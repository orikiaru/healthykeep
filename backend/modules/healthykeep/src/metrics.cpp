#include "indicators.h"
#include "app.h"
#include "oi_json.h"
#include "oi_rpcdata_parsedreading.h"
#include <openssl/bn.h>
#include <algorithm>
#include <memory>
#include <regex>
#include <string_view>
#include <tuple>

IndicatorCatalog& IndicatorCatalog::Instance()
{
	static IndicatorCatalog stCatalog;
	return stCatalog;
}

std::string IndicatorCatalog::Key(const std::string& sValue)
{
	std::string sKey;
	bool bSpace = false;
	bool bPreviousHan = false;
	const std::string_view sText(sValue);
	for (size_t iStart = 0; iStart < sText.size();)
	{
		size_t iEnd = iStart + 1;
		while (iEnd < sText.size() && (static_cast<unsigned char>(sText[iEnd]) & 0xc0) == 0x80)
		{
			++iEnd;
		}
		auto sChar = sText.substr(iStart, iEnd - iStart);
		iStart = iEnd;
		uint32_t iCodePoint = static_cast<unsigned char>(sChar.front());
		if (sChar.size() >= 2 && sChar.size() <= 4)
		{
			iCodePoint &= 0x7f >> sChar.size();
			for (size_t iByte = 1; iByte < sChar.size(); ++iByte)
			{
				iCodePoint = (iCodePoint << 6) | (static_cast<unsigned char>(sChar[iByte]) & 0x3f);
			}
		}
		if (iCodePoint == 0x3000 || iCodePoint == 0x00a0 || iCodePoint == ' ' || iCodePoint == '\t' || iCodePoint == '\r' || iCodePoint == '\n')
		{
			bSpace = !sKey.empty();
			continue;
		}
		bool bHan = (iCodePoint >= 0x3400 && iCodePoint <= 0x4dbf) || (iCodePoint >= 0x4e00 && iCodePoint <= 0x9fff) ||
		            (iCodePoint >= 0xf900 && iCodePoint <= 0xfaff) || (iCodePoint >= 0x20000 && iCodePoint <= 0x323af);
		if (bSpace && !bPreviousHan && !bHan)
		{
			sKey += ' ';
		}
		bSpace = false;
		bPreviousHan = bHan;
		if (iCodePoint >= 0xff01 && iCodePoint <= 0xff5e)
		{
			iCodePoint -= 0xfee0;
		}
		if (iCodePoint < 0x80)
		{
			char iAscii = static_cast<char>(iCodePoint);
			if (iAscii >= 'A' && iAscii <= 'Z')
			{
				iAscii += 'a' - 'A';
			}
			sKey += iAscii;
		}
		else if (sChar == "Ⅰ" || sChar == "Ⅱ")
		{
			sKey += sChar == "Ⅰ" ? "i" : "ii";
		}
		else if (sChar == "²")
		{
			sKey += '2';
		}
		else if (sChar == "µ")
		{
			sKey += "μ";
		}
		else
		{
			sKey += sChar;
		}
	}
	return sKey;
}

std::string IndicatorCatalog::ReportSex(const std::string& sSex)
{
	RequestError::Check(sSex.empty() || sSex == "unknown" || sSex == "male" || sSex == "female", 400, "体检人性别无效");
	return sSex.empty() ? "unknown" : sSex;
}

std::string IndicatorCatalog::SexScope(const std::string& sScope)
{
	RequestError::Check(sScope.empty() || sScope == "all" || sScope == "male" || sScope == "female", 400, "指标适用性别无效");
	return sScope.empty() ? "all" : sScope;
}

std::set<std::string> IndicatorCatalog::Candidates(const std::string& sName) const
{
	auto it = m_mAliases.find(sName);
	if (it != m_mAliases.end())
	{
		return it->second;
	}
	// 只去除检查项目的通用后缀，保留样本、侧别和时点。
	for (const std::string sSuffix : {"测定", "检测"})
	{
		if (sName.ends_with(sSuffix))
		{
			it = m_mAliases.find(ReportText::Trim(sName.substr(0, sName.size() - sSuffix.size())));
			if (it != m_mAliases.end())
			{
				return it->second;
			}
		}
	}
	// 括号内外指向相同的一组候选时，接受“名称（缩写）”。
	auto iOpen = sName.find('(');
	if (iOpen != std::string::npos && sName.ends_with(')'))
	{
		auto itName = m_mAliases.find(ReportText::Trim(sName.substr(0, iOpen)));
		auto itLabel = m_mAliases.find(ReportText::Trim(sName.substr(iOpen + 1, sName.size() - iOpen - 2)));
		if (itName != m_mAliases.end() && itLabel != m_mAliases.end() && itName->second == itLabel->second)
		{
			return itName->second;
		}
	}
	return {};
}

