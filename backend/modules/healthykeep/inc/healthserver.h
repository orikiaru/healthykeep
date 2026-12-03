#pragma once
#include "app.h"
#include "oi_http_server.h"
#include "oi_singleton.h"
#include <exception>

class HealthServer : public OI::Http::ServerManager
{
	DECLARE_SINGLETON(HealthServer)
	HealthServer() = default;

  public:
	int32_t Init() override;
	const std::string GetIDString() override;

  private:
	static OI::Coro::Task ManageModelRoutes(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task ManageProviderKey(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task RegisterAccount(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task Login(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task Logout(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task ChangePassword(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task ListAccounts(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task ReviewAccount(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task GetArchive(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task GetReport(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task CreateReport(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task PreviewReport(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task UpdateReport(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task DeleteReport(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task Summarize(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task GetAnalysisHistory(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task DeleteAnalysis(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task GetPendingImport(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task DiscardPendingImports(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task AnalyzeTrend(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task ListStandards(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task SaveStandard(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task SuggestStandard(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task ImportDraft(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::TaskResult<uint64_t> Authenticate(const OI::Http::Request& stRequest, OI::Http::Response& stResponse, bool* pIsAdmin = nullptr);
	static OI::Coro::Task MatchPdf(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task StageSource(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task SaveSourcePage(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static uint32_t ReadPageNumber(const std::string& sNumber);
	static OI::Coro::Task SaveSourceThumbnail(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task DiscardSource(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task ReadSource(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static std::string AccessToken(const OI::Http::Request& stRequest);
	static uint64_t ReadId(const OI::Http::Request& stRequest, const std::string& sKind = "报告");
	template <typename Result>
	static void Reply(OI::Http::Response& stResponse, const ServiceStatus& stStatus, const Result& stResult);
	static void ReplyError(OI::Http::Response& stResponse, const ServiceStatus& stStatus);
};
