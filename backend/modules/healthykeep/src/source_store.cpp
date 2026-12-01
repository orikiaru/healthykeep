#include "source_store.h"
#include "archive_mgr.h"
#include "oi_db_table.h"
#include "oi_json_wire.h"
#include "oi_rpcdata_memberrow.h"
#include "oi_rpcdata_reportsourcerow.h"
#include "oi_rpcdata_sourcefilerow.h"
#include <algorithm>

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
	stBatch.Add("DELETE FROM source_files WHERE member=? AND NOT EXISTS (SELECT 1 FROM report_sources s WHERE s.file_id=source_files.id)", {OI::Db::Parameter(iMemberId)});
}

void SourceStore::RemoveUnreferenced(OI::Db::Batch& stBatch, uint64_t iMemberId)
{
	stBatch.Add("DELETE FROM report_sources WHERE member=? AND expires_at=0 AND NOT EXISTS (SELECT 1 FROM report_metrics m WHERE m.source_id=report_sources.id)", {OI::Db::Parameter(iMemberId)});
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
