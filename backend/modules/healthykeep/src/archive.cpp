#include "archive_mgr.h"
#include "app.h"
#include "indicators.h"
#include "model_service.h"
#include "model_routes.h"
#include "source_store.h"
#include "oi_json.h"
#include "oi_http_json.h"
#include "oi_rpcdata_memberrow.h"
#include "oi_rpcdata_pendingimportrow.h"
#include "oi_rpcdata_accountrow.h"
#include "oi_rpcdata_providerkeyrow.h"
#include "oi_rpcdata_gatewaykeyrow.h"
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
	std::string sPassword = ServiceSettings::Environment("HEALTHYKEEP_MYSQL_PASSWORD");
	KeepDatabasePassword(sPassword, stConfig);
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
	auto stResult = co_await Query("SELECT r.id,r.day,r.revision,r.sex,m.report_id,m.pos,m.code,m.name,m.value,m.unit,m.`reference`,m.parsed,m.source_id,m.source_page,s.file_id,s.file_name,f.mime_type,f.has_thumbnail "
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
				stSource.iFileId = stLink.iFileId;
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
		co_await ModelRoutes::EnsureLoaded();
		stResult.iImportConcurrency = ModelService::MaxConcurrentImports;
		std::vector<OI::Db::Parameter> vParameters{OI::Db::Parameter(iMemberId)};
		auto stIdentity = co_await Query("SELECT m.id,m.name,a.status,a.is_admin FROM members m JOIN accounts a ON a.member_id=m.id WHERE m.id=? AND a.status IN ('service_only','approved')", std::move(vParameters));
		RequestError::Check(!stIdentity.vRows.empty(), 401, "账户不可用");
		OI::RpcData::MemberRow stMember;
		OI::RpcData::AccountRow stAccount;
		RequestError::Check(stMember.FromDbMap(stIdentity.vRows[0].mCells) && stAccount.FromDbMap(stIdentity.vRows[0].mCells), 503, "账户数据错误");
		co_await SourceStore::PurgeExpired();
		auto vHistory = co_await History(iMemberId);
		stResult.sMember = stMember.sName;
		stResult.bPlatformApproved = stAccount.sStatus == "approved";
		stResult.bIsAdmin = stAccount.bIsAdmin && stResult.bPlatformApproved;
		stResult.vKeyProviders = ModelService::KeyProviders();
		std::vector<OI::Db::Parameter> vKeyParameters{iMemberId};
		const auto stKeys = co_await Query("SELECT provider FROM provider_keys WHERE member=?", std::move(vKeyParameters));
		std::set<std::string> vPersonal;
		for (const auto& stRow : stKeys.vRows)
		{
			OI::RpcData::ProviderKeyRow stKey;
			RequestError::Check(stKey.FromDbMap(stRow.mCells), 503, "个人线路配置无效");
			vPersonal.insert(std::move(stKey.sProvider));
		}
		std::set<std::string> vGateway;
		if (stResult.bPlatformApproved)
		{
			const auto stGateways = co_await Query("SELECT provider FROM gateway_keys", {});
			for (const auto& stRow : stGateways.vRows)
			{
				OI::RpcData::GatewayKeyRow stGateway;
				RequestError::Check(stGateway.FromDbMap(stRow.mCells), 503, "公共线路配置无效");
				vGateway.insert(std::move(stGateway.sProvider));
			}
		}
		const auto vPlatform = ModelService::Providers();
		stResult.vProviders.clear();
		stResult.vDocumentProviders.clear();
		for (const auto& sProvider : stResult.vKeyProviders)
		{
			OI::RpcData::ManagedModelRoute stDefinition;
			if (!ModelRoutes::Find(sProvider, stDefinition) || !stDefinition.bEnabled)
			{
				continue;
			}
			const bool bPersonal = vPersonal.contains(sProvider);
			if (bPersonal || (vGateway.contains(sProvider) && std::find(vPlatform.begin(), vPlatform.end(), sProvider) != vPlatform.end()))
			{
				stResult.vProviders.push_back(sProvider);
				const bool bImages = ModelService::SupportsImages(sProvider, bPersonal);
				const bool bPdf = ModelService::SupportsPdf(sProvider, bPersonal);
				if (bImages)
				{
					stResult.vImageProviders.push_back(sProvider);
				}
				if (bPdf)
				{
					stResult.vPdfProviders.push_back(sProvider);
				}
				if (bImages && bPdf)
				{
					stResult.vDocumentProviders.push_back(sProvider);
				}
			}
		}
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
		// Older entries lack exact inputs. Comparisons have two explicit dates;
		// a legacy trend can only contain observations up to its cutoff.
		stBatch.Add("DELETE h,s,a FROM reports r JOIN analysis_history h ON h.member=r.member "
		            "LEFT JOIN analysis_inputs d ON d.member=h.member AND d.fingerprint=h.fingerprint "
		            "LEFT JOIN summaries s ON s.member=h.member AND s.fingerprint=h.fingerprint "
		            "LEFT JOIN analysis_heads a ON a.member=h.member AND a.version_fingerprint=h.fingerprint "
		            "WHERE r.member=? AND r.id=? AND (d.report_id=r.id OR (d.report_id IS NULL AND "
		            "((h.scope='comparison' AND r.day IN (h.context_day,h.through_day)) OR (h.scope<>'comparison' AND r.day<=h.through_day))))",
		    {iMemberId, iReportId});
		stBatch.Add("DELETE d FROM analysis_inputs d LEFT JOIN analysis_history h ON h.member=d.member AND h.fingerprint=d.fingerprint WHERE d.member=? AND h.id IS NULL", {iMemberId});
		stBatch.AddExpectAffected(1, "DELETE FROM reports WHERE member=? AND id=? AND revision=?", {OI::Db::Parameter(iMemberId), OI::Db::Parameter(iReportId), OI::Db::Parameter(iRevision)});
		stBatch.Add("DELETE FROM report_metrics WHERE report_id=?", {OI::Db::Parameter(iReportId)});
		SourceStore::RemoveUnreferenced(stBatch, iMemberId);
		co_await Transaction(std::move(stBatch));
		stResult.bDeleted = true;
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}
OI::Coro::TaskResult<int32_t> ArchiveMgr::ReserveModel(uint64_t iMemberId, std::string sDay, bool bImporting, std::string sProvider)
{
	std::string sTable = bImporting ? "recognition_usage" : "`usage`";
	OI::Db::Batch stBatch;
	// Each model round reserves its own quota while holding the account approval lock.
	stBatch.Add("SELECT status FROM accounts WHERE member_id=? FOR SHARE", {iMemberId});
	stBatch.Add("INSERT INTO model_route_usage (member,day,provider,importing,count) SELECT a.member_id,?,?,?,COALESCE((SELECT count FROM " + sTable +
	                " WHERE member=a.member_id AND day=?),0) FROM accounts a WHERE a.member_id=? AND a.status='approved' ON DUPLICATE KEY UPDATE count=model_route_usage.count",
	    {sDay, sProvider, bImporting, sDay, iMemberId});
	stBatch.Add("UPDATE model_route_usage u JOIN accounts a ON a.member_id=u.member SET u.count=u.count+1 WHERE a.status='approved' AND u.member=? AND u.day=? AND u.provider=? AND u.importing=? AND u.count<?",
	    {iMemberId, sDay, sProvider, bImporting, OI::Db::Parameter(bImporting ? 12 : 5)});
	std::vector<OI::Db::Result> vResults;
	co_await Transaction(std::move(stBatch), vResults);
	const auto& vAccounts = vResults.front().vRows;
	RequestError::Check(!vAccounts.empty() && vAccounts.front().at("status").as_string() == "approved", 403, "公共模型额度未开通，请配置该线路的个人密钥");
	RequestError::Check(vResults.back().iAffected == 1, 429, "已达今日模型调用上限");
	co_return OI_OK;
}

