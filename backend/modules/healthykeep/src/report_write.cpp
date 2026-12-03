#include "archive_mgr.h"
#include "indicators.h"
#include "source_store.h"
#include <algorithm>
#include <map>
#include <set>

using OI::RpcData::ArchivedMetric;
using OI::RpcData::ArchivedReport;
using OI::RpcData::ReportWrite;
using OI::RpcData::SaveReportResult;

namespace
{
class ReportIntake
{
  public:
	static bool Supplement(ArchivedMetric& stSaved, const ArchivedMetric& stInput)
	{
		const auto fnCheck = [&](bool bValid, const char* pField)
		{
			RequestError::Check(bValid, 409, "同一天的「" + stSaved.sName + "」" + pField + "不一致，请核对后保存，或编辑原报告");
		};
		bool bChanged = false;
		if (!stInput.sValue.empty())
		{
			if (stSaved.sValue.empty())
			{
				stSaved.sValue = stInput.sValue;
				stSaved.stParsed = stInput.stParsed;
				bChanged = true;
			}
			else
			{
				fnCheck(IndicatorCatalog::SameReading(stSaved, stInput), "结果");
			}
		}
		const auto fnFill = [&](std::string& sSaved, const std::string& sInput, const char* pField)
		{
			if (!sInput.empty())
			{
				fnCheck(sSaved.empty() || sSaved == sInput, pField);
				if (sSaved.empty())
				{
					sSaved = sInput;
					bChanged = true;
				}
			}
		};
		fnFill(stSaved.sUnit, stInput.sUnit, "单位");
		const bool bSameSource = stSaved.iSourceId && stSaved.iSourceId == stInput.iSourceId;
		const bool bEquivalentReference = bSameSource && stSaved.sName == stInput.sName && IndicatorCatalog::SameReading(stSaved, stInput) && stSaved.sUnit == stInput.sUnit && IndicatorCatalog::SameReference(stSaved.sReference, stInput.sReference);
		if (!bEquivalentReference)
		{
			fnFill(stSaved.sReference, stInput.sReference, "参考值");
		}
		if (!stSaved.iSourceId && stInput.iSourceId)
		{
			stSaved.iSourceId = stInput.iSourceId;
			stSaved.iSourcePage = stInput.iSourcePage;
			bChanged = true;
		}
		else if (bEquivalentReference && !stSaved.iSourcePage && stInput.iSourcePage)
		{
			stSaved.iSourcePage = stInput.iSourcePage;
			bChanged = true;
		}
		return bChanged;
	}

	static std::vector<ArchivedMetric> Prepare(const ReportWrite& stInput, uint32_t& iIgnored)
	{
		std::map<std::string, size_t> mPositions;
		std::vector<ArchivedMetric> vRows;
		for (const auto& stEntry : stInput.vMetrics)
		{
			if (ReportText::Trim(stEntry.sName).empty())
			{
				continue;
			}
			OI::RpcData::ReportMetric stMetric(stEntry.sName, stEntry.sValue, stEntry.sUnit, stEntry.sReference, stEntry.iSourceId ? stEntry.iSourcePage : 0);
			auto stRow = IndicatorCatalog::ParseMetric(stMetric, true);
			stRow.iSourceId = stEntry.iSourceId;
			auto [it, bNew] = mPositions.emplace(IndicatorCatalog::Key(stRow.sName), vRows.size());
			if (bNew)
			{
				vRows.push_back(std::move(stRow));
				RequestError::Check(vRows.size() <= 250, 400, "每份报告最多 250 项指标");
			}
			else if (!Supplement(vRows[it->second], stRow))
			{
				++iIgnored;
			}
		}
		return vRows;
	}

	static bool Merge(ArchivedReport& stTarget, const std::vector<ArchivedMetric>& vIncoming, const std::string& sSex, SaveReportResult& stResult)
	{
		RequestError::Check(stTarget.sSex == "unknown" || sSex == "unknown" || sSex == stTarget.sSex, 409, "当天报告的体检人性别不同，请核对体检日期和性别");
		bool bSexChanged = stTarget.sSex == "unknown" && sSex != "unknown" && !vIncoming.empty();
		if (bSexChanged)
		{
			stTarget.sSex = sSex;
		}
		std::map<std::string, size_t> mPositions;
		for (size_t iIndex = 0; iIndex < stTarget.vMetrics.size(); ++iIndex)
		{
			mPositions.emplace(IndicatorCatalog::Key(stTarget.vMetrics[iIndex].sName), iIndex);
		}
		for (const auto& stRow : vIncoming)
		{
			auto [it, bNew] = mPositions.emplace(IndicatorCatalog::Key(stRow.sName), stTarget.vMetrics.size());
			if (bNew)
			{
				stTarget.vMetrics.push_back(stRow);
				++stResult.iAdded;
			}
			else if (Supplement(stTarget.vMetrics[it->second], stRow))
			{
				++stResult.iUpdated;
			}
			else
			{
				++stResult.iIgnored;
			}
		}
		return bSexChanged || stResult.iAdded || stResult.iUpdated;
	}

