#pragma once
#include "oi_coro.h"
#include "oi_rpcdata_modelselection.h"
#include "oi_rpcdata_importresult.h"
#include "oi_rpcdata_summaryresult.h"
#include "oi_rpcdata_reportmetric.h"
#include <atomic>
#include <map>
#include <string>
#include <vector>

class ModelService
{
  public:
	static std::vector<std::string> Providers();
	static OI::Coro::TaskResult<OI::RpcData::ImportResult> ImportDraft(uint64_t iMemberId, const OI::RpcData::ModelSelection& stSelection);
	static OI::Coro::TaskResult<OI::RpcData::SummaryResult> Summarize(uint64_t iMemberId, const OI::RpcData::ModelSelection& stSelection);

  private:
	struct DraftPass
	{
		std::string sDay;
		std::map<std::string, OI::RpcData::ReportMetric> mRows;
	};
	static DraftPass ValidateDraft(std::string sText);
	static OI::RpcData::ImportResult Reconcile(const std::vector<DraftPass>& vPasses, std::vector<std::string>& vConflicts);
	static OI::Coro::TaskResult<std::string> RequestModel(uint64_t iMemberId, const std::string& sDay, bool bImporting, const std::string& sModel, const std::string& sInstruction, const std::string& sSource);
	static OI::Coro::TaskResult<OI::RpcData::ImportResult> Import(uint64_t iMemberId, const std::string& sModel, const std::string& sSource);
	static OI::Coro::TaskResult<OI::RpcData::SummaryResult> Summary(uint64_t iMemberId, const std::string& sProvider, const std::string& sModel);
	static std::atomic_flag m_stModelInUse;
};
