#include "archive_mgr.h"
#include "app.h"
#include "indicators.h"
#include "model_service.h"
#include "source_store.h"
#include "oi_json.h"
#include "oi_http_json.h"
#include "oi_rpcdata_memberrow.h"
#include "oi_rpcdata_accountrow.h"
#include "oi_rpcdata_reportsourcerow.h"
#include "oi_rpcdata_sourcefilerow.h"
#include "oi_rpcdata_summaryrow.h"
#include "oi_rpcdata_parsedreading.h"
#include <algorithm>
#include <cstdio>
#include <set>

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
	CheckDb(iCode, stError);
	co_return stResult;
}

void ArchiveMgr::CheckDb(int32_t iCode, const OI::Db::Error& stError)
{
	if (iCode != OI_OK)
	{
		std::fprintf(stderr, "MySQL query failed code=%d stage=%s native=%u\n", iCode, stError.sStage.c_str(), stError.iNativeCode);
		throw RequestError(503, "档案库暂不可用");
	}
}

OI::Coro::TaskResult<int32_t> ArchiveMgr::Transaction(OI::Db::Batch stBatch, int32_t iMismatch, std::string sMismatch, std::string sDuplicate)
{
	std::vector<OI::Db::Result> vResults;
	co_return co_await Transaction(std::move(stBatch), vResults, iMismatch, std::move(sMismatch), std::move(sDuplicate));
}

OI::Coro::TaskResult<int32_t> ArchiveMgr::Transaction(OI::Db::Batch stBatch, std::vector<OI::Db::Result>& vResults, int32_t iMismatch, std::string sMismatch, std::string sDuplicate)
{
	OI::Db::Error stError;
	int32_t iCode = co_await m_pClient->Transaction(std::move(stBatch), vResults, stError);
	if (iCode != OI_OK)
	{
		if (stError.sStage == "affected_rows")
		{
			if (sMismatch.empty())
			{
				sMismatch = iMismatch == 429 ? "已达今日模型调用上限" : "报告版本已变更或无权操作";
			}
			throw RequestError(iMismatch, sMismatch);
		}
		if (stError.iNativeCode == 1062)
		{
			if (sDuplicate.empty())
			{
				sDuplicate = "该日期已有报告，请编辑原记录";
			}
			throw RequestError(409, sDuplicate);
		}
		std::fprintf(stderr, "MySQL transaction failed code=%d stage=%s native=%u\n", iCode, stError.sStage.c_str(), stError.iNativeCode);
		throw RequestError(503, "档案事务失败");
	}
	co_return OI_OK;
}

OI::Coro::TaskResult<std::vector<OI::RpcData::ArchivedReport>> ArchiveMgr::History(uint64_t iMemberId)
{
	std::vector<OI::Db::Parameter> vParameters{OI::Db::Parameter(iMemberId)};
	auto stResult = co_await Query("SELECT r.id,r.day,r.revision,r.sex,m.report_id,m.pos,m.code,m.name,m.value,m.unit,m.`reference`,m.parsed,m.source_id,s.file_name,f.mime_type,f.has_thumbnail "
	                               "FROM reports r JOIN report_metrics m ON m.report_id=r.id LEFT JOIN report_sources s ON s.id=m.source_id AND s.member=r.member "
	                               "LEFT JOIN source_files f ON f.id=s.file_id AND f.member=r.member WHERE r.member=? ORDER BY r.day DESC,m.pos",
	    std::move(vParameters));
	co_await IndicatorCatalog::Instance().Refresh();
	std::vector<OI::RpcData::ArchivedReport> vOutput;
	uint64_t iLast = 0;
	std::map<uint64_t, size_t> mSourcePositions;
	for (const auto& stRow : stResult.vRows)
	{
		OI::RpcData::ArchivedMetric stMetric;
		RequestError::Check(stMetric.FromDbMap(stRow.mCells), 503, "档案库数据错误");
		if (stMetric.iReportId != iLast)
		{
			OI::RpcData::ArchivedReport stItem;
			RequestError::Check(stItem.FromDbMap(stRow.mCells), 503, "报告数据错误");
			vOutput.push_back(std::move(stItem));
			iLast = stMetric.iReportId;
			mSourcePositions.clear();
		}
		if (stMetric.iSourceId)
		{
			auto& vSources = vOutput.back().vSources;
			const auto [it, bNew] = mSourcePositions.emplace(stMetric.iSourceId, vSources.size());
			if (bNew)
			{
				OI::RpcData::ReportSource stSource;
				stSource.iId = stMetric.iSourceId;
				OI::RpcData::ReportSourceRow stLink;
				OI::RpcData::SourceFileRow stFile;
				RequestError::Check(stLink.FromDbMap(stRow.mCells) && stFile.FromDbMap(stRow.mCells), 503, "来源数据错误");
				stSource.sName = std::move(stLink.sFileName);
				stSource.sMimeType = std::move(stFile.sMimeType);
				stSource.bHasThumbnail = stFile.bHasThumbnail;
				vSources.push_back(std::move(stSource));
			}
			++vSources[it->second].iMetricCount;
		}
		vOutput.back().vMetrics.push_back(std::move(stMetric));
	}
	for (auto& stReport : vOutput)
	{
		IndicatorCatalog::Instance().FilterReport(stReport, stReport.sSex);
		std::set<uint64_t> vVisibleSources;
		for (const auto& stMetric : stReport.vMetrics)
		{
			vVisibleSources.insert(stMetric.iSourceId);
		}
		std::erase_if(stReport.vSources, [vVisibleSources = std::move(vVisibleSources)](const auto& stSource)
		{
			return !vVisibleSources.contains(stSource.iId);
		});
	}
	co_return vOutput;
}

