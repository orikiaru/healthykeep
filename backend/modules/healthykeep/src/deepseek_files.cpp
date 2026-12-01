#include "auth.h"
#include "model_service.h"
#include "oi_http_json.h"
#include <curl/curl.h>
#include <cstdio>
#include <memory>

OI::Coro::TaskResult<std::string> ModelService::UploadDeepSeekPdf(const std::string& sUrl, const std::string& sKey, const std::string& sFile)
{
	OI::Http::Request stRequest;
	stRequest.sMethod = "POST";
	stRequest.vHeaders.emplace_back("Authorization", "Bearer " + sKey);
	// Encode the framing separately so an 8 MiB PDF plus MIME headers still fits.
	std::string sBoundary;
	do
	{
		sBoundary = "HealthyKeep-" + AuthService::RandomHex(16);
	} while (sFile.find(sBoundary) != std::string::npos);
	stRequest.sContentType = "multipart/form-data; boundary=" + sBoundary;
	auto fnField = [&stRequest, &sBoundary](const char* pName, const char* pValue)
	{
		stRequest.sBody += "--" + sBoundary + "\r\nContent-Disposition: form-data; name=\"" + pName + "\"\r\n\r\n" + pValue + "\r\n";
	};
	fnField("purpose", "rich_layout_recognition");
	fnField("expires_after[anchor]", "created_at");
	fnField("expires_after[seconds]", "3600");
	stRequest.sBody += "--" + sBoundary + "\r\nContent-Disposition: form-data; name=\"file\"; filename=\"report.pdf\"\r\nContent-Type: application/pdf\r\n\r\n";
	stRequest.sBody += sFile;
	stRequest.sBody += "\r\n--" + sBoundary + "--\r\n";
	OI::Http::ClientOptions stOptions;
	stOptions.sCaFile = ServiceSettings::Environment("HEALTHYKEEP_PERSONAL_CA");
	stOptions.iTimeoutMilliseconds = 250000;
	const auto stResponse = co_await OI::Http::Client::SendUrl(sUrl, stRequest, stOptions);
	RequestError::Check(stResponse.iCode != OI_ERR_TIMEOUT, 504, "DeepSeek PDF 上传或解析超时");
	RequestError::Check(stResponse.iCode == OI_OK, 502, "DeepSeek PDF 上传连接失败");
	if (stResponse.iStatus < 200 || stResponse.iStatus >= 300)
	{
		throw ModelResponseError(stResponse, sKey);
	}
	Json::Value stFile;
	RequestError::Check(stResponse.GetJson(stFile) == OI_OK && stFile["id"].isString(), 502, "DeepSeek 未返回 PDF 文件编号");
	const auto sId = stFile["id"].asString();
	RequestError::Check(!sId.empty() && sId.size() <= 256 && sId.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_") == std::string::npos, 502, "DeepSeek PDF 文件编号无效");
	co_return sId;
}

// The framework HTTP client supports GET and POST. Drive libcurl DELETE on the same event loop.
OI::Coro::Task ModelService::DeleteDeepSeekPdf(std::string sUrl, const std::string& sKey)
{
	std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> pCall(curl_easy_init(), curl_easy_cleanup);
	std::unique_ptr<CURLM, decltype(&curl_multi_cleanup)> pMulti(curl_multi_init(), curl_multi_cleanup);
	const auto sAuth = "Authorization: Bearer " + sKey;
	std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> pHeaders(curl_slist_append(nullptr, sAuth.c_str()), curl_slist_free_all);
	if (!pCall || !pMulti || !pHeaders)
	{
		std::fputs("DeepSeek PDF cleanup unavailable; file expiry requested\n", stderr);
		co_return;
	}
	const auto sCa = ServiceSettings::Environment("HEALTHYKEEP_PERSONAL_CA");
	auto fnDiscard = [](char*, size_t iSize, size_t iCount, void*) -> size_t
	{
		return iSize * iCount;
	};
	curl_easy_setopt(pCall.get(), CURLOPT_URL, sUrl.c_str());
	curl_easy_setopt(pCall.get(), CURLOPT_CUSTOMREQUEST, "DELETE");
	curl_easy_setopt(pCall.get(), CURLOPT_HTTPHEADER, pHeaders.get());
	curl_easy_setopt(pCall.get(), CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(pCall.get(), CURLOPT_TIMEOUT_MS, 5000L);
	curl_easy_setopt(pCall.get(), CURLOPT_WRITEFUNCTION, +fnDiscard);
	if (!sCa.empty())
	{
		curl_easy_setopt(pCall.get(), CURLOPT_CAINFO, sCa.c_str());
	}
	long iStatus = 0;
	if (curl_multi_add_handle(pMulti.get(), pCall.get()) == CURLM_OK)
	{
		int iRunning = 0;
		while (curl_multi_perform(pMulti.get(), &iRunning) == CURLM_OK && iRunning > 0)
		{
			co_await OI::Coro::yield(25);
		}
		curl_easy_getinfo(pCall.get(), CURLINFO_RESPONSE_CODE, &iStatus);
		curl_multi_remove_handle(pMulti.get(), pCall.get());
	}
	if ((iStatus < 200 || iStatus >= 300) && iStatus != 404)
	{
		std::fprintf(stderr, "DeepSeek PDF cleanup HTTP %ld; file expiry requested\n", iStatus);
	}
}
