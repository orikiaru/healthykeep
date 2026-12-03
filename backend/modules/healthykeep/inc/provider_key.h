#pragma once
#include "app.h"
#include "oi_http.h"
#include "oi_coro.h"
#include "oi_rpcdata_providerkeyinput.h"
#include "oi_rpcdata_providerkeystatus.h"

struct ModelRoute
{
	std::string sProvider;
	std::string sModel;
	std::string sApiKey;
	std::string sUrl;
	bool bImages = false;
	bool bPdf = false;
	bool bPersonal = false;
	~ModelRoute();
};

class ProviderKey
{
  public:
	static std::string Redact(std::string sText, const std::string& sKey);
	static OI::Coro::TaskResult<bool> TrustedTls(const OI::Http::Request& stRequest);
	static OI::Coro::TaskResult<ModelRoute> Resolve(uint64_t iMember, const std::string& sProvider, bool bTls, bool bMetadataOnly = false);
	static OI::Coro::TaskResult<ServiceStatus> Manage(uint64_t iMember, bool bGateway, const std::string& sProvider, const std::string& sMethod, const OI::RpcData::ProviderKeyInput& stInput, OI::RpcData::ProviderKeyStatus& stResult);

  private:
	template <typename KeyRow>
	static OI::Coro::TaskResult<bool> ReadOrRevoke(KeyRow& stIdentity, bool bRevoke);
};

class ModelResponseError : public RequestError
{
  public:
	ModelResponseError(const OI::Http::Response& stResponse, const std::string& sKey);
	std::string sBody;
	std::string sContentType;
};