	static void Edit(ArchivedReport& stTarget, const ReportWrite& stInput, std::vector<ArchivedMetric> vReplacement)
	{
		auto& stCatalog = IndicatorCatalog::Instance();
		RequestError::Check(stInput.sVisibilityVersion.empty() || stInput.sVisibilityVersion == stCatalog.VisibilityVersion(stTarget.vMetrics, stTarget.sSex), 409, "项目适用范围已变更，请重新打开报告");
		std::set<uint64_t> vRemoved(stInput.vRemoveSourceIds.begin(), stInput.vRemoveSourceIds.end());
		for (size_t iPos = 0; iPos < stTarget.vMetrics.size(); ++iPos)
		{
			auto& stPrevious = stTarget.vMetrics[iPos];
			if (!stCatalog.VisibleMetric(stPrevious, stTarget.sSex) && !vRemoved.contains(stPrevious.iSourceId))
			{
				auto it = std::find_if(vReplacement.begin(), vReplacement.end(), [&](const auto& stRow)
				{
					return IndicatorCatalog::Key(stRow.sName) == IndicatorCatalog::Key(stPrevious.sName);
				});
				if (it == vReplacement.end())
				{
					vReplacement.insert(vReplacement.begin() + std::min(iPos, vReplacement.size()), std::move(stPrevious));
				}
				else
				{
					Supplement(stPrevious, *it);
					*it = std::move(stPrevious);
				}
			}
		}
		std::erase_if(vReplacement, [&vRemoved](const auto& stRow)
		{
			return vRemoved.contains(stRow.iSourceId);
		});
		RequestError::Check(!vReplacement.empty(), 400, "请至少保留一个指标，或返回档案删除整份报告");
		stTarget.vMetrics = std::move(vReplacement);
		stTarget.sDay = stInput.sDay;
		if (!stInput.sSex.empty())
		{
			stTarget.sSex = stInput.sSex;
		}
	}

	static void InsertMetric(OI::Db::Batch& stBatch, const ArchivedReport& stReport, const ArchivedMetric& stRow)
	{
		OI::Db::Picked stFields;
		RequestError::Check(OI::Db::Pick(stRow, stFields, &ArchivedMetric::iPos, &ArchivedMetric::sCode, &ArchivedMetric::sName,
		                        &ArchivedMetric::sValue, &ArchivedMetric::sUnit, &ArchivedMetric::sReference, &ArchivedMetric::stParsed, &ArchivedMetric::iSourceId, &ArchivedMetric::iSourcePage) == OI_OK,
		    500, "指标数据库编码失败");
		std::string sSql = "INSERT INTO report_metrics(report_id," + stFields.sColumns + ") SELECT r.id," + stFields.sMarks + " FROM reports r WHERE r.member=? AND r.day=?";
		stFields.vParameters.emplace_back(stReport.iMember);
		stFields.vParameters.emplace_back(stReport.sDay);
		if (stRow.iSourceId)
		{
			sSql += " AND EXISTS (SELECT 1 FROM report_sources s WHERE s.id=? AND s.member=r.member AND (s.expires_at=0 OR s.expires_at>UNIX_TIMESTAMP()) AND NOT EXISTS (SELECT 1 FROM source_page_uploads u WHERE u.source_id=s.id))";
			stFields.vParameters.emplace_back(stRow.iSourceId);
		}
		stBatch.AddExpectAffected(1, std::move(sSql), std::move(stFields.vParameters));
	}
};
}