OI::Coro::TaskResult<int32_t> ArchiveMgr::RefundModel(uint64_t iMemberId, std::string sDay, bool bImporting, std::string sProvider)
{
	std::vector<OI::Db::Parameter> vParameters{OI::Db::Parameter(iMemberId), OI::Db::Parameter(sDay), OI::Db::Parameter(sProvider), OI::Db::Parameter(bImporting)};
	co_await Query("UPDATE model_route_usage SET count=count-1 WHERE member=? AND day=? AND provider=? AND importing=? AND count>0", std::move(vParameters));
	co_return OI_OK;
}

OI::Db::BoundSql ArchiveMgr::LatestAnalysisQuery(uint64_t iMemberId, const std::string& sInputFingerprint, bool bIncludeBody)
{
	OI::Db::BoundSql stQuery;
	stQuery.sSql = bIncludeBody ? "SELECT h.id,h.fingerprint,s.summary" : "SELECT h.id";
	stQuery.sSql += " FROM analysis_history h JOIN summaries s ON s.member=h.member AND s.fingerprint=h.fingerprint "
	                "WHERE h.member=? AND h.fingerprint=COALESCE((SELECT version_fingerprint FROM analysis_heads WHERE member=? AND input_fingerprint=?),?)";
	stQuery.vParameters = {iMemberId, iMemberId, sInputFingerprint, sInputFingerprint};
	return stQuery;
}

