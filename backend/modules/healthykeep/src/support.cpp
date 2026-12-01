#include "app.h"
#include "provider_key.h"
#include "oi_timer_helper.h"
#include <openssl/evp.h>
#include <cstdlib>

ServiceStatus ServiceStatus::FromException(const std::exception& stError)
{
	if (const auto* pUpstream = dynamic_cast<const ModelResponseError*>(&stError))
	{
		return {pUpstream->iStatus, pUpstream->sBody, pUpstream->sContentType};
	}
	if (const auto* pError = dynamic_cast<const RequestError*>(&stError))
	{
		return {pError->iStatus, pError->what()};
	}
	return {500, "服务暂时无法完成请求"};
}

RequestError::RequestError(int32_t iStatusLocal, const std::string& sMessage)
    : std::runtime_error(sMessage), iStatus(iStatusLocal)
{
}

void RequestError::Check(bool bSuccess, int32_t iStatus, const std::string& sMessage)
{
	if (!bSuccess)
	{
		throw RequestError(iStatus, sMessage);
	}
}

std::string ServiceSettings::Environment(const char* pName, const std::string& sDefault)
{
	const char* pValue = std::getenv(pName);
	if (!pValue || !*pValue)
	{
		return sDefault;
	}
	return pValue;
}

void ReportFile::Validate(const std::string& sMimeType, const std::string& sBytes)
{
	RequestError::Check(!sBytes.empty(), 400, "文件为空");
	RequestError::Check(sBytes.size() <= 8 * 1024 * 1024, 413, "文件超过 8 MiB");
	const bool bSupported = sMimeType == "application/pdf" || sMimeType == "image/jpeg" || sMimeType == "image/png" || sMimeType == "image/webp";
	RequestError::Check(bSupported, 415, "请选择 PDF、JPEG、PNG 或 WebP 文件");
	const bool bMatches = (sMimeType == "application/pdf" && sBytes.starts_with("%PDF-")) ||
	                      (sMimeType == "image/jpeg" && sBytes.starts_with("\xff\xd8\xff")) ||
	                      (sMimeType == "image/png" && sBytes.starts_with("\x89PNG\r\n\x1a\n")) ||
	                      (sMimeType == "image/webp" && sBytes.size() >= 12 && sBytes.starts_with("RIFF") && sBytes.compare(8, 4, "WEBP") == 0);
	RequestError::Check(bMatches, 400, "文件内容与类型不符");
}

std::string ReportText::Trim(std::string sText)
{
	const auto iStart = sText.find_first_not_of(" \r\n\t");
	if (iStart == std::string::npos)
	{
		return {};
	}
	const auto iEnd = sText.find_last_not_of(" \r\n\t");
	return sText.substr(iStart, iEnd - iStart + 1);
}

std::string MemberCredential::Digest(const std::string& sInput)
{
	unsigned char vDigest[EVP_MAX_MD_SIZE];
	unsigned int iDigestSize = 0;
	const int iStatus = EVP_Digest(sInput.data(), sInput.size(), vDigest, &iDigestSize, EVP_sha256(), nullptr);
	RequestError::Check(iStatus == 1, 500, "摘要计算失败");
	constexpr char vHexDigits[] = "0123456789abcdef";
	std::string sHex;
	sHex.reserve(iDigestSize * 2);
	for (unsigned int iIndex = 0; iIndex < iDigestSize; ++iIndex)
	{
		const auto iByte = vDigest[iIndex];
		sHex.push_back(vHexDigits[iByte >> 4]);
		sHex.push_back(vHexDigits[iByte & 15]);
	}
	return sHex;
}

std::string ReportDate::Today()
{
	// 报告日期上限和模型每日额度都按北京时间零点切换。
	constexpr int64_t iChinaOffsetSeconds = 8 * 60 * 60;
	const auto sDay = OI::Timer::FormatUnixSeconds(OI::Timer::Shift(OI::Timer::GetTime(), iChinaOffsetSeconds), "%F");
	RequestError::Check(sDay.has_value(), 500, "无法读取当前日期");
	return *sDay;
}

bool ReportDate::Valid(const std::string& sDay)
{
	if (sDay.size() != 10)
	{
		return false;
	}
	const auto iDay = OI::Timer::ParseUnixSeconds(sDay, "%F");
	return iDay && OI::Timer::FormatUnixSeconds(*iDay, "%F") == sDay && sDay <= Today();
}
