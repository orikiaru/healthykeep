#include "model_routes.h"
#include "archive_mgr.h"
#include "model_service.h"
#include <algorithm>
#include <cctype>
#include <map>

bool ModelRoutes::m_bBusy = false;
std::map<std::string, OI::RpcData::ManagedModelRoute> ModelRoutes::m_mRows;

namespace
{
bool ValidHttps(const std::string& sUrl)
{
	if (std::any_of(sUrl.begin(), sUrl.end(), [](unsigned char iChar)
	{
		return iChar < 0x20 || iChar == 0x7f;
	}) ||
	    !sUrl.starts_with("https://") || sUrl.size() > 2048 || sUrl.find_first_of("?#@\\ \t\r\n") != std::string::npos)
	{
		return false;
	}
	const auto iStart = std::string("https://").size();
	const auto iEnd = sUrl.find('/', iStart);
	const auto sAuthority = sUrl.substr(iStart, iEnd == std::string::npos ? iEnd : iEnd - iStart);
	if (sAuthority.empty())
	{
		return false;
	}
	std::string sHost;
	std::string sPort;
	if (sAuthority.front() == '[')
	{
		const auto iClose = sAuthority.find(']');
		if (iClose == std::string::npos || iClose == 1 || (iClose + 1 < sAuthority.size() && sAuthority[iClose + 1] != ':'))
		{
			return false;
		}
		sHost = sAuthority.substr(1, iClose - 1);
		if (!std::all_of(sHost.begin(), sHost.end(), [](unsigned char iChar)
		{
			return std::isxdigit(iChar) || iChar == ':' || iChar == '.';
		}) ||
		    sHost.find(':') == std::string::npos)
		{
			return false;
		}
		if (iClose + 1 < sAuthority.size())
		{
			sPort = sAuthority.substr(iClose + 2);
		}
	}
	else
	{
		const auto iColon = sAuthority.find(':');
		sHost = sAuthority.substr(0, iColon);
		if (iColon != std::string::npos)
		{
			sPort = sAuthority.substr(iColon + 1);
		}
		if (sHost.empty() || sHost.find("..") != std::string::npos || sHost.find(".-") != std::string::npos || sHost.find("-.") != std::string::npos || !std::isalnum(static_cast<unsigned char>(sHost.front())) || !std::isalnum(static_cast<unsigned char>(sHost.back())) ||
		    !std::all_of(sHost.begin(), sHost.end(), [](unsigned char iChar)
		{
			return (iChar >= 'a' && iChar <= 'z') || (iChar >= 'A' && iChar <= 'Z') || (iChar >= '0' && iChar <= '9') || iChar == '.' || iChar == '-';
		}))
		{
			return false;
		}
	}
	const bool bHasPort = sAuthority.back() == ':' || !sPort.empty();
	if (bHasPort)
	{
		if (sPort.empty() || sPort.size() > 5 || !std::all_of(sPort.begin(), sPort.end(), [](unsigned char iChar)
		{
			return iChar >= '0' && iChar <= '9';
		}))
		{
			return false;
		}
		const auto iPort = std::stoul(sPort);
		if (!iPort || iPort > 65535)
		{
			return false;
		}
	}
	return true;
}
std::string Fold(std::string sValue)
{
	std::transform(sValue.begin(), sValue.end(), sValue.begin(), [](unsigned char iChar)
	{
		return static_cast<char>(std::tolower(iChar));
	});
	return sValue;
}
}