void ArchiveMgr::ReadSummaryRow(const OI::Db::Row& stRow, OI::RpcData::SummaryResult& stResult)
{
	OI::RpcData::SummaryRow stSummary;
	RequestError::Check(stSummary.FromDbMap(stRow.mCells), 503, "历史分析内容无效");
	stResult.iHistoryId = stRow.at("id").as_uint64();
	stResult.sSummary = std::move(stSummary.sSummary);
	stResult.bCached = true;
}

OI::Coro::Task ArchiveMgr::LoadSummary(uint64_t iMemberId, const std::string& sInputFingerprint, OI::RpcData::SummaryResult& stResult, bool bIncludeBody, std::string sLegacyFingerprint, const std::string& sThroughDay, const std::string& sScope)
{
	stResult = OI::RpcData::SummaryResult();
	auto stQuery = LatestAnalysisQuery(iMemberId, sInputFingerprint, bIncludeBody);
	auto stPage = co_await Query(std::move(stQuery.sSql), std::move(stQuery.vParameters));
	if (stPage.vRows.empty() && !sLegacyFingerprint.empty())
	{
		std::string sLegacySql = bIncludeBody ? "SELECT h.id,s.summary" : "SELECT h.id";
		sLegacySql += " FROM analysis_history h JOIN summaries s ON s.member=h.member AND s.fingerprint=h.fingerprint "
		              "WHERE h.member=? AND h.fingerprint=? AND h.through_day=? AND h.scope=?";
		std::vector<OI::Db::Parameter> vParameters{iMemberId, sLegacyFingerprint, sThroughDay, sScope};
		stPage = co_await Query(std::move(sLegacySql), std::move(vParameters));
	}
	if (!stPage.vRows.empty())
	{
		ReadSummaryRow(stPage.vRows.front(), stResult);
	}
}

OI::Coro::Task ArchiveMgr::SaveSummary(uint64_t iMemberId, const std::string& sInputFingerprint, const std::map<uint64_t, uint32_t>& mInputs, const OI::RpcData::AnalysisEntry& stEntry, const std::string& sSummary, OI::RpcData::SummaryResult& stResult)
{
	using OI::Db::Parameter;
	OI::Db::Batch stBatch;
	SourceStore::LockMember(stBatch, iMemberId);
	stBatch.Add("INSERT INTO summaries (member,fingerprint,summary) VALUES(?,?,?) ON DUPLICATE KEY UPDATE summary=summaries.summary",
	    {Parameter(iMemberId), Parameter(stEntry.sFingerprint), Parameter(sSummary)});
	stBatch.Add("INSERT INTO analysis_history (member,fingerprint,title,provider,scope,through_day,context_day,created_at) VALUES(?,?,?,?,?,?,?,UNIX_TIMESTAMP()) ON DUPLICATE KEY UPDATE id=analysis_history.id",
	    {Parameter(iMemberId), Parameter(stEntry.sFingerprint), Parameter(stEntry.sTitle), Parameter(stEntry.sProvider), Parameter(stEntry.sScope), Parameter(stEntry.sThroughDay), Parameter(stEntry.sContextDay)});
	std::string sHeadSql = "INSERT INTO analysis_heads (member,input_fingerprint,version_fingerprint) VALUES(?,?,?) ON DUPLICATE KEY UPDATE version_fingerprint=";
	std::vector<Parameter> vHeadParameters{iMemberId, sInputFingerprint, stEntry.sFingerprint};
	if (sInputFingerprint == stEntry.sFingerprint)
	{
		// A first generation finishing late must not displace an explicit regeneration.
		sHeadSql += "analysis_heads.version_fingerprint";
	}
	else
	{
		sHeadSql += "?";
		vHeadParameters.emplace_back(stEntry.sFingerprint);
	}
	stBatch.Add(std::move(sHeadSql), std::move(vHeadParameters));
	stBatch.Add("DELETE FROM analysis_inputs WHERE member=? AND fingerprint=?", {iMemberId, stEntry.sFingerprint});
	for (const auto& [iReportId, iRevision] : mInputs)
	{
		stBatch.AddExpectAffected(1, "INSERT INTO analysis_inputs(member,fingerprint,report_id,revision) SELECT member,?,id,revision FROM reports WHERE member=? AND id=? AND revision=?",
		    {stEntry.sFingerprint, iMemberId, iReportId, iRevision});
	}
	auto stQuery = LatestAnalysisQuery(iMemberId, sInputFingerprint, true);
	stBatch.Add(std::move(stQuery.sSql), std::move(stQuery.vParameters));
	std::vector<OI::Db::Result> vResults;
	co_await Transaction(std::move(stBatch), vResults);
	const auto& stRows = vResults.back().vRows;
	RequestError::Check(!stRows.empty(), 503, "分析结果未存入历史");
	ReadSummaryRow(stRows.front(), stResult);
	stResult.bCached = vResults.at(1).iAffected == 0 || stRows.front().at("fingerprint").as_string() != stEntry.sFingerprint;
}

