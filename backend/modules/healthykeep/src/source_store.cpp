#include "source_store.h"
#include "archive_mgr.h"
#include "oi_db_table.h"
#include "oi_json_wire.h"
#include "oi_rpcdata_memberrow.h"
#include "oi_rpcdata_reportsourcerow.h"
#include "oi_rpcdata_pendingimportrow.h"
#include "oi_rpcdata_sourcefilerow.h"
#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <charconv>
#include <memory>
#include <spawn.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>

using OI::RpcData::MemberRow;
using OI::RpcData::ReportSourceRow;
using OI::RpcData::SourceFileRow;

void SourceStore::LockMember(OI::Db::Batch& stBatch, uint64_t iMemberId)
{
	MemberRow stMember;
	stMember.iId = iMemberId;
	OI::Db::BoundSql stLock;
	const int32_t iCode = OI::Db::BuildSelectByKey(MemberRow::DbTableName(), stMember, stLock, &MemberRow::iId);
	RequestError::Check(iCode == OI_OK, 500, "无法构造成员锁定语句");
	stLock.sSql += " FOR UPDATE";
	stBatch.Add(std::move(stLock.sSql), std::move(stLock.vParameters));
}

void SourceStore::AddDeletePending(OI::Db::Batch& stBatch, uint64_t iMemberId, uint64_t iSourceId)
{
	OI::RpcData::PendingImportRow stPending;
	stPending.iSourceId = iSourceId;
	OI::Db::BoundSql stDelete;
	RequestError::Check(OI::Db::BuildDeleteByKey(stPending.DbTableName(), stPending, stDelete) == OI_OK, 500, "无法构造待确认草稿删除语句");
	stDelete.sSql += " AND member=?";
	stDelete.vParameters.emplace_back(iMemberId);
	stBatch.AddExpectAffected(1, std::move(stDelete.sSql), std::move(stDelete.vParameters));
}

void SourceStore::AddRetainSource(OI::Db::Batch& stBatch, uint64_t iMemberId, uint64_t iSourceId, bool bRequireUnexpired)
{
	ReportSourceRow stSource;
	stSource.iId = iSourceId;
	stSource.iExpiresAt = 0;
	OI::Db::BoundSql stUpdate;
	RequestError::Check(OI::Db::BuildUpdateByKey(ReportSourceRow::DbTableName(), stSource, stUpdate, &ReportSourceRow::iExpiresAt) == OI_OK, 500, "无法构造来源保留语句");
	stUpdate.sSql += " AND member=?";
	stUpdate.vParameters.emplace_back(iMemberId);
	if (bRequireUnexpired)
	{
		stUpdate.sSql += " AND expires_at>UNIX_TIMESTAMP()";
		stBatch.AddExpectAffected(1, std::move(stUpdate.sSql), std::move(stUpdate.vParameters));
	}
	else
	{
		stBatch.Add(std::move(stUpdate.sSql), std::move(stUpdate.vParameters));
	}
}

void SourceStore::AddDeleteStaged(OI::Db::Batch& stBatch, uint64_t iMemberId, uint64_t iSourceId, bool bRequireFound)
{
	ReportSourceRow stSource;
	stSource.iId = iSourceId;
	OI::Db::BoundSql stDelete;
	RequestError::Check(OI::Db::BuildDeleteByKey(ReportSourceRow::DbTableName(), stSource, stDelete) == OI_OK, 500, "无法构造暂存来源删除语句");
	stDelete.sSql += " AND member=? AND expires_at>0";
	stDelete.vParameters.emplace_back(iMemberId);
	if (bRequireFound)
	{
		stBatch.AddExpectAffected(1, std::move(stDelete.sSql), std::move(stDelete.vParameters));
	}
	else
	{
		stBatch.Add(std::move(stDelete.sSql), std::move(stDelete.vParameters));
	}
}

