#include "archive_mgr.h"
#include "app.h"
#include "indicators.h"
#include "model_service.h"
#include "oi_json.h"
#include "oi_http_json.h"
#include "oi_rpcdata_memberrow.h"
#include "oi_rpcdata_reportrow.h"
#include "oi_rpcdata_metricrow.h"
#include "oi_rpcdata_summaryrow.h"
#include "oi_rpcdata_parsedreading.h"
#include <cstdio>

ArchiveMgr& ArchiveMgr::Instance()
{
	static ArchiveMgr stManager;
	return stManager;
}

void ArchiveMgr::Init()
{
	int32_t iStatus = OI::Thread::ConfigureBlockingPool(OI::Thread::BlockingType::Mysql, 4, 64);
	RequestError::Check(iStatus == OI_OK, 500, "MySQL 阻塞工作池初始化失败");
	OI::Mysql::Config stConfig;
	stConfig.sHost = ServiceSettings::Environment("HEALTHYKEEP_MYSQL_HOST", "127.0.0.1");
	stConfig.iPort = std::stoul(ServiceSettings::Environment("HEALTHYKEEP_MYSQL_PORT", "3306"));
	stConfig.sDatabase = ServiceSettings::Environment("HEALTHYKEEP_MYSQL_DATABASE", "healthykeep");
	stConfig.sUser = ServiceSettings::Environment("HEALTHYKEEP_MYSQL_USER");
	stConfig.sPassword = ServiceSettings::Environment("HEALTHYKEEP_MYSQL_PASSWORD");
	stConfig.sTlsCaFile = ServiceSettings::Environment("HEALTHYKEEP_MYSQL_CA");
	RequestError::Check(!stConfig.sUser.empty(), 500, "请配置 HEALTHYKEEP_MYSQL_USER");
	m_pClient = std::make_unique<OI::Db::Client>(OI::Mysql::MakeDriver(std::move(stConfig)), 4);
}

OI::Coro::TaskResult<OI::Db::Result> ArchiveMgr::Query(std::string sSql, std::vector<OI::Db::Parameter> vParameters)
{
	OI::Db::Result stResult;
	OI::Db::Error stError;
	int32_t iCode = co_await m_pClient->Call(std::move(sSql), std::move(vParameters), stResult, stError);
	if (iCode != OI_OK)
	{
		std::fprintf(stderr, "MySQL query failed code=%d stage=%s native=%u\n", iCode, stError.sStage.c_str(), stError.iNativeCode);
		throw RequestError(503, "档案库暂不可用");
	}
	co_return stResult;
}

OI::Coro::TaskResult<int32_t> ArchiveMgr::Transaction(OI::Db::Batch stBatch, int32_t iMismatch)
{
	OI::Db::Error stError;
	std::vector<OI::Db::Result> vResults;
	int32_t iCode = co_await m_pClient->Transaction(std::move(stBatch), vResults, stError);
	if (iCode != OI_OK)
	{
		if (stError.sStage == "affected_rows")
		{
			throw RequestError(iMismatch, iMismatch == 429 ? "已达今日模型调用上限" : "报告版本已变更或无权操作");
		}
		if (stError.iNativeCode == 1062)
		{
			throw RequestError(409, "该日期已有报告，请编辑原记录");
		}
		std::fprintf(stderr, "MySQL transaction failed code=%d stage=%s native=%u\n", iCode, stError.sStage.c_str(), stError.iNativeCode);
		throw RequestError(503, "档案事务失败");
	}
	co_return OI_OK;
}

OI::Coro::TaskResult<uint64_t> ArchiveMgr::Authenticate(const std::string& sAccessToken)
{
	RequestError::Check(sAccessToken.size() == 43, 401, "请用成员访问码登录");
	std::vector<OI::Db::Parameter> vParameters{OI::Db::Parameter(MemberCredential::Digest(sAccessToken))};
	auto stResult = co_await Query("SELECT id,name,digest FROM members WHERE digest=?", std::move(vParameters));
	RequestError::Check(!stResult.vRows.empty(), 401, "访问码无效");
	OI::RpcData::MemberRow stMember;
	RequestError::Check(stMember.FromDbMap(stResult.vRows[0].mCells), 503, "档案库数据错误");
	co_return stMember.iId;
}

OI::Coro::TaskResult<std::string> ArchiveMgr::MemberName(uint64_t iMemberId)
{
	std::vector<OI::Db::Parameter> vParameters{OI::Db::Parameter(iMemberId)};
	auto stResult = co_await Query("SELECT id,name,digest FROM members WHERE id=?", std::move(vParameters));
	RequestError::Check(!stResult.vRows.empty(), 401, "访问码无效");
	OI::RpcData::MemberRow stMember;
	RequestError::Check(stMember.FromDbMap(stResult.vRows[0].mCells), 503, "档案库数据错误");
	co_return stMember.sName;
}

