#include "healthserver.h"
#include "app.h"
#include "archive_mgr.h"
#include "indicators.h"
#include "model_service.h"
#include "oi_config.h"
#include "oi_http_json.h"
#include "oi_rpcdata_reportrevision.h"
#include <charconv>

int32_t HealthServer::Init()
{
	IndicatorCatalog::Instance().Init();
	ArchiveMgr::Instance().Init();
	std::string sIp = "127.0.0.1";
	int32_t iPort = 8766;
	TryGetConfig("HealthServer.ip", sIp);
	TryGetConfig("HealthServer.port", iPort);
	if (iPort <= 0 || iPort > 65535)
	{
		return OI_ERR_INVALID_ARGUMENT;
	}
	DefaultInit(sIp, std::to_string(iPort));
	const int32_t iStatus = LoadSessionLimits();
	if (iStatus != OI_OK)
	{
		return iStatus;
	}
	Register("GET", "/api/archive", GetArchive);
	Register("GET", "/api/report", GetReport);
	Register("POST", "/api/reports", CreateReport);
	Register("PUT", "/api/reports", UpdateReport);
	Register("DELETE", "/api/reports", DeleteReport);
	Register("POST", "/api/summary", Summarize);
	Register("POST", "/api/import/draft", ImportDraft);
	return OI_OK;
}

const std::string HealthServer::GetIDString()
{
	return "HealthServer";
}

OI::Coro::TaskResult<uint64_t> HealthServer::Authenticate(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	stResponse.vHeaders.emplace_back("Cache-Control", "no-store");
	const auto* pAuthorization = stRequest.GetHeader("Authorization");
	RequestError::Check(pAuthorization && pAuthorization->starts_with("Bearer "), 401, "请用成员访问码登录");
	const std::string sAccessToken = pAuthorization->substr(7);
	co_return co_await ArchiveMgr::Instance().Authenticate(sAccessToken);
}

uint64_t HealthServer::ReadReportId(const OI::Http::Request& stRequest)
{
	const auto* pReportId = stRequest.mQuery.Get("id");
	RequestError::Check(pReportId && !pReportId->empty(), 400, "缺少报告编号");
	uint64_t iReportId = 0;
	const char* pEnd = pReportId->data() + pReportId->size();
	const auto stParse = std::from_chars(pReportId->data(), pEnd, iReportId);
	RequestError::Check(stParse.ec == std::errc{} && stParse.ptr == pEnd && iReportId != 0, 400, "报告编号无效");
	return iReportId;
}

void HealthServer::ReplyError(OI::Http::Response& stResponse, const std::exception& stError)
{
	stResponse.sContentType = "text/plain; charset=utf-8";
	const auto* pRequestError = dynamic_cast<const RequestError*>(&stError);
	if (pRequestError)
	{
		stResponse.iStatus = pRequestError->iStatus;
		stResponse.sBody = pRequestError->what();
		return;
	}
	stResponse.iStatus = 500;
	stResponse.sBody = "服务暂时无法完成请求";
}

OI::Coro::Task HealthServer::GetArchive(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const uint64_t iMemberId = co_await Authenticate(stRequest, stResponse);
		const auto stResult = co_await ArchiveMgr::Instance().GetArchive(iMemberId);
		RequestError::Check(stResponse.SetJson(stResult) == OI_OK, 500, "回复编码失败");
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, stError);
	}
}

OI::Coro::Task HealthServer::GetReport(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const uint64_t iMemberId = co_await Authenticate(stRequest, stResponse);
		const uint64_t iReportId = ReadReportId(stRequest);
		const auto stResult = co_await ArchiveMgr::Instance().GetReport(iMemberId, iReportId);
		RequestError::Check(stResponse.SetJson(stResult) == OI_OK, 500, "回复编码失败");
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, stError);
	}
}

OI::Coro::Task HealthServer::CreateReport(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const uint64_t iMemberId = co_await Authenticate(stRequest, stResponse);
		OI::RpcData::ReportWrite stReport;
		RequestError::Check(stRequest.GetJson(stReport) == OI_OK, 400, "报告格式错误");
		const auto stResult = co_await ArchiveMgr::Instance().Save(iMemberId, 0, stReport);
		RequestError::Check(stResponse.SetJson(stResult) == OI_OK, 500, "回复编码失败");
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, stError);
	}
}

OI::Coro::Task HealthServer::UpdateReport(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const uint64_t iMemberId = co_await Authenticate(stRequest, stResponse);
		const uint64_t iReportId = ReadReportId(stRequest);
		OI::RpcData::ReportWrite stReport;
		RequestError::Check(stRequest.GetJson(stReport) == OI_OK, 400, "报告格式错误");
		const auto stResult = co_await ArchiveMgr::Instance().Save(iMemberId, iReportId, stReport);
		RequestError::Check(stResponse.SetJson(stResult) == OI_OK, 500, "回复编码失败");
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, stError);
	}
}

OI::Coro::Task HealthServer::DeleteReport(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const uint64_t iMemberId = co_await Authenticate(stRequest, stResponse);
		const uint64_t iReportId = ReadReportId(stRequest);
		OI::RpcData::ReportRevision stRevision;
		RequestError::Check(stRequest.GetJson(stRevision) == OI_OK, 400, "报告版本格式错误");
		const auto stResult = co_await ArchiveMgr::Instance().Erase(iMemberId, iReportId, stRevision.iRevision);
		RequestError::Check(stResponse.SetJson(stResult) == OI_OK, 500, "回复编码失败");
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, stError);
	}
}

OI::Coro::Task HealthServer::Summarize(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const uint64_t iMemberId = co_await Authenticate(stRequest, stResponse);
		OI::RpcData::ModelSelection stSelection;
		RequestError::Check(stRequest.GetJson(stSelection) == OI_OK, 400, "模型请求格式错误");
		const auto stResult = co_await ModelService::Summarize(iMemberId, stSelection);
		RequestError::Check(stResponse.SetJson(stResult) == OI_OK, 500, "回复编码失败");
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, stError);
	}
}

OI::Coro::Task HealthServer::ImportDraft(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const uint64_t iMemberId = co_await Authenticate(stRequest, stResponse);
		OI::RpcData::ModelSelection stSelection;
		RequestError::Check(stRequest.GetJson(stSelection) == OI_OK, 400, "模型请求格式错误");
		const auto stResult = co_await ModelService::ImportDraft(iMemberId, stSelection);
		RequestError::Check(stResponse.SetJson(stResult) == OI_OK, 500, "回复编码失败");
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, stError);
	}
}
