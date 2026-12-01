#pragma once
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
	static OI::Coro::Task GetArchive(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task GetReport(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task CreateReport(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task UpdateReport(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task DeleteReport(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task Summarize(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::Task ImportDraft(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static OI::Coro::TaskResult<uint64_t> Authenticate(const OI::Http::Request& stRequest, OI::Http::Response& stResponse);
	static uint64_t ReadReportId(const OI::Http::Request& stRequest);
	static void ReplyError(OI::Http::Response& stResponse, const std::exception& stError);
};
