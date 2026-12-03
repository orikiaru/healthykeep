#include "provider_key.h"
#include "model_routes.h"
#include "archive_mgr.h"
#include "model_service.h"
#include "oi_rpcdata_accountrow.h"
#include "oi_rpcdata_gatewaykeyrow.h"
#include "oi_rpcdata_memberrow.h"
#include "oi_rpcdata_providerkeyrow.h"
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>

namespace
{
using Key = std::array<unsigned char, 32>;
using Row = OI::RpcData::ProviderKeyRow;

template <typename Buffer> class ClearOnExit
{
public:
	explicit ClearOnExit(Buffer& stBuffer) : mBuffer(stBuffer)
	{
	}
	~ClearOnExit()
	{
		OPENSSL_cleanse(mBuffer.data(), mBuffer.size());
	}
	ClearOnExit(const ClearOnExit&) = delete;
	ClearOnExit& operator=(const ClearOnExit&) = delete;

private:
	Buffer& mBuffer;
};

uint32_t CurrentVersion()
{
	const auto sVersion = ServiceSettings::Environment("HEALTHYKEEP_KEY_VERSION", "1");
	uint32_t iVersion = 0;
	const auto stParse = std::from_chars(sVersion.data(), sVersion.data() + sVersion.size(), iVersion);
	RequestError::Check(stParse.ec == std::errc{} && stParse.ptr == sVersion.data() + sVersion.size() && iVersion > 0, 503, "成员密钥版本配置错误");
	return iVersion;
}

OI::Coro::TaskResult<Key> DeriveKey(uint32_t iVersion, const std::string& sIdentity)
{
	auto sMaster = co_await ArchiveMgr::Instance().LoadProcessSecret("key-master", iVersion);
	ClearOnExit stClearMaster(sMaster);
	RequestError::Check(sMaster.size() == 64 && sMaster.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos, 503, "模型密钥服务尚未配置");
	std::transform(sMaster.begin(), sMaster.end(), sMaster.begin(), [](char cValue)
	{
		return static_cast<char>(std::tolower(static_cast<unsigned char>(cValue)));
	});
	Key vKey{};
	unsigned int iLength = 0;
	const bool bOk = HMAC(EVP_sha256(), sMaster.data(), sMaster.size(), reinterpret_cast<const unsigned char*>(sIdentity.data()), sIdentity.size(), vKey.data(), &iLength) && iLength == vKey.size();
	RequestError::Check(bOk, 503, "模型密钥生成失败");
	co_return vKey;
}

OI::Coro::TaskResult<Key> MemberKey(uint64_t iMember, uint32_t iVersion, std::string sDomain = "HealthyKeep/member/")
{
	OI::RpcData::MemberRow stMember;
	stMember.iId = iMember;
	RequestError::Check(co_await ArchiveMgr::Instance().Select(stMember, &OI::RpcData::MemberRow::sDigest), 403, "成员不存在");
	RequestError::Check(stMember.sDigest.size() == 64, 503, "成员密钥绑定数据错误");
	co_return co_await DeriveKey(iVersion, sDomain + std::to_string(iMember) + "/" + stMember.sDigest);
}

std::string Hex(std::string_view sValue)
{
	constexpr char vDigits[] = "0123456789abcdef";
	std::string sOutput;
	for (unsigned char iByte : sValue)
	{
		sOutput += vDigits[iByte >> 4];
		sOutput += vDigits[iByte & 15];
	}
	return sOutput;
}

std::string Unhex(const std::string& sValue)
{
	RequestError::Check(sValue.size() > 56 && sValue.size() <= 4152 && sValue.size() % 2 == 0, 400, "密文长度错误");
	std::string sOutput;
	for (size_t i = 0; i < sValue.size(); i += 2)
	{
		unsigned int iByte = 0;
		const auto* pStart = sValue.data() + i;
		auto stParse = std::from_chars(pStart, pStart + 2, iByte, 16);
		RequestError::Check(stParse.ec == std::errc{} && stParse.ptr == pStart + 2, 400, "密文编码错误");
		sOutput += static_cast<char>(iByte);
	}
	return sOutput;
}

std::string Crypt(const Key& vKey, const std::string& sProvider, const std::string& sInput, bool bSeal)
{
	constexpr size_t iIvSize = 12, iTagSize = 16;
	RequestError::Check(bSeal || sInput.size() > iIvSize + iTagSize, 503, "个人凭据数据不完整");
	std::string sEnvelope = bSeal ? std::string(iIvSize + iTagSize, '\0') : sInput.substr(0, iIvSize + iTagSize);
	auto* pIv = reinterpret_cast<unsigned char*>(sEnvelope.data());
	if (bSeal)
	{
		RequestError::Check(RAND_bytes(pIv, iIvSize) == 1, 503, "密钥服务暂不可用");
	}
	const auto sData = std::string_view(sInput).substr(bSeal ? 0 : iIvSize + iTagSize);
	std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> pContext(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
	std::string sOutput(sData.size() + EVP_MAX_BLOCK_LENGTH, '\0');
	auto* pOutput = reinterpret_cast<unsigned char*>(sOutput.data());
	int iWritten = 0, iFinal = 0;
	RequestError::Check(pContext && EVP_CipherInit_ex(pContext.get(), EVP_aes_256_gcm(), nullptr, vKey.data(), pIv, bSeal) == 1 &&
	                        EVP_CipherUpdate(pContext.get(), nullptr, &iWritten, reinterpret_cast<const unsigned char*>(sProvider.data()), sProvider.size()) == 1 &&
	                        EVP_CipherUpdate(pContext.get(), pOutput, &iWritten, reinterpret_cast<const unsigned char*>(sData.data()), sData.size()) == 1,
	    503, "个人凭据加解密失败");
	if (!bSeal)
	{
		RequestError::Check(EVP_CIPHER_CTX_ctrl(pContext.get(), EVP_CTRL_GCM_SET_TAG, iTagSize, pIv + iIvSize) == 1, 503, "个人凭据校验失败");
	}
	RequestError::Check(EVP_CipherFinal_ex(pContext.get(), pOutput + iWritten, &iFinal) == 1, 503, "个人凭据校验失败");
	sOutput.resize(iWritten + iFinal);
	if (bSeal)
	{
		RequestError::Check(EVP_CIPHER_CTX_ctrl(pContext.get(), EVP_CTRL_GCM_GET_TAG, iTagSize, pIv + iIvSize) == 1, 503, "个人凭据加密失败");
		return sEnvelope + sOutput;
	}
	return sOutput;
}
}

ModelRoute::~ModelRoute()
{
	OPENSSL_cleanse(sApiKey.data(), sApiKey.size());
}

OI::Coro::TaskResult<bool> ProviderKey::TrustedTls(const OI::Http::Request& stRequest)
{
	auto sProof = co_await ArchiveMgr::Instance().LoadProcessSecret("tls-proxy", 0);
	ClearOnExit stClear(sProof);
	const auto* pProof = stRequest.GetHeader("X-HealthyKeep-Tls");
	co_return sProof.size() >= 32 && pProof && pProof->size() == sProof.size() && CRYPTO_memcmp(pProof->data(), sProof.data(), sProof.size()) == 0;
}

OI::Coro::TaskResult<ModelRoute> ProviderKey::Resolve(uint64_t iMember, const std::string& sProvider, bool bTls, bool bMetadataOnly)
{
	Row stRow;
	stRow.iMember = iMember;
	stRow.sProvider = sProvider;
	co_await ModelRoutes::EnsureLoaded();
	OI::RpcData::ManagedModelRoute stDefinition;
	RequestError::Check(ModelRoutes::Find(sProvider, stDefinition) && stDefinition.bEnabled, 400, "模型线路未开放");
	ModelRoute stRoute;
	stRoute.sProvider = sProvider;
	stRoute.sModel = stDefinition.sPlatformModel;
	auto& stArchive = ArchiveMgr::Instance();
	if (bMetadataOnly)
	{
		stRoute.bPersonal = co_await stArchive.Select(stRow, &Row::iKeyVersion);
	}
	else
	{
		stRoute.bPersonal = co_await stArchive.Select(stRow, &Row::sSealed, &Row::iKeyVersion);
	}
	if (stRoute.bPersonal)
	{
		stRoute.sModel = stDefinition.sPersonalModel;
		stRoute.sUrl = stDefinition.sPersonalUrl;
		stRoute.bImages = stDefinition.sSource == "dynamic" ? stDefinition.bImages : ModelService::SupportsDocuments(sProvider, true);
		stRoute.bPdf = stDefinition.sSource == "dynamic" ? stDefinition.bPdf : ModelService::SupportsDocuments(sProvider, true);
		if (!bMetadataOnly)
		{
			RequestError::Check(bTls, 403, "请使用 HTTPS 入口调用个人模型");
			auto vKey = co_await MemberKey(iMember, stRow.iKeyVersion);
			ClearOnExit stClearKey(vKey);
			stRoute.sApiKey = Crypt(vKey, stDefinition.sSource == "dynamic" ? sProvider + "|" + stRoute.sUrl : sProvider, stRow.sSealed, false);
			RequestError::Check(!stRoute.sApiKey.empty(), 503, "个人密钥无效，请重新配置");
		}
	}
	else if (!bMetadataOnly)
	{
		stRoute.sUrl = stDefinition.sPlatformUrl;
		stRoute.bImages = stDefinition.sSource == "dynamic" ? stDefinition.bImages : ModelService::SupportsDocuments(sProvider, false);
		stRoute.bPdf = stDefinition.sSource == "dynamic" ? stDefinition.bPdf : ModelService::SupportsDocuments(sProvider, false);
		OI::RpcData::AccountRow stAccount;
		stAccount.iMemberId = iMember;
		const bool bFound = co_await stArchive.Select(stAccount, &OI::RpcData::AccountRow::sStatus);
		RequestError::Check(bFound && stAccount.sStatus == "approved", 403, "公共模型额度未开通，请配置该线路的个人密钥");
		RequestError::Check(!stRoute.sModel.empty(), 400, "模型未开放，请先配置个人密钥");
		OI::RpcData::GatewayKeyRow stGateway;
		stGateway.sProvider = sProvider;
		RequestError::Check(co_await stArchive.Select(stGateway, &OI::RpcData::GatewayKeyRow::sSealed, &OI::RpcData::GatewayKeyRow::iKeyVersion), 503, "管理员尚未配置该线路的公共密钥");
		auto vKey = co_await DeriveKey(stGateway.iKeyVersion, "HealthyKeep/gateway/" + sProvider);
		ClearOnExit stClearKey(vKey);
		stRoute.sApiKey = Crypt(vKey, stDefinition.sSource == "dynamic" ? "gateway:" + sProvider + "|" + stRoute.sUrl : "gateway:" + sProvider, stGateway.sSealed, false);
	}
	if (stRoute.sUrl.empty()) stRoute.sUrl = stRoute.bPersonal ? stDefinition.sPersonalUrl : stDefinition.sPlatformUrl;
	RequestError::Check(!stRoute.sModel.empty(), 400, "模型未开放，请先配置个人密钥");
	co_return stRoute;
}

template <typename KeyRow>
OI::Coro::TaskResult<bool> ProviderKey::ReadOrRevoke(KeyRow& stIdentity, bool bRevoke)
{
	auto& stArchive = ArchiveMgr::Instance();
	if (bRevoke)
	{
		co_await stArchive.Delete(stIdentity);
		co_return false;
	}
	co_return co_await stArchive.Select(stIdentity, &KeyRow::iKeyVersion);
}

OI::Coro::TaskResult<ServiceStatus> ProviderKey::Manage(uint64_t iMember, bool bGateway, const std::string& sProvider, const std::string& sMethod, const OI::RpcData::ProviderKeyInput& stInput, OI::RpcData::ProviderKeyStatus& stResult)
{
	try
	{
		co_await ModelRoutes::EnsureLoaded();
		const auto vProviders = ModelService::KeyProviders();
		RequestError::Check(std::find(vProviders.begin(), vProviders.end(), sProvider) != vProviders.end(), 400, "模型线路未开放");
		OI::RpcData::ManagedModelRoute stDefinition;
		RequestError::Check(ModelRoutes::Find(sProvider, stDefinition) && (stDefinition.bEnabled || sMethod == "GET" || sMethod == "DELETE"), 400, "模型线路未开放");
		const std::string sEndpoint = bGateway ? stDefinition.sPlatformUrl : stDefinition.sPersonalUrl;
		const std::string sContext = bGateway ? "gateway:" + sProvider : sProvider;
		const std::string sStorageContext = stDefinition.sSource == "dynamic" ? sContext + "|" + sEndpoint : sContext;
		const std::string sUploadDomain = (bGateway ? "HealthyKeep/gateway-upload/" : "HealthyKeep/upload/") + (stDefinition.sSource == "dynamic" ? MemberCredential::Digest(sEndpoint) : "");
		stResult.sProvider = sProvider;
		if (sMethod == "POST")
		{
			stResult.iVersion = CurrentVersion();
			auto vKey = co_await MemberKey(iMember, stResult.iVersion, sUploadDomain);
			ClearOnExit stClearKey(vKey);
			stResult.sUploadKey = Hex(std::string_view(reinterpret_cast<const char*>(vKey.data()), vKey.size()));
		}
		else if (sMethod == "GET" || sMethod == "DELETE")
		{
			const bool bRevoke = sMethod == "DELETE";
			if (bGateway)
			{
				OI::RpcData::GatewayKeyRow stGateway;
				stGateway.sProvider = sProvider;
				stResult.bConfigured = co_await ReadOrRevoke(stGateway, bRevoke);
			}
			else
			{
				Row stRow;
				stRow.iMember = iMember;
				stRow.sProvider = sProvider;
				stResult.bConfigured = co_await ReadOrRevoke(stRow, bRevoke);
			}
		}
		else
		{
			const auto iVersion = CurrentVersion();
			RequestError::Check(stInput.iVersion == iVersion, 409, "密钥版本已更新，请重试");
			std::string sKey;
			ClearOnExit stClearPlaintext(sKey);
			auto vUpload = co_await MemberKey(iMember, iVersion, sUploadDomain);
			ClearOnExit stClearUpload(vUpload);
			try
			{
				sKey = Crypt(vUpload, sContext, Unhex(stInput.sEnvelope), false);
			}
			catch (const RequestError&)
			{
				throw RequestError(400, "模型密钥密文校验失败");
			}
			RequestError::Check(!sKey.empty() && sKey.size() <= 2048 && std::all_of(sKey.begin(), sKey.end(), [](unsigned char iByte)
			{
				return iByte > 32 && iByte < 127;
			}),
			    400, "无效的 API key");
			Key vKey{};
			ClearOnExit stClearStorage(vKey);
			if (bGateway)
			{
				vKey = co_await DeriveKey(iVersion, "HealthyKeep/gateway/" + sProvider);
			}
			else
			{
				vKey = co_await MemberKey(iMember, iVersion);
			}
			const auto sSealed = Crypt(vKey, sStorageContext, sKey, true);
			OPENSSL_cleanse(sKey.data(), sKey.size());
			std::vector<OI::Db::Parameter> vParams;
			if (!bGateway)
			{
				vParams.emplace_back(iMember);
			}
			vParams.emplace_back(sProvider);
			vParams.emplace_back(OI::Db::Parameter::Binary(sSealed));
			vParams.emplace_back(iVersion);
			const auto* pSql = bGateway
			    ? "INSERT INTO gateway_keys(provider,sealed,key_version) VALUES(?,?,?) ON DUPLICATE KEY UPDATE sealed=VALUES(sealed),key_version=VALUES(key_version)"
			    : "INSERT INTO provider_keys(member,provider,sealed,key_version) VALUES(?,?,?,?) ON DUPLICATE KEY UPDATE sealed=VALUES(sealed),key_version=VALUES(key_version)";
			if (stDefinition.sSource == "dynamic")
			{
				OI::Db::Batch stBatch;
				stBatch.AddExpectAffected(1, "UPDATE model_routes SET revision=revision+1 WHERE id=? AND revision=? AND enabled=1", {sProvider, stDefinition.iRevision});
				stBatch.Add(pSql, std::move(vParams));
				co_await ArchiveMgr::Instance().Transaction(std::move(stBatch), 409, "模型线路已变更，请重试");
			}
			else
			{
				co_await ArchiveMgr::Instance().Query(pSql, std::move(vParams));
			}
			stResult.bConfigured = true;
		}
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}

namespace
{
bool RedactText(std::string& sText, const std::string& sKey)
{
	if (sKey.empty())
	{
		return false;
	}
	auto iMatch = sText.find(sKey);
	if (iMatch == std::string::npos)
	{
		return false;
	}
	std::string sSafe;
	size_t iStart = 0;
	do
	{
		sSafe.append(sText, iStart, iMatch - iStart);
		sSafe += "[redacted]";
		iStart = iMatch + sKey.size();
		iMatch = sText.find(sKey, iStart);
	} while (iMatch != std::string::npos);
	sSafe.append(sText, iStart);
	sText = std::move(sSafe);
	return true;
}

bool RedactJson(Json::Value& stValue, const std::string& sKey)
{
	if (stValue.isString())
	{
		auto sText = stValue.asString();
		if (RedactText(sText, sKey))
		{
			stValue = std::move(sText);
			return true;
		}
	}
	bool bChanged = false;
	if (stValue.isObject() || stValue.isArray())
	{
		for (auto it = stValue.begin(); it != stValue.end(); ++it)
		{
			auto sName = stValue.isObject() ? it.name() : std::string();
			std::transform(sName.begin(), sName.end(), sName.begin(), [](unsigned char iByte)
			{
				return static_cast<char>(std::tolower(iByte));
			});
			if (sName == "authorization" || sName == "api_key" || sName == "apikey" || sName == "api-key" || sName == "access_token")
			{
				*it = "[redacted]";
				bChanged = true;
			}
			else
			{
				bChanged |= RedactJson(*it, sKey);
			}
		}
	}
	return bChanged;
}
}

std::string ProviderKey::Redact(std::string sText, const std::string& sKey)
{
	Json::CharReaderBuilder stBuilder;
	Json::Value stValue;
	std::string sErrors;
	std::unique_ptr<Json::CharReader> pReader(stBuilder.newCharReader());
	if (pReader->parse(sText.data(), sText.data() + sText.size(), &stValue, &sErrors) && RedactJson(stValue, sKey))
	{
		Json::StreamWriterBuilder stWriter;
		stWriter["indentation"] = "";
		stWriter["emitUTF8"] = true;
		sText = Json::writeString(stWriter, stValue);
	}
	RedactText(sText, sKey);
	return sText;
}

ModelResponseError::ModelResponseError(const OI::Http::Response& stResponse, const std::string& sKey)
    : RequestError(stResponse.iStatus, "模型提供商返回错误"),
      sBody(ProviderKey::Redact(stResponse.sBody, sKey)),
      sContentType(stResponse.sContentType.empty() || (!sKey.empty() && stResponse.sContentType.find(sKey) != std::string::npos)
              ? "application/octet-stream"
              : stResponse.sContentType)
{
}
