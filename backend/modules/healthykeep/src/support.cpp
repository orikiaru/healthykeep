#include "app.h"
#include "oi_timer_helper.h"
#include <openssl/evp.h>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <regex>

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
	const auto stLocalTime = OI::Timer::GetLocalTime();
	char vDate[16]{};
	std::strftime(vDate, sizeof(vDate), "%Y-%m-%d", &stLocalTime);
	return vDate;
}

bool ReportDate::Valid(const std::string& sDay)
{
	static const std::regex stDatePattern("[0-9]{4}-[0-9]{2}-[0-9]{2}");
	if (!std::regex_match(sDay, stDatePattern) || sDay > Today())
	{
		return false;
	}
	const int iYear = std::stoi(sDay.substr(0, 4));
	const unsigned iMonth = std::stoul(sDay.substr(5, 2));
	const unsigned iDay = std::stoul(sDay.substr(8, 2));
	const auto stDate = std::chrono::year(iYear) / std::chrono::month(iMonth) / std::chrono::day(iDay);
	return iYear > 0 && stDate.ok();
}