OI::Coro::TaskResult<ServiceStatus> ArchiveMgr::GetArchive(uint64_t iMemberId, OI::RpcData::ArchiveResult& stResult)
{
	try
	{
		std::vector<OI::Db::Parameter> vParameters{OI::Db::Parameter(iMemberId)};
		auto stIdentity = co_await Query("SELECT m.id,m.name,a.is_admin FROM members m JOIN accounts a ON a.member_id=m.id WHERE m.id=? AND a.status='approved'", std::move(vParameters));
		RequestError::Check(!stIdentity.vRows.empty(), 401, "账户不可用");
		OI::RpcData::MemberRow stMember;
		OI::RpcData::AccountRow stAccount;
		RequestError::Check(stMember.FromDbMap(stIdentity.vRows[0].mCells) && stAccount.FromDbMap(stIdentity.vRows[0].mCells), 503, "账户数据错误");
		co_await SourceStore::PurgeExpired();
		auto vHistory = co_await History(iMemberId);
		stResult.sMember = stMember.sName;
		stResult.bIsAdmin = stAccount.bIsAdmin;
		stResult.vProviders = ModelService::Providers();
		stResult.vDocumentProviders = ModelService::DocumentProviders();
		stResult.vComparison.clear();
		if (vHistory.size() >= 2)
		{
			stResult.vComparison = IndicatorCatalog::Instance().Compare(vHistory[0], &vHistory[1]);
		}
		stResult.vReports = std::move(vHistory);
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}
OI::Coro::TaskResult<ServiceStatus> ArchiveMgr::GetReport(uint64_t iMemberId, uint64_t iReportId, OI::RpcData::ReportResult& stResult)
{
	try
	{
		auto vHistory = co_await History(iMemberId);
		for (size_t iIndex = 0; iIndex < vHistory.size(); ++iIndex)
		{
			if (vHistory[iIndex].iId != iReportId)
			{
				continue;
			}
			const OI::RpcData::ArchivedReport* pPrior = iIndex + 1 < vHistory.size() ? &vHistory[iIndex + 1] : nullptr;
			stResult.sDay = vHistory[iIndex].sDay;
			stResult.sSex = vHistory[iIndex].sSex;
			if (pPrior)
			{
				stResult.sPreviousDay = pPrior->sDay;
			}
			else
			{
				stResult.sPreviousDay.clear();
			}
			stResult.vRows = IndicatorCatalog::Instance().Compare(vHistory[iIndex], pPrior);
			co_return ServiceStatus{};
		}
		throw RequestError(404, "未找到报告");
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}
OI::Coro::TaskResult<ServiceStatus> ArchiveMgr::Erase(uint64_t iMemberId, uint64_t iReportId, uint32_t iRevision, OI::RpcData::DeleteReportResult& stResult)
{
	try
	{
		RequestError::Check(iRevision > 0, 400, "缺少报告版本");
		OI::Db::Batch stBatch;
		SourceStore::LockMember(stBatch, iMemberId);
		stBatch.AddExpectAffected(1, "DELETE FROM reports WHERE member=? AND id=? AND revision=?", {OI::Db::Parameter(iMemberId), OI::Db::Parameter(iReportId), OI::Db::Parameter(iRevision)});
		stBatch.Add("DELETE FROM report_metrics WHERE report_id=?", {OI::Db::Parameter(iReportId)});
		SourceStore::RemoveUnreferenced(stBatch, iMemberId);
		stBatch.Add("DELETE FROM summaries WHERE member=?", {OI::Db::Parameter(iMemberId)});
		co_await Transaction(std::move(stBatch));
		stResult.bDeleted = true;
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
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
	OI::RpcData::SummaryRow stSummary(iMemberId, sFingerprint, {});
	if (!(co_await Select(stSummary, &OI::RpcData::SummaryRow::sSummary)))
	{
		co_return std::string();
	}
	co_return stSummary.sSummary;
}

OI::Coro::TaskResult<int32_t> ArchiveMgr::SaveSummary(uint64_t iMemberId, std::string sFingerprint, std::string sSummary)
{
	OI::RpcData::SummaryRow stRow(iMemberId, sFingerprint, sSummary);
	OI::Db::Error stError;
	const auto iCode = co_await m_pClient->Upsert(stRow, stError);
	CheckDb(iCode, stError);
	co_return OI_OK;
}
