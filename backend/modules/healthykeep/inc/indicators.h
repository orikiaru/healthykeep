#pragma once
#include "app.h"
#include "oi_coro.h"
#include "oi_rpcdata_indicatorrule.h"
#include "oi_rpcdata_reportmetric.h"
#include "oi_rpcdata_archivedmetric.h"
#include "oi_rpcdata_archivedreport.h"
#include "oi_rpcdata_parsedreading.h"
#include "oi_rpcdata_metriccomparison.h"
#include "oi_rpcdata_standardcatalogresult.h"
#include "oi_rpcdata_standardwrite.h"
#include <json/json.h>
#include <map>
#include <set>
#include <string>
#include <vector>

class IndicatorCatalog
{
  public:
	static IndicatorCatalog& Instance();
	void Init();
	OI::Coro::Task Refresh();
	OI::Coro::TaskResult<ServiceStatus> ListStandards(std::string sSex, OI::RpcData::StandardCatalogResult& stResult);
	OI::Coro::TaskResult<ServiceStatus> SaveStandard(uint64_t iActorId, const OI::RpcData::StandardWrite& stWrite, bool bHasPrivacy, OI::RpcData::StandardCatalogResult& stResult);
	static std::string ReportSex(const std::string& sSex);
	static std::string SexScope(const std::string& sScope);
	bool VisibleMetric(const OI::RpcData::ArchivedMetric& stMetric, const std::string& sSex) const;
	bool CommonMetric(const OI::RpcData::ArchivedMetric& stMetric) const;
	std::string VisibilityVersion(const std::vector<OI::RpcData::ArchivedMetric>& vMetrics, const std::string& sSex) const;
	void FilterReport(OI::RpcData::ArchivedReport& stReport, const std::string& sSex) const;
	void MatchReport(std::vector<OI::RpcData::ArchivedMetric>& vMetrics, uint64_t iReportId, const std::string& sSex = {}) const;
	static std::string Key(const std::string& sValue);
	static OI::RpcData::ArchivedMetric ParseMetric(const OI::RpcData::ReportMetric& stMetric, bool bAllowEmptyValue = false);
	static bool SameReading(const OI::RpcData::ArchivedMetric& stLeft, const OI::RpcData::ArchivedMetric& stRight);
	static bool SameValue(const std::string& sLeft, const std::string& sRight);
	static bool SameReference(const std::string& sLeft, const std::string& sRight);
	static void DeduplicateDraft(std::vector<OI::RpcData::ReportMetric>& vMetrics);
	std::vector<OI::RpcData::ArchivedMetric> Parse(const std::vector<OI::RpcData::ReportMetric>& vMetrics) const;
	std::vector<OI::RpcData::MetricComparison> Compare(const OI::RpcData::ArchivedReport& stRecent, const OI::RpcData::ArchivedReport* pPrior) const;
	static Json::Value ComparisonJson(const std::vector<OI::RpcData::MetricComparison>& vRows);
	static void NormalizeComparisonNulls(Json::Value& stRows);

  private:
	std::set<std::string> Candidates(const std::string& sName) const;
	void BuildIndex();
	static std::string CheckField(const std::string& sValue, size_t iLength, bool bAllowEmpty);
	void FillStandards(const std::string& sSex, OI::RpcData::StandardCatalogResult& stResult) const;
	OI::RpcData::MetricStandard PrepareWrite(const OI::RpcData::StandardWrite& stWrite, bool bHasPrivacy) const;
	static OI::RpcData::ParsedReading ParseReading(const std::string& sValue);
	static std::string ReadingOrderKey(const std::string& sValue);
	static std::string ReferenceOrderKey(const std::string& sValue);
	static int Precision(const std::string& sValue);
	static std::string Difference(const std::string& sOld, const std::string& sNew);
	static int CompareNumbers(const std::string& sLeft, const std::string& sRight);
	static std::string Flag(const OI::RpcData::ArchivedMetric* pRow);
	std::map<std::string, OI::RpcData::MetricStandard> m_mDefaults;
	std::map<std::string, OI::RpcData::MetricStandard> m_mRules;
	std::map<std::string, std::set<std::string>> m_mAliases;
	std::map<std::string, uint64_t> m_mRevisions;
	uint64_t m_iNextRefresh = 0;
	uint64_t m_iAppliedRefresh = 0;
};
