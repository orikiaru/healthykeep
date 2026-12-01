
cmake_minimum_required(VERSION 2.6)

###### healthykeep CMake文件 ######

#设置可执行程序依赖的源文件
set(MODULE_SRCS 
        src/main.cpp
        src/auth.cpp
        src/archive.cpp
        src/source_store.cpp
        src/metrics.cpp
        src/standards.cpp
        src/report_write.cpp
        src/deepseek_files.cpp
        src/models.cpp
        src/recognition_stream.cpp
        src/provider_key.cpp
        src/support.cpp
    )
#可执行程序
add_executable(healthykeep ${MODULE_SRCS})
include(oi_module_components.cmake)

#头文件目录
target_include_directories(healthykeep
    PUBLIC
		inc
)

set(SINGLE_THREAD TRUE)

#链接base,net,proto,timer,logger
if(MSVC)
	if(SINGLE_THREAD)
		target_link_libraries(healthykeep PUBLIC http_static ${BASE_LIBS})
		target_compile_definitions(healthykeep PUBLIC _SINGLE_THREAD_)
	else()
		target_link_libraries(healthykeep PUBLIC http_m_static ${BASE_M_LIBS})
	endif()
else()
	if(SINGLE_THREAD)
		target_link_libraries(healthykeep PUBLIC -Wl,--start-group http_static ${BASE_LIBS} -Wl,--end-group)
		target_compile_definitions(healthykeep PUBLIC _SINGLE_THREAD_)
	else()
		target_link_libraries(healthykeep PUBLIC -Wl,--start-group http_m_static ${BASE_M_LIBS} -Wl,--end-group)
		target_link_libraries(healthykeep PUBLIC pthread)
	endif()
endif()

find_path(CURL_INCLUDE_DIR curl/curl.h REQUIRED)
find_library(HEALTHYKEEP_CURL_LIBRARY NAMES curl libcurl.so.4 REQUIRED)
target_include_directories(healthykeep PRIVATE ${CURL_INCLUDE_DIR})
target_link_libraries(healthykeep PRIVATE ${HEALTHYKEEP_CURL_LIBRARY})

# 指标数值比较与访问码摘要使用 OpenSSL。
if(TARGET oi_sdk_ssl)
    target_link_libraries(healthykeep PRIVATE oi_sdk_ssl)
else()
    find_package(OpenSSL REQUIRED COMPONENTS Crypto)
    target_link_libraries(healthykeep PRIVATE OpenSSL::Crypto)
endif()