OI::Coro::Task ModelRoutes::Enter()
{
	while (m_bBusy)
	{
		co_await OI::Coro::yield(1);
	}
	m_bBusy = true;
}
void ModelRoutes::Leave()
{
	m_bBusy = false;
}
OI::Coro::Task ModelRoutes::EnsureLoaded()
{
	co_await Enter();
	try
	{
		{
			std::vector<OI::RpcData::ManagedModelRoute> vStored;
			co_await ArchiveMgr::Instance().SelectAll(vStored);
			const auto vBase = ModelService::BaseRoutes();
			std::map<std::string, OI::RpcData::ManagedModelRoute> mRows;
			for (auto& stRoute : vStored)
			{
				const auto sKey = Fold(stRoute.sId);
				const auto it = std::find_if(vBase.begin(), vBase.end(), [&](const auto& stBase)
				{
					return Fold(stBase.sId) == sKey;
				});
				// A static route can disappear from deployment configuration between restarts.
				if (stRoute.sSource == "static" && it == vBase.end())
				{
					continue;
				}
				RequestError::Check(stRoute.sIdFold == sKey && ((stRoute.sSource == "dynamic" && it == vBase.end()) || (it != vBase.end() && stRoute.sSource == it->sSource && stRoute.sId == it->sId)), 503, "模型线路配置冲突");
				RequestError::Check(mRows.emplace(sKey, std::move(stRoute)).second, 503, "模型线路编号冲突");
			}
			m_mRows = std::move(mRows);
		}
	}
	catch (...)
	{
		Leave();
		throw;
	}
	Leave();
}
std::vector<OI::RpcData::ManagedModelRoute> ModelRoutes::All()
{
	auto vRoutes = ModelService::BaseRoutes();
	for (auto& stRoute : vRoutes)
	{
		const auto it = m_mRows.find(Fold(stRoute.sId));
		if (it != m_mRows.end() && it->second.sSource != "dynamic")
		{
			stRoute.bEnabled = it->second.bEnabled;
			stRoute.iRevision = it->second.iRevision;
		}
	}
	for (const auto& [sId, stRoute] : m_mRows)
	{
		if (stRoute.sSource == "dynamic")
		{
			vRoutes.push_back(stRoute);
		}
	}
	return vRoutes;
}
bool ModelRoutes::Find(const std::string& sId, OI::RpcData::ManagedModelRoute& stResult)
{
	for (const auto& stRoute : All())
	{
		if (stRoute.sId == sId)
		{
			stResult = stRoute;
			return true;
		}
	}
	return false;
}
OI::Coro::TaskResult<ServiceStatus> ModelRoutes::List(OI::RpcData::ManagedModelRoutes& stResult)
{
	try
	{
		co_await EnsureLoaded();
		stResult.vRoutes = All();
		co_return ServiceStatus{};
	}
	catch (const std::exception& stError)
	{
		co_return ServiceStatus::FromException(stError);
	}
}
OI::Coro::TaskResult<ServiceStatus> ModelRoutes::Save(bool bCreate, const std::string& sId, const OI::RpcData::ManagedModelRoute& stInput, OI::RpcData::ManagedModelRoute& stResult)
{
	ServiceStatus stStatus;
	try
	{
		co_await EnsureLoaded();
		co_await Enter();
		try
		{
			const auto sFolded = Fold(stInput.sId);
			RequestError::Check(!stInput.sId.empty() && stInput.sId.size() <= 32 && std::all_of(stInput.sId.begin(), stInput.sId.end(), [](unsigned char iChar)
			{
				return (iChar >= 'a' && iChar <= 'z') || (iChar >= 'A' && iChar <= 'Z') || (iChar >= '0' && iChar <= '9') || iChar == '-' || iChar == '_';
			}),
			    400, "模型线路编号无效");
			auto vRoutes = All();
			const auto it = std::find_if(vRoutes.begin(), vRoutes.end(), [&](const auto& stRoute)
			{
				return Fold(stRoute.sId) == sFolded;
			});
			RequestError::Check(bCreate ? it == vRoutes.end() : it != vRoutes.end() && it->sId == sId && sId == stInput.sId, 409, "模型线路编号冲突或不存在");
			OI::RpcData::ManagedModelRoute stNext = stInput;
			stNext.sIdFold = sFolded;
			if (bCreate)
			{
				stNext.sSource = "dynamic";
				stNext.iRevision = 1;
			}
			else
			{
				const auto& stOld = *it;
				RequestError::Check(stInput.iRevision == stOld.iRevision, 409, "模型线路已变更，请刷新");
				stNext.sSource = stOld.sSource;
				stNext.iRevision = stOld.iRevision + 1;
				if (stOld.sSource != "dynamic")
				{
					RequestError::Check(stInput.sPlatformUrl == stOld.sPlatformUrl && stInput.sPlatformModel == stOld.sPlatformModel && stInput.sPersonalUrl == stOld.sPersonalUrl && stInput.sPersonalModel == stOld.sPersonalModel && stInput.bImages == stOld.bImages && stInput.bPdf == stOld.bPdf, 400, "内置或配置文件线路只能启停");
					stNext = stOld;
					stNext.bEnabled = stInput.bEnabled;
					++stNext.iRevision;
				}
				else if (stNext.sPlatformUrl != stOld.sPlatformUrl || stNext.sPersonalUrl != stOld.sPersonalUrl)
				{
					std::vector<OI::Db::Parameter> vParams{sId, sId};
					const auto stCounts = co_await ArchiveMgr::Instance().Query("SELECT (SELECT COUNT(*) FROM gateway_keys WHERE provider=?) AS gateway_count,(SELECT COUNT(*) FROM provider_keys WHERE provider=?) AS personal_count", std::move(vParams));
					const auto& stCount = stCounts.vRows.at(0);
					RequestError::Check(stNext.sPlatformUrl == stOld.sPlatformUrl || stCount.at("gateway_count").as_uint64() == 0, 409, "请先撤销该线路公共密钥");
					RequestError::Check(stNext.sPersonalUrl == stOld.sPersonalUrl || stCount.at("personal_count").as_uint64() == 0, 409, "请先撤销该线路所有个人密钥");
				}
			}
			stNext.sIdFold = sFolded;
			if (stNext.sSource == "dynamic")
			{
				RequestError::Check(ValidHttps(stNext.sPlatformUrl) && ValidHttps(stNext.sPersonalUrl) && !stNext.sPlatformModel.empty() && !stNext.sPersonalModel.empty() && stNext.sPlatformModel.size() <= 255 && stNext.sPersonalModel.size() <= 255, 400, "模型线路配置无效");
			}
			OI::Db::BoundSql stSql;
			OI::Db::Batch stBatch;
			if (bCreate || stInput.iRevision == 0)
			{
				RequestError::Check(OI::Db::BuildInsert(stNext.DbTableName(), stNext, stSql) == OI_OK, 500, "模型线路编码失败");
			}
			else
			{
				RequestError::Check(OI::Db::BuildUpdateByKey(stNext.DbTableName(), stNext, stSql) == OI_OK, 500, "模型线路编码失败");
				stSql.sSql += " AND revision=?";
				stSql.vParameters.emplace_back(stInput.iRevision);
				if (stNext.sSource == "dynamic")
				{
					stSql.sSql += " AND (platform_url=? OR NOT EXISTS (SELECT 1 FROM gateway_keys WHERE provider=?)) AND (personal_url=? OR NOT EXISTS (SELECT 1 FROM provider_keys WHERE provider=?))";
					stSql.vParameters.emplace_back(stNext.sPlatformUrl);
					stSql.vParameters.emplace_back(stNext.sId);
					stSql.vParameters.emplace_back(stNext.sPersonalUrl);
					stSql.vParameters.emplace_back(stNext.sId);
				}
			}
			stBatch.AddExpectAffected(1, std::move(stSql.sSql), std::move(stSql.vParameters));
			co_await ArchiveMgr::Instance().Transaction(std::move(stBatch), 409, "模型线路已变更，请刷新", "模型线路编号已存在");
			m_mRows[sFolded] = stNext;
			stResult = std::move(stNext);
		}
		catch (...)
		{
			Leave();
			throw;
		}
		Leave();
	}
	catch (const std::exception& stError)
	{
		stStatus = ServiceStatus::FromException(stError);
	}
	co_return stStatus;
}
