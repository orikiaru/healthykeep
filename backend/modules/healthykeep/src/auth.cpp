#include "auth.h"
#include "app.h"
#include "archive_mgr.h"
#include "oi_db_table.h"
#include "oi_rpcdata_accountrow.h"
#include "oi_rpcdata_memberrow.h"
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/crypto.h>
#include <algorithm>
#include <chrono>
#include "oi_redis_cmd.h"
#include <charconv>
#include <memory>

std::string AuthService::RandomHex(size_t iBytes)
{
	std::string sRandom(iBytes, '\0');
	RequestError::Check(RAND_bytes(reinterpret_cast<unsigned char*>(sRandom.data()), static_cast<int>(iBytes)) == 1, 500, "随机数生成失败");
	static constexpr char sHex[] = "0123456789abcdef";
	std::string sResult;
	sResult.reserve(iBytes * 2);
	for (unsigned char iByte : sRandom)
	{
		sResult += sHex[iByte >> 4];
		sResult += sHex[iByte & 15];
	}
	return sResult;
}
int32_t AuthService::HashPassword(std::string sPassword, std::string sSalt, std::string& sOutput)
{
	unsigned char vDigest[32];
	if (PKCS5_PBKDF2_HMAC(sPassword.data(), static_cast<int>(sPassword.size()), reinterpret_cast<const unsigned char*>(sSalt.data()), static_cast<int>(sSalt.size()), 310000, EVP_sha256(), sizeof(vDigest), vDigest) != 1)
	{
		return -1;
	}
	static constexpr char sHex[] = "0123456789abcdef";
	sOutput.clear();
	sOutput.reserve(64);
	for (unsigned char iByte : vDigest)
	{
		sOutput += sHex[iByte >> 4];
		sOutput += sHex[iByte & 15];
	}
	OPENSSL_cleanse(vDigest, sizeof(vDigest));
	return 0;
}
OI::Coro::TaskResult<std::string> AuthService::PasswordHash(std::string sPassword, std::string sSalt)
{
	std::string sHash;
	int32_t iCode = co_await OI::Coro::RunBlocking(HashPassword, std::move(sPassword), std::move(sSalt), sHash);
	RequestError::Check(iCode == 0, 503, "密码处理失败");
	co_return sHash;
}
bool AuthService::HashEqual(const std::string& sLeft, const std::string& sRight)
{
	return sLeft.size() == sRight.size() && CRYPTO_memcmp(sLeft.data(), sRight.data(), sLeft.size()) == 0;
}
std::string AuthService::SessionFingerprint(const std::string& sSalt, uint64_t iVersion)
{
	// 重建数据库后账号编号和版本都可能复用，随机盐还能区分两次注册。
	return MemberCredential::Digest(sSalt + ":" + std::to_string(iVersion));
}
void AuthService::ValidateCredentials(const std::string& sUsername, const std::string& sPassword)
{
	RequestError::Check(!sUsername.empty() && sUsername.size() <= 80 && sUsername == ReportText::Trim(sUsername), 400, "用户名格式错误");
	RequestError::Check(sPassword.size() >= 8 && sPassword.size() <= 128, 400, "密码须为 8 至 128 字节");
}
int64_t AuthService::SessionTtlSeconds()
{
	std::string sValue = ServiceSettings::Environment("HEALTHYKEEP_SESSION_TTL_SECONDS", "1800");
	try
	{
		size_t iEnd = 0;
		long long iValue = std::stoll(sValue, &iEnd);
		RequestError::Check(iEnd == sValue.size() && iValue > 0 && iValue <= 86400, 500, "会话时长配置错误");
		return iValue;
	}
	catch (const RequestError&)
	{
		throw;
	}
	catch (const std::exception&)
	{
		throw RequestError(500, "会话时长配置错误");
	}
}

OI::Coro::TaskResult<int32_t> AuthService::AuthenticateRedis()
{
	std::string sPassword = co_await ArchiveMgr::Instance().LoadProcessSecret("redis-auth", 0);
	if (sPassword.empty())
	{
		co_return OI_OK;
	}
	std::vector<std::string> vCommand{"AUTH", sPassword};
	OPENSSL_cleanse(sPassword.data(), sPassword.size());
	sPassword.clear();
	auto stResult = co_await OI::Redis::CallRedis(std::move(vCommand));
	RequestError::Check(stResult.GetRet() == OI_OK && stResult.pReply && stResult.pReply->type == REDIS_REPLY_STATUS, 503, "会话服务不可用");
	co_return OI_OK;
}

