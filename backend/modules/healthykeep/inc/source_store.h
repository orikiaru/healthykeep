#pragma once
#include "app.h"
#include "oi_db.h"
#include "oi_rpcdata_sourcedeleteresult.h"
#include "oi_rpcdata_sourcethumbnailresult.h"
#include "oi_rpcdata_sourceuploadresult.h"
#include "oi_rpcdata_sourcepageresult.h"

struct SourceFile
{
	std::string sMimeType;
	std::string sBytes;
};

class SourceStore
{
  public:
	static OI::Coro::TaskResult<ServiceStatus> MatchPdf(uint64_t iMemberId, std::string sHash, uint64_t iReuseSourceId, OI::RpcData::SourceUploadResult& stResult);
	static OI::Coro::TaskResult<ServiceStatus> Stage(uint64_t iMemberId, std::string sName, std::string sMimeType, std::string sBytes, uint32_t iPageCount, OI::RpcData::SourceUploadResult& stResult);
	static OI::Coro::Task SavePage(uint64_t iMemberId, uint64_t iSourceId, uint32_t iPage, std::string sBytes, OI::RpcData::SourcePageResult& stResult);
	static OI::Coro::TaskResult<ServiceStatus> Read(uint64_t iMemberId, uint64_t iSourceId, bool bThumbnail, SourceFile& stResult);
	static OI::Coro::Task ReadForImport(uint64_t iMemberId, uint64_t iSourceId, bool bIncludeOriginal, SourceFile& stResult);
	static OI::Coro::Task ReadPage(uint64_t iMemberId, uint64_t iSourceId, uint32_t iPage, SourceFile& stResult);
	static OI::Coro::TaskResult<ServiceStatus> SaveThumbnail(uint64_t iMemberId, uint64_t iSourceId, std::string sBytes, OI::RpcData::SourceThumbnailResult& stResult);
	static OI::Coro::TaskResult<ServiceStatus> Discard(uint64_t iMemberId, uint64_t iSourceId, OI::RpcData::SourceDeleteResult& stResult);

	// 同一成员的来源分配、指标替换和清理均先锁成员行。
	static void LockMember(OI::Db::Batch& stBatch, uint64_t iMemberId);
	static void AddDeletePending(OI::Db::Batch& stBatch, uint64_t iMemberId, uint64_t iSourceId);
	static void AddRetainSource(OI::Db::Batch& stBatch, uint64_t iMemberId, uint64_t iSourceId, bool bRequireUnexpired);
	static void AddDeleteStaged(OI::Db::Batch& stBatch, uint64_t iMemberId, uint64_t iSourceId, bool bRequireFound);
	static void RemoveUnreferenced(OI::Db::Batch& stBatch, uint64_t iMemberId);
	static OI::Coro::Task PurgeExpired();

  private:
	static int32_t RunPdfTool(const std::string& sOriginal, uint32_t iPage, std::string& sOutput);
	static OI::Coro::Task StoreLegacyPages(uint64_t iMemberId, uint64_t iSourceId, uint32_t iPageCount, const std::string& sOriginal);
	static OI::Db::Batch BuildStage(uint64_t iMemberId, const std::string& sName, const std::string& sMimeType, const std::string& sBytes);
	static void RemoveUnusedFiles(OI::Db::Batch& stBatch, uint64_t iMemberId);
};
