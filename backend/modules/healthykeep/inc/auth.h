#pragma once
#include "app.h"
#include "oi_coro.h"
#include "oi_rpcdata_accountcredentials.h"
#include "oi_rpcdata_accountlist.h"
#include "oi_rpcdata_accountreview.h"
#include "oi_rpcdata_accountstatus.h"
#include "oi_rpcdata_loginresult.h"
#include "oi_rpcdata_logoutresult.h"
#include "oi_rpcdata_passwordchange.h"
#include "oi_rpcdata_passwordchangeresult.h"
#include <cstdint>
#include <string>

class AuthService
{
  public:
	static OI::Coro::TaskResult<ServiceStatus> Register(OI::RpcData::AccountCredentials stCredentials, OI::RpcData::AccountStatus& stResult);
	static OI::Coro::TaskResult<ServiceStatus> Login(OI::RpcData::AccountCredentials stCredentials, OI::RpcData::LoginResult& stResult);
	static OI::Coro::TaskResult<uint64_t> Authenticate(const std::string& sToken, bool* pIsAdmin = nullptr);
	static OI::Coro::TaskResult<int32_t> RequireAdmin(uint64_t iActorId);
	static OI::Coro::TaskResult<ServiceStatus> Revoke(const std::string& sToken, OI::RpcData::LogoutResult& stResult);
	static OI::Coro::TaskResult<ServiceStatus> ChangePassword(const std::string& sToken, OI::RpcData::PasswordChange stChange, OI::RpcData::PasswordChangeResult& stResult);
	static OI::Coro::TaskResult<ServiceStatus> Accounts(uint64_t iActorId, OI::RpcData::AccountList& stResult);
	static OI::Coro::TaskResult<ServiceStatus> Review(uint64_t iActorId, const OI::RpcData::AccountReview& stReview, OI::RpcData::AccountStatus& stResult);

	static std::string RandomHex(size_t iBytes);

  private:
	static int32_t HashPassword(std::string sPassword, std::string sSalt, std::string& sOutput);
	static OI::Coro::TaskResult<std::string> PasswordHash(std::string sPassword, std::string sSalt);
	static bool HashEqual(const std::string& sLeft, const std::string& sRight);
	static std::string SessionFingerprint(const std::string& sSalt, uint64_t iVersion);
	static void ValidateCredentials(const std::string& sUsername, const std::string& sPassword);
	static int64_t SessionTtlSeconds();
	static OI::Coro::TaskResult<int32_t> AuthenticateRedis();
};