bool IndicatorCatalog::VisibleMetric(const OI::RpcData::ArchivedMetric& stMetric, const std::string& sSex) const
{
	const auto vCandidates = Candidates(Key(stMetric.sName));
	if (vCandidates.empty())
	{
		return true;
	}
	for (const auto& sCode : vCandidates)
	{
		const auto& sScope = m_mRules.at(sCode).sSexScope;
		if (sScope == "all" || sScope == sSex)
		{
			return true;
		}
	}
	return false;
}

void IndicatorCatalog::FilterReport(OI::RpcData::ArchivedReport& stReport, const std::string& sSex) const
{
	stReport.sVisibilityVersion = VisibilityVersion(stReport.vMetrics, sSex);
	std::erase_if(stReport.vMetrics, [this, &sSex](const auto& stMetric)
	{
		return !VisibleMetric(stMetric, sSex);
	});
	MatchReport(stReport.vMetrics, stReport.iId, sSex);
	for (auto& stMetric : stReport.vMetrics)
	{
		stMetric.bSexRestricted = !CommonMetric(stMetric);
		const auto it = m_mRules.find(stMetric.sCode);
		if (it != m_mRules.end())
		{
			stMetric.bIsPrivate = it->second.bIsPrivate;
		}
		else
		{
			const auto vCandidates = Candidates(Key(stMetric.sName));
			stMetric.bIsPrivate = std::any_of(vCandidates.begin(), vCandidates.end(), [this](const auto& sCode)
			{
				return m_mRules.at(sCode).bIsPrivate;
			});
		}
	}
}

std::string IndicatorCatalog::VisibilityVersion(const std::vector<OI::RpcData::ArchivedMetric>& vMetrics, const std::string& sSex) const
{
	std::vector<std::vector<std::string>> vFacts{{sSex}};
	for (const auto& stMetric : vMetrics)
	{
		auto& vRow = vFacts.emplace_back();
		vRow.push_back(stMetric.sName);
		for (const auto& sCode : Candidates(Key(stMetric.sName)))
		{
			vRow.push_back(sCode);
			vRow.push_back(m_mRules.at(sCode).sSexScope);
		}
	}
	return MemberCredential::Digest(OI::Rpc::ToJsonText(vFacts));
}

bool IndicatorCatalog::CommonMetric(const OI::RpcData::ArchivedMetric& stMetric) const
{
	auto it = m_mRules.find(stMetric.sCode);
	if (it != m_mRules.end())
	{
		return it->second.sSexScope == "all";
	}
	for (const auto& sCode : Candidates(Key(stMetric.sName)))
	{
		if (m_mRules.at(sCode).sSexScope != "all")
		{
			return false;
		}
	}
	return true;
}

void IndicatorCatalog::MatchReport(std::vector<OI::RpcData::ArchivedMetric>& vMetrics, uint64_t iReportId, const std::string& sSex) const
{
	std::map<std::string, size_t> mCodeCounts;
	std::map<std::string, size_t> mMeasuredCounts;
	std::map<std::string, std::vector<size_t>> mNamePositions;
	for (size_t iIndex = 0; iIndex < vMetrics.size(); ++iIndex)
	{
		auto& stRow = vMetrics[iIndex];
		auto sName = Key(stRow.sName);
		auto vCandidates = Candidates(sName);
		if (!sSex.empty())
		{
			std::erase_if(vCandidates, [this, &sSex](const auto& sCode)
			{
				const auto& sScope = m_mRules.at(sCode).sSexScope;
				return sScope != "all" && sScope != sSex;
			});
		}
		stRow.sCode = vCandidates.size() == 1 ? *vCandidates.begin() : "";
		++mCodeCounts[stRow.sCode];
		if (!stRow.sValue.empty())
		{
			++mMeasuredCounts[stRow.sCode];
		}
		mNamePositions[sName].push_back(iIndex);
	}
	for (auto& [sName, vPositions] : mNamePositions)
	{
		if (vPositions.size() == 1)
		{
			auto& stRow = vMetrics[vPositions.front()];
			// 留空的别名不影响该标准唯一实测值的跨期对照。
			size_t iCount = stRow.sValue.empty() ? mCodeCounts.at(stRow.sCode) : mMeasuredCounts.at(stRow.sCode);
			if (stRow.sCode.empty() || iCount > 1)
			{
				stRow.sCode = "raw/" + sName;
			}
			continue;
		}
		if (iReportId == 0)
		{
			// 同份草稿多次转录可能换行序。按原始观察排序，保证相同的一组原值可以逐项核对。
			std::sort(vPositions.begin(), vPositions.end(), [&vMetrics](size_t iLeft, size_t iRight)
			{
				const auto& stLeft = vMetrics[iLeft];
				const auto& stRight = vMetrics[iRight];
				return std::make_tuple(stLeft.sName, ReadingOrderKey(stLeft.sValue), stLeft.sUnit, ReferenceOrderKey(stLeft.sReference)) <
				       std::make_tuple(stRight.sName, ReadingOrderKey(stRight.sValue), stRight.sUnit, ReferenceOrderKey(stRight.sReference));
			});
		}
		for (size_t iRank = 0; iRank < vPositions.size(); ++iRank)
		{
			// 已归档的同名多行不能跨年盲配，以报告和原行号隔离。
			const auto iIndex = vPositions[iRank];
			const auto iPosition = iReportId == 0 ? iRank : iIndex;
			vMetrics[iIndex].sCode = "row/" + std::to_string(iReportId) + "/" + std::to_string(iPosition) + "/" + sName;
		}
	}
}

