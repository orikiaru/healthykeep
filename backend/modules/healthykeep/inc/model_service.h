#pragma once
#include "app.h"
#include "oi_coro.h"
#include "oi_rpcdata_modelselection.h"
#include "oi_rpcdata_importresult.h"
#include "oi_rpcdata_summaryresult.h"
#include "oi_rpcdata_metrictrendrequest.h"
#include "oi_rpcdata_standardsuggestion.h"
#include "oi_rpcdata_standardsuggestionrequest.h"
#include "oi_rpcdata_reportmetric.h"
#include "oi_rpcdata_modelpromptconfig.h"
#include <atomic>
#include <map>
#include <string>
#include <vector>

class ModelService
{
  public:
	static void InitPrompts();
	static std::vector<std::string> Providers();
	static std::vector<std::string> DocumentProviders();
	static OI::Coro::TaskResult<ServiceStatus> ImportDraft(uint64_t iMemberId, const OI::RpcData::ModelSelection& stSelection, OI::RpcData::ImportResult& stResult);
	static OI::Coro::TaskResult<ServiceStatus> ImportDocument(uint64_t iMemberId, const OI::RpcData::ModelSelection& stSelection, const std::string& sMimeType, const std::string& sFile, OI::RpcData::ImportResult& stResult);
	static OI::Coro::TaskResult<ServiceStatus> Summarize(uint64_t iMemberId, const OI::RpcData::ModelSelection& stSelection, OI::RpcData::SummaryResult& stResult);
	static OI::Coro::TaskResult<ServiceStatus> AnalyzeTrend(uint64_t iMemberId, const OI::RpcData::MetricTrendRequest& stSelection, OI::RpcData::SummaryResult& stResult);
	static OI::Coro::TaskResult<ServiceStatus> SuggestStandard(uint64_t iActorId, const OI::RpcData::StandardSuggestionRequest& stInput, OI::RpcData::StandardSuggestion& stResult);

  private:
	struct DraftPass
	{
		std::string sDay;
		std::string sSex;
		std::map<std::string, OI::RpcData::ReportMetric> mRows;
	};
	static DraftPass ValidateDraft(std::string sText);
	static Json::Value DecodeModelObject(std::string sText);
	static std::string ModelName(const std::string& sProvider);
	static OI::RpcData::ImportResult Reconcile(const std::vector<DraftPass>& vPasses, std::vector<std::string>& vConflicts);
	static OI::Coro::TaskResult<std::string> RequestModel(uint64_t iMemberId, const std::string& sDay, bool bImporting, const std::string& sModel, const std::string& sInstruction, const std::string& sSource, const std::string& sMimeType = {}, const std::vector<std::string>& vConflicts = {});
	static OI::Coro::TaskResult<OI::RpcData::ImportResult> Import(uint64_t iMemberId, const std::string& sModel, const std::string& sSource, const std::string& sMimeType);
	static OI::Coro::TaskResult<OI::RpcData::SummaryResult> Summary(uint64_t iMemberId, const std::string& sProvider, const std::string& sModel);
	static OI::Coro::TaskResult<OI::RpcData::SummaryResult> CachedAnalysis(uint64_t iMemberId, const std::string& sProvider, const std::string& sModel, const std::string& sInstruction, const std::string& sFacts);
	static std::atomic_flag m_stModelInUse;
	static OI::RpcData::ModelPromptConfig m_stPrompts;
	static std::string PromptText(const std::vector<std::string>& vLines);
};