OI::Coro::TaskResult<std::vector<OI::RpcData::ArchivedReport>> ArchiveMgr::History(uint64_t iMemberId)
{
	std::vector<OI::Db::Parameter> vParameters{OI::Db::Parameter(iMemberId)};
	auto stResult = co_await Query("SELECT r.id,r.day,r.revision,m.report_id,m.pos,m.code,m.name,m.value,m.unit,m.`reference`,m.parsed FROM reports r JOIN report_metrics m ON m.report_id=r.id WHERE r.member=? ORDER BY r.day DESC,m.pos", std::move(vParameters));
	std::vector<OI::RpcData::ArchivedReport> vOutput;
	uint64_t iLast = 0;
	for (const auto& stRow : stResult.vRows)
	{
		OI::RpcData::ReportRow stReport;
		OI::RpcData::MetricRow stMetric;
		RequestError::Check(stReport.FromDbMap(stRow.mCells) && stMetric.FromDbMap(stRow.mCells), 503, "档案库数据错误");
		if (stReport.iId != iLast)
		{
			OI::RpcData::ArchivedReport stItem;
			stItem.iId = stReport.iId;
			stItem.sDay = stReport.sDay;
			stItem.iRevision = stReport.iRevision;
			vOutput.push_back(std::move(stItem));
			iLast = stReport.iId;
		}
		OI::RpcData::ArchivedMetric stItem;
		stItem.sCode = stMetric.sCode;
		stItem.sName = stMetric.sName;
		stItem.sValue = stMetric.sValue;
		stItem.sUnit = stMetric.sUnit;
		stItem.sReference = stMetric.sReference;
		RequestError::Check(OI::Rpc::FromJsonText(stMetric.sParsed, stItem.stParsed), 503, "档案库数据错误");
		vOutput.back().vMetrics.push_back(std::move(stItem));
	}
	co_return vOutput;
}

OI::Coro::TaskResult<Json::Value> ArchiveMgr::GetArchive(uint64_t iMemberId)
{
	auto sName = co_await MemberName(iMemberId);
	auto vHistory = co_await History(iMemberId);
	Json::Value stResult;
	stResult["member"] = sName;
	OI::Rpc::ToJsonValue(stResult["providers"], ModelService::Providers());
	OI::Rpc::ToJsonValue(stResult["reports"], vHistory);
	stResult["comparison"] = Json::Value(Json::arrayValue);
	if (vHistory.size() >= 2)
	{
		stResult["comparison"] = IndicatorCatalog::Instance().Compare(vHistory[0], &vHistory[1]);
	}
	co_return stResult;
}

OI::Coro::TaskResult<Json::Value> ArchiveMgr::GetReport(uint64_t iMemberId, uint64_t iReportId)
{
	auto vHistory = co_await History(iMemberId);
	for (size_t iIndex = 0; iIndex < vHistory.size(); ++iIndex)
	{
		if (vHistory[iIndex].iId != iReportId)
		{
			continue;
		}
		const OI::RpcData::ArchivedReport* pPrior = iIndex + 1 < vHistory.size() ? &vHistory[iIndex + 1] : nullptr;
		Json::Value stResult;
		stResult["day"] = vHistory[iIndex].sDay;
		if (pPrior)
		{
			stResult["previousDay"] = pPrior->sDay;
		}
		else
		{
			stResult["previousDay"] = Json::Value();
		}
		stResult["rows"] = IndicatorCatalog::Instance().Compare(vHistory[iIndex], pPrior);
		co_return stResult;
	}
	throw RequestError(404, "未找到报告");
}

