#pragma once
#include "app.h"
#include "oi_db.h"
#include "oi_rpcdata_sourcedeleteresult.h"
#include "oi_rpcdata_sourcethumbnailresult.h"
#include "oi_rpcdata_sourceuploadresult.h"

struct SourceFile
{
	std::string sMimeType;
	std::string sBytes;
};

class SourceStore
{
  public:
	static OI::Coro::TaskResult<ServiceStatus> Stage(uint64_t iMemberId, std::string sName, std::string sMimeType, std::string sBytes, OI::RpcData::SourceUploadResult& stResult);
	static OI::Coro::TaskResult<ServiceStatus> Read(uint64_t iMemberId, uint64_t iSourceId, bool bThumbnail, SourceFile& stResult);
	static OI::Coro::Task ReadForImport(uint64_t iMemberId, uint64_t iSourceId, bool bIncludeOriginal, SourceFile& stResult);
	static OI::Coro::Task ReadPage(uint64_t iMemberId, uint64_t iSourceId, uint32_t iPage, SourceFile& stResult);
	static OI::Coro::TaskResult<ServiceStatus> SaveThumbnail(uint64_t iMemberId, uint64_t iSourceId, std::string sBytes, OI::RpcData::SourceThumbnailResult& stResult);
	static OI::Coro::TaskResult<ServiceStatus> Discard(uint64_t iMemberId, uint64_t iSourceId, OI::RpcData::SourceDeleteResult& stResult);

	// 同一成员的来源分配、指标替换和清理均先锁成员行。
	static void LockMember(OI::Db::Batch& stBatch, uint64_t iMemberId);
	static void RemoveUnreferenced(OI::Db::Batch& stBatch, uint64_t iMemberId);
	static OI::Coro::Task PurgeExpired();

  private:
	static OI::Db::Batch BuildStage(uint64_t iMemberId, const std::string& sName, const std::string& sMimeType, std::string sBytes);
	static void RemoveUnusedFiles(OI::Db::Batch& stBatch, uint64_t iMemberId);
};
