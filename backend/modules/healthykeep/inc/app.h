#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>

struct ServiceStatus
{
	int32_t iCode = 0;
	std::string sErrMsg;
	std::string sUpstreamType{};
	static ServiceStatus FromException(const std::exception& stError);
};

class RequestError : public std::runtime_error
{
  public:
	RequestError(int32_t iStatusLocal, const std::string& sMessage);
	static void Check(bool bSuccess, int32_t iStatus, const std::string& sMessage);
	const int32_t iStatus;
};

class ReportText
{
  public:
	static std::string Trim(std::string sText);
};

class ReportFile
{
  public:
	static void Validate(const std::string& sMimeType, const std::string& sBytes);
};

class ServiceSettings
{
  public:
	static std::string Environment(const char* pName, const std::string& sDefault = {});
};

class MemberCredential
{
  public:
	static std::string Digest(const std::string& sInput);
};

class ReportDate
{
  public:
	static std::string Today();
	static bool Valid(const std::string& sDay);
};