OI::RpcData::ParsedReading IndicatorCatalog::ParseReading(const std::string& sValue)
{
	static const std::regex stNumeric(R"(^\s*(<=|>=|<|>|≤|≥)?\s*([+-]?[0-9]{1,12}(?:\.[0-9]{1,8})?)\s*$)");
	static const std::regex stPressure(R"(^\s*([0-9]{2,3})\s*/\s*([0-9]{2,3})\s*$)");
	std::smatch stMatch;
	OI::RpcData::ParsedReading stReading;
	if (sValue.empty())
	{
		stReading.sKind = "missing";
	}
	else if (std::regex_match(sValue, stMatch, stNumeric))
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

OI::RpcData::ArchivedMetric IndicatorCatalog::ParseMetric(const OI::RpcData::ReportMetric& stMetric, bool bAllowEmptyValue)
{
	OI::RpcData::ArchivedMetric stRow;
	stRow.sName = ReportText::Trim(stMetric.sName);
	stRow.sValue = ReportText::Trim(stMetric.sValue);
	stRow.sUnit = ReportText::Trim(stMetric.sUnit);
	stRow.iSourcePage = stMetric.iSourcePage;
	stRow.sReference = ReportText::Trim(stMetric.sReference);
	for (const auto* pField : {&stRow.sName, &stRow.sValue, &stRow.sUnit, &stRow.sReference})
	{
		auto iLength = std::count_if(pField->begin(), pField->end(), [](unsigned char iCharacter)
		{
			return (iCharacter & 0xc0) != 0x80;
		});
		RequestError::Check(iLength <= 80 && pField->find('\0') == std::string::npos, 400, "指标内容过长或无效");
	}
	if (Key(stRow.sValue).empty())
	{
		stRow.sValue.clear();
	}
	RequestError::Check(!Key(stRow.sName).empty() && (bAllowEmptyValue || !stRow.sValue.empty()), 400, "请填写指标名称与原值");
	stRow.stParsed = ParseReading(stRow.sValue);
	return stRow;
}

std::vector<OI::RpcData::ArchivedMetric> IndicatorCatalog::Parse(const std::vector<OI::RpcData::ReportMetric>& vMetrics) const
{
	RequestError::Check(!vMetrics.empty() && vMetrics.size() <= 250, 400, "每份报告可录入 1 至 250 项指标");
	std::vector<OI::RpcData::ArchivedMetric> vResult;
	for (const auto& stMetric : vMetrics)
	{
		vResult.push_back(ParseMetric(stMetric));
	}
	MatchReport(vResult, 0);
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
	if (std::regex_match(sReference, stMatch, stRange) && CompareNumbers(stMatch[1], stMatch[2]) <= 0)
	{
		if (CompareNumbers(sValue, stMatch[1]) < 0)
		{
			return "↓";
		}
		if (CompareNumbers(sValue, stMatch[2]) > 0)
		{
			return "↑";
		}
		return "";
	}
	if (std::regex_match(sReference, stMatch, stLimit))
	{
		int iDifference = CompareNumbers(sValue, stMatch[2]);
		std::string sOperator = stMatch[1];
		if (sOperator == "<" || sOperator == "<=" || sOperator == "≤")
		{
			return iDifference > 0 || (iDifference == 0 && sOperator == "<") ? "↑" : "";
		}
		return iDifference < 0 || (iDifference == 0 && sOperator == ">") ? "↓" : "";
	}
	return "";
}

namespace
{
std::string OrderNumber(std::string sNumber)
{
	bool bNegative = sNumber.starts_with('-');
	if (sNumber.starts_with('+') || bNegative)
	{
		sNumber.erase(0, 1);
	}
	const auto iPoint = sNumber.find('.');
	if (iPoint != std::string::npos)
	{
		while (sNumber.back() == '0')
		{
			sNumber.pop_back();
		}
		if (sNumber.back() == '.')
		{
			sNumber.pop_back();
		}
	}
	while (sNumber.size() > 1 && sNumber[0] == '0' && sNumber[1] != '.')
	{
		sNumber.erase(0, 1);
	}
	return (bNegative && sNumber != "0" ? "-" : "") + sNumber;
}
}

std::string IndicatorCatalog::ReadingOrderKey(const std::string& sValue)
{
	const auto stReading = ParseReading(sValue);
	if (stReading.sKind == "number" || stReading.sKind == "bound")
	{
		auto sOperator = stReading.sOperator;
		if (sOperator == "≤")
		{
			sOperator = "<=";
		}
		if (sOperator == "≥")
		{
			sOperator = ">=";
		}
		return stReading.sKind + ":" + sOperator + ":" + OrderNumber(stReading.sNumber);
	}
	if (stReading.sKind == "pair")
	{
		return "pair:" + OrderNumber(stReading.sSystolic) + "/" + OrderNumber(stReading.sDiastolic);
	}
	return stReading.sKind + ":" + ReportText::Trim(sValue);
}

std::string IndicatorCatalog::ReferenceOrderKey(const std::string& sValue)
{
	static const std::string sNumber = "([+-]?[0-9]{1,12}(?:\\.[0-9]{1,8})?)";
	static const std::regex stRange("^\\s*" + sNumber + "\\s*(?:~|～|-|–|—|至)\\s*" + sNumber + "(.*)$");
	std::smatch stMatch;
	if (std::regex_match(sValue, stMatch, stRange))
	{
		return "range:" + OrderNumber(stMatch[1].str()) + ":" + OrderNumber(stMatch[2].str()) + ":" + ReportText::Trim(stMatch[3].str());
	}
	return "text:" + sValue;
}

int IndicatorCatalog::CompareNumbers(const std::string& sLeft, const std::string& sRight)
{
	auto sDifference = Difference(sRight, sLeft);
	if (sDifference[0] == '-')
	{
		return -1;
	}
	return sDifference.find_first_of("123456789") != std::string::npos ? 1 : 0;
}

bool IndicatorCatalog::SameReference(const std::string& sLeft, const std::string& sRight)
{
	return ReferenceOrderKey(sLeft) == ReferenceOrderKey(sRight);
}

void IndicatorCatalog::DeduplicateDraft(std::vector<OI::RpcData::ReportMetric>& vMetrics)
{
	RequestError::Check(vMetrics.size() <= 250, 400, "每份报告可录入 1 至 250 项指标");
	for (const auto& stMetric : vMetrics)
	{
		ParseMetric(stMetric);
	}
	std::vector<OI::RpcData::ReportMetric> vUnique;
	std::map<std::tuple<std::string, std::string, std::string, std::string>, size_t> mPositions;
	for (auto& stMetric : vMetrics)
	{
		const auto stKey = std::make_tuple(stMetric.sName, ReadingOrderKey(stMetric.sValue), stMetric.sUnit, ReferenceOrderKey(stMetric.sReference));
		const auto [it, bNew] = mPositions.emplace(stKey, vUnique.size());
		if (bNew)
		{
			vUnique.push_back(std::move(stMetric));
		}
		else if (!vUnique[it->second].iSourcePage && stMetric.iSourcePage)
		{
			vUnique[it->second].iSourcePage = stMetric.iSourcePage;
		}
	}
	vMetrics = std::move(vUnique);
}

bool IndicatorCatalog::SameValue(const std::string& sLeft, const std::string& sRight)
{
	OI::RpcData::ArchivedMetric stLeft;
	OI::RpcData::ArchivedMetric stRight;
	stLeft.sValue = sLeft;
	stRight.sValue = sRight;
	stLeft.stParsed = ParseReading(sLeft);
	stRight.stParsed = ParseReading(sRight);
	return SameReading(stLeft, stRight);
}

bool IndicatorCatalog::SameReading(const OI::RpcData::ArchivedMetric& stLeft, const OI::RpcData::ArchivedMetric& stRight)
{
	if (ReportText::Trim(stLeft.sValue) == ReportText::Trim(stRight.sValue))
	{
		return true;
	}
	const auto& stFirst = stLeft.stParsed;
	const auto& stSecond = stRight.stParsed;
	if (stFirst.sKind != stSecond.sKind)
	{
		return false;
	}
	if (stFirst.sKind == "pair")
	{
		return CompareNumbers(stFirst.sSystolic, stSecond.sSystolic) == 0 && CompareNumbers(stFirst.sDiastolic, stSecond.sDiastolic) == 0;
	}
	if (stFirst.sKind == "bound")
	{
		const auto fnOperator = [](std::string_view sOperator) -> std::string_view
		{
			if (sOperator == "≤")
			{
				return "<=";
			}
			if (sOperator == "≥")
			{
				return ">=";
			}
			return sOperator;
		};
		if (fnOperator(stFirst.sOperator) != fnOperator(stSecond.sOperator))
		{
			return false;
		}
	}
	if (stFirst.sKind == "number" || stFirst.sKind == "bound")
	{
		return CompareNumbers(stFirst.sNumber, stSecond.sNumber) == 0;
	}
	return false;
}

std::vector<OI::RpcData::MetricComparison> IndicatorCatalog::Compare(const OI::RpcData::ArchivedReport& stRecent, const OI::RpcData::ArchivedReport* pPrior) const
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
			if (pPrior->sSex != stRecent.sSex && !CommonMetric(stRow))
			{
				continue;
			}
			mOld[stRow.sCode] = &stRow;
			if (!mCurrent.count(stRow.sCode))
			{
				vOrder.push_back(stRow.sCode);
			}
		}
	}
	std::vector<OI::RpcData::MetricComparison> vResults;
	vResults.reserve(vOrder.size());
	for (const auto& sCode : vOrder)
	{
		const auto* pOld = mOld[sCode];
		const auto* pCurrent = mCurrent[sCode];
		auto it = m_mRules.find(sCode);
		OI::RpcData::MetricComparison stComparison;
		stComparison.bIsPrivate = (pCurrent && pCurrent->bIsPrivate) || (pOld && pOld->bIsPrivate);
		if (it == m_mRules.end())
		{
			stComparison.sName = pCurrent ? pCurrent->sName : pOld->sName;
			stComparison.sSection = "其他检查";
		}
		else
		{
			stComparison.sName = it->second.sName;
			stComparison.sSection = it->second.sGroup;
			stComparison.sPolicy = it->second.sPolicy;
		}
		if (pCurrent)
		{
			stComparison.stCurrent = *pCurrent;
		}
		if (pOld)
		{
			stComparison.stPrevious = *pOld;
		}
		stComparison.sFlag = Flag(pCurrent);
		auto& sNote = stComparison.sNote;
		const bool bOldValue = pOld && !pOld->sValue.empty();
		const bool bCurrentValue = pCurrent && !pCurrent->sValue.empty();
		if (!bOldValue && !bCurrentValue)
		{
			sNote = "待补录";
		}
		else if (!bOldValue)
		{
			sNote = pPrior ? "上次报告未记录" : "首次记录";
		}
		else if (!bCurrentValue)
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
					        "，舒张压 " + Difference(stOldReading.sDiastolic, stCurrentReading.sDiastolic) + " " + pCurrent->sUnit;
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
				stComparison.sDelta = sDifference;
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
		vResults.push_back(std::move(stComparison));
	}
	return vResults;
}

void IndicatorCatalog::NormalizeComparisonNulls(Json::Value& stRows)
{
	for (auto& stRow : stRows)
	{
		for (const auto* pField : {"current", "previous"})
		{
			if (stRow[pField]["code"].asString().empty())
			{
				stRow[pField] = Json::Value();
			}
		}
		if (stRow["delta"].asString().empty())
		{
			stRow["delta"] = Json::Value();
		}
	}
}

Json::Value IndicatorCatalog::ComparisonJson(const std::vector<OI::RpcData::MetricComparison>& vRows)
{
	Json::Value stRows;
	OI::Rpc::ToJsonValue(stRows, vRows);
	NormalizeComparisonNulls(stRows);
	return stRows;
}