OI::Coro::TaskResult<ServiceStatus> ArchiveMgr::ListAnalyses(uint64_t iMemberId, uint64_t iBefore, OI::RpcData::AnalysisList& stResult)
{
	std::vector<OI::Db::Parameter> vParams{OI::Db::Parameter(iMemberId)};
	const std::string sHistory = " FROM analysis_history h JOIN summaries s ON s.member=h.member AND s.fingerprint=h.fingerprint WHERE h.member=?";
	std::string sSql = "SELECT h.id,h.title,h.provider,h.scope,h.through_day,h.context_day,h.created_at" + sHistory;
	if (iBefore)
	{
		sSql += " AND h.id<?";
		vParams.emplace_back(iBefore);
	}
	OI::Db::Batch stBatch;
	stBatch.Add("SELECT COUNT(*) AS total" + sHistory, {OI::Db::Parameter(iMemberId)});
	stBatch.Add(sSql + " ORDER BY h.id DESC LIMIT 21", std::move(vParams));
	std::vector<OI::Db::Result> vResults;
	co_await Transaction(std::move(stBatch), vResults);
	stResult.iTotal = vResults.at(0).vRows.at(0).at("total").as_uint64();
	const auto& stPage = vResults.at(1);
	stResult.bHasMore = stPage.vRows.size() > 20;
	for (const auto& stRow : stPage.vRows)
	{
		if (stResult.vEntries.size() == 20)
		{
			break;
		}
		RequestError::Check(stResult.vEntries.emplace_back().FromDbMap(stRow.mCells), 503, "历史分析记录无效");
	}
	co_return ServiceStatus{};
}

OI::Coro::TaskResult<ServiceStatus> ArchiveMgr::ReadAnalysis(uint64_t iMemberId, uint64_t iId, OI::RpcData::SummaryResult& stResult)
{
	std::vector<OI::Db::Parameter> vParams{OI::Db::Parameter(iMemberId), OI::Db::Parameter(iId)};
	const auto stPage = co_await Query("SELECT h.id,s.summary FROM analysis_history h JOIN summaries s ON s.member=h.member AND s.fingerprint=h.fingerprint WHERE h.member=? AND h.id=?", std::move(vParams));
	RequestError::Check(!stPage.vRows.empty(), 404, "未找到分析记录");
	ReadSummaryRow(stPage.vRows.front(), stResult);
	co_return ServiceStatus{};
}