void SourceStore::RemoveUnusedFiles(OI::Db::Batch& stBatch, uint64_t iMemberId)
{
	stBatch.Add("DELETE FROM source_page_uploads WHERE member=? AND NOT EXISTS (SELECT 1 FROM report_sources s WHERE s.id=source_page_uploads.source_id AND s.member=source_page_uploads.member)", {iMemberId});
	stBatch.Add("DELETE FROM source_pages WHERE member=? AND NOT EXISTS (SELECT 1 FROM report_sources s WHERE s.id=source_pages.source_id AND s.member=source_pages.member)", {iMemberId});
	stBatch.Add("DELETE FROM source_files WHERE member=? AND NOT EXISTS (SELECT 1 FROM report_sources s WHERE s.file_id=source_files.id)", {OI::Db::Parameter(iMemberId)});
}

void SourceStore::RemoveUnreferenced(OI::Db::Batch& stBatch, uint64_t iMemberId)
{
	stBatch.Add("DELETE FROM report_sources WHERE member=? AND expires_at=0 AND NOT EXISTS (SELECT 1 FROM pending_imports d WHERE d.source_id=report_sources.id) AND NOT EXISTS (SELECT 1 FROM report_metrics m WHERE m.source_id=report_sources.id)", {OI::Db::Parameter(iMemberId)});
	RemoveUnusedFiles(stBatch, iMemberId);
}

OI::Coro::Task SourceStore::PurgeExpired()
{
	auto& stArchive = ArchiveMgr::Instance();
	auto stExpired = co_await stArchive.Query("SELECT DISTINCT member FROM report_sources WHERE expires_at>0 AND expires_at<=UNIX_TIMESTAMP() LIMIT 16", {});
	std::vector<ReportSourceRow> vExpired;
	RequestError::Check(OI::Db::FromRows(stExpired, vExpired) == OI_OK, 503, "暂存来源数据错误");
	for (const auto& stSource : vExpired)
	{
		OI::Db::Batch stBatch;
		LockMember(stBatch, stSource.iMember);
		stBatch.Add("DELETE FROM report_sources WHERE member=? AND expires_at>0 AND expires_at<=UNIX_TIMESTAMP()", {OI::Db::Parameter(stSource.iMember)});
		RemoveUnusedFiles(stBatch, stSource.iMember);
		co_await stArchive.Transaction(std::move(stBatch));
	}
}

