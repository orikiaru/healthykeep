#include "archive_mgr.h"
#include "oi_coro.h"
#include "oi_rpcdata_processsecretrow.h"
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <string_view>
#include <vector>
#include <cstdlib>

namespace
{
using SecretRow = OI::RpcData::ProcessSecretRow;
constexpr int32_t iMasterSecret = 1;
constexpr int32_t iProxySecret = 2;
constexpr int32_t iRedisSecret = 3;
constexpr char sProcessDomain[] = "HealthyKeep/process-secret/v1";
constexpr size_t iIvSize = 12;
constexpr size_t iTagSize = 16;
constexpr size_t iSecretLimit = 4068;

template <typename Buffer>
class ClearOnExit
{
  public:
	explicit ClearOnExit(Buffer& stBuffer)
	    : mBuffer(stBuffer)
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

int CheckedLength(size_t iLength)
{
	RequestError::Check(iLength <= static_cast<size_t>(std::numeric_limits<int>::max()), 503, "进程凭据无法保存");
	return static_cast<int>(iLength);
}

std::string Associate(const std::string& sName, uint32_t iVersion)
{
	return sName + "/" + std::to_string(iVersion);
}

bool AcceptSecret(int32_t iKind, std::string& sValue)
{
	if (iKind == iMasterSecret)
	{
		if (sValue.size() != 64 || sValue.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
		{
			return false;
		}
		std::transform(sValue.begin(), sValue.end(), sValue.begin(), [](unsigned char iChar)
		{
			return static_cast<char>(std::tolower(iChar));
		});
		return true;
	}
	if (iKind == iProxySecret)
	{
		return sValue.size() >= 32;
	}
	return !sValue.empty();
}
}

ArchiveMgr::~ArchiveMgr()
{
	OPENSSL_cleanse(m_vProcessKey.data(), m_vProcessKey.size());
}

void ArchiveMgr::DropEnvironment(const char* pName)
{
#if defined(_WIN32)
	(void)_putenv_s(pName, "");
#else
	(void)unsetenv(pName);
#endif
}

void ArchiveMgr::PrepareProcessKey()
{
	auto sWrappingKey = ServiceSettings::Environment("HEALTHYKEEP_PROCESS_WRAPPING_KEY");
	ClearOnExit stClear(sWrappingKey);
	DropEnvironment("HEALTHYKEEP_PROCESS_WRAPPING_KEY");
	if (sWrappingKey.empty())
	{
		return;
	}
	RequestError::Check(AcceptSecret(iMasterSecret, sWrappingKey), 500, "进程凭据服务初始化失败");
	unsigned int iLength = 0;
	const bool bOk = HMAC(EVP_sha256(), sWrappingKey.data(), static_cast<int>(sWrappingKey.size()), reinterpret_cast<const unsigned char*>(sProcessDomain), sizeof(sProcessDomain) - 1, m_vProcessKey.data(), &iLength) != nullptr && iLength == m_vProcessKey.size();
	RequestError::Check(bOk, 500, "进程凭据服务初始化失败");
	m_bProcessKey = true;
}

void ArchiveMgr::KeepDatabasePassword(std::string& sPassword, OI::Mysql::Config& stConfig)
{
	PrepareProcessKey();
	stConfig.sPassword = sPassword;
	OPENSSL_cleanse(sPassword.data(), sPassword.size());
	sPassword.clear();
	DropEnvironment("HEALTHYKEEP_MYSQL_PASSWORD");
}

std::string ArchiveMgr::SealProcessSecret(const std::string& sName, uint32_t iVersion, const std::string& sPlain)
{
	RequestError::Check(m_bProcessKey, 503, "进程凭据服务尚未配置");
	RequestError::Check(sPlain.size() <= iSecretLimit, 503, "进程凭据无法保存");
	const auto sAad = Associate(sName, iVersion);
	std::string sEnvelope(iIvSize + iTagSize, '\0');
	auto* pIv = reinterpret_cast<unsigned char*>(sEnvelope.data());
	RequestError::Check(RAND_bytes(pIv, static_cast<int>(iIvSize)) == 1, 503, "进程凭据服务暂不可用");
	std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> pContext(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
	std::string sOutput(sPlain.size(), '\0');
	int iWritten = 0;
	int iFinal = 0;
	RequestError::Check(pContext && EVP_CipherInit_ex(pContext.get(), EVP_aes_256_gcm(), nullptr, m_vProcessKey.data(), pIv, 1) == 1 &&
	                        EVP_CipherUpdate(pContext.get(), nullptr, &iWritten, reinterpret_cast<const unsigned char*>(sAad.data()), CheckedLength(sAad.size())) == 1 &&
	                        EVP_CipherUpdate(pContext.get(), reinterpret_cast<unsigned char*>(sOutput.data()), &iWritten, reinterpret_cast<const unsigned char*>(sPlain.data()), CheckedLength(sPlain.size())) == 1 &&
	                        EVP_CipherFinal_ex(pContext.get(), reinterpret_cast<unsigned char*>(sOutput.data()) + iWritten, &iFinal) == 1 &&
	                        EVP_CIPHER_CTX_ctrl(pContext.get(), EVP_CTRL_GCM_GET_TAG, static_cast<int>(iTagSize), pIv + iIvSize) == 1,
	    503, "进程凭据无法保存");
	sOutput.resize(static_cast<size_t>(iWritten) + static_cast<size_t>(iFinal));
	return sEnvelope + sOutput;
}

std::string ArchiveMgr::OpenProcessSecret(const std::string& sName, uint32_t iVersion, const std::string& sSealed)
{
	RequestError::Check(m_bProcessKey, 503, "进程凭据服务尚未配置");
	RequestError::Check(sSealed.size() > iIvSize + iTagSize, 503, "进程凭据数据不完整");
	const auto sAad = Associate(sName, iVersion);
	unsigned char vIv[iIvSize];
	unsigned char vTag[iTagSize];
	std::memcpy(vIv, sSealed.data(), iIvSize);
	std::memcpy(vTag, sSealed.data() + iIvSize, iTagSize);
	const auto sData = std::string_view(sSealed).substr(iIvSize + iTagSize);
	std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> pContext(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
	std::string sOutput(sData.size(), '\0');
	ClearOnExit stClear(sOutput);
	int iWritten = 0;
	int iFinal = 0;
	RequestError::Check(pContext && EVP_CipherInit_ex(pContext.get(), EVP_aes_256_gcm(), nullptr, m_vProcessKey.data(), vIv, 0) == 1 &&
	                        EVP_CipherUpdate(pContext.get(), nullptr, &iWritten, reinterpret_cast<const unsigned char*>(sAad.data()), CheckedLength(sAad.size())) == 1 &&
	                        EVP_CipherUpdate(pContext.get(), reinterpret_cast<unsigned char*>(sOutput.data()), &iWritten, reinterpret_cast<const unsigned char*>(sData.data()), CheckedLength(sData.size())) == 1 &&
	                        EVP_CIPHER_CTX_ctrl(pContext.get(), EVP_CTRL_GCM_SET_TAG, static_cast<int>(iTagSize), vTag) == 1 &&
	                        EVP_CipherFinal_ex(pContext.get(), reinterpret_cast<unsigned char*>(sOutput.data()) + iWritten, &iFinal) == 1,
	    503, "进程凭据校验失败");
	sOutput.resize(static_cast<size_t>(iWritten) + static_cast<size_t>(iFinal));
	std::string sPlain = sOutput;
	return sPlain;
}

OI::Coro::Task ArchiveMgr::EnsureProcessSecrets()
{
	while (m_bSecretsBusy)
	{
		co_await OI::Coro::yield(1);
	}
	if (m_bSecretsReady)
	{
		co_return;
	}
	m_bSecretsBusy = true;
	try
	{
		co_await ImportProcessSecrets();
		m_bSecretsReady = true;
	}
	catch (...)
	{
		m_bSecretsBusy = false;
		throw;
	}
	m_bSecretsBusy = false;
}

OI::Coro::Task ArchiveMgr::ImportEnvironmentSecret(std::string sName, uint32_t iVersion, std::string sEnvironment, int32_t iKind)
{
	auto sValue = ServiceSettings::Environment(sEnvironment.c_str());
	if (sValue.empty())
	{
		co_return;
	}
	ClearOnExit stClearValue(sValue);
	SecretRow stRow;
	stRow.sName = std::move(sName);
	stRow.iVersion = iVersion;
	ClearOnExit stClearStored(stRow.sSealed);
	if (co_await Select(stRow, &SecretRow::sSealed))
	{
		DropEnvironment(sEnvironment.c_str());
		co_return;
	}
	if (!AcceptSecret(iKind, sValue))
	{
		std::fprintf(stderr, "ignored invalid process secret setting %s\n", sEnvironment.c_str());
		DropEnvironment(sEnvironment.c_str());
		co_return;
	}
	RequestError::Check(m_bProcessKey, 503, "进程凭据服务尚未配置");
	auto sSealed = SealProcessSecret(stRow.sName, iVersion, sValue);
	ClearOnExit stClearSealed(sSealed);
	std::vector<OI::Db::Parameter> vParameters;
	vParameters.emplace_back(stRow.sName);
	vParameters.emplace_back(iVersion);
	vParameters.emplace_back(OI::Db::Parameter::Binary(sSealed));
	co_await Query("INSERT IGNORE INTO process_secrets(name,version,sealed) VALUES(?,?,?)", std::move(vParameters));
	DropEnvironment(sEnvironment.c_str());
}

OI::Coro::Task ArchiveMgr::ImportProcessSecrets()
{
	co_await ImportEnvironmentSecret("tls-proxy", 0, "HEALTHYKEEP_TLS_PROXY_TOKEN", iProxySecret);
	co_await ImportEnvironmentSecret("redis-auth", 0, "HEALTHYKEEP_REDIS_PASSWORD", iRedisSecret);
	for (uint32_t iVersion = 1; iVersion <= 32; ++iVersion)
	{
		co_await ImportEnvironmentSecret("key-master", iVersion, "HEALTHYKEEP_KEY_MASTER_" + std::to_string(iVersion), iMasterSecret);
	}
	const auto sVersion = ServiceSettings::Environment("HEALTHYKEEP_KEY_VERSION");
	uint32_t iConfigured = 0;
	const auto stParse = std::from_chars(sVersion.data(), sVersion.data() + sVersion.size(), iConfigured);
	if (!sVersion.empty() && stParse.ec == std::errc{} && stParse.ptr == sVersion.data() + sVersion.size() && iConfigured > 32)
	{
		co_await ImportEnvironmentSecret("key-master", iConfigured, "HEALTHYKEEP_KEY_MASTER_" + std::to_string(iConfigured), iMasterSecret);
	}
}

OI::Coro::TaskResult<std::string> ArchiveMgr::LoadProcessSecret(std::string sName, uint32_t iVersion)
{
	co_await EnsureProcessSecrets();
	SecretRow stRow;
	stRow.sName = std::move(sName);
	stRow.iVersion = iVersion;
	if (!co_await Select(stRow, &SecretRow::sSealed))
	{
		co_return std::string{};
	}
	ClearOnExit stClear(stRow.sSealed);
	co_return OpenProcessSecret(stRow.sName, stRow.iVersion, stRow.sSealed);
}
