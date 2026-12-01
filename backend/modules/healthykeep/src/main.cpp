#include <stdio.h>
#include "oi_net.h"
#include "oi_base.h"
#include "oi_module_components.h"

int main(int argc, char* argv[])
{
    //加载模块配置，初始化线程池、定时器、IO复用
    int32_t iCode = ::OI::Base::StartFramework("../config/healthykeep.toml", argc, argv);
    if (iCode != OI_OK)
    {
        fprintf(stderr, "StartFramework failed: code=%d\n", iCode);
        return iCode;
    }

    return ::OI::Base::RunFramework([]() -> int32_t
    {
        int32_t iCode = ::OI::Log::Init();
        if (iCode != OI_OK)
        {
            fprintf(stderr, "Log Init failed: code=%d\n", iCode);
            return iCode;
        }
        return ModuleComponents::Start();
    });
}
        