OI::Coro::TaskResult<ServiceStatus> SourceStore::MatchPdf(uint64_t iMemberId, std::string sHash, uint64_t iReuseSourceId, OI::RpcData::SourceUploadResult& stResult)
{
	try
	{
		const std::string sMatch = " FROM source_files f JOIN report_sources s ON s.member=f.member AND s.file_id=f.id "
		                           "WHERE f.member=? AND f.sha256=? AND f.mime_type='application/pdf' "
		                           "AND (s.expires_at=0 OR s.expires_at>UNIX_TIMESTAMP()) "
		                           "AND NOT EXISTS (SELECT 1 FROM source_page_uploads u WHERE u.source_id=s.id) ";
		auto& stArchive = ArchiveMgr::Instance();
		if (iReuseSourceId)
		{
			OI::Db::Batch stBatch;
			LockMember(stBatch, iMemberId);
			stBatch.AddExpectAffected(1, "INSERT INTO report_sources(member,file_id,file_name,expires_at) SELECT s.member,s.file_id,s.file_name,UNIX_TIMESTAMP()+86400" + sMatch + "AND s.id=?", {iMemberId, sHash, iReuseSourceId});
			// The new draft can be deleted independently of the matched source.
			stBatch.Add("INSERT INTO source_pages(source_id,member,page_number,document) SELECT LAST_INSERT_ID(),member,page_number,document FROM source_pages WHERE member=? AND source_id=?", {iMemberId, iReuseSourceId});
			stBatch.Add("SELECT has_thumbnail FROM source_files WHERE member=? AND sha256=?", {iMemberId, sHash});
			std::vector<OI::Db::Result> vResults;
			co_await stArchive.Transaction(std::move(stBatch), vResults, 404, "原件已移除，请重新选择 PDF");
			stResult.iSourceId = vResults.at(1).iInsertId;
			stResult.bHasThumbnail = vResults.back().vRows.at(0).at("has_thumbnail").as_uint64() != 0;
		}
		else
		{
			std::vector<OI::Db::Parameter> vParameters{iMemberId, sHash};
			const auto stRows = co_await stArchive.Query("SELECT s.id,f.has_thumbnail" + sMatch + "ORDER BY s.id LIMIT 1", std::move(vParameters));
			if (!stRows.vRows.empty())
			{
				stResult.iSourceId = stRows.vRows.front().at("id").as_uint64();
				stResult.bHasThumbnail = stRows.vRows.front().at("has_thumbnail").as_uint64() != 0;
			}
		}
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}

OI::Db::Batch SourceStore::BuildStage(uint64_t iMemberId, const std::string& sName, const std::string& sMimeType, const std::string& sBytes)
{
	SourceFileRow stFile;
	stFile.iMember = iMemberId;
	stFile.sSha256 = MemberCredential::Digest(sBytes);
	stFile.sMimeType = sMimeType;
	stFile.stOriginal.Append(sBytes.data(), sBytes.size());
	OI::Db::BoundSql stInsert;
	const int32_t iCode = OI::Db::BuildInsert(SourceFileRow::DbTableName(), stFile, stInsert);
	RequestError::Check(iCode == OI_OK, 500, "无法构造来源文件写入语句");
	// 相同原件复用已有行，包括其中已保存的缩略图。
	stInsert.sSql += " ON DUPLICATE KEY UPDATE id=id";
	OI::Db::Batch stBatch;
	LockMember(stBatch, iMemberId);
	stBatch.Add(std::move(stInsert.sSql), std::move(stInsert.vParameters));
	stBatch.Add("SELECT has_thumbnail FROM source_files WHERE member=? AND sha256=?", {iMemberId, stFile.sSha256});
	stBatch.AddExpectAffected(1, "INSERT INTO report_sources(member,file_id,file_name,expires_at) SELECT member,id,?,UNIX_TIMESTAMP()+86400 FROM source_files WHERE member=? AND sha256=?", {sName, iMemberId, stFile.sSha256});
	return stBatch;
}

OI::Coro::TaskResult<ServiceStatus> SourceStore::Stage(uint64_t iMemberId, std::string sName, std::string sMimeType, std::string sBytes, uint32_t iPageCount, OI::RpcData::SourceUploadResult& stResult)
{
	uint64_t iPartialSource = 0;
	ServiceStatus stFailure;
	try
	{
		ReportFile::Validate(sMimeType, sBytes);
		const bool bHasControl = std::any_of(sName.begin(), sName.end(), [](unsigned char iByte)
		{
			return iByte < 32 || iByte == 127;
		});
		RequestError::Check(!sName.empty() && sName.size() <= 255 && !bHasControl && OI::Rpc::ValidJsonUtf8(sName), 400, "文件名为空、过长或包含无效字符");
		RequestError::Check(!iPageCount || sMimeType == "application/pdf", 400, "只有 PDF 可以上传分页");
		const bool bLegacyPdf = !iPageCount && sMimeType == "application/pdf";
		if (bLegacyPdf)
		{
			std::string sCount;
			const auto iCode = co_await OI::Coro::RunBlocking(RunPdfTool, sBytes, 0U, sCount);
			RequestError::Check(iCode == 0, iCode > 0 ? iCode : 503, "无法读取 PDF 页数");
			sCount = ReportText::Trim(std::move(sCount));
			const auto* pEnd = sCount.data() + sCount.size();
			const auto stParse = std::from_chars(sCount.data(), pEnd, iPageCount);
			RequestError::Check(stParse.ec == std::errc{} && stParse.ptr == pEnd && iPageCount, 422, "PDF 页数无效");
		}
		co_await PurgeExpired();
		auto stBatch = BuildStage(iMemberId, sName, sMimeType, sBytes);
		if (iPageCount)
		{
			stBatch.AddExpectAffected(1, "INSERT INTO source_page_uploads(source_id,member,page_count) VALUES(LAST_INSERT_ID(),?,?)", {iMemberId, iPageCount});
		}
		std::vector<OI::Db::Result> vResults;
		co_await ArchiveMgr::Instance().Transaction(std::move(stBatch), vResults);
		const auto& stMetadata = vResults.at(2);
		const auto iSourceId = vResults.at(3).iInsertId;
		SourceFileRow stFile;
		RequestError::Check(iSourceId && stMetadata.vRows.size() == 1 && stFile.FromDbMap(stMetadata.vRows.front().mCells), 503, "暂存来源数据错误");
		if (bLegacyPdf)
		{
			iPartialSource = iSourceId;
			co_await StoreLegacyPages(iMemberId, iSourceId, iPageCount, sBytes);
		}
		stResult.iSourceId = iSourceId;
		stResult.bHasThumbnail = stFile.bHasThumbnail;
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		stFailure = ServiceStatus::FromException(stError);
	}
	if (iPartialSource)
	{
		OI::RpcData::SourceDeleteResult stDiscarded;
		co_await Discard(iMemberId, iPartialSource, stDiscarded);
	}
	co_return stFailure;
}

OI::Coro::TaskResult<ServiceStatus> SourceStore::SaveThumbnail(uint64_t iMemberId, uint64_t iSourceId, std::string sBytes, OI::RpcData::SourceThumbnailResult& stResult)
{
	try
	{
		RequestError::Check(sBytes.size() <= 100 * 1024, 413, "缩略图超过 100 KiB");
		ReportFile::Validate("image/jpeg", sBytes);
		OI::Db::Batch stBatch;
		LockMember(stBatch, iMemberId);
		SourceFileRow stFile;
		stFile.stThumbnail.Append(sBytes.data(), sBytes.size());
		stFile.bHasThumbnail = true;
		OI::Db::Picked stFields;
		const int32_t iCode = OI::Db::Pick(stFile, stFields, &SourceFileRow::stThumbnail, &SourceFileRow::bHasThumbnail);
		RequestError::Check(iCode == OI_OK, 500, "无法构造缩略图写入语句");
		stFields.vParameters.emplace_back(iMemberId);
		stFields.vParameters.emplace_back(iSourceId);
		const std::string sVisibleSource = " WHERE s.member=? AND s.id=? AND (s.expires_at=0 OR s.expires_at>UNIX_TIMESTAMP()) AND NOT EXISTS (SELECT 1 FROM source_page_uploads u WHERE u.source_id=s.id)";
		stBatch.Add("UPDATE source_files f JOIN report_sources s ON s.file_id=f.id AND s.member=f.member SET " + stFields.sAssignments + sVisibleSource + " AND f.has_thumbnail=0", std::move(stFields.vParameters));
		stBatch.Add("SELECT f.has_thumbnail FROM source_files f JOIN report_sources s ON s.file_id=f.id AND s.member=f.member" + sVisibleSource, {OI::Db::Parameter(iMemberId), OI::Db::Parameter(iSourceId)});
		std::vector<OI::Db::Result> vResults;
		co_await ArchiveMgr::Instance().Transaction(std::move(stBatch), vResults);
		RequestError::Check(!vResults.back().vRows.empty(), 404, "未找到来源文件");
		SourceFileRow stSaved;
		RequestError::Check(stSaved.FromDbMap(vResults.back().vRows.front().mCells) && stSaved.bHasThumbnail, 503, "缩略图数据错误");
		stResult.bSaved = true;
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}

OI::Coro::TaskResult<ServiceStatus> SourceStore::Read(uint64_t iMemberId, uint64_t iSourceId, bool bThumbnail, SourceFile& stResult)
{
	try
	{
		std::string sSql = bThumbnail ? "SELECT f.thumbnail" : "SELECT f.mime_type,f.original";
		sSql += " FROM report_sources s JOIN source_files f ON f.id=s.file_id AND f.member=s.member WHERE s.member=? AND s.id=? AND (s.expires_at=0 OR s.expires_at>UNIX_TIMESTAMP()) AND NOT EXISTS (SELECT 1 FROM source_page_uploads u WHERE u.source_id=s.id)";
		if (bThumbnail)
		{
			sSql += " AND f.has_thumbnail=1";
		}
		std::vector<OI::Db::Parameter> vParameters{iMemberId, iSourceId};
		auto stRows = co_await ArchiveMgr::Instance().Query(std::move(sSql), std::move(vParameters));
		RequestError::Check(!stRows.vRows.empty(), 404, "未找到来源文件或缩略图");
		SourceFileRow stFile;
		RequestError::Check(stFile.FromDbMap(stRows.vRows.front().mCells), 503, "来源文件数据错误");
		const auto& stBytes = bThumbnail ? stFile.stThumbnail : stFile.stOriginal;
		stResult.sMimeType = bThumbnail ? "image/jpeg" : std::move(stFile.sMimeType);
		stResult.sBytes.assign(stBytes.Data(), stBytes.Size());
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}

OI::Coro::Task SourceStore::ReadForImport(uint64_t iMemberId, uint64_t iSourceId, bool bIncludeOriginal, SourceFile& stResult)
{
	std::string sSql = bIncludeOriginal ? "SELECT f.mime_type,f.original" : "SELECT f.mime_type";
	sSql += " FROM report_sources s JOIN source_files f ON f.id=s.file_id AND f.member=s.member WHERE s.member=? AND s.id=? AND s.expires_at>UNIX_TIMESTAMP() AND NOT EXISTS (SELECT 1 FROM source_page_uploads u WHERE u.source_id=s.id)";
	std::vector<OI::Db::Parameter> vParameters{iMemberId, iSourceId};
	auto stRows = co_await ArchiveMgr::Instance().Query(std::move(sSql), std::move(vParameters));
	RequestError::Check(!stRows.vRows.empty(), 404, "待识别原件不存在");
	SourceFileRow stFile;
	RequestError::Check(stFile.FromDbMap(stRows.vRows.front().mCells), 503, "来源文件数据错误");
	stResult.sMimeType = std::move(stFile.sMimeType);
	if (bIncludeOriginal)
	{
		stResult.sBytes.assign(stFile.stOriginal.Data(), stFile.stOriginal.Size());
	}
}

OI::Coro::TaskResult<ServiceStatus> SourceStore::Discard(uint64_t iMemberId, uint64_t iSourceId, OI::RpcData::SourceDeleteResult& stResult)
{
	try
	{
		OI::Db::Batch stBatch;
		LockMember(stBatch, iMemberId);
		AddDeleteStaged(stBatch, iMemberId, iSourceId, true);
		RemoveUnusedFiles(stBatch, iMemberId);
		co_await ArchiveMgr::Instance().Transaction(std::move(stBatch), 404, "未找到可撤销的暂存来源");
		stResult.bDeleted = true;
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}

// Older clients submit only the original. qpdf runs during staging, never during reads.
int32_t SourceStore::RunPdfTool(const std::string& sOriginal, uint32_t iPage, std::string& sOutput)
{
	const auto fnClose = [](FILE* pFile)
	{
		fclose(pFile);
	};
	using File = std::unique_ptr<FILE, decltype(fnClose)>;
	File pInput(tmpfile(), fnClose);
	File pOutput(tmpfile(), fnClose);
	if (!pInput || !pOutput || fwrite(sOriginal.data(), 1, sOriginal.size(), pInput.get()) != sOriginal.size() || fflush(pInput.get()) != 0)
	{
		return 503;
	}
	rewind(pInput.get());
	const auto sNumber = std::to_string(iPage);
	const char* vPages[] = {"prlimit", "--as=536870912", "--cpu=10", "--fsize=16777215", "--", "qpdf", "--empty", "--pages", "/proc/self/fd/0", sNumber.c_str(), "--", "-", nullptr};
	const char* vCount[] = {"prlimit", "--as=536870912", "--cpu=10", "--fsize=16777215", "--", "qpdf", "--show-npages", "/proc/self/fd/0", nullptr};
	const auto vArgs = iPage ? vPages : vCount;
	posix_spawn_file_actions_t stActions;
	if (posix_spawn_file_actions_init(&stActions) != 0)
	{
		return 503;
	}
	pid_t iPid = 0;
	int iCode = posix_spawn_file_actions_adddup2(&stActions, fileno(pInput.get()), STDIN_FILENO);
	if (!iCode)
	{
		iCode = posix_spawn_file_actions_adddup2(&stActions, fileno(pOutput.get()), STDOUT_FILENO);
	}
	if (!iCode)
	{
		iCode = posix_spawn_file_actions_addopen(&stActions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
	}
	if (!iCode)
	{
		iCode = posix_spawn_file_actions_addclosefrom_np(&stActions, 3);
	}
	std::string sPath = "PATH=/usr/bin:/bin";
	if (const char* pPath = std::getenv("PATH"))
	{
		if (*pPath)
		{
			sPath = std::string("PATH=") + pPath;
		}
	}
	// qpdf only needs PATH. Database and process credentials stay in this process.
	char* vEnvironment[] = {sPath.data(), nullptr};
	if (!iCode)
	{
		iCode = posix_spawn(&iPid, "/usr/bin/prlimit", &stActions, nullptr, const_cast<char**>(vArgs), vEnvironment);
	}
	posix_spawn_file_actions_destroy(&stActions);
	if (iCode)
	{
		return 503;
	}
	int iStatus = 0;
	pid_t iWait;
	do
	{
		iWait = waitpid(iPid, &iStatus, 0);
	} while (iWait < 0 && errno == EINTR);
	if (iWait < 0 || !WIFEXITED(iStatus))
	{
		return 422;
	}
	if (WEXITSTATUS(iStatus) == 127)
	{
		return 503;
	}
	if (WEXITSTATUS(iStatus) != 0 && WEXITSTATUS(iStatus) != 3)
	{
		return 422;
	}
	if (fseek(pOutput.get(), 0, SEEK_END) != 0)
	{
		return 503;
	}
	const long iSize = ftell(pOutput.get());
	if (iSize <= 0 || iSize > 16777215)
	{
		return 422;
	}
	rewind(pOutput.get());
	sOutput.resize(iSize);
	return fread(sOutput.data(), 1, sOutput.size(), pOutput.get()) == sOutput.size() ? 0 : 503;
}

OI::Coro::Task SourceStore::StoreLegacyPages(uint64_t iMemberId, uint64_t iSourceId, uint32_t iPageCount, const std::string& sOriginal)
{
	for (uint64_t iNumber = 1; iNumber <= iPageCount; ++iNumber)
	{
		const auto iPage = static_cast<uint32_t>(iNumber);
		std::string sPage;
		if (iPageCount == 1)
		{
			sPage = sOriginal;
		}
		else
		{
			const auto iCode = co_await OI::Coro::RunBlocking(RunPdfTool, sOriginal, iPage, sPage);
			RequestError::Check(iCode == 0, iCode > 0 ? iCode : 503, "无法提取 PDF 分页");
		}
		OI::RpcData::SourcePageResult stSaved;
		co_await SavePage(iMemberId, iSourceId, iPage, std::move(sPage), stSaved);
	}
}

OI::Coro::Task SourceStore::SavePage(uint64_t iMemberId, uint64_t iSourceId, uint32_t iPage, std::string sBytes, OI::RpcData::SourcePageResult& stResult)
{
	const auto sDigest = MemberCredential::Digest(sBytes);
	OI::Db::Batch stBatch;
	LockMember(stBatch, iMemberId);
	stBatch.Add("INSERT INTO source_pages(source_id,member,page_number,document) "
	            "SELECT u.source_id,u.member,?,? FROM source_page_uploads u JOIN report_sources s ON s.id=u.source_id AND s.member=u.member "
	            "WHERE u.member=? AND u.source_id=? AND s.expires_at>UNIX_TIMESTAMP() AND ?<=u.page_count "
	            "ON DUPLICATE KEY UPDATE document=source_pages.document",
	    {iPage, OI::Db::Parameter::Binary(std::move(sBytes)), iMemberId, iSourceId, iPage});
	stBatch.Add("SELECT p.page_number,COALESCE(SHA2(p.document,256)=?,0) AS matches FROM report_sources s "
	            "LEFT JOIN source_pages p ON p.source_id=s.id AND p.member=s.member AND p.page_number=? "
	            "WHERE s.id=? AND s.member=? AND (s.expires_at=0 OR s.expires_at>UNIX_TIMESTAMP())", {sDigest, iPage, iSourceId, iMemberId});
	stBatch.Add("DELETE FROM source_page_uploads WHERE member=? AND source_id=? AND page_count="
	            "(SELECT COUNT(*) FROM source_pages p WHERE p.source_id=source_page_uploads.source_id AND p.member=source_page_uploads.member)",
	    {iMemberId, iSourceId});
	std::vector<OI::Db::Result> vResults;
	co_await ArchiveMgr::Instance().Transaction(std::move(stBatch), vResults);
	const auto& vRows = vResults.at(2).vRows;
	RequestError::Check(!vRows.empty(), 404, "未找到可上传的来源");
	RequestError::Check(!vRows.front().at("page_number").is_null(), 422, "来源页码无效");
	RequestError::Check(vRows.front().at("matches").as_uint64() != 0, 409, "该页已保存且内容不同");
	stResult.bSaved = true;
}

OI::Coro::Task SourceStore::ReadPage(uint64_t iMemberId, uint64_t iSourceId, uint32_t iPage, SourceFile& stResult)
{
	std::vector<OI::Db::Parameter> vParameters{iPage, iPage, iMemberId, iSourceId};
	const auto stRows = co_await ArchiveMgr::Instance().Query(
	    "SELECT f.mime_type,CASE WHEN f.mime_type='application/pdf' THEN p.document WHEN ?=1 THEN f.original END AS original "
	    "FROM report_sources s JOIN source_files f ON f.id=s.file_id AND f.member=s.member "
	    "LEFT JOIN source_pages p ON p.source_id=s.id AND p.member=s.member AND p.page_number=? "
	    "WHERE s.member=? AND s.id=? AND (s.expires_at=0 OR s.expires_at>UNIX_TIMESTAMP()) "
	    "AND NOT EXISTS (SELECT 1 FROM source_page_uploads u WHERE u.source_id=s.id)", std::move(vParameters));
	RequestError::Check(!stRows.vRows.empty(), 404, "未找到来源文件");
	const auto& stRow = stRows.vRows.front();
	if (stRow.at("original").is_null())
	{
		if (stRow.at("mime_type").as_string() == "application/pdf")
		{
			throw RequestError(422, "未找到该页，请核对页码");
		}
		throw RequestError(404, "图片只有一页");
	}
	SourceFileRow stFile;
	RequestError::Check(stFile.FromDbMap(stRow.mCells), 503, "来源页读取失败");
	stResult.sMimeType = std::move(stFile.sMimeType);
	stResult.sBytes.assign(stFile.stOriginal.Data(), stFile.stOriginal.Size());
}