OI::Coro::TaskResult<ArchivedReport> ArchiveMgr::LoadForWrite(uint64_t iMemberId, uint64_t iReportId, const std::string& sDay)
{
	std::string sSql = "SELECT r.id,r.member,r.day,r.revision,r.sex,m.report_id,m.pos,m.code,m.name,m.value,m.unit,m.`reference`,m.parsed,m.source_id,m.source_page FROM reports r JOIN report_metrics m ON m.report_id=r.id WHERE r.member=? AND ";
	std::vector<OI::Db::Parameter> vParameters{iMemberId};
	if (iReportId)
	{
		sSql += "r.id=?";
		vParameters.emplace_back(iReportId);
	}
	else
	{
		sSql += "r.day=?";
		vParameters.emplace_back(sDay);
	}
	auto stRows = co_await Query(sSql + " ORDER BY m.pos", std::move(vParameters));
	ArchivedReport stReport;
	stReport.iMember = iMemberId;
	stReport.sDay = sDay;
	stReport.sSex = "unknown";
	if (!stRows.vRows.empty())
	{
		RequestError::Check(stReport.FromDbMap(stRows.vRows.front().mCells) && OI::Db::FromRows(stRows, stReport.vMetrics) == OI_OK, 503, "报告数据错误");
	}
	co_return stReport;
}

OI::Coro::Task ArchiveMgr::PersistReport(ArchivedReport& stReport, const ReportWrite& stInput, bool bChanged)
{
	std::set<uint64_t> vPending;
	for (const auto& stInputMetric : stInput.vMetrics)
	{
		if (stInputMetric.iSourceId)
		{
			vPending.insert(stInputMetric.iSourceId);
		}
	}
	if (!bChanged && vPending.empty() && stInput.vConfirmDraftIds.empty())
	{
		co_return;
	}
	OI::Db::Batch stBatch;
	SourceStore::LockMember(stBatch, stReport.iMember);
	RequestError::Check(stInput.vConfirmDraftIds.size() <= 250, 400, "待确认草稿过多");
	for (auto iDraft : stInput.vConfirmDraftIds)
	{
		SourceStore::AddDeletePending(stBatch, stReport.iMember, iDraft);
	}
	if (bChanged)
	{
		if (!stReport.iId)
		{
			stReport.iRevision = 1;
			OI::Db::BoundSql stInsert;
			RequestError::Check(OI::Db::BuildInsert(ArchivedReport::DbTableName(), stReport, stInsert) == OI_OK, 500, "报告数据库编码失败");
			stBatch.AddExpectAffected(1, std::move(stInsert.sSql), std::move(stInsert.vParameters));
		}
		else
		{
			const auto iOldRevision = stReport.iRevision++;
			OI::Db::BoundSql stUpdate;
			RequestError::Check(OI::Db::BuildUpdateByKey(ArchivedReport::DbTableName(), stReport, stUpdate, &ArchivedReport::sDay, &ArchivedReport::sSex, &ArchivedReport::iRevision) == OI_OK, 500, "报告数据库编码失败");
			stUpdate.sSql += " AND member=? AND revision=?";
			stUpdate.vParameters.emplace_back(stReport.iMember);
			stUpdate.vParameters.emplace_back(iOldRevision);
			stBatch.AddExpectAffected(1, std::move(stUpdate.sSql), std::move(stUpdate.vParameters));
			stBatch.Add("DELETE FROM report_metrics WHERE report_id=?", {stReport.iId});
		}
		std::set<uint64_t> vUsed;
		uint32_t iPos = 0;
		for (auto& stRow : stReport.vMetrics)
		{
			stRow.iPos = iPos++;
			ReportIntake::InsertMetric(stBatch, stReport, stRow);
			if (stRow.iSourceId)
			{
				vUsed.insert(stRow.iSourceId);
			}
		}
		for (auto iSourceId : vUsed)
		{
			vPending.erase(iSourceId);
			SourceStore::AddRetainSource(stBatch, stReport.iMember, iSourceId, false);
		}
	}
	for (auto iSourceId : vPending)
	{
		SourceStore::AddDeleteStaged(stBatch, stReport.iMember, iSourceId, false);
	}
	SourceStore::RemoveUnreferenced(stBatch, stReport.iMember);
	co_await Transaction(std::move(stBatch), 409, "报告版本已变更、来源已失效或无权操作");
}

