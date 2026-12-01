#include "indicators.h"
#include "app.h"
#include "oi_json.h"
#include "oi_rpcdata_parsedreading.h"
#include <openssl/bn.h>
#include <algorithm>
#include <fstream>
#include <iterator>
#include <memory>
#include <regex>
#include <set>

IndicatorCatalog& IndicatorCatalog::Instance()
{
	static IndicatorCatalog stCatalog;
	return stCatalog;
}

std::string IndicatorCatalog::Key(std::string sValue)
{
	for (const auto& [sFrom, sTo] : std::initializer_list<std::pair<std::string, std::string>>{{"（", "("}, {"）", ")"}, {"Ⅰ", "I"}, {"Ⅱ", "II"}, {"²", "2"}, {"µ", "μ"}})
	{
		size_t iPosition = 0;
		while ((iPosition = sValue.find(sFrom, iPosition)) != std::string::npos)
		{
			sValue.replace(iPosition, sFrom.size(), sTo);
			iPosition += sTo.size();
		}
	}
	for (char& iCharacter : sValue)
	{
		if (iCharacter >= 'A' && iCharacter <= 'Z')
		{
			iCharacter += 32;
		}
	}
	return ReportText::Trim(sValue);
}

void IndicatorCatalog::Init()
{
	std::ifstream stFile(ServiceSettings::Environment("HEALTHYKEEP_RULES", "backend/deploy/config/indicators.json"), std::ios::binary);
	std::string sText{std::istreambuf_iterator<char>(stFile), {}};
	std::vector<OI::RpcData::IndicatorRule> vRules;
	RequestError::Check(stFile.is_open() && OI::Rpc::FromJsonText(sText, vRules), 500, "指标规则加载失败");
	m_mRules.clear();
	m_mAliases.clear();
	for (const auto& stRule : vRules)
	{
		m_mRules[stRule.sCode] = stRule;
		m_mAliases[Key(stRule.sName)] = stRule.sCode;
		for (const auto& sAlias : stRule.vAliases)
		{
			m_mAliases[Key(sAlias)] = stRule.sCode;
		}
	}
}

OI::RpcData::ParsedReading IndicatorCatalog::ParseReading(const std::string& sValue)
{
	static const std::regex stNumeric(R"(^\s*(<=|>=|<|>|≤|≥)?\s*([+-]?[0-9]{1,12}(?:\.[0-9]{1,8})?)\s*$)");
	static const std::regex stPressure(R"(^\s*([0-9]{2,3})\s*/\s*([0-9]{2,3})\s*$)");
	std::smatch stMatch;
	OI::RpcData::ParsedReading stReading;
	if (std::regex_match(sValue, stMatch, stNumeric))
	{
		stReading.sKind = stMatch[1].length() ? "bound" : "number";
		stReading.sOperator = stMatch[1].str();
		stReading.sNumber = stMatch[2].str();
	}
	else if (std::regex_match(sValue, stMatch, stPressure))
	{
		stReading.sKind = "pair";
		stReading.sSystolic = stMatch[1].str();
		stReading.sDiastolic = stMatch[2].str();
	}
	else
	{
		stReading.sKind = "text";
	}
	return stReading;
}

std::vector<OI::RpcData::ArchivedMetric> IndicatorCatalog::Parse(const std::vector<OI::RpcData::ReportMetric>& vMetrics) const
{
	RequestError::Check(!vMetrics.empty() && vMetrics.size() <= 250, 400, "每份报告可录入 1 至 250 项指标");
	std::vector<OI::RpcData::ArchivedMetric> vResult;
	std::set<std::string> vSeen;
	for (const auto& stInput : vMetrics)
	{
		OI::RpcData::ReportMetric stMetric = stInput;
		for (std::string* pField : {&stMetric.sName, &stMetric.sValue, &stMetric.sUnit, &stMetric.sReference})
		{
			*pField = ReportText::Trim(*pField);
			auto iLength = std::count_if(pField->begin(), pField->end(), [](unsigned char iCharacter)
			{
				return (iCharacter & 0xc0) != 0x80;
			});
			RequestError::Check(iLength <= 80 && pField->find('\0') == std::string::npos, 400, "指标内容过长或无效");
		}
		std::string sName = Key(stMetric.sName);
		RequestError::Check(!sName.empty() && !stMetric.sValue.empty(), 400, "请填写指标名称与原值");
		auto it = m_mAliases.find(sName);
		std::string sCode = it == m_mAliases.end() ? "raw/" + sName : it->second;
		RequestError::Check(vSeen.insert(sCode).second, 400, "指标重名，请补充部位或合并");
		OI::RpcData::ArchivedMetric stRow;
		stRow.sCode = sCode;
		stRow.sName = stMetric.sName;
		stRow.sValue = stMetric.sValue;
		stRow.sUnit = stMetric.sUnit;
		stRow.sReference = stMetric.sReference;
		stRow.stParsed = ParseReading(stMetric.sValue);
		vResult.push_back(std::move(stRow));
	}
	return vResult;
}

