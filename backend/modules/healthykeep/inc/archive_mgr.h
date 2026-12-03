#pragma once
#include "app.h"
#include "oi_rpcdata_analysislist.h"
#include "oi_rpcdata_deleteanalysisresult.h"
#include "oi_rpcdata_pendingimportlist.h"
#include "oi_rpcdata_pendingimportdiscard.h"
#include "oi_rpcdata_sourcedeleteresult.h"
#include "oi_rpcdata_importresult.h"
#include "oi_rpcdata_summaryresult.h"
#include "oi_rpcdata_archiveresult.h"
#include "oi_rpcdata_reportresult.h"
#include "oi_mysql.h"
#include "oi_db_table.h"
#include "oi_rpcdata_savereportresult.h"
#include "oi_rpcdata_intakepreview.h"
#include "oi_rpcdata_deletereportresult.h"
#include "oi_http_message.h"
#include "oi_rpcdata_reportwrite.h"
#include "oi_rpcdata_archivedreport.h"
#include <array>
#include <map>
#include <memory>

class ArchiveMgr
{
  public:
	static ArchiveMgr& Instance();
	void Init();
	~ArchiveMgr();
	OI::Coro::TaskResult<std::string> LoadProcessSecret(std::string sName, uint32_t iVersion);
	OI::Coro::Task SavePendingImport(uint64_t iMember, uint64_t iSource, const OI::RpcData::ImportResult& stDraft);
	OI::Coro::TaskResult<ServiceStatus> PendingImports(uint64_t iMember, OI::RpcData::PendingImportList& stResult);
	OI::Coro::TaskResult<ServiceStatus> ReadPendingImport(uint64_t iMember, uint64_t iSource, OI::RpcData::ImportResult& stResult);
	OI::Coro::TaskResult<ServiceStatus> DiscardPendingImports(uint64_t iMemberId, const OI::RpcData::PendingImportDiscard& stInput, OI::RpcData::SourceDeleteResult& stResult);
	OI::Coro::TaskResult<std::vector<OI::RpcData::ArchivedReport>> History(uint64_t iMemberId);
	OI::Coro::TaskResult<ServiceStatus> GetArchive(uint64_t iMemberId, OI::RpcData::ArchiveResult& stResult);
	OI::Coro::TaskResult<ServiceStatus> GetReport(uint64_t iMemberId, uint64_t iReportId, OI::RpcData::ReportResult& stResult);
	OI::Coro::TaskResult<ServiceStatus> Preview(uint64_t iMemberId, const OI::RpcData::ReportWrite& stReport, OI::RpcData::IntakePreview& stResult);
	OI::Coro::TaskResult<ServiceStatus> Save(uint64_t iMemberId, uint64_t iReportId, const OI::RpcData::ReportWrite& stReport, OI::RpcData::SaveReportResult& stResult);
	OI::Coro::TaskResult<ServiceStatus> Erase(uint64_t iMemberId, uint64_t iReportId, uint32_t iRevision, OI::RpcData::DeleteReportResult& stResult);
	OI::Coro::TaskResult<int32_t> ReserveModel(uint64_t iMemberId, std::string sDay, bool bImporting, std::string sProvider);
	OI::Coro::TaskResult<int32_t> RefundModel(uint64_t iMemberId, std::string sDay, bool bImporting, std::string sProvider);
	OI::Coro::Task LoadSummary(uint64_t iMemberId, const std::string& sInputFingerprint, OI::RpcData::SummaryResult& stResult, bool bIncludeBody, std::string sLegacyFingerprint = {}, const std::string& sThroughDay = {}, const std::string& sScope = {});
	OI::Coro::Task SaveSummary(uint64_t iMemberId, const std::string& sInputFingerprint, const std::map<uint64_t, uint32_t>& mInputs, const OI::RpcData::AnalysisEntry& stEntry, const std::string& sSummary, OI::RpcData::SummaryResult& stResult);
	OI::Coro::TaskResult<ServiceStatus> ListAnalyses(uint64_t iMemberId, uint64_t iBefore, OI::RpcData::AnalysisList& stResult);
	OI::Coro::TaskResult<ServiceStatus> ReadAnalysis(uint64_t iMemberId, uint64_t iId, OI::RpcData::SummaryResult& stResult);
	OI::Coro::TaskResult<ServiceStatus> DeleteAnalysis(uint64_t iMemberId, uint64_t iHistoryId, OI::RpcData::DeleteAnalysisResult& stResult);

	OI::Coro::TaskResult<OI::Db::Result> Query(std::string sSql, std::vector<OI::Db::Parameter> vParameters);
	template <typename RowType, typename... FieldTypes>
	OI::Coro::TaskResult<bool> Select(RowType& stRow, FieldTypes RowType::*... pFields)
	{
		OI::Db::Error stError;
		const auto iCode = co_await m_pClient->Select(stRow, stError, pFields...);
		if (iCode == OI_ERR_NOT_FOUND)
		{
			co_return false;
		}
		CheckDb(iCode, stError);
		co_return true;
	}
	template <typename RowType>
	OI::Coro::Task SelectAll(std::vector<RowType>& vRows)
	{
		OI::Db::Error stError;
		const auto iCode = co_await m_pClient->SelectAll(vRows, stError);
		CheckDb(iCode, stError);
	}
	template <typename RowType>
	OI::Coro::Task Delete(const RowType& stRow)
	{
		OI::Db::Error stError;
		const auto iCode = co_await m_pClient->Delete(stRow, stError);
		CheckDb(iCode, stError);
	}
	OI::Coro::TaskResult<int32_t> Transaction(OI::Db::Batch stBatch, int32_t iMismatch = 409, std::string sMismatch = {}, std::string sDuplicate = {});
	OI::Coro::TaskResult<int32_t> Transaction(OI::Db::Batch stBatch, std::vector<OI::Db::Result>& vResults, int32_t iMismatch = 409, std::string sMismatch = {}, std::string sDuplicate = {});

  private:
	static OI::Db::BoundSql LatestAnalysisQuery(uint64_t iMemberId, const std::string& sInputFingerprint, bool bIncludeBody);
	static void ReadSummaryRow(const OI::Db::Row& stRow, OI::RpcData::SummaryResult& stResult);
	static void CheckDb(int32_t iCode, const OI::Db::Error& stError);
	OI::Coro::TaskResult<OI::RpcData::ArchivedReport> LoadForWrite(uint64_t iMemberId, uint64_t iReportId, const std::string& sDay);
	OI::Coro::Task PersistReport(OI::RpcData::ArchivedReport& stReport, const OI::RpcData::ReportWrite& stInput, bool bChanged);
	void KeepDatabasePassword(std::string& sPassword, OI::Mysql::Config& stConfig);
	void PrepareProcessKey();
	OI::Coro::Task EnsureProcessSecrets();
	OI::Coro::Task ImportProcessSecrets();
	OI::Coro::Task ImportEnvironmentSecret(std::string sName, uint32_t iVersion, std::string sEnvironment, int32_t iKind);
	std::string SealProcessSecret(const std::string& sName, uint32_t iVersion, const std::string& sPlain);
	std::string OpenProcessSecret(const std::string& sName, uint32_t iVersion, const std::string& sSealed);
	static void DropEnvironment(const char* pName);
	std::array<unsigned char, 32> m_vProcessKey{};
	bool m_bProcessKey = false;
	bool m_bSecretsReady = false;
	bool m_bSecretsBusy = false;
	std::unique_ptr<OI::Db::Client> m_pClient;
};
