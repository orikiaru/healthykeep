#include "provider_key.h"
#include "archive_mgr.h"
#include "model_service.h"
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

uint32_t CurrentVersion()
{
	const auto sVersion = ServiceSettings::Environment("HEALTHYKEEP_KEY_VERSION", "1");
	uint32_t iVersion = 0;
	const auto stParse = std::from_chars(sVersion.data(), sVersion.data() + sVersion.size(), iVersion);
	RequestError::Check(stParse.ec == std::errc{} && stParse.ptr == sVersion.data() + sVersion.size() && iVersion > 0, 503, "成员密钥版本配置错误");
	return iVersion;
}

OI::Coro::TaskResult<Key> MemberKey(uint64_t iMember, uint32_t iVersion, bool bUpload = false)
{
	OI::RpcData::MemberRow stMember;
	stMember.iId = iMember;
	RequestError::Check(co_await ArchiveMgr::Instance().Select(stMember, &OI::RpcData::MemberRow::sDigest), 403, "成员不存在");
	RequestError::Check(stMember.sDigest.size() == 64, 503, "成员密钥绑定数据错误");
	const auto sSetting = "HEALTHYKEEP_KEY_MASTER_" + std::to_string(iVersion);
	auto sMaster = ServiceSettings::Environment(sSetting.c_str());
	RequestError::Check(sMaster.size() == 64 && sMaster.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos, 503, "个人密钥服务尚未配置");
	std::transform(sMaster.begin(), sMaster.end(), sMaster.begin(), [](char cValue)
	{
		return static_cast<char>(std::tolower(static_cast<unsigned char>(cValue)));
	});
	// digest is random at registration and is stable across password changes.
	const std::string sDomain = bUpload ? "HealthyKeep/upload/" : "HealthyKeep/member/";
	const auto sIdentity = sDomain + std::to_string(iMember) + "/" + stMember.sDigest;
	Key vKey{};
	unsigned int iLength = 0;
	const bool bOk = HMAC(EVP_sha256(), sMaster.data(), sMaster.size(), reinterpret_cast<const unsigned char*>(sIdentity.data()), sIdentity.size(), vKey.data(), &iLength) && iLength == vKey.size();
	OPENSSL_cleanse(sMaster.data(), sMaster.size());
	RequestError::Check(bOk, 503, "成员密钥生成失败");
	co_return vKey;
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

bool ProviderKey::TrustedTls(const OI::Http::Request& stRequest)
{
	const auto sProof = ServiceSettings::Environment("HEALTHYKEEP_TLS_PROXY_TOKEN");
	const auto* pProof = stRequest.GetHeader("X-HealthyKeep-Tls");
	return sProof.size() >= 32 && pProof && pProof->size() == sProof.size() && CRYPTO_memcmp(pProof->data(), sProof.data(), sProof.size()) == 0;
}

OI::Coro::TaskResult<ModelRoute> ProviderKey::Resolve(uint64_t iMember, const std::string& sProvider, std::string sPlatformModel, bool bTls, bool bMetadataOnly)
{
	Row stRow;
	stRow.iMember = iMember;
	stRow.sProvider = sProvider;
	ModelRoute stRoute{sProvider, std::move(sPlatformModel), {}};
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
		stRoute.sModel = ModelService::PersonalModel(sProvider);
		if (!bMetadataOnly)
		{
			RequestError::Check(bTls, 403, "请使用 HTTPS 入口调用个人模型");
			auto vKey = co_await MemberKey(iMember, stRow.iKeyVersion);
			stRoute.sApiKey = Crypt(vKey, sProvider, stRow.sSealed, false);
			OPENSSL_cleanse(vKey.data(), vKey.size());
		}
	}
	RequestError::Check(!stRoute.sModel.empty(), 400, "模型未开放，请先配置个人密钥");
	co_return stRoute;
}

OI::Coro::TaskResult<ServiceStatus> ProviderKey::Manage(uint64_t iMember, const std::string& sProvider, const std::string& sMethod, const OI::RpcData::ProviderKeyInput& stInput, OI::RpcData::ProviderKeyStatus& stResult)
{
	try
	{
		const auto vProviders = ModelService::KeyProviders();
		RequestError::Check(std::find(vProviders.begin(), vProviders.end(), sProvider) != vProviders.end(), 400, "模型线路未开放");
		Row stRow;
		stRow.iMember = iMember;
		stRow.sProvider = sProvider;
		stResult.sProvider = sProvider;
		std::vector<OI::Db::Parameter> vParams{OI::Db::Parameter(iMember), OI::Db::Parameter(sProvider)};
		if (sMethod == "POST")
		{
			stResult.iVersion = CurrentVersion();
			auto vKey = co_await MemberKey(iMember, stResult.iVersion, true);
			stResult.sUploadKey = Hex(std::string_view(reinterpret_cast<const char*>(vKey.data()), vKey.size()));
			OPENSSL_cleanse(vKey.data(), vKey.size());
		}
		else if (sMethod == "GET")
		{
			stResult.bConfigured = co_await ArchiveMgr::Instance().Select(stRow, &Row::iMember, &Row::sProvider);
		}
		else if (sMethod == "DELETE")
		{
			co_await ArchiveMgr::Instance().Query("DELETE FROM provider_keys WHERE member=? AND provider=?", std::move(vParams));
			stResult.bConfigured = false;
		}
		else
		{
			const auto iVersion = CurrentVersion();
			RequestError::Check(stInput.iVersion == iVersion, 409, "密钥版本已更新，请重试");
			auto vUpload = co_await MemberKey(iMember, iVersion, true);
			std::string sKey;
			try
			{
				sKey = Crypt(vUpload, sProvider, Unhex(stInput.sEnvelope), false);
			}
			catch (const RequestError&)
			{
				throw RequestError(400, "个人密钥密文校验失败");
			}
			OPENSSL_cleanse(vUpload.data(), vUpload.size());
			RequestError::Check(!sKey.empty() && sKey.size() <= 2048 && std::all_of(sKey.begin(), sKey.end(), [](unsigned char iByte)
			{
				return iByte > 32 && iByte < 127;
			}),
			    400, "无效的 API key");
			auto vKey = co_await MemberKey(iMember, iVersion);
			const auto sSealed = Crypt(vKey, sProvider, sKey, true);
			OPENSSL_cleanse(vKey.data(), vKey.size());
			OPENSSL_cleanse(sKey.data(), sKey.size());
			vParams.emplace_back(OI::Db::Parameter::Binary(sSealed));
			vParams.emplace_back(iVersion);
			co_await ArchiveMgr::Instance().Query("INSERT INTO provider_keys(member,provider,sealed,key_version) VALUES(?,?,?,?) ON DUPLICATE KEY UPDATE sealed=VALUES(sealed),key_version=VALUES(key_version)", std::move(vParams));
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
      sContentType(stResponse.sContentType.empty() ? "application/octet-stream" : stResponse.sContentType)
{
}