OI::Coro::TaskResult<Json::Value> ArchiveMgr::Save(uint64_t iMemberId, uint64_t iReportId, const OI::RpcData::ReportWrite& stReport)
{
	RequestError::Check(ReportDate::Valid(stReport.sDay), 400, "请核对体检日期");
	auto vRows = IndicatorCatalog::Instance().Parse(stReport.vMetrics);
	OI::Db::Batch stBatch;
	if (iReportId == 0)
	{
		stBatch.AddExpectAffected(1, "INSERT INTO reports(member,day,revision) VALUES(?,?,1)", {OI::Db::Parameter(iMemberId), OI::Db::Parameter(stReport.sDay)});
	}
	else
	{
		RequestError::Check(stReport.iRevision > 0, 400, "缺少报告版本");
		stBatch.AddExpectAffected(1, "UPDATE reports SET day=?,revision=revision+1 WHERE member=? AND id=? AND revision=?", {OI::Db::Parameter(stReport.sDay), OI::Db::Parameter(iMemberId), OI::Db::Parameter(iReportId), OI::Db::Parameter(stReport.iRevision)});
		stBatch.Add("DELETE FROM report_metrics WHERE report_id=?", {OI::Db::Parameter(iReportId)});
	}
	uint32_t iPosition = 0;
	for (const auto& stRow : vRows)
	{
		std::string sParsed = OI::Rpc::ToJsonText(stRow.stParsed);
		stBatch.AddExpectAffected(1, "INSERT INTO report_metrics(report_id,pos,code,name,value,unit,`reference`,parsed) SELECT id,?,?,?,?,?,?,? FROM reports WHERE member=? AND day=?", {OI::Db::Parameter(iPosition++), OI::Db::Parameter(stRow.sCode), OI::Db::Parameter(stRow.sName), OI::Db::Parameter(stRow.sValue), OI::Db::Parameter(stRow.sUnit), OI::Db::Parameter(stRow.sReference), OI::Db::Parameter(sParsed), OI::Db::Parameter(iMemberId), OI::Db::Parameter(stReport.sDay)});
	}
	co_await Transaction(std::move(stBatch));
	Json::Value stResult;
	stResult["saved"] = true;
	co_return stResult;
}

OI::Coro::TaskResult<Json::Value> ArchiveMgr::Erase(uint64_t iMemberId, uint64_t iReportId, uint32_t iRevision)
{
	RequestError::Check(iRevision > 0, 400, "缺少报告版本");
	OI::Db::Batch stBatch;
	stBatch.AddExpectAffected(1, "DELETE FROM reports WHERE member=? AND id=? AND revision=?", {OI::Db::Parameter(iMemberId), OI::Db::Parameter(iReportId), OI::Db::Parameter(iRevision)});
	stBatch.Add("DELETE FROM report_metrics WHERE report_id=?", {OI::Db::Parameter(iReportId)});
	stBatch.Add("DELETE FROM summaries WHERE member=?", {OI::Db::Parameter(iMemberId)});
	co_await Transaction(std::move(stBatch));
	Json::Value stResult;
	stResult["deleted"] = true;
	co_return stResult;
}

OI::Coro::TaskResult<int32_t> ArchiveMgr::ReserveModel(uint64_t iMemberId, std::string sDay, bool bImporting)
{
	std::string sTable = bImporting ? "recognition_usage" : "`usage`";
	OI::Db::Batch stBatch;
	stBatch.Add("INSERT INTO " + sTable + " (member,day,count) VALUES(?,?,0) ON DUPLICATE KEY UPDATE count=count", {OI::Db::Parameter(iMemberId), OI::Db::Parameter(sDay)});
	stBatch.AddExpectAffected(1, "UPDATE " + sTable + " SET count=count+1 WHERE member=? AND day=? AND count<?", {OI::Db::Parameter(iMemberId), OI::Db::Parameter(sDay), OI::Db::Parameter(bImporting ? 12 : 5)});
	co_return co_await Transaction(std::move(stBatch), 429);
}

OI::Coro::TaskResult<int32_t> ArchiveMgr::RefundModel(uint64_t iMemberId, std::string sDay, bool bImporting)
{
	std::string sTable = bImporting ? "recognition_usage" : "`usage`";
	std::vector<OI::Db::Parameter> vParameters{OI::Db::Parameter(iMemberId), OI::Db::Parameter(sDay)};
	co_await Query("UPDATE " + sTable + " SET count=count-1 WHERE member=? AND day=? AND count>0", std::move(vParameters));
	co_return OI_OK;
}

OI::Coro::TaskResult<std::string> ArchiveMgr::LoadSummary(uint64_t iMemberId, std::string sFingerprint)
{
	std::vector<OI::Db::Parameter> vParameters{OI::Db::Parameter(iMemberId), OI::Db::Parameter(sFingerprint)};
	auto stResult = co_await Query("SELECT member,fingerprint,summary FROM summaries WHERE member=? AND fingerprint=?", std::move(vParameters));
	if (stResult.vRows.empty())
	{
		co_return std::string();
	}
	OI::RpcData::SummaryRow stSummary;
	RequestError::Check(stSummary.FromDbMap(stResult.vRows[0].mCells), 503, "档案库数据错误");
	co_return stSummary.sSummary;
}

OI::Coro::TaskResult<int32_t> ArchiveMgr::SaveSummary(uint64_t iMemberId, std::string sFingerprint, std::string sSummary)
{
	std::vector<OI::Db::Parameter> vParameters{OI::Db::Parameter(iMemberId), OI::Db::Parameter(sFingerprint), OI::Db::Parameter(sSummary)};
	co_await Query("INSERT INTO summaries (member,fingerprint,summary) VALUES(?,?,?) ON DUPLICATE KEY UPDATE summary=VALUES(summary)", std::move(vParameters));
	co_return OI_OK;
}