OI::Coro::TaskResult<ServiceStatus> ArchiveMgr::Preview(uint64_t iMemberId, const ReportWrite& stInput, OI::RpcData::IntakePreview& stResult)
{
	try
	{
		RequestError::Check(ReportDate::Valid(stInput.sDay) && stInput.vMetrics.size() <= 250, 400, "请核对日期和指标数量");
		const auto sSex = IndicatorCatalog::ReportSex(stInput.sSex);
		auto& stCatalog = IndicatorCatalog::Instance();
		co_await stCatalog.Refresh();
		const auto stTarget = co_await LoadForWrite(iMemberId, 0, stInput.sDay);
		RequestError::Check(stTarget.sSex == "unknown" || sSex == "unknown" || sSex == stTarget.sSex, 409, "当天报告的体检人性别不同");
		std::map<std::string, ArchivedMetric> mRows;
		for (const auto& stMetric : stTarget.vMetrics)
		{
			mRows.emplace(stCatalog.Key(stMetric.sName), stMetric);
		}
		for (const auto& stEntry : stInput.vMetrics)
		{
			if (ReportText::Trim(stEntry.sName).empty())
			{
				continue;
			}
			OI::RpcData::ReportMetric stMetric(stEntry.sName, stEntry.sValue, stEntry.sUnit, stEntry.sReference, stEntry.iSourcePage);
			auto stIncoming = stCatalog.ParseMetric(stMetric, true);
			stIncoming.iSourceId = stEntry.iSourceId;
			auto [it, bAdded] = mRows.emplace(stCatalog.Key(stIncoming.sName), stIncoming);
			if (bAdded)
			{
				++stResult.iAdded;
				continue;
			}
			auto stMerged = it->second;
			try
			{
				if (ReportIntake::Supplement(stMerged, stIncoming))
				{
					it->second = std::move(stMerged);
					++stResult.iUpdated;
				}
				else
				{
					++stResult.iIgnored;
				}
			}
			catch (const RequestError& stError)
			{
				if (stError.iStatus != 409)
				{
					throw;
				}
				auto& stConflict = stResult.vConflicts.emplace_back();
				stConflict.sName = stMetric.sName;
				stConflict.sReason = stError.what();
				stConflict.stIncoming = std::move(stMetric);
				const auto& stSaved = it->second;
				if (stCatalog.VisibleMetric(stSaved, stTarget.sSex))
				{
					stConflict.stSaved = OI::RpcData::ReportMetric(stSaved.sName, stSaved.sValue, stSaved.sUnit, stSaved.sReference, stSaved.iSourcePage);
				}
			}
		}
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}

OI::Coro::TaskResult<ServiceStatus> ArchiveMgr::Save(uint64_t iMemberId, uint64_t iReportId, const ReportWrite& stInput, SaveReportResult& stResult)
{
	try
	{
		RequestError::Check(ReportDate::Valid(stInput.sDay), 400, "请核对体检日期");
		const auto sSex = IndicatorCatalog::ReportSex(stInput.sSex);
		RequestError::Check(stInput.vRemoveSourceIds.size() <= 250 && (stInput.vRemoveSourceIds.empty() || iReportId) &&
		                        std::find(stInput.vRemoveSourceIds.begin(), stInput.vRemoveSourceIds.end(), 0) == stInput.vRemoveSourceIds.end(),
		    400, "移除来源列表无效");
		co_await IndicatorCatalog::Instance().Refresh();
		uint32_t iDuplicates = 0;
		const auto vIncoming = ReportIntake::Prepare(stInput, iDuplicates);
		auto stTarget = co_await LoadForWrite(iMemberId, iReportId, stInput.sDay);
		for (size_t iAttempt = 0;; ++iAttempt)
		{
			const auto iReadId = stTarget.iId;
			const auto iReadRevision = stTarget.iRevision;
			stResult.iAdded = 0;
			stResult.iUpdated = 0;
			stResult.iIgnored = iDuplicates;
			bool bChanged = true;
			if (iReportId)
			{
				RequestError::Check(iReadId == iReportId && stInput.iRevision && stInput.iRevision == iReadRevision, 409, "报告版本已变更或无权操作");
				ReportIntake::Edit(stTarget, stInput, vIncoming);
			}
			else
			{
				bChanged = ReportIntake::Merge(stTarget, vIncoming, sSex, stResult);
			}
			RequestError::Check(stTarget.vMetrics.size() <= 250, 400, "合并后每份报告最多 250 项指标");
			if (bChanged)
			{
				IndicatorCatalog::Instance().MatchReport(stTarget.vMetrics, stTarget.iId, stTarget.sSex);
			}
			std::string sConflict;
			try
			{
				co_await PersistReport(stTarget, stInput, bChanged);
			}
			catch (const RequestError& stError)
			{
				if (iReportId || stError.iStatus != 409 || iAttempt >= 7)
				{
					throw;
				}
				sConflict = stError.what();
			}
			if (sConflict.empty())
			{
				break;
			}
			// 同日并发追加时按最新版本重新合并；来源错误不作为并发冲突重试。
			stTarget = co_await LoadForWrite(iMemberId, 0, stInput.sDay);
			RequestError::Check(stTarget.iId != iReadId || stTarget.iRevision != iReadRevision, 409, sConflict);
		}
		stResult.bSaved = true;
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}
