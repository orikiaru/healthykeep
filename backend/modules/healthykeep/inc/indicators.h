#pragma once
#include "oi_rpcdata_indicatorrule.h"
#include "oi_rpcdata_reportmetric.h"
#include "oi_rpcdata_archivedmetric.h"
#include "oi_rpcdata_archivedreport.h"
#include "oi_rpcdata_parsedreading.h"
#include <json/json.h>
#include <map>
#include <string>
#include <vector>

class IndicatorCatalog
{
  public:
	static IndicatorCatalog& Instance();
	void Init();
	std::vector<OI::RpcData::ArchivedMetric> Parse(const std::vector<OI::RpcData::ReportMetric>& vMetrics) const;
	Json::Value Compare(const OI::RpcData::ArchivedReport& stRecent, const OI::RpcData::ArchivedReport* pPrior) const;

  private:
	static std::string Key(std::string sValue);
	static OI::RpcData::ParsedReading ParseReading(const std::string& sValue);
	static int Precision(const std::string& sValue);
	static std::string Difference(const std::string& sOld, const std::string& sNew);
	static std::string Flag(const OI::RpcData::ArchivedMetric* pRow);
	std::map<std::string, OI::RpcData::IndicatorRule> m_mRules;
	std::map<std::string, std::string> m_mAliases;
};
