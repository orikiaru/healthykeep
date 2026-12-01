#include "healthserver.h"
#include "app.h"
#include "auth.h"
#include "provider_key.h"
#include "oi_redis.h"
#include "oi_rpcdata_accountcredentials.h"
#include "oi_rpcdata_accountreview.h"
#include "oi_rpcdata_passwordchange.h"
#include "archive_mgr.h"
#include "indicators.h"
#include "model_service.h"
#include "source_store.h"
#include "oi_config.h"
#include "oi_http_json.h"
#include "oi_rpcdata_reportrevision.h"
#include "oi_rpcdata_standardcatalogresult.h"
#include "oi_rpcdata_standardwrite.h"
#include <charconv>
#include <type_traits>

int32_t HealthServer::Init()
{
	IndicatorCatalog::Instance().Init();
	ModelService::InitPrompts();
	ArchiveMgr::Instance().Init();
	int32_t iRedisStatus = OI::Redis::RedisClient::GetInstance().Init();
	if (iRedisStatus != OI_OK)
	{
		return iRedisStatus;
	}
	OI::Redis::RedisClient::GetInstance().StartClient();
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
	Register("GET", "/api/account/model-key", ManageProviderKey);
	Register("POST", "/api/account/model-key", ManageProviderKey);
	Register("PUT", "/api/account/model-key", ManageProviderKey);
	Register("DELETE", "/api/account/model-key", ManageProviderKey);
	Register("POST", "/api/auth/register", RegisterAccount);
	Register("POST", "/api/auth/token", Login);
	Register("DELETE", "/api/auth/token", Logout);
	Register("POST", "/api/auth/password", ChangePassword);
	Register("GET", "/api/admin/accounts", ListAccounts);
	Register("POST", "/api/admin/review", ReviewAccount);
	Register("GET", "/api/archive", GetArchive);
	Register("GET", "/api/report", GetReport);
	Register("POST", "/api/reports", CreateReport);
	Register("PUT", "/api/reports", UpdateReport);
	Register("DELETE", "/api/reports", DeleteReport);
	Register("POST", "/api/report/source", StageSource);
	Register("GET", "/api/report/source", ReadSource);
	Register("DELETE", "/api/report/source", DiscardSource);
	Register("PUT", "/api/report/source/thumbnail", SaveSourceThumbnail);
	Register("GET", "/api/report/source/thumbnail", ReadSource);
	Register("POST", "/api/summary", Summarize);
	Register("POST", "/api/trend", AnalyzeTrend);
	Register("GET", "/api/standards", ListStandards);
	Register("POST", "/api/admin/standards", SaveStandard);
	Register("POST", "/api/standards/suggest", SuggestStandard);
	Register("POST", "/api/import/draft", ImportDraft);
	return OI_OK;
}

const std::string HealthServer::GetIDString()
{
	return "HealthServer";
}

std::string HealthServer::AccessToken(const OI::Http::Request& stRequest)
{
	const auto* pAuthorization = stRequest.GetHeader("Authorization");
	RequestError::Check(pAuthorization && pAuthorization->starts_with("Bearer "), 401, "请登录");
	return pAuthorization->substr(7);
}

OI::Coro::TaskResult<uint64_t> HealthServer::Authenticate(const OI::Http::Request& stRequest, OI::Http::Response& stResponse, bool* pIsAdmin)
{
	stResponse.vHeaders.emplace_back("Cache-Control", "no-store");
	auto sToken = AccessToken(stRequest);
	co_return co_await AuthService::Authenticate(sToken, pIsAdmin);
}

uint64_t HealthServer::ReadId(const OI::Http::Request& stRequest, const std::string& sKind)
{
	const auto* pReportId = stRequest.mQuery.Get("id");
	RequestError::Check(pReportId && !pReportId->empty(), 400, "缺少" + sKind + "编号");
	uint64_t iReportId = 0;
	const char* pEnd = pReportId->data() + pReportId->size();
	const auto stParse = std::from_chars(pReportId->data(), pEnd, iReportId);
	RequestError::Check(stParse.ec == std::errc{} && stParse.ptr == pEnd && iReportId != 0, 400, sKind + "编号无效");
	return iReportId;
}

void HealthServer::ReplyError(OI::Http::Response& stResponse, const ServiceStatus& stStatus)
{
	stResponse.iStatus = stStatus.iCode;
	stResponse.sContentType = stStatus.sUpstreamType.empty() ? "text/plain; charset=utf-8" : stStatus.sUpstreamType;
	if (!stStatus.sUpstreamType.empty())
	{
		stResponse.vHeaders.emplace_back("X-HealthyKeep-Model-Error", "1");
		stResponse.vHeaders.emplace_back("Content-Disposition", "attachment");
		stResponse.vHeaders.emplace_back("Content-Security-Policy", "sandbox");
	}
	stResponse.sBody = stStatus.sErrMsg;
}

