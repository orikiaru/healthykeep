#include "source_store.h"
#include "archive_mgr.h"
#include "oi_db_table.h"
#include "oi_json_wire.h"
#include "oi_rpcdata_memberrow.h"
#include "oi_rpcdata_reportsourcerow.h"
#include "oi_rpcdata_sourcefilerow.h"
#include <algorithm>
#include "oi_rpcdata_sourcepagerow.h"
#include <cstdio>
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

void SourceStore::RemoveUnusedFiles(OI::Db::Batch& stBatch, uint64_t iMemberId)
{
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

OI::Db::Batch SourceStore::BuildStage(uint64_t iMemberId, const std::string& sName, const std::string& sMimeType, std::string sBytes)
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

OI::Coro::TaskResult<ServiceStatus> SourceStore::Stage(uint64_t iMemberId, std::string sName, std::string sMimeType, std::string sBytes, OI::RpcData::SourceUploadResult& stResult)
{
	try
	{
		ReportFile::Validate(sMimeType, sBytes);
		const bool bHasControl = std::any_of(sName.begin(), sName.end(), [](unsigned char iByte)
		{
			return iByte < 32 || iByte == 127;
		});
		RequestError::Check(!sName.empty() && sName.size() <= 255 && !bHasControl && OI::Rpc::ValidJsonUtf8(sName), 400, "文件名为空、过长或包含无效字符");
		co_await PurgeExpired();
		auto stBatch = BuildStage(iMemberId, sName, sMimeType, std::move(sBytes));
		std::vector<OI::Db::Result> vResults;
		co_await ArchiveMgr::Instance().Transaction(std::move(stBatch), vResults);
		const auto& stMetadata = vResults.at(vResults.size() - 2);
		const auto iSourceId = vResults.back().iInsertId;
		SourceFileRow stFile;
		RequestError::Check(iSourceId && stMetadata.vRows.size() == 1 && stFile.FromDbMap(stMetadata.vRows.front().mCells), 503, "暂存来源数据错误");
		stResult.iSourceId = iSourceId;
		stResult.bHasThumbnail = stFile.bHasThumbnail;
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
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
		stBatch.Add("UPDATE source_files f JOIN report_sources s ON s.file_id=f.id AND s.member=f.member SET " + stFields.sAssignments + " WHERE s.member=? AND s.id=? AND (s.expires_at=0 OR s.expires_at>UNIX_TIMESTAMP()) AND f.has_thumbnail=0", std::move(stFields.vParameters));
		stBatch.Add("SELECT f.has_thumbnail FROM source_files f JOIN report_sources s ON s.file_id=f.id AND s.member=f.member WHERE s.member=? AND s.id=? AND (s.expires_at=0 OR s.expires_at>UNIX_TIMESTAMP())", {OI::Db::Parameter(iMemberId), OI::Db::Parameter(iSourceId)});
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
		sSql += " FROM report_sources s JOIN source_files f ON f.id=s.file_id AND f.member=s.member WHERE s.member=? AND s.id=? AND (s.expires_at=0 OR s.expires_at>UNIX_TIMESTAMP())";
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
	sSql += " FROM report_sources s JOIN source_files f ON f.id=s.file_id AND f.member=s.member WHERE s.member=? AND s.id=? AND s.expires_at>UNIX_TIMESTAMP()";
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
		ReportSourceRow stSource;
		stSource.iId = iSourceId;
		OI::Db::BoundSql stDelete;
		const int32_t iCode = OI::Db::BuildDeleteByKey(ReportSourceRow::DbTableName(), stSource, stDelete);
		RequestError::Check(iCode == OI_OK, 500, "无法构造暂存来源删除语句");
		stDelete.sSql += " AND member=? AND expires_at>0";
		stDelete.vParameters.emplace_back(iMemberId);
		stBatch.AddExpectAffected(1, std::move(stDelete.sSql), std::move(stDelete.vParameters));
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

namespace
{
// qpdf needs seekable input. Anonymous temporary files disappear on close.
int32_t ExtractPdfPage(std::string sOriginal, uint32_t iPage, std::string& sPage)
{
	const auto fnClose = [](FILE* pFile) { fclose(pFile); };
	using File = std::unique_ptr<FILE, decltype(fnClose)>;
	File pInput(tmpfile(), fnClose);
	File pOutput(tmpfile(), fnClose);
	if (!pInput || !pOutput || fwrite(sOriginal.data(), 1, sOriginal.size(), pInput.get()) != sOriginal.size() || fflush(pInput.get()) != 0)
	{
		return 503;
	}
	rewind(pInput.get());
	const auto sNumber = std::to_string(iPage);
	const char* vArgs[] = {"prlimit", "--as=536870912", "--cpu=10", "--fsize=16777215", "--", "qpdf", "--empty", "--pages", "/proc/self/fd/0", sNumber.c_str(), "--", "-", nullptr};
	posix_spawn_file_actions_t stActions;
	if (posix_spawn_file_actions_init(&stActions) != 0)
	{
		return 503;
	}
	pid_t iPid = 0;
	int iCode = posix_spawn_file_actions_adddup2(&stActions, fileno(pInput.get()), STDIN_FILENO);
	if (!iCode) iCode = posix_spawn_file_actions_adddup2(&stActions, fileno(pOutput.get()), STDOUT_FILENO);
	if (!iCode) iCode = posix_spawn_file_actions_addopen(&stActions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
	if (!iCode) iCode = posix_spawn_file_actions_addclosefrom_np(&stActions, 3);
	if (!iCode) iCode = posix_spawn(&iPid, "/usr/bin/prlimit", &stActions, nullptr, const_cast<char**>(vArgs), environ);
	posix_spawn_file_actions_destroy(&stActions);
	if (iCode) return 503;
	int iStatus = 0;
	pid_t iWait;
	do
	{
		iWait = waitpid(iPid, &iStatus, 0);
	} while (iWait < 0 && errno == EINTR);
	if (iWait < 0 || !WIFEXITED(iStatus)) return 422;
	if (WEXITSTATUS(iStatus) == 127) return 503;
	if (WEXITSTATUS(iStatus) != 0 && WEXITSTATUS(iStatus) != 3) return 422;
	if (fseek(pOutput.get(), 0, SEEK_END) != 0) return 503;
	const long iSize = ftell(pOutput.get());
	if (iSize <= 0 || iSize > 16777215) return 422;
	rewind(pOutput.get());
	sPage.resize(iSize);
	return fread(sPage.data(), 1, sPage.size(), pOutput.get()) == sPage.size() ? 0 : 503;
}
}

OI::Coro::Task SourceStore::ReadPage(uint64_t iMemberId, uint64_t iSourceId, uint32_t iPage, SourceFile& stResult)
{
	auto& stArchive = ArchiveMgr::Instance();
	std::vector<OI::Db::Parameter> vParameters{iMemberId, iSourceId, iPage};
	auto stRows = co_await stArchive.Query("SELECT p.document FROM source_pages p JOIN report_sources s ON s.id=p.source_id AND s.member=p.member WHERE p.member=? AND p.source_id=? AND p.page_number=? AND (s.expires_at=0 OR s.expires_at>UNIX_TIMESTAMP())", std::move(vParameters));
	if (!stRows.vRows.empty())
	{
		OI::RpcData::SourcePageRow stPage;
		RequestError::Check(stPage.FromDbMap(stRows.vRows.front().mCells), 503, "来源页读取失败");
		stResult.sBytes.assign(stPage.stDocument.Data(), stPage.stDocument.Size());
		stResult.sMimeType = "application/pdf";
		co_return;
	}
	const auto stStatus = co_await Read(iMemberId, iSourceId, false, stResult);
	RequestError::Check(!stStatus.iCode, stStatus.iCode, stStatus.sErrMsg);
	if (stResult.sMimeType != "application/pdf")
	{
		RequestError::Check(iPage == 1, 404, "图片只有一页");
		co_return;
	}
	std::string sPage;
	const auto iCode = co_await OI::Coro::RunBlocking(ExtractPdfPage, std::move(stResult.sBytes), iPage, sPage);
	RequestError::Check(iCode == 0, iCode, "无法提取该页，可下载原件核对页码");
	OI::RpcData::SourcePageRow stPage;
	stPage.stDocument.Append(sPage.data(), sPage.size());
	OI::Db::Picked stFields;
	RequestError::Check(OI::Db::Pick(stPage, stFields, &OI::RpcData::SourcePageRow::stDocument) == OI_OK, 503, "来源页编码失败");
	stFields.vParameters.emplace_back(iPage);
	stFields.vParameters.emplace_back(iSourceId);
	stFields.vParameters.emplace_back(iMemberId);
	OI::Db::Batch stBatch;
	LockMember(stBatch, iMemberId);
	stBatch.Add("INSERT INTO source_pages(document,page_number,source_id,member) SELECT ?,?,s.id,s.member FROM report_sources s WHERE s.id=? AND s.member=? AND (s.expires_at=0 OR s.expires_at>UNIX_TIMESTAMP()) ON DUPLICATE KEY UPDATE source_id=source_pages.source_id", std::move(stFields.vParameters));
	co_await stArchive.Transaction(std::move(stBatch));
	stResult.sBytes = std::move(sPage);
}
