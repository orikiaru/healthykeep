#pragma once
#include <map>
#include "app.h"
#include "oi_rpcdata_analysisentry.h"
#include "recognition_stream.h"
#include "provider_key.h"
#include "oi_rpcdata_managedmodelroute.h"
#include "oi_coro.h"
#include "oi_rpcdata_modelselection.h"
#include "oi_rpcdata_analysisrequest.h"
#include "oi_rpcdata_importresult.h"
#include "oi_rpcdata_summaryresult.h"
#include "oi_rpcdata_metrictrendrequest.h"
#include "oi_rpcdata_standardsuggestion.h"
#include "oi_rpcdata_standardsuggestionrequest.h"
#include "oi_rpcdata_reportmetric.h"
#include "oi_rpcdata_modelpromptconfig.h"
#include <atomic>
#include <map>
#include <optional>
#include <string>
#include <vector>

class ModelService
{
  public:
	static constexpr uint32_t MaxConcurrentImports = 3;
	static void InitPrompts();
	static std::vector<OI::RpcData::ManagedModelRoute> BaseRoutes();
	static std::vector<std::string> Providers();
	static std::vector<std::string> KeyProviders();
	static std::string PersonalModel(const std::string& sProvider);
	static std::string RouteUrl(const std::string& sProvider, bool bPersonal);
	static bool SupportsDocuments(const std::string& sProvider, bool bPersonal);
	static bool SupportsImages(const std::string& sProvider, bool bPersonal);
	static bool SupportsPdf(const std::string& sProvider, bool bPersonal);
	static OI::Coro::TaskResult<ServiceStatus> ImportDraft(uint64_t iMemberId, bool bTls, const OI::RpcData::ModelSelection& stSelection, OI::RpcData::ImportResult& stResult, std::shared_ptr<RecognitionProgress> pProgress = nullptr);
	static OI::Coro::TaskResult<ServiceStatus> ImportDocument(uint64_t iMemberId, bool bTls, const OI::RpcData::ModelSelection& stSelection, const std::string& sMimeType, const std::string& sFile, OI::RpcData::ImportResult& stResult, std::shared_ptr<RecognitionProgress> pProgress = nullptr);
	static OI::Coro::TaskResult<ServiceStatus> Summarize(uint64_t iMemberId, bool bTls, bool bHistoryOnly, const OI::RpcData::AnalysisRequest& stSelection, OI::RpcData::SummaryResult& stResult);
	static OI::Coro::TaskResult<ServiceStatus> AnalyzeTrend(uint64_t iMemberId, bool bTls, bool bHistoryOnly, const OI::RpcData::MetricTrendRequest& stSelection, OI::RpcData::SummaryResult& stResult, std::shared_ptr<RecognitionProgress> pProgress = nullptr);
	static OI::Coro::TaskResult<ServiceStatus> SuggestStandard(uint64_t iActorId, bool bTls, const OI::RpcData::StandardSuggestionRequest& stInput, OI::RpcData::StandardSuggestion& stResult);

  private:
	static std::string DeepSeekFilesUrl(bool bPersonal);
	static OI::Coro::TaskResult<std::string> SendModel(const ModelRoute& stRoute, OI::Http::Request& stRequest, std::shared_ptr<RecognitionProgress> pProgress);
	static OI::Coro::TaskResult<std::string> UploadDeepSeekPdf(std::string sUrl, const std::string& sKey, const std::string& sFile);
	static OI::Coro::Task DeleteDeepSeekPdf(std::string sUrl, const std::string& sKey);
	struct DraftPass
	{
		std::string sDay;
		std::string sSex;
		std::map<std::string, OI::RpcData::ReportMetric> mRows;
	};
	static DraftPass ValidateDraft(std::string sText, const DraftPass* pBaseline, const std::vector<std::string>& vConflicts, bool bPdf);
	static Json::Value DecodeModelObject(std::string sText);
	static OI::RpcData::ImportResult Reconcile(const std::vector<DraftPass>& vPasses, std::vector<std::string>& vConflicts, bool bPdf);
	static OI::Coro::TaskResult<std::string> RequestModel(uint64_t iMemberId, const std::string& sDay, bool bImporting, const ModelRoute& stRoute, const std::string& sInstruction, const std::string& sSource, const std::string& sMimeType = {}, const std::vector<std::string>& vConflicts = {}, std::shared_ptr<RecognitionProgress> pProgress = nullptr, std::string* pFileId = nullptr, std::optional<OI::Coro::TaskResult<std::string>>* pUpload = nullptr);
	static OI::Coro::TaskResult<OI::RpcData::ImportResult> Import(uint64_t iMemberId, const ModelRoute& stRoute, const std::string& sSource, const std::string& sMimeType, std::shared_ptr<RecognitionProgress> pProgress = nullptr, std::string* pFileId = nullptr);
	enum class AnalysisMode
	{
		Lookup,
		Generate,
		Regenerate
	};
	static AnalysisMode GetAnalysisMode(bool bHistoryOnly, bool bRegenerate);
	static OI::Coro::TaskResult<OI::RpcData::SummaryResult> Summary(uint64_t iMemberId, const ModelRoute& stRoute, AnalysisMode eMode);
	static OI::Coro::TaskResult<OI::RpcData::SummaryResult> CachedAnalysis(uint64_t iMemberId, const ModelRoute& stRoute, const std::string& sInstruction, const std::string& sFacts, OI::RpcData::AnalysisEntry stEntry, std::map<uint64_t, uint32_t> mInputs, AnalysisMode eMode, std::string sSelectionKey = {}, std::shared_ptr<RecognitionProgress> pProgress = nullptr);
	static std::atomic_flag m_stModelInUse;
	static OI::RpcData::ModelPromptConfig m_stPrompts;
	static std::string PromptText(const std::vector<std::string>& vLines);
};
