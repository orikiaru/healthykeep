#include "indicators.h"
#include "archive_mgr.h"
#include "auth.h"
#include "oi_db_table.h"
#include "oi_json.h"
#include "oi_rpcdata_metricstandardrow.h"
#include <algorithm>
#include <fstream>
#include <iterator>
#include <set>

void IndicatorCatalog::Init()
{
	std::ifstream stFile(ServiceSettings::Environment("HEALTHYKEEP_RULES", "backend/deploy/config/indicators.json"), std::ios::binary);
	std::string sText{std::istreambuf_iterator<char>(stFile), {}};
	std::vector<OI::RpcData::IndicatorRule> vRules;
	RequestError::Check(stFile.is_open() && OI::Rpc::FromJsonText(sText, vRules), 500, "指标规则加载失败");
	m_mDefaults.clear();
	for (const auto& stRule : vRules)
	{
		auto& stStandard = m_mDefaults[stRule.sCode];
		stStandard.sCode = stRule.sCode;
		stStandard.sGroup = stRule.sSection;
		stStandard.sName = stRule.sName;
		stStandard.sPolicy = stRule.sPolicy;
		stStandard.sSexScope = SexScope(stRule.sSexScope);
		stStandard.vUnits = stRule.vUnits;
		stStandard.vKeywords = stRule.vAliases;
	}
	m_mRules = m_mDefaults;
	BuildIndex();
}

void IndicatorCatalog::BuildIndex()
{
	m_mAliases.clear();
	for (const auto& [sCode, stStandard] : m_mRules)
	{
		m_mAliases[Key(stStandard.sName)].insert(sCode);
		for (const auto& sKeyword : stStandard.vKeywords)
		{
			m_mAliases[Key(sKeyword)].insert(sCode);
		}
	}
}

OI::Coro::Task IndicatorCatalog::Refresh()
{
	const auto iRefresh = ++m_iNextRefresh;
	std::vector<OI::RpcData::MetricStandardRow> vStored;
	co_await ArchiveMgr::Instance().SelectAll(vStored);
	if (iRefresh < m_iAppliedRefresh)
	{
		co_return;
	}
	auto mRules = m_mDefaults;
	std::map<std::string, uint64_t> mRevisions;
	for (auto& stStored : vStored)
	{
		mRevisions.emplace(stStored.sCode, stStored.iRevision);
		auto [it, bCustom] = mRules.try_emplace(stStored.sCode);
		auto& stStandard = it->second;
		if (bCustom)
		{
			stStandard.sCode = stStored.sCode;
			stStandard.sGroup = stStored.sGroup;
			stStandard.sName = stStored.sName;
			stStandard.sPolicy = stStored.sPolicy;
			stStandard.vUnits = std::move(stStored.vUnits);
		}
		RequestError::Check(stStored.sSexScope == "all" || stStored.sSexScope == "male" || stStored.sSexScope == "female", 503, "指标标准库适用性别错误");
		stStandard.sSexScope = stStored.sSexScope;
		stStandard.bIsPrivate = stStored.bIsPrivate;
		std::set<std::string> vKnown{Key(stStandard.sName)};
		for (const auto& sKeyword : stStandard.vKeywords)
		{
			vKnown.insert(Key(sKeyword));
		}
		for (const auto& sKeyword : stStored.vKeywords)
		{
			if (vKnown.insert(Key(sKeyword)).second)
			{
				stStandard.vKeywords.push_back(sKeyword);
				stStandard.vEditableKeywords.push_back(sKeyword);
			}
		}
	}
	m_mRules = std::move(mRules);
	m_mRevisions = std::move(mRevisions);
	BuildIndex();
	m_iAppliedRefresh = iRefresh;
}

void IndicatorCatalog::FillStandards(const std::string& sSex, OI::RpcData::StandardCatalogResult& stResult) const
{
	stResult.vStandards.clear();
	for (const auto& [sCode, stStandard] : m_mRules)
	{
		if (sSex.empty() || stStandard.sSexScope == "all" || stStandard.sSexScope == sSex)
		{
			stResult.vStandards.push_back(stStandard);
		}
	}
}