int IndicatorCatalog::Precision(const std::string& sValue)
{
	auto iPosition = sValue.find('.');
	return iPosition == std::string::npos ? 0 : static_cast<int>(sValue.size() - iPosition - 1);
}

std::string IndicatorCatalog::Difference(const std::string& sOld, const std::string& sNew)
{
	int iScale = std::max(Precision(sOld), Precision(sNew));
	auto fnInteger = [iScale](std::string sValue)
	{
		sValue.append(iScale - Precision(sValue), '0');
		auto iDot = sValue.find('.');
		if (iDot != std::string::npos)
		{
			sValue.erase(iDot, 1);
		}
		if (sValue.starts_with("+"))
		{
			sValue.erase(0, 1);
		}
		BIGNUM* pNumber = nullptr;
		RequestError::Check(BN_dec2bn(&pNumber, sValue.c_str()) != 0, 500, "数值解析失败");
		return std::unique_ptr<BIGNUM, decltype(&BN_free)>(pNumber, BN_free);
	};
	auto pOld = fnInteger(sOld);
	auto pNew = fnInteger(sNew);
	RequestError::Check(BN_sub(pNew.get(), pNew.get(), pOld.get()) == 1, 500, "数值计算失败");
	char* pRaw = BN_bn2dec(pNew.get());
	RequestError::Check(pRaw != nullptr, 500, "数值格式错误");
	std::string sResult(pRaw);
	OPENSSL_free(pRaw);
	bool bNegative = sResult.starts_with("-");
	if (bNegative)
	{
		sResult.erase(0, 1);
	}
	if (iScale)
	{
		if (sResult.size() <= static_cast<size_t>(iScale))
		{
			sResult.insert(0, iScale + 1 - sResult.size(), '0');
		}
		sResult.insert(sResult.size() - iScale, ".");
	}
	return (bNegative ? "-" : "+") + sResult;
}

std::string IndicatorCatalog::Flag(const OI::RpcData::ArchivedMetric* pRow)
{
	if (!pRow || pRow->stParsed.sKind != "number")
	{
		return "";
	}
	std::string sReference = pRow->sReference;
	std::string sValue = pRow->stParsed.sNumber;
	static const std::string sNumber = "([+-]?[0-9]{1,12}(?:\\.[0-9]{1,8})?)";
	static const std::regex stRange(sNumber + "\\s*(?:-|~|～|–|—|至)\\s*" + sNumber);
	static const std::regex stLimit("(<=|>=|<|>|≤|≥)\\s*" + sNumber);
	std::smatch stMatch;
	auto fnCompare = [](const std::string& sLeft, const std::string& sRight)
	{
		auto sDifference = Difference(sRight, sLeft);
		if (sDifference[0] == '-')
		{
			return -1;
		}
		return sDifference.find_first_of("123456789") != std::string::npos ? 1 : 0;
	};
	if (std::regex_match(sReference, stMatch, stRange) && fnCompare(stMatch[1], stMatch[2]) <= 0)
	{
		if (fnCompare(sValue, stMatch[1]) < 0)
		{
			return "↓";
		}
		if (fnCompare(sValue, stMatch[2]) > 0)
		{
			return "↑";
		}
		return "";
	}
	if (std::regex_match(sReference, stMatch, stLimit))
	{
		int iDifference = fnCompare(sValue, stMatch[2]);
		std::string sOperator = stMatch[1];
		if (sOperator == "<" || sOperator == "<=" || sOperator == "≤")
		{
			return iDifference > 0 || (iDifference == 0 && sOperator == "<") ? "↑" : "";
		}
		return iDifference < 0 || (iDifference == 0 && sOperator == ">") ? "↓" : "";
	}
	return "";
}

