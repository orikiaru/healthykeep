#include "healthserver.h"
#include "model_routes.h"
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
#include <set>
#include <type_traits>
#ifdef __linux__
#include <sys/mman.h>
#include <sys/prctl.h>
#endif

int32_t HealthServer::Init()
{
#ifdef __linux__
	if (prctl(PR_SET_DUMPABLE, 0L) != 0)
	{
		return OI_ERR_FAIL;
	}
	if (ServiceSettings::Environment("HEALTHYKEEP_LOCK_MEMORY") == "1" && mlockall(MCL_CURRENT | MCL_FUTURE | MCL_ONFAULT) != 0)
	{
		return OI_ERR_FAIL;
	}
#endif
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
	Register("GET", "/api/admin/model-routes", ManageModelRoutes);
	Register("POST", "/api/admin/model-routes", ManageModelRoutes);
	Register("PUT", "/api/admin/model-routes", ManageModelRoutes);
	Register("GET", "/api/admin/model-key", ManageProviderKey);
	Register("POST", "/api/admin/model-key", ManageProviderKey);
	Register("PUT", "/api/admin/model-key", ManageProviderKey);
	Register("DELETE", "/api/admin/model-key", ManageProviderKey);
	Register("POST", "/api/auth/register", RegisterAccount);
	Register("POST", "/api/auth/token", Login);
	Register("DELETE", "/api/auth/token", Logout);
	Register("POST", "/api/auth/password", ChangePassword);
	Register("GET", "/api/admin/accounts", ListAccounts);
	Register("POST", "/api/admin/review", ReviewAccount);
	Register("GET", "/api/archive", GetArchive);
	Register("GET", "/api/report", GetReport);
	Register("POST", "/api/reports", CreateReport);
	Register("POST", "/api/reports/preview", PreviewReport);
	Register("PUT", "/api/reports", UpdateReport);
	Register("DELETE", "/api/reports", DeleteReport);
	Register("GET", "/api/report/source/match", MatchPdf);
	Register("POST", "/api/report/source/reuse", MatchPdf);
	Register("POST", "/api/report/source", StageSource);
	Register("PUT", "/api/report/source", SaveSourcePage);
	Register("GET", "/api/report/source", ReadSource);
	Register("DELETE", "/api/report/source", DiscardSource);
	Register("PUT", "/api/report/source/thumbnail", SaveSourceThumbnail);
	Register("GET", "/api/report/source/thumbnail", ReadSource);
	Register("POST", "/api/summary", Summarize);
	Register("POST", "/api/summary/history", Summarize);
	Register("POST", "/api/trend", AnalyzeTrend);
	Register("POST", "/api/trend/history", AnalyzeTrend);
	Register("GET", "/api/analysis/history", GetAnalysisHistory);
	Register("GET", "/api/analysis/detail", GetAnalysisHistory);
	Register("DELETE", "/api/analysis/history", DeleteAnalysis);
	Register("GET", "/api/import/pending", GetPendingImport);
	Register("DELETE", "/api/import/pending", DiscardPendingImports);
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
	const auto iMember = co_await AuthService::Authenticate(sToken, pIsAdmin);
	const auto sMember = std::to_string(iMember);
	Json::Value stBody;
	if (!stRequest.sBody.empty() && stRequest.sContentType.starts_with("application/json"))
	{
		RequestError::Check(stRequest.GetJson(stBody) == OI_OK && stBody.isObject(), 400, "请求格式错误");
	}
	for (const char* pField : {"memberId", "accountId", "userId"})
	{
		for (const auto& [sName, sValue] : stRequest.mQuery)
		{
			RequestError::Check(sName != pField || sValue == sMember, 403, "账号与登录会话不符");
		}
		if (stBody.isMember(pField))
		{
			const auto& stId = stBody[pField];
			RequestError::Check((stId.isUInt64() && stId.asUInt64() == iMember) || (stId.isString() && stId.asString() == sMember), 403, "账号与登录会话不符");
		}
	}
	co_return iMember;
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

OI::Coro::Task HealthServer::PreviewReport(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const uint64_t iMemberId = co_await Authenticate(stRequest, stResponse);
		OI::RpcData::ReportWrite stReport;
		RequestError::Check(stRequest.GetJson(stReport) == OI_OK, 400, "报告格式错误");
		OI::RpcData::IntakePreview stResult;
		const auto stStatus = co_await ArchiveMgr::Instance().Preview(iMemberId, stReport, stResult);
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
		OI::RpcData::AnalysisRequest stSelection;
		RequestError::Check(stRequest.GetJson(stSelection) == OI_OK, 400, "模型请求格式错误");
		OI::RpcData::SummaryResult stResult;
		const bool bTls = co_await ProviderKey::TrustedTls(stRequest);
		const auto stStatus = co_await ModelService::Summarize(iMemberId, bTls, stRequest.sPath == "/api/summary/history", stSelection, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::MatchPdf(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const auto iMemberId = co_await Authenticate(stRequest, stResponse);
		const auto* pHash = stRequest.mQuery.Get("sha256");
		RequestError::Check(pHash && pHash->size() == 64 && pHash->find_first_not_of("0123456789abcdef") == std::string::npos, 400, "原件摘要无效");
		OI::RpcData::SourceUploadResult stResult;
		const auto iReuseSourceId = stRequest.sMethod == "POST" ? ReadId(stRequest, "来源") : 0;
		const auto stStatus = co_await SourceStore::MatchPdf(iMemberId, *pHash, iReuseSourceId, stResult);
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
		const auto* pPages = stRequest.mQuery.Get("pages");
		const uint32_t iPageCount = pPages ? ReadPageNumber(*pPages) : 0;
		const auto stStatus = co_await SourceStore::Stage(iMemberId, *pName, stRequest.sContentType, stRequest.sBody, iPageCount, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

uint32_t HealthServer::ReadPageNumber(const std::string& sNumber)
{
	uint32_t iPage = 0;
	const auto* pEnd = sNumber.data() + sNumber.size();
	const auto stParse = std::from_chars(sNumber.data(), pEnd, iPage);
	RequestError::Check(stParse.ec == std::errc{} && stParse.ptr == pEnd && iPage > 0, 400, "页码无效");
	return iPage;
}

OI::Coro::Task HealthServer::SaveSourcePage(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const auto iMemberId = co_await Authenticate(stRequest, stResponse);
		const auto* pPage = stRequest.mQuery.Get("page");
		RequestError::Check(pPage, 400, "缺少页码");
		RequestError::Check(stRequest.sContentType == "application/pdf", 415, "分页文件需要 PDF 格式");
		ReportFile::Validate(stRequest.sContentType, stRequest.sBody);
		OI::RpcData::SourcePageResult stResult;
		co_await SourceStore::SavePage(iMemberId, ReadId(stRequest, "来源"), ReadPageNumber(*pPage), stRequest.sBody, stResult);
		Reply(stResponse, ServiceStatus{}, stResult);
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
		ServiceStatus stStatus;
		const auto iSource = ReadId(stRequest, "来源");
		if (const auto* pPage = stRequest.mQuery.Get("page"))
		{
			RequestError::Check(!bThumbnail, 400, "缩略图不接受页码");
			co_await SourceStore::ReadPage(iMemberId, iSource, ReadPageNumber(*pPage), stFile);
		}
		else
		{
			stStatus = co_await SourceStore::Read(iMemberId, iSource, bThumbnail, stFile);
		}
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

namespace
{
// Admission and release run on the business coroutine thread. Streaming imports
// retain their place, including their staged source, until the draft is saved.
class ImportPermit
{
  public:
	ImportPermit(uint64_t iMemberId, uint64_t iSourceId, OI::Http::Response& stResponse)
	    : m_stSource(iMemberId, iSourceId)
	{
		if (iSourceId)
		{
			RequestError::Check(!m_stSources.contains(m_stSource), 409, "该原件正在识别");
		}
		if (m_iActive >= ModelService::MaxConcurrentImports)
		{
			stResponse.vHeaders.emplace_back("Retry-After", "2");
			stResponse.vHeaders.emplace_back("X-HealthyKeep-Import-Busy", "1");
			throw RequestError(503, "识别并发已满，请稍后重试");
		}
		if (iSourceId)
		{
			m_stSources.insert(m_stSource);
		}
		++m_iActive;
	}
	ImportPermit(const ImportPermit&) = delete;
	ImportPermit& operator=(const ImportPermit&) = delete;
	~ImportPermit()
	{
		if (m_stSource.second)
		{
			m_stSources.erase(m_stSource);
		}
		--m_iActive;
	}

  private:
	std::pair<uint64_t, uint64_t> m_stSource;
	inline static uint32_t m_iActive = 0;
	inline static std::set<std::pair<uint64_t, uint64_t>> m_stSources;
};

template<class Result, class Work>
void StartProgressResponse(OI::Http::Response& stResponse, Work fnWork, bool bContinueOnDisconnect = false)
{
	auto pStream = std::make_shared<RecognitionProgress>(bContinueOnDisconnect);
	auto fnRun = [pStream, fnWork = std::move(fnWork)]() -> OI::Coro::Task
	{
		try
		{
			Result stResult;
			const auto stOutcome = co_await fnWork(stResult, pStream);
			if (stOutcome.iCode)
			{
				pStream->Fail(stOutcome.iCode, stOutcome.sErrMsg);
				co_return;
			}
			Json::Value stJson;
			stResult.ToJson(stJson);
			pStream->Complete(stJson);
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
	OI::Coro::StartTask(std::move(fnRun));
	stResponse.iStatus = 200;
	stResponse.sContentType = "text/event-stream";
	stResponse.vHeaders.emplace_back("X-Accel-Buffering", "no");
	stResponse.pBodySource = std::move(pStream);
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
		const bool bTls = co_await ProviderKey::TrustedTls(stRequest);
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
		const uint64_t iDraftSource = stRequest.mQuery.Get("id") ? ReadId(stRequest, "报告原件") : 0;
		auto pPermit = std::make_shared<ImportPermit>(iMemberId, iDraftSource, stResponse);
		SourceFile stOriginal;
		if (iDraftSource)
		{
			RequestError::Check(stSelection.bConsent, 400, "请确认发送识别请求");
			co_await SourceStore::ReadForImport(iMemberId, iDraftSource, !sMime.empty() && stRequest.sBody.empty(), stOriginal);
			const bool bImageCopy = !stRequest.sBody.empty() && stOriginal.sMimeType.starts_with("image/") && sMime.starts_with("image/");
			RequestError::Check(sMime.empty() || sMime == stOriginal.sMimeType || bImageCopy, 415, "识别副本与原件类型不匹配");
		}
		const auto* pAccept = stRequest.GetHeader("Accept");
		if (pAccept && *pAccept == "text/event-stream")
		{
			std::string sFile = std::move(stOriginal.sBytes);
			if (!sMime.empty() && sFile.empty())
			{
				sFile = stRequest.sBody;
			}
			auto fnImport = [pPermit = std::move(pPermit), iMemberId, iDraftSource, bTls, stSelection = std::move(stSelection), sMime, sFile = std::move(sFile)](OI::RpcData::ImportResult& stDraft, const std::shared_ptr<RecognitionProgress>& pStream) -> OI::Coro::TaskResult<ServiceStatus>
			{
				(void)pPermit;
				ServiceStatus stOutcome;
				if (sMime.empty())
				{
					stOutcome = co_await ModelService::ImportDraft(iMemberId, bTls, stSelection, stDraft, pStream);
				}
				else
				{
					stOutcome = co_await ModelService::ImportDocument(iMemberId, bTls, stSelection, sMime, sFile, stDraft, pStream);
				}
				if (!stOutcome.iCode && iDraftSource)
				{
					co_await ArchiveMgr::Instance().SavePendingImport(iMemberId, iDraftSource, stDraft);
				}
				co_return stOutcome;
			};
			StartProgressResponse<OI::RpcData::ImportResult>(stResponse, std::move(fnImport), iDraftSource != 0);
			co_return;
		}
		if (sMime.empty())
		{
			stStatus = co_await ModelService::ImportDraft(iMemberId, bTls, stSelection, stResult);
		}
		else
		{
			const auto& sFile = stOriginal.sBytes.empty() ? stRequest.sBody : stOriginal.sBytes;
			stStatus = co_await ModelService::ImportDocument(iMemberId, bTls, stSelection, sMime, sFile, stResult);
		}
		if (!stStatus.iCode && iDraftSource)
		{
			co_await ArchiveMgr::Instance().SavePendingImport(iMemberId, iDraftSource, stResult);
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
		Json::Value stFields;
		RequestError::Check(stRequest.GetJson(stFields) == OI_OK && stFields.isObject() &&
		                        (!stFields.isMember("isPrivate") || stFields["isPrivate"].isBool()) && stWrite.FromJson(stFields),
		    400, "标准项目格式错误");
		OI::RpcData::StandardCatalogResult stResult;
		const auto stStatus = co_await IndicatorCatalog::Instance().SaveStandard(iActorId, stWrite, stFields.isMember("isPrivate"), stResult);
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
		const bool bTls = co_await ProviderKey::TrustedTls(stRequest);
		const auto stStatus = co_await ModelService::SuggestStandard(iActorId, bTls, stInput, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::GetPendingImport(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const auto iMember = co_await Authenticate(stRequest, stResponse);
		auto& stArchive = ArchiveMgr::Instance();
		if (stRequest.mQuery.Get("id"))
		{
			OI::RpcData::ImportResult stResult;
			const auto stStatus = co_await stArchive.ReadPendingImport(iMember, ReadId(stRequest, "草稿"), stResult);
			Reply(stResponse, stStatus, stResult);
		}
		else
		{
			OI::RpcData::PendingImportList stResult;
			const auto stStatus = co_await stArchive.PendingImports(iMember, stResult);
			Reply(stResponse, stStatus, stResult);
		}
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::DiscardPendingImports(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const auto iMemberId = co_await Authenticate(stRequest, stResponse);
		OI::RpcData::PendingImportDiscard stInput;
		RequestError::Check(stRequest.GetJson(stInput) == OI_OK, 400, "草稿删除请求格式错误");
		OI::RpcData::SourceDeleteResult stResult;
		const auto stStatus = co_await ArchiveMgr::Instance().DiscardPendingImports(iMemberId, stInput, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::GetAnalysisHistory(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const auto iMember = co_await Authenticate(stRequest, stResponse);
		auto& stArchive = ArchiveMgr::Instance();
		if (stRequest.sPath == "/api/analysis/detail")
		{
			OI::RpcData::SummaryResult stResult;
			const auto stStatus = co_await stArchive.ReadAnalysis(iMember, ReadId(stRequest, "分析记录"), stResult);
			Reply(stResponse, stStatus, stResult);
		}
		else
		{
			const auto iBefore = stRequest.mQuery.Get("id") ? ReadId(stRequest, "分页") : 0;
			OI::RpcData::AnalysisList stResult;
			const auto stStatus = co_await stArchive.ListAnalyses(iMember, iBefore, stResult);
			Reply(stResponse, stStatus, stResult);
		}
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}

OI::Coro::Task HealthServer::DeleteAnalysis(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const auto iMemberId = co_await Authenticate(stRequest, stResponse);
		const auto iHistoryId = ReadId(stRequest, "分析记录");
		OI::RpcData::DeleteAnalysisResult stResult;
		const auto stStatus = co_await ArchiveMgr::Instance().DeleteAnalysis(iMemberId, iHistoryId, stResult);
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
		const bool bHistoryOnly = stRequest.sPath == "/api/trend/history";
		const auto* pAccept = stRequest.GetHeader("Accept");
		if (!bHistoryOnly && pAccept && *pAccept == "text/event-stream")
		{
			const bool bTls = co_await ProviderKey::TrustedTls(stRequest);
			auto fnAnalyze = [iMemberId, bTls, stSelection = std::move(stSelection)](OI::RpcData::SummaryResult& stResult, const std::shared_ptr<RecognitionProgress>& pStream)
			{
				return ModelService::AnalyzeTrend(iMemberId, bTls, false, stSelection, stResult, pStream);
			};
			StartProgressResponse<OI::RpcData::SummaryResult>(stResponse, std::move(fnAnalyze), true);
			co_return;
		}
		OI::RpcData::SummaryResult stResult;
		const bool bTls = co_await ProviderKey::TrustedTls(stRequest);
		const auto stStatus = co_await ModelService::AnalyzeTrend(iMemberId, bTls, bHistoryOnly, stSelection, stResult);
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
	try
	{
		co_await Authenticate(stRequest, stResponse);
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
	try
	{
		co_await Authenticate(stRequest, stResponse);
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

OI::Coro::Task HealthServer::ManageModelRoutes(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		const auto iMember = co_await Authenticate(stRequest, stResponse);
		co_await AuthService::RequireAdmin(iMember);
		if (stRequest.sMethod == "GET")
		{
			OI::RpcData::ManagedModelRoutes stResult;
			const auto stStatus = co_await ModelRoutes::List(stResult);
			Reply(stResponse, stStatus, stResult);
		}
		else
		{
			OI::RpcData::ManagedModelRoute stInput, stResult;
			RequestError::Check(stRequest.GetJson(stInput) == OI_OK, 400, "请求格式错误");
			const auto* pId = stRequest.mQuery.Get("id");
			RequestError::Check(stRequest.sMethod == "POST" || (pId && !pId->empty()), 400, "缺少模型线路编号");
			const auto stStatus = co_await ModelRoutes::Save(stRequest.sMethod == "POST", pId ? *pId : "", stInput, stResult);
			Reply(stResponse, stStatus, stResult);
		}
	}
	catch (const std::exception& stError) { ReplyError(stResponse, ServiceStatus::FromException(stError)); }
}

OI::Coro::Task HealthServer::ManageProviderKey(const OI::Http::Request& stRequest, OI::Http::Response& stResponse)
{
	try
	{
		RequestError::Check(co_await ProviderKey::TrustedTls(stRequest), 403, "请通过 HTTPS 管理模型密钥");
		const auto iMember = co_await Authenticate(stRequest, stResponse);
		const bool bGateway = stRequest.sPath == "/api/admin/model-key";
		if (bGateway)
		{
			co_await AuthService::RequireAdmin(iMember);
		}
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
		const auto stStatus = co_await ProviderKey::Manage(iMember, bGateway, *pProvider, stRequest.sMethod, stInput, stResult);
		Reply(stResponse, stStatus, stResult);
	}
	catch (const std::exception& stError)
	{
		ReplyError(stResponse, ServiceStatus::FromException(stError));
	}
}
