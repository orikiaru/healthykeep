#pragma once
#include "app.h"
#include "oi_coro.h"
#include "oi_rpcdata_managedmodelroute.h"
#include "oi_rpcdata_managedmodelroutes.h"
#include <map>
#include <string>
#include <vector>

class ModelRoutes
{
  public:
	static OI::Coro::Task EnsureLoaded();
	static OI::Coro::Task Enter();
	static void Leave();
	static std::vector<OI::RpcData::ManagedModelRoute> All();
	static bool Find(const std::string& sId, OI::RpcData::ManagedModelRoute& stResult);
	static OI::Coro::TaskResult<ServiceStatus> List(OI::RpcData::ManagedModelRoutes& stResult);
	static OI::Coro::TaskResult<ServiceStatus> Save(bool bCreate, const std::string& sId, const OI::RpcData::ManagedModelRoute& stInput, OI::RpcData::ManagedModelRoute& stResult);

  private:
	static bool m_bBusy;
	static std::map<std::string, OI::RpcData::ManagedModelRoute> m_mRows;
};