Json::Value IndicatorCatalog::Compare(const OI::RpcData::ArchivedReport& stRecent, const OI::RpcData::ArchivedReport* pPrior) const
{
	std::map<std::string, const OI::RpcData::ArchivedMetric*> mOld;
	std::map<std::string, const OI::RpcData::ArchivedMetric*> mCurrent;
	std::vector<std::string> vOrder;
	for (const auto& stRow : stRecent.vMetrics)
	{
		mCurrent[stRow.sCode] = &stRow;
		vOrder.push_back(stRow.sCode);
	}
	if (pPrior)
	{
		for (const auto& stRow : pPrior->vMetrics)
		{
			mOld[stRow.sCode] = &stRow;
			if (!mCurrent.count(stRow.sCode))
			{
				vOrder.push_back(stRow.sCode);
			}
		}
	}
	Json::Value stResult(Json::arrayValue);
	for (const auto& sCode : vOrder)
	{
		const auto* pOld = mOld[sCode];
		const auto* pCurrent = mCurrent[sCode];
		auto it = m_mRules.find(sCode);
		Json::Value stComparison;
		if (it == m_mRules.end())
		{
			stComparison["name"] = pCurrent ? pCurrent->sName : pOld->sName;
			stComparison["section"] = "其他检查";
		}
		else
		{
			stComparison["name"] = it->second.sName;
			stComparison["section"] = it->second.sSection;
		}
		stComparison["current"] = Json::Value();
		stComparison["previous"] = Json::Value();
		if (pCurrent)
		{
			pCurrent->ToJson(stComparison["current"]);
		}
		if (pOld)
		{
			pOld->ToJson(stComparison["previous"]);
		}
		stComparison["flag"] = Flag(pCurrent);
		stComparison["delta"] = Json::Value();
		std::string sNote;
		if (!pOld)
		{
			sNote = "首次记录";
		}
		else if (!pCurrent)
		{
			sNote = "本次未检";
		}
		else if (it == m_mRules.end())
		{
			sNote = "未配置该项目规则，仅列原值";
		}
		else
		{
			const auto& stRule = it->second;
			bool bMatch = false;
			for (const auto& sAllowed : stRule.vUnits)
			{
				if (sAllowed == pCurrent->sUnit || (sAllowed == "kg/m2" && pCurrent->sUnit == "kg/m²"))
				{
					bMatch = true;
				}
			}
			const auto& stOldReading = pOld->stParsed;
			const auto& stCurrentReading = pCurrent->stParsed;
			if (!bMatch || pOld->sUnit != pCurrent->sUnit)
			{
				sNote = "单位不同或未收录，仅列原值";
			}
			else if (stRule.sPolicy == "qualitative")
			{
				sNote = pOld->sValue == pCurrent->sValue ? "结果相同" : "定性结果有变化";
			}
			else if (stRule.sPolicy == "pressure")
			{
				if (stOldReading.sKind == "pair" && stCurrentReading.sKind == "pair")
				{
					sNote = "收缩压 " + Difference(stOldReading.sSystolic, stCurrentReading.sSystolic) +
					        "，舒张压 " + Difference(stOldReading.sDiastolic, stCurrentReading.sDiastolic) + " mmHg";
				}
				else
				{
					sNote = "需要收缩压/舒张压原值";
				}
			}
			else if (stOldReading.sKind != "number" || stCurrentReading.sKind != "number")
			{
				sNote = "含界限或文字，仅列原值";
			}
			else
			{
				std::string sDifference = Difference(stOldReading.sNumber, stCurrentReading.sNumber);
				stComparison["delta"] = sDifference;
				if (sDifference.find_first_of("123456789") == std::string::npos)
				{
					sNote = "持平";
				}
				else if (sDifference[0] == '-')
				{
					sNote = "降低";
				}
				else
				{
					sNote = "升高";
				}
			}
		}
		stComparison["note"] = sNote;
		stResult.append(stComparison);
	}
	return stResult;
}