template <typename Result>
void HealthServer::Reply(OI::Http::Response& stResponse, const ServiceStatus& stStatus, const Result& stResult)
{
	if (stStatus.iCode != OI_OK)
	{
		ReplyError(stResponse, stStatus);
		return;
	}
	int32_t iCode;
	if constexpr (std::is_same_v<Result, OI::RpcData::ArchiveResult> || std::is_same_v<Result, OI::RpcData::ReportResult>)
	{
		// The public report API represents missing prior measurements and deltas with JSON null.
		Json::Value stBody;
		stResult.ToJson(stBody);
		if constexpr (std::is_same_v<Result, OI::RpcData::ArchiveResult>)
		{
			IndicatorCatalog::NormalizeComparisonNulls(stBody["comparison"]);
		}
		else
		{
			IndicatorCatalog::NormalizeComparisonNulls(stBody["rows"]);
			if (stResult.sPreviousDay.empty())
			{
				stBody["previousDay"] = Json::Value();
			}
		}
		iCode = stResponse.SetJson(stBody);
	}
	else
	{
		iCode = stResponse.SetJson(stResult);
	}
	if (iCode != OI_OK)
	{
		ReplyError(stResponse, {500, "回复编码失败"});
	}
}

OI::Coro::Task HealthServer::GetArchive(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const uint64_t iMemberId = co_await Authenticate(stRequest, stResponse);
		OI::RpcData::ArchiveResult stResult;
		const auto stStatus = co_await ArchiveMgr::Instance().GetArchive(iMemberId, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::GetReport(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const uint64_t iMemberId = co_await Authenticate(stRequest, stResponse);
		const uint64_t iReportId = ReadId(stRequest);
		OI::RpcData::ReportResult stResult;
		const auto stStatus = co_await ArchiveMgr::Instance().GetReport(iMemberId, iReportId, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::CreateReport(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const uint64_t iMemberId = co_await Authenticate(stRequest, stResponse);
		OI::RpcData::ReportWrite stReport;
		RequestError::Check(stRequest.GetJson(stReport) == OI_OK, 400, "报告格式错误");
		OI::RpcData::SaveReportResult stResult;
		const auto stStatus = co_await ArchiveMgr::Instance().Save(iMemberId, 0, stReport, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::UpdateReport(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const uint64_t iMemberId = co_await Authenticate(stRequest, stResponse);
		const uint64_t iReportId = ReadId(stRequest);
		OI::RpcData::ReportWrite stReport;
		RequestError::Check(stRequest.GetJson(stReport) == OI_OK, 400, "报告格式错误");
		OI::RpcData::SaveReportResult stResult;
		const auto stStatus = co_await ArchiveMgr::Instance().Save(iMemberId, iReportId, stReport, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::DeleteReport(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const uint64_t iMemberId = co_await Authenticate(stRequest, stResponse);
		const uint64_t iReportId = ReadId(stRequest);
		OI::RpcData::ReportRevision stRevision;
		RequestError::Check(stRequest.GetJson(stRevision) == OI_OK, 400, "报告版本格式错误");
		OI::RpcData::DeleteReportResult stResult;
		const auto stStatus = co_await ArchiveMgr::Instance().Erase(iMemberId, iReportId, stRevision.iRevision, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::Summarize(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const uint64_t iMemberId = co_await Authenticate(stRequest, stResponse);
		OI::RpcData::ModelSelection stSelection;
		RequestError::Check(stRequest.GetJson(stSelection) == OI_OK, 400, "模型请求格式错误");
		OI::RpcData::SummaryResult stResult;
		const auto stStatus = co_await ModelService::Summarize(iMemberId, ProviderKey::TrustedTls(stRequest), stSelection, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::StageSource(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const auto iMemberId = co_await Authenticate(stRequest, stResponse);
		const auto* pName = stRequest.mQuery.Get("name");
		RequestError::Check(pName && !pName->empty(), 400, "缺少来源文件名");
		OI::RpcData::SourceUploadResult stResult;
		const auto stStatus = co_await SourceStore::Stage(iMemberId, *pName, stRequest.sContentType, stRequest.sBody, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::SaveSourceThumbnail(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const auto iMemberId = co_await Authenticate(stRequest, stResponse);
		RequestError::Check(stRequest.sContentType == "image/jpeg", 415, "缩略图需要 JPEG 格式");
		OI::RpcData::SourceThumbnailResult stResult;
		const auto stStatus = co_await SourceStore::SaveThumbnail(iMemberId, ReadId(stRequest, "来源"), stRequest.sBody, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::DiscardSource(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const auto iMemberId = co_await Authenticate(stRequest, stResponse);
		OI::RpcData::SourceDeleteResult stResult;
		const auto stStatus = co_await SourceStore::Discard(iMemberId, ReadId(stRequest, "来源"), stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::ReadSource(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const auto iMemberId = co_await Authenticate(stRequest, stResponse);
		const bool bThumbnail = stRequest.sPath == "/api/report/source/thumbnail";
		SourceFile stFile;
		const auto stStatus = co_await SourceStore::Read(iMemberId, ReadId(stRequest, "来源"), bThumbnail, stFile);
		if (stStatus.iCode != OI_OK)
		{
			ReplyError(stResponse, stStatus);
			co_return;
		}
		stResponse.sContentType = std::move(stFile.sMimeType);
		stResponse.sBody = std::move(stFile.sBytes);
		stResponse.vHeaders.emplace_back("X-Content-Type-Options", "nosniff");
		stResponse.vHeaders.emplace_back("Content-Security-Policy", "sandbox; default-src 'none'");
		if (!bThumbnail)
		{
			stResponse.vHeaders.emplace_back("Content-Disposition", "attachment");
		}
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::ImportDraft(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const uint64_t iMemberId = co_await Authenticate(stRequest, stResponse);
		OI::RpcData::ModelSelection stSelection;
		OI::RpcData::ImportResult stResult;
		ServiceStatus stStatus;
		const bool bTls = ProviderKey::TrustedTls(stRequest);
		std::string sMime;
		if (stRequest.sContentType.substr(0, stRequest.sContentType.find(';')) == "application/json")
		{
			RequestError::Check(stRequest.GetJson(stSelection) == OI_OK, 400, "模型请求格式错误");
		}
		else
		{
			const auto* pProvider = stRequest.mQuery.Get("provider");
			const auto* pConsent = stRequest.mQuery.Get("consent");
			RequestError::Check(pProvider && !pProvider->empty(), 400, "请选择识别模型");
			stSelection.sProvider = *pProvider;
			stSelection.bConsent = pConsent && *pConsent == "true";
			sMime = stRequest.sContentType;
		}
		const auto* pAccept = stRequest.GetHeader("Accept");
		if (pAccept && *pAccept == "text/event-stream")
		{
			auto pStream = std::make_shared<RecognitionProgress>();
			std::string sFile = sMime.empty() ? std::string() : stRequest.sBody;
			auto fnImport = [iMemberId, bTls, stSelection = std::move(stSelection), sMime, sFile = std::move(sFile), pStream]() -> OI::Coro::Task
			{
				try
				{
					OI::RpcData::ImportResult stDraft;
					ServiceStatus stOutcome;
					if (sMime.empty())
					{
						stOutcome = co_await ModelService::ImportDraft(iMemberId, bTls, stSelection, stDraft, pStream);
					}
					else
					{
						stOutcome = co_await ModelService::ImportDocument(iMemberId, bTls, stSelection, sMime, sFile, stDraft, pStream);
					}
					if (stOutcome.iCode)
					{
						pStream->Fail(stOutcome.iCode, stOutcome.sErrMsg);
					}
					else
					{
						Json::Value stJson;
						stDraft.ToJson(stJson);
						pStream->Complete(stJson);
					}
				}
				catch (const std::exception& stError)
				{
					const auto stFailure = ServiceStatus::FromException(stError);
					pStream->Fail(stFailure.iCode, stFailure.sErrMsg);
				}
			};
			auto fnWatch = [pWeak = std::weak_ptr<RecognitionProgress>(pStream)]() -> OI::Coro::Task
			{
				while (!pWeak.expired())
				{
					if (auto pActive = pWeak.lock())
					{
						pActive->CheckActivity();
					}
					co_await OI::Coro::yield(1000);
				}
			};
			OI::Coro::StartTask(std::move(fnWatch));
			OI::Coro::StartTask(std::move(fnImport));
			stResponse.iStatus = 200;
			stResponse.sContentType = "text/event-stream";
			stResponse.vHeaders.emplace_back("X-Accel-Buffering", "no");
			stResponse.pBodySource = std::move(pStream);
			co_return;
		}
		if (sMime.empty())
		{
			stStatus = co_await ModelService::ImportDraft(iMemberId, bTls, stSelection, stResult);
		}
		else
		{
			stStatus = co_await ModelService::ImportDocument(iMemberId, bTls, stSelection, sMime, stRequest.sBody, stResult);
		}
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::RegisterAccount(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	stResponse.vHeaders.emplace_back("Cache-Control", "no-store");
	try
	{
		OI::RpcData::AccountCredentials stCredentials;
		RequestError::Check(stRequest.GetJson(stCredentials) == OI_OK, 400, "请求格式错误");
		OI::RpcData::AccountStatus stResult;
		const auto stStatus = co_await AuthService::Register(std::move(stCredentials), stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}
OI::Coro::Task HealthServer::ListStandards(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		bool bIsAdmin = false;
		co_await Authenticate(stRequest, stResponse, &bIsAdmin);
		const auto* pSex = stRequest.mQuery.Get("sex");
		const std::string sSex = pSex && !pSex->empty() ? *pSex : (bIsAdmin ? "" : "unknown");
		OI::RpcData::StandardCatalogResult stResult;
		const auto stStatus = co_await IndicatorCatalog::Instance().ListStandards(sSex, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::SaveStandard(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const auto iActorId = co_await Authenticate(stRequest, stResponse);
		co_await AuthService::RequireAdmin(iActorId);
		OI::RpcData::StandardWrite stWrite;
		RequestError::Check(stRequest.GetJson(stWrite) == OI_OK, 400, "标准项目格式错误");
		OI::RpcData::StandardCatalogResult stResult;
		const auto stStatus = co_await IndicatorCatalog::Instance().SaveStandard(iActorId, stWrite, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::SuggestStandard(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const auto iActorId = co_await Authenticate(stRequest, stResponse);
		co_await AuthService::RequireAdmin(iActorId);
		OI::RpcData::StandardSuggestionRequest stInput;
		RequestError::Check(stRequest.GetJson(stInput) == OI_OK, 400, "关键词请求格式错误");
		OI::RpcData::StandardSuggestion stResult;
		const auto stStatus = co_await ModelService::SuggestStandard(iActorId, ProviderKey::TrustedTls(stRequest), stInput, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::AnalyzeTrend(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		auto iMemberId = co_await Authenticate(stRequest, stResponse);
		OI::RpcData::MetricTrendRequest stSelection;
		RequestError::Check(stRequest.GetJson(stSelection) == OI_OK, 400, "请求格式错误");
		OI::RpcData::SummaryResult stResult;
		const auto stStatus = co_await ModelService::AnalyzeTrend(iMemberId, ProviderKey::TrustedTls(stRequest), stSelection, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::Login(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	stResponse.vHeaders.emplace_back("Cache-Control", "no-store");
	try
	{
		OI::RpcData::AccountCredentials stCredentials;
		RequestError::Check(stRequest.GetJson(stCredentials) == OI_OK, 400, "请求格式错误");
		OI::RpcData::LoginResult stResult;
		const auto stStatus = co_await AuthService::Login(std::move(stCredentials), stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}
OI::Coro::Task HealthServer::Logout(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	stResponse.vHeaders.emplace_back("Cache-Control", "no-store");
	try
	{
		auto sToken = AccessToken(stRequest);
		OI::RpcData::LogoutResult stResult;
		const auto stStatus = co_await AuthService::Revoke(sToken, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}
OI::Coro::Task HealthServer::ChangePassword(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	stResponse.vHeaders.emplace_back("Cache-Control", "no-store");
	try
	{
		auto sToken = AccessToken(stRequest);
		OI::RpcData::PasswordChange stChange;
		RequestError::Check(stRequest.GetJson(stChange) == OI_OK, 400, "请求格式错误");
		OI::RpcData::PasswordChangeResult stResult;
		const auto stStatus = co_await AuthService::ChangePassword(sToken, std::move(stChange), stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}
OI::Coro::Task HealthServer::ListAccounts(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		auto iMemberId = co_await Authenticate(stRequest, stResponse);
		OI::RpcData::AccountList stResult;
		const auto stStatus = co_await AuthService::Accounts(iMemberId, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}
OI::Coro::Task HealthServer::ReviewAccount(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		auto iMemberId = co_await Authenticate(stRequest, stResponse);
		OI::RpcData::AccountReview stReview;
		RequestError::Check(stRequest.GetJson(stReview) == OI_OK, 400, "请求格式错误");
		OI::RpcData::AccountStatus stResult;
		const auto stStatus = co_await AuthService::Review(iMemberId, stReview, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::ManageProviderKey(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		RequestError::Check(ProviderKey::TrustedTls(stRequest), 403, "请通过 HTTPS 管理个人模型密钥");
		const auto iMember = co_await Authenticate(stRequest, stResponse);
		const auto* pProvider = stRequest.mQuery.Get("provider");
		RequestError::Check(pProvider && !pProvider->empty(), 400, "缺少模型线路");
		OI::RpcData::ProviderKeyInput stInput;
		if (stRequest.sMethod == "PUT")
		{
			Json::Value stFields;
			RequestError::Check(stRequest.sBody.size() < 8192 && stRequest.GetJson(stFields) == OI_OK && stFields.isObject() &&
			    stFields.size() == 2 && stFields.isMember("envelope") && stFields.isMember("version") && stInput.FromJson(stFields), 400, "只接受加密后的密钥和版本");
		}
		OI::RpcData::ProviderKeyStatus stResult;
		const auto stStatus = co_await ProviderKey::Manage(iMember, *pProvider, stRequest.sMethod, stInput, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}
