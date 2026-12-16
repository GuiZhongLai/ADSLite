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
  ${CMAKE_SOURCE_DIR}/backend/AdsRegistryService.cpp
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

find_package(Threads REQUIRED)

function(adslite_add_unit_test target_name source_file)
  add_executable(${target_name}
    ${source_file}
    ${ADSLITE_TEST_IMPL_SOURCES}
  )

  target_include_directories(${target_name} PRIVATE
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/backend
    ${CMAKE_SOURCE_DIR}/standalone
  )

  target_link_libraries(${target_name} PRIVATE Threads::Threads)
  # 仅测试目标启用测试辅助符号（如 AdsLiteDebugHasNotifyDispatcher），库目标不定义。
  target_compile_definitions(${target_name} PRIVATE ADSLITE_TEST_BUILD)

  if(MSVC)
    target_compile_options(${target_name} PRIVATE /utf-8)
  endif()

  if(WIN32)
    # 源文件编入测试 exe 时使用 dllexport，避免头文件默认 dllimport 导致链接失败。
    target_compile_definitions(${target_name} PRIVATE ADS_LITE_BUILD_DLL)
    # 测试不依赖 TwinCAT 导入库；与禁用 TwinCAT 的库构建一致。
    target_compile_definitions(${target_name} PRIVATE ADSLITE_TWINCAT_ENABLED=0)
    target_link_libraries(${target_name} PRIVATE ws2_32 iphlpapi)
  endif()

  add_test(NAME ${target_name} COMMAND ${target_name})
endfunction()

adslite_add_unit_test(test_init_routing_ex test_init_routing_ex.cpp)
adslite_add_unit_test(test_device_notification test_device_notification.cpp)
adslite_add_unit_test(test_notification_mock_ams test_notification_mock_ams.cpp)
adslite_add_unit_test(test_registry_service test_registry_service.cpp)