OI::Coro::TaskResult<ServiceStatus> IndicatorCatalog::ListStandards(std::string sSex, OI::RpcData::StandardCatalogResult& stResult)
{
	try
	{
		if (!sSex.empty())
		{
			sSex = ReportSex(sSex);
		}
		co_await Refresh();
		FillStandards(sSex, stResult);
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}

std::string IndicatorCatalog::CheckField(const std::string& sValue, size_t iLength, bool bAllowEmpty)
{
	auto sField = ReportText::Trim(sValue);
	size_t iCount = 0;
	for (unsigned char iByte : sField)
	{
		RequestError::Check(iByte >= 32 && iByte != 127, 400, "指标标准内容含控制字符");
		if ((iByte & 0xc0) != 0x80)
		{
			++iCount;
		}
	}
	RequestError::Check(iCount <= iLength && (bAllowEmpty || !Key(sField).empty()), 400, "指标标准内容为空或过长");
	return sField;
}

OI::RpcData::MetricStandard IndicatorCatalog::PrepareWrite(const OI::RpcData::StandardWrite& stWrite, bool bHasPrivacy) const
{
	RequestError::Check(stWrite.vUnits.size() <= 16 && stWrite.vKeywords.size() <= 128 && stWrite.vRemoveKeywords.size() <= 128, 400, "指标标准的单位或关键词过多");
	auto sCode = CheckField(stWrite.sCode, 512, true);
	auto sGroup = CheckField(stWrite.sGroup, 80, !sCode.empty());
	auto sName = CheckField(stWrite.sName, 80, !sCode.empty());
	auto sPolicy = CheckField(stWrite.sPolicy, 16, true);
	auto sScope = SexScope(stWrite.sSexScope);
	RequestError::Check(sPolicy.empty() || sPolicy == "numeric" || sPolicy == "qualitative" || sPolicy == "pressure", 400, "指标标准的比较策略无效");
	std::vector<std::string> vUnits;
	for (const auto& sUnit : stWrite.vUnits)
	{
		auto sTrimmed = CheckField(sUnit, 80, true);
		if (std::find(vUnits.begin(), vUnits.end(), sTrimmed) == vUnits.end())
		{
			vUnits.push_back(std::move(sTrimmed));
		}
	}
	const bool bCreate = sCode.empty();
	if (bCreate)
	{
		sCode = "custom/" + MemberCredential::Digest(Key(sGroup) + "\n" + Key(sName));
		for (const auto& [sExistingCode, stExisting] : m_mRules)
		{
			if (Key(stExisting.sGroup) == Key(sGroup) && Key(stExisting.sName) == Key(sName))
			{
				sCode = sExistingCode;
				break;
			}
		}
		if (sPolicy.empty())
		{
			sPolicy = "numeric";
		}
	}
	OI::RpcData::MetricStandard stStandard;
	auto it = m_mRules.find(sCode);
	if (it == m_mRules.end())
	{
		RequestError::Check(bCreate, 404, "未找到指标标准");
		stStandard.sCode = sCode;
		stStandard.sGroup = sGroup;
		stStandard.sName = sName;
		stStandard.sPolicy = sPolicy;
		stStandard.sSexScope = sScope;
		stStandard.vUnits = vUnits;
	}
	else
	{
		stStandard = it->second;
		RequestError::Check(!bCreate || !bHasPrivacy || stStandard.bIsPrivate == stWrite.bIsPrivate, 409, "同名标准已存在，请编辑已有项目的隐私标记");
		RequestError::Check(!bCreate || stWrite.sSexScope.empty() || stStandard.sSexScope == sScope, 409, "同名标准已存在，请编辑已有项目的适用性别");
		if (!stWrite.sSexScope.empty())
		{
			stStandard.sSexScope = sScope;
		}
		RequestError::Check((sGroup.empty() || stStandard.sGroup == sGroup) && (sName.empty() || stStandard.sName == sName) &&
		                        (sPolicy.empty() || stStandard.sPolicy == sPolicy) && (vUnits.empty() || stStandard.vUnits == vUnits),
		    409, "已有标准的分组、名称、单位和比较策略不能覆盖");
	}
	if (bHasPrivacy)
	{
		stStandard.bIsPrivate = stWrite.bIsPrivate;
	}
	std::set<std::string> vProtected{Key(stStandard.sName)};
	auto itDefault = m_mDefaults.find(sCode);
	if (itDefault != m_mDefaults.end())
	{
		for (const auto& sKeyword : itDefault->second.vKeywords)
		{
			vProtected.insert(Key(sKeyword));
		}
	}
	std::set<std::string> vRemove;
	for (const auto& sKeyword : stWrite.vRemoveKeywords)
	{
		auto sKey = Key(CheckField(sKeyword, 80, false));
		RequestError::Check(!vProtected.contains(sKey), 400, "标准名称和内置关键词不能移除");
		vRemove.insert(std::move(sKey));
	}
	std::erase_if(stStandard.vEditableKeywords, [&vRemove](const std::string& sKeyword)
	{
		return vRemove.contains(Key(sKeyword));
	});
	auto vKnown = std::move(vProtected);
	for (const auto& sKeyword : stStandard.vEditableKeywords)
	{
		vKnown.insert(Key(sKeyword));
	}
	for (const auto& sKeyword : stWrite.vKeywords)
	{
		auto sTrimmed = CheckField(sKeyword, 80, false);
		auto sKey = Key(sTrimmed);
		RequestError::Check(!vRemove.contains(sKey), 400, "同一关键词不能同时添加和移除");
		if (vKnown.insert(sKey).second)
		{
			stStandard.vEditableKeywords.push_back(std::move(sTrimmed));
		}
	}
	RequestError::Check(stStandard.vEditableKeywords.size() <= 128, 400, "每个指标最多可配置 128 个自定义关键词");
	return stStandard;
}

OI::Coro::TaskResult<ServiceStatus> IndicatorCatalog::SaveStandard(uint64_t iActorId, const OI::RpcData::StandardWrite& stWrite, bool bHasPrivacy, OI::RpcData::StandardCatalogResult& stResult)
{
	try
	{
		auto& stArchive = ArchiveMgr::Instance();
		for (int iAttempt = 0; iAttempt < 5; ++iAttempt)
		{
			co_await Refresh();
			auto stStandard = PrepareWrite(stWrite, bHasPrivacy);
			const auto itExisting = m_mRules.find(stStandard.sCode);
			if (itExisting != m_mRules.end() && itExisting->second.vEditableKeywords == stStandard.vEditableKeywords &&
			    itExisting->second.sSexScope == stStandard.sSexScope && itExisting->second.bIsPrivate == stStandard.bIsPrivate)
			{
				co_await AuthService::RequireAdmin(iActorId);
				FillStandards({}, stResult);
				co_return ServiceStatus{};
			}
			using Row = OI::RpcData::MetricStandardRow;
			Row stStored;
			stStored.sCode = stStandard.sCode;
			stStored.vKeywords = stStandard.vEditableKeywords;
			stStored.sSexScope = stStandard.sSexScope;
			stStored.bIsPrivate = stStandard.bIsPrivate;
			OI::Db::Batch stBatch;
			stBatch.Add("SELECT member_id FROM accounts WHERE member_id=? AND status='approved' AND is_admin=1 FOR UPDATE", {iActorId});
			OI::Db::BoundSql stCommand;
			if (m_mRevisions.contains(stStandard.sCode))
			{
				const auto iRevision = m_mRevisions.at(stStandard.sCode);
				RequestError::Check(iRevision < UINT64_MAX, 503, "指标标准版本已达到上限");
				stStored.iRevision = iRevision + 1;
				const auto iCode = OI::Db::BuildUpdateByKey(Row::DbTableName(), stStored, stCommand, &Row::vKeywords, &Row::sSexScope, &Row::bIsPrivate, &Row::iRevision);
				RequestError::Check(iCode == OI_OK, 500, "指标标准更新映射错误");
				stCommand.sSql += " AND revision=? AND EXISTS (SELECT 1 FROM accounts WHERE member_id=? AND status='approved' AND is_admin=1)";
				stCommand.vParameters.emplace_back(iRevision);
			}
			else
			{
				stStored.sGroup = stStandard.sGroup;
				stStored.sName = stStandard.sName;
				stStored.sPolicy = stStandard.sPolicy;
				stStored.vUnits = stStandard.vUnits;
				stStored.iRevision = 1;
				stCommand.sSql = std::string("INSERT INTO metric_standards(") + Row::DbColumnList() + ") SELECT " + Row::DbPlaceholders() +
				                 " FROM accounts WHERE member_id=? AND status='approved' AND is_admin=1";
				stStored.AppendDbParameters(stCommand.vParameters);
			}
			stCommand.vParameters.emplace_back(iActorId);
			stBatch.AddExpectAffected(1, std::move(stCommand.sSql), std::move(stCommand.vParameters));
			bool bConflict = false;
			try
			{
				co_await stArchive.Transaction(std::move(stBatch), 409, "指标标准已变更", "指标标准已存在");
			}
			catch (const RequestError& stError)
			{
				if (stError.iStatus != 409)
				{
					throw;
				}
				bConflict = true;
			}
			if (!bConflict)
			{
				co_return co_await ListStandards({}, stResult);
			}
			co_await AuthService::RequireAdmin(iActorId);
		}
		throw RequestError(409, "指标标准正在被其他管理员修改，请重试");
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}