OI::Coro::TaskResult<ServiceStatus> AuthService::Register(OI::RpcData::AccountCredentials stCredentials, OI::RpcData::AccountStatus& stResult)
{
	try
	{
		ValidateCredentials(stCredentials.sUsername, stCredentials.sPassword);
		std::string sSalt = RandomHex(16);
		std::string sHash = co_await PasswordHash(std::move(stCredentials.sPassword), sSalt);
		// This immutable registration nonce also binds both versioned AES keys to this account.
		OI::RpcData::MemberRow stMember(0, stCredentials.sUsername, RandomHex(32));
		OI::Db::BoundSql stInsert;
		RequestError::Check(OI::Db::BuildInsert(stMember.DbTableName(), stMember, stInsert) == OI_OK, 500, "成员注册映射错误");
		OI::Db::Batch stBatch;
		stBatch.AddExpectAffected(1, std::move(stInsert.sSql), std::move(stInsert.vParameters));
		using AccountRow = OI::RpcData::AccountRow;
		AccountRow stAccount(0, sSalt, sHash, "pending", false, 1);
		OI::Db::Picked stFields;
		const auto iCode = OI::Db::Pick(stAccount, stFields, &AccountRow::sPasswordSalt, &AccountRow::sPasswordHash, &AccountRow::sStatus, &AccountRow::bIsAdmin, &AccountRow::iSessionVersion);
		RequestError::Check(iCode == OI_OK, 500, "账号注册映射错误");
		stBatch.AddExpectAffected(1, "INSERT INTO accounts(member_id," + stFields.sColumns + ") VALUES(LAST_INSERT_ID()," + stFields.sMarks + ")", std::move(stFields.vParameters));
		co_await ArchiveMgr::Instance().Transaction(std::move(stBatch), 409, "注册失败", "用户名已存在");
		stResult.sStatus = "pending";
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}

OI::Coro::TaskResult<ServiceStatus> AuthService::Login(OI::RpcData::AccountCredentials stCredentials, OI::RpcData::LoginResult& stResult)
{
	try
	{
		RequestError::Check(!stCredentials.sUsername.empty() && stCredentials.sUsername.size() <= 80 && stCredentials.sUsername == ReportText::Trim(stCredentials.sUsername) && stCredentials.sPassword.size() >= 8 && stCredentials.sPassword.size() <= 128, 401, "用户名或密码错误");
		std::vector<OI::Db::Parameter> vParameters{OI::Db::Parameter(stCredentials.sUsername)};
		std::string sSql = std::string("SELECT ") + OI::RpcData::AccountRow::DbColumnList() + " FROM accounts WHERE member_id=(SELECT id FROM members WHERE name=?)";
		auto stRows = co_await ArchiveMgr::Instance().Query(std::move(sSql), std::move(vParameters));
		RequestError::Check(!stRows.vRows.empty(), 401, "用户名或密码错误");
		OI::RpcData::AccountRow stAccount;
		RequestError::Check(stAccount.FromDbMap(stRows.vRows[0].mCells), 503, "账户数据错误");
		auto sHash = co_await PasswordHash(std::move(stCredentials.sPassword), stAccount.sPasswordSalt);
		RequestError::Check(HashEqual(sHash, stAccount.sPasswordHash), 401, "用户名或密码错误");
		RequestError::Check((stAccount.sStatus == "approved" || stAccount.sStatus == "service_only"), 403, "账户尚未获批");
		std::string sToken = RandomHex(32);
		std::string sKey = "healthykeep:session:" + MemberCredential::Digest(sToken);
		std::string sValue = std::to_string(stAccount.iMemberId) + ":" + SessionFingerprint(stAccount.sPasswordSalt, stAccount.iSessionVersion);
		std::vector<std::string> vCommand{"SET", sKey, sValue, "EX", std::to_string(SessionTtlSeconds()), "NX"};
		co_await AuthenticateRedis();
		auto stRedis = co_await OI::Redis::CallRedis(std::move(vCommand));
		RequestError::Check(stRedis.GetRet() == OI_OK && stRedis.pReply && stRedis.pReply->type == REDIS_REPLY_STATUS, 503, "会话服务不可用");
		stResult.sToken = std::move(sToken);
		stResult.bIsAdmin = stAccount.sStatus == "approved" && stAccount.bIsAdmin;
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}

OI::Coro::TaskResult<uint64_t> AuthService::Authenticate(const std::string& sToken, bool* pIsAdmin)
{
	RequestError::Check(sToken.size() == 64, 401, "访问令牌无效");
	std::string sKey = "healthykeep:session:" + MemberCredential::Digest(sToken);
	std::string sValue;
	co_await AuthenticateRedis();
	int32_t iCode = co_await OI::Redis::RedisGetEx(sKey, OI::Timer::MS(OI::Timer::Seconds(SessionTtlSeconds())), sValue);
	if (iCode == OI_ERR_NOT_FOUND)
	{
		throw RequestError(401, "访问令牌无效或已过期");
	}
	RequestError::Check(iCode == OI_OK, 503, "会话服务不可用");
	auto iSplit = sValue.find(':');
	uint64_t iMemberId = 0;
	RequestError::Check(iSplit != std::string::npos, 401, "访问令牌无效");
	auto stId = std::from_chars(sValue.data(), sValue.data() + iSplit, iMemberId);
	RequestError::Check(stId.ec == std::errc{} && stId.ptr == sValue.data() + iSplit && iMemberId > 0, 401, "访问令牌无效");
	using AccountRow = OI::RpcData::AccountRow;
	AccountRow stAccount;
	stAccount.iMemberId = iMemberId;
	const bool bFound = co_await ArchiveMgr::Instance().Select(stAccount, &AccountRow::sStatus, &AccountRow::iSessionVersion, &AccountRow::sPasswordSalt, &AccountRow::bIsAdmin);
	if (!bFound || (stAccount.sStatus != "approved" && stAccount.sStatus != "service_only") || !stAccount.iSessionVersion || !HashEqual(sValue.substr(iSplit + 1), SessionFingerprint(stAccount.sPasswordSalt, stAccount.iSessionVersion)))
	{
		co_await AuthenticateRedis();
		int64_t iDeleted = 0;
		int32_t iDeleteCode = co_await OI::Redis::RedisDel(sKey, iDeleted);
		RequestError::Check(iDeleteCode == OI_OK, 503, "会话服务不可用");
		throw RequestError(401, "访问令牌无效或已过期");
	}
	if (pIsAdmin)
	{
		*pIsAdmin = stAccount.sStatus == "approved" && stAccount.bIsAdmin;
	}
	co_return iMemberId;
}

OI::Coro::TaskResult<ServiceStatus> AuthService::Revoke(const std::string& sToken, OI::RpcData::LogoutResult& stResult)
{
	try
	{
		co_await Authenticate(sToken);
		std::string sKey = "healthykeep:session:" + MemberCredential::Digest(sToken);
		int64_t iDeleted = 0;
		co_await AuthenticateRedis();
		int32_t iCode = co_await OI::Redis::RedisDel(sKey, iDeleted);
		RequestError::Check(iCode == OI_OK, 503, "会话服务不可用");
		stResult.bRevoked = true;
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}

OI::Coro::TaskResult<ServiceStatus> AuthService::ChangePassword(const std::string& sToken, OI::RpcData::PasswordChange stChange, OI::RpcData::PasswordChangeResult& stResult)
{
	try
	{
		uint64_t iMemberId = co_await Authenticate(sToken);
		RequestError::Check(stChange.sNewPassword.size() >= 8 && stChange.sNewPassword.size() <= 128, 400, "密码须为 8 至 128 字节");
		using AccountRow = OI::RpcData::AccountRow;
		AccountRow stAccount;
		stAccount.iMemberId = iMemberId;
		const bool bFound = co_await ArchiveMgr::Instance().Select(stAccount, &AccountRow::sStatus, &AccountRow::sPasswordSalt, &AccountRow::sPasswordHash, &AccountRow::iSessionVersion);
		RequestError::Check(bFound && (stAccount.sStatus == "approved" || stAccount.sStatus == "service_only"), 401, "账户不可用");
		auto sOldHash = co_await PasswordHash(std::move(stChange.sCurrentPassword), stAccount.sPasswordSalt);
		RequestError::Check(HashEqual(sOldHash, stAccount.sPasswordHash), 403, "原密码错误");
		stAccount.sPasswordSalt = RandomHex(16);
		stAccount.sPasswordHash = co_await PasswordHash(std::move(stChange.sNewPassword), stAccount.sPasswordSalt);
		const auto iVersion = stAccount.iSessionVersion;
		RequestError::Check(iVersion < UINT64_MAX, 503, "账户版本已达到上限");
		++stAccount.iSessionVersion;
		OI::Db::BoundSql stUpdate;
		const auto iCode = OI::Db::BuildUpdateByKey(stAccount.DbTableName(), stAccount, stUpdate, &AccountRow::sPasswordSalt, &AccountRow::sPasswordHash, &AccountRow::iSessionVersion);
		RequestError::Check(iCode == OI_OK, 500, "密码更新映射错误");
		stUpdate.sSql += " AND password_hash=? AND session_version=? AND status IN ('approved','service_only')";
		stUpdate.vParameters.emplace_back(sOldHash);
		stUpdate.vParameters.emplace_back(iVersion);
		OI::Db::Batch stBatch;
		stBatch.AddExpectAffected(1, std::move(stUpdate.sSql), std::move(stUpdate.vParameters));
		co_await ArchiveMgr::Instance().Transaction(std::move(stBatch), 403, "原密码已更改或账户不可用");
		stResult.bChanged = true;
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}

OI::Coro::TaskResult<int32_t> AuthService::RequireAdmin(uint64_t iActorId)
{
	using AccountRow = OI::RpcData::AccountRow;
	AccountRow stActor;
	stActor.iMemberId = iActorId;
	const bool bFound = co_await ArchiveMgr::Instance().Select(stActor, &AccountRow::sStatus, &AccountRow::bIsAdmin);
	RequestError::Check(bFound && stActor.sStatus == "approved" && stActor.bIsAdmin, 403, "需要管理员权限");
	co_return OI_OK;
}

OI::Coro::TaskResult<ServiceStatus> AuthService::Accounts(uint64_t iActorId, OI::RpcData::AccountList& stResult)
{
	try
	{
		co_await RequireAdmin(iActorId);
		std::vector<OI::Db::Parameter> vParameters{OI::Db::Parameter(iActorId)};
		auto stRows = co_await ArchiveMgr::Instance().Query("SELECT m.id,m.name,a.status,a.is_admin FROM accounts a JOIN members m ON m.id=a.member_id WHERE EXISTS(SELECT 1 FROM accounts x WHERE x.member_id=? AND x.status='approved' AND x.is_admin=1) ORDER BY m.id", std::move(vParameters));
		stResult.vAccounts.clear();
		stResult.vAccounts.reserve(stRows.vRows.size());
		for (const auto& stRow : stRows.vRows)
		{
			OI::RpcData::MemberRow stMember;
			OI::RpcData::AccountRow stAccount;
			RequestError::Check(stMember.FromDbMap(stRow.mCells) && stAccount.FromDbMap(stRow.mCells), 503, "账号清单数据错误");
			stResult.vAccounts.emplace_back(stMember.iId, stMember.sName, stAccount.sStatus, stAccount.bIsAdmin);
		}
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}

OI::Coro::TaskResult<ServiceStatus> AuthService::Review(uint64_t iActorId, const OI::RpcData::AccountReview& stReview, OI::RpcData::AccountStatus& stResult)
{
	try
	{
		RequestError::Check(stReview.iId > 0 && (stReview.sStatus == "approved" || stReview.sStatus == "service_only" || stReview.sStatus == "rejected"), 400, "审核参数错误");
		co_await RequireAdmin(iActorId);
		OI::Db::Batch stBatch;
		stBatch.AddExpectAffected(1, "UPDATE accounts SET session_version=session_version+CASE WHEN ?='rejected' THEN 1 ELSE 0 END,status=? WHERE member_id=? AND is_admin=0 AND status<>? AND EXISTS(SELECT 1 FROM (SELECT member_id FROM accounts WHERE member_id=? AND status='approved' AND is_admin=1) x)", {OI::Db::Parameter(stReview.sStatus), OI::Db::Parameter(stReview.sStatus), OI::Db::Parameter(stReview.iId), OI::Db::Parameter(stReview.sStatus), OI::Db::Parameter(iActorId)});
		co_await ArchiveMgr::Instance().Transaction(std::move(stBatch), 403, "审核失败或无权操作");
		stResult.sStatus = stReview.sStatus;
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}