OI::Coro::TaskResult<ServiceStatus> ArchiveMgr::DeleteAnalysis(uint64_t iMemberId, uint64_t iHistoryId, OI::RpcData::DeleteAnalysisResult& stResult)
{
	try
	{
		OI::Db::Batch stBatch;
		SourceStore::LockMember(stBatch, iMemberId);
		stBatch.Add("DELETE d FROM analysis_inputs d JOIN analysis_history h ON h.member=d.member AND h.fingerprint=d.fingerprint WHERE h.member=? AND h.id=?", {iMemberId, iHistoryId});
		stBatch.Add("DELETE a FROM analysis_heads a JOIN analysis_history h ON h.member=a.member AND h.fingerprint=a.version_fingerprint WHERE h.member=? AND h.id=?", {iMemberId, iHistoryId});
		stBatch.Add("DELETE s FROM summaries s JOIN analysis_history h ON h.member=s.member AND h.fingerprint=s.fingerprint WHERE h.member=? AND h.id=?", {iMemberId, iHistoryId});
		OI::RpcData::AnalysisEntry stEntry;
		stEntry.iId = iHistoryId;
		OI::Db::BoundSql stDelete;
		RequestError::Check(OI::Db::BuildDeleteByKey(stEntry.DbTableName(), stEntry, stDelete) == OI_OK, 500, "无法构造历史记录删除语句");
		stDelete.sSql += " AND member=?";
		stDelete.vParameters.emplace_back(iMemberId);
		stBatch.AddExpectAffected(1, std::move(stDelete.sSql), std::move(stDelete.vParameters));
		co_await Transaction(std::move(stBatch), 404, "未找到分析记录");
		stResult.bDeleted = true;
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}

OI::Coro::Task ArchiveMgr::SavePendingImport(uint64_t iMember, uint64_t iSource, const OI::RpcData::ImportResult& stDraft)
{
	OI::Http::Message stJson;
	RequestError::Check(stJson.SetJson(stDraft) == OI_OK, 500, "无法保存识别草稿");
	OI::Db::Batch stBatch;
	SourceStore::LockMember(stBatch, iMember);
	SourceStore::AddRetainSource(stBatch, iMember, iSource, true);
	stBatch.Add("INSERT INTO pending_imports(source_id,member,draft,created_at) VALUES(?,?,?,UNIX_TIMESTAMP())", {iSource,iMember,stJson.sBody});
	co_await Transaction(std::move(stBatch),409,"来源已变更，请重新选择文件");
}

OI::Coro::TaskResult<ServiceStatus> ArchiveMgr::PendingImports(uint64_t iMember, OI::RpcData::PendingImportList& stResult)
{
	std::vector<OI::Db::Parameter> vParams{iMember};
	const auto stRows = co_await Query("SELECT s.id,s.file_name,f.mime_type,f.has_thumbnail FROM pending_imports d JOIN report_sources s ON s.id=d.source_id AND s.member=d.member JOIN source_files f ON f.id=s.file_id AND f.member=s.member WHERE d.member=? ORDER BY d.created_at DESC,d.source_id DESC", std::move(vParams));
	for (const auto& stRow : stRows.vRows)
	{
		OI::RpcData::ReportSourceRow stLink;
		OI::RpcData::SourceFileRow stFile;
		RequestError::Check(stLink.FromDbMap(stRow.mCells) && stFile.FromDbMap(stRow.mCells), 503, "待确认原件数据无效");
		auto& stSource = stResult.vSources.emplace_back();
		stSource.iId = stLink.iId;
		stSource.sName = stLink.sFileName;
		stSource.sMimeType = stFile.sMimeType;
		stSource.bHasThumbnail = stFile.bHasThumbnail;
	}
	co_return ServiceStatus{};
}

OI::Coro::TaskResult<ServiceStatus> ArchiveMgr::ReadPendingImport(uint64_t iMember, uint64_t iSource, OI::RpcData::ImportResult& stResult)
{
	std::vector<OI::Db::Parameter> vParams{iMember,iSource};
	const auto stRows = co_await Query("SELECT draft FROM pending_imports WHERE member=? AND source_id=?", std::move(vParams));
	RequestError::Check(!stRows.vRows.empty(), 404, "待确认草稿不存在");
	OI::RpcData::PendingImportRow stRow;
	RequestError::Check(stRow.FromDbMap(stRows.vRows.front().mCells) && OI::Rpc::FromJsonText(stRow.sDraft, stResult), 503, "待确认草稿无效");
	IndicatorCatalog::DeduplicateDraft(stResult.vMetrics);
	co_return ServiceStatus{};
}

OI::Coro::TaskResult<ServiceStatus> ArchiveMgr::DiscardPendingImports(uint64_t iMemberId, const OI::RpcData::PendingImportDiscard& stInput, OI::RpcData::SourceDeleteResult& stResult)
{
	RequestError::Check(!stInput.vSourceIds.empty() && stInput.vSourceIds.size() <= 250, 400, "请选择待删除的草稿");
	OI::Db::Batch stBatch;
	SourceStore::LockMember(stBatch, iMemberId);
	for (const auto iSourceId : stInput.vSourceIds)
	{
		RequestError::Check(iSourceId > 0, 400, "草稿编号无效");
		SourceStore::AddDeletePending(stBatch, iMemberId, iSourceId);
	}
	SourceStore::RemoveUnreferenced(stBatch, iMemberId);
	co_await Transaction(std::move(stBatch), 404, "待确认草稿不存在或已处理");
	stResult.bDeleted = true;
	co_return ServiceStatus{};
}
