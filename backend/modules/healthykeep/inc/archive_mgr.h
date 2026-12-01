#pragma once
#include "oi_mysql.h"
#include "oi_http_message.h"
#include "oi_rpcdata_reportwrite.h"
#include "oi_rpcdata_archivedreport.h"
#include <memory>

class ArchiveMgr
{
  public:
	static ArchiveMgr& Instance();
	void Init();
	OI::Coro::TaskResult<uint64_t> Authenticate(const std::string& sAccessToken);
	OI::Coro::TaskResult<std::string> MemberName(uint64_t iMemberId);
	OI::Coro::TaskResult<std::vector<OI::RpcData::ArchivedReport>> History(uint64_t iMemberId);
	OI::Coro::TaskResult<Json::Value> GetArchive(uint64_t iMemberId);
	OI::Coro::TaskResult<Json::Value> GetReport(uint64_t iMemberId, uint64_t iReportId);
	OI::Coro::TaskResult<Json::Value> Save(uint64_t iMemberId, uint64_t iReportId, const OI::RpcData::ReportWrite& stReport);
	OI::Coro::TaskResult<Json::Value> Erase(uint64_t iMemberId, uint64_t iReportId, uint32_t iRevision);
	OI::Coro::TaskResult<int32_t> ReserveModel(uint64_t iMemberId, std::string sDay, bool bImporting);
	OI::Coro::TaskResult<int32_t> RefundModel(uint64_t iMemberId, std::string sDay, bool bImporting);
	OI::Coro::TaskResult<std::string> LoadSummary(uint64_t iMemberId, std::string sFingerprint);
	OI::Coro::TaskResult<int32_t> SaveSummary(uint64_t iMemberId, std::string sFingerprint, std::string sSummary);

  private:
	OI::Coro::TaskResult<OI::Db::Result> Query(std::string sSql, std::vector<OI::Db::Parameter> vParameters);
	OI::Coro::TaskResult<int32_t> Transaction(OI::Db::Batch stBatch, int32_t iMismatch = 409);
	std::unique_ptr<OI::Db::Client> m_pClient;
};
