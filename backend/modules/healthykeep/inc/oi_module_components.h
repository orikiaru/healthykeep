// Generated from module.proto.
#pragma once
#include "oi_base.h"
#include <cstdio>
#include "healthserver.h"

class ModuleComponents
{
  public:
    static int32_t Start()
    {
        int32_t iCode;

        iCode = HealthServer::GetInstance().Init();
        if (iCode != OI_OK)
        {
            fprintf(stderr, "HealthServer Init failed: code=%d\n", iCode);
            return iCode;
        }
        iCode = HealthServer::GetInstance().StartServer();
        if (iCode != OI_OK)
        {
            fprintf(stderr, "HealthServer StartServer failed: code=%d\n", iCode);
            return iCode;
        }
        return OI_OK;
    }
};
