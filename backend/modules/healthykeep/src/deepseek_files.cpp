#include "auth.h"
#include "model_service.h"
#include "oi_http_json.h"
#include <cstdio>

OI::Coro::TaskResult<std::string> ModelService::UploadDeepSeekPdf(const std::string& sUrl, const std::string& sKey, const std::string& sFile)
{
	RequestError::Check(sUrl.starts_with("https://") && !sKey.empty(), 503, "文件线路需要 HTTPS 和有效密钥");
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
	RequestError::Check(!sId.empty() && sId.size() <= 256 && sId.find(sKey) == std::string::npos && sId.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_") == std::string::npos, 502, "DeepSeek PDF 文件编号无效");
	co_return sId;
}

OI::Coro::Task ModelService::DeleteDeepSeekPdf(std::string sUrl, const std::string& sKey)
{
	RequestError::Check(sUrl.starts_with("https://") && !sKey.empty(), 503, "文件线路需要 HTTPS 和有效密钥");
	OI::Http::Request stRequest;
	stRequest.sMethod = "DELETE";
	stRequest.vHeaders.emplace_back("Authorization", "Bearer " + sKey);
	OI::Http::ClientOptions stOptions;
	stOptions.sCaFile = ServiceSettings::Environment("HEALTHYKEEP_PERSONAL_CA");
	const auto stResponse = co_await OI::Http::Client::SendUrl(sUrl, stRequest, stOptions);
	if (stResponse.iCode != OI_OK || ((stResponse.iStatus < 200 || stResponse.iStatus >= 300) && stResponse.iStatus != 404))
	{
		std::fprintf(stderr, "DeepSeek PDF cleanup transport %d HTTP %d; file expiry requested\n", stResponse.iCode, stResponse.iStatus);
	}
}
