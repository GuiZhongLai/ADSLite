# 将库实现源文件直接编入测试程序，避免依赖 Windows DLL 未导出的内部符号。
# 不链接共享库 ADSLite，也不把内部符号加入公开 API / DLL 导出表。
set(ADSLITE_TEST_IMPL_SOURCES
  ${CMAKE_SOURCE_DIR}/AdsLiteAPI.cpp
  ${CMAKE_SOURCE_DIR}/backend/StandaloneBackend.cpp
  ${CMAKE_SOURCE_DIR}/backend/BroadcastDiscovery.cpp
  ${CMAKE_SOURCE_DIR}/backend/BackendSelector.cpp
  ${CMAKE_SOURCE_DIR}/backend/BackendServices.cpp
  ${CMAKE_SOURCE_DIR}/backend/TwinCATBackend.cpp
  ${CMAKE_SOURCE_DIR}/backend/NetworkUtils.cpp
  ${CMAKE_SOURCE_DIR}/backend/AdsFileService.cpp
  ${CMAKE_SOURCE_DIR}/backend/AdsStartProcessService.cpp
  ${CMAKE_SOURCE_DIR}/backend/AdsECatService.cpp
  ${CMAKE_SOURCE_DIR}/backend/TargetSystemInfo.cpp
  ${CMAKE_SOURCE_DIR}/standalone/AdsLiteLib.cpp
  ${CMAKE_SOURCE_DIR}/standalone/Sockets.cpp
  ${CMAKE_SOURCE_DIR}/standalone/Log.cpp
  ${CMAKE_SOURCE_DIR}/standalone/Frame.cpp
  ${CMAKE_SOURCE_DIR}/standalone/AmsRouter.cpp
  ${CMAKE_SOURCE_DIR}/standalone/AmsConnection.cpp
  ${CMAKE_SOURCE_DIR}/standalone/AmsPort.cpp
  ${CMAKE_SOURCE_DIR}/standalone/NotificationDispatcher.cpp
)

add_executable(test_init_routing_ex
  test_init_routing_ex.cpp
  ${ADSLITE_TEST_IMPL_SOURCES}
)

target_include_directories(test_init_routing_ex PRIVATE
  ${CMAKE_SOURCE_DIR}
  ${CMAKE_SOURCE_DIR}/backend
  ${CMAKE_SOURCE_DIR}/standalone
)

find_package(Threads REQUIRED)
target_link_libraries(test_init_routing_ex PRIVATE Threads::Threads)

if(MSVC)
  target_compile_options(test_init_routing_ex PRIVATE /utf-8)
endif()

if(WIN32)
  # 源文件编入测试 exe 时使用 dllexport，避免头文件默认 dllimport 导致链接失败。
  target_compile_definitions(test_init_routing_ex PRIVATE ADS_LITE_BUILD_DLL)
  # 测试不依赖 TwinCAT 导入库；与禁用 TwinCAT 的库构建一致。
  target_compile_definitions(test_init_routing_ex PRIVATE ADSLITE_TWINCAT_ENABLED=0)
  target_link_libraries(test_init_routing_ex PRIVATE ws2_32 iphlpapi)
endif()

add_test(NAME test_init_routing_ex COMMAND test_init_routing_ex)
