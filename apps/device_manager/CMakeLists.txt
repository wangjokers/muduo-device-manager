set(DEVICE_MANAGER_SOURCES
    BaselineLoader.cc
    ConfigDiffEngine.cc
    ConfigSnapshotProtocol.cc
    DeviceMessageCodec.cc
    DeviceProtocol.cc
    DeviceRegistry.cc
    DeviceServer.cc
    DeviceSession.cc
)

add_library(device_manager_core STATIC ${DEVICE_MANAGER_SOURCES})
target_include_directories(device_manager_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/include
)
target_link_libraries(device_manager_core muduo_core ${LIBS})
target_compile_options(device_manager_core PRIVATE -Wall -Wextra)

add_executable(device_server device_server_main.cc)
target_link_libraries(device_server device_manager_core muduo_core ${LIBS})
target_compile_options(device_server PRIVATE -Wall -Wextra)

add_executable(mock_device_agent mock_device_agent.cc DeviceProtocol.cc)
target_include_directories(mock_device_agent PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(mock_device_agent ${LIBS})
target_compile_options(mock_device_agent PRIVATE -Wall -Wextra)

add_executable(device_message_codec_test tests/DeviceMessageCodecTest.cc)
target_link_libraries(device_message_codec_test device_manager_core muduo_core ${LIBS})
target_compile_options(device_message_codec_test PRIVATE -Wall -Wextra)

add_test(NAME device_message_codec_test COMMAND device_message_codec_test)

add_executable(
    config_snapshot_protocol_test
    tests/ConfigSnapshotProtocolTest.cc
)
target_link_libraries(
    config_snapshot_protocol_test
    device_manager_core
    muduo_core
    ${LIBS}
)
target_compile_options(config_snapshot_protocol_test PRIVATE -Wall -Wextra)

add_test(
    NAME config_snapshot_protocol_test
    COMMAND config_snapshot_protocol_test
)

add_executable(
    baseline_loader_test
    tests/BaselineLoaderTest.cc
)
target_link_libraries(
    baseline_loader_test
    device_manager_core
    muduo_core
    ${LIBS}
)
target_compile_options(baseline_loader_test PRIVATE -Wall -Wextra)

add_test(
    NAME baseline_loader_test
    COMMAND baseline_loader_test
)

add_executable(
    config_diff_engine_test
    tests/ConfigDiffEngineTest.cc
)
target_link_libraries(
    config_diff_engine_test
    device_manager_core
    muduo_core
    ${LIBS}
)
target_compile_options(config_diff_engine_test PRIVATE -Wall -Wextra)

add_test(
    NAME config_diff_engine_test
    COMMAND config_diff_engine_test
)

add_executable(timer_queue_test tests/TimerQueueTest.cc)
target_link_libraries(timer_queue_test muduo_core ${LIBS})
target_compile_options(timer_queue_test PRIVATE -Wall -Wextra)

add_test(NAME timer_queue_test COMMAND timer_queue_test)

add_executable(cross_thread_send_test tests/CrossThreadSendTest.cc)
target_link_libraries(cross_thread_send_test muduo_core ${LIBS})
target_compile_options(cross_thread_send_test PRIVATE -Wall -Wextra)

add_test(NAME cross_thread_send_test COMMAND cross_thread_send_test)
set_tests_properties(cross_thread_send_test PROPERTIES TIMEOUT 10)

add_executable(device_server_timeout_test tests/DeviceServerTimeoutTest.cc)
target_link_libraries(device_server_timeout_test device_manager_core muduo_core ${LIBS})
target_compile_options(device_server_timeout_test PRIVATE -Wall -Wextra)

add_test(NAME device_server_timeout_test COMMAND device_server_timeout_test)
set_tests_properties(device_server_timeout_test PROPERTIES TIMEOUT 10)

add_executable(device_status_report_test tests/DeviceStatusReportTest.cc)
target_link_libraries(device_status_report_test device_manager_core muduo_core ${LIBS})
target_compile_options(device_status_report_test PRIVATE -Wall -Wextra)

add_test(NAME device_status_report_test COMMAND device_status_report_test)
set_tests_properties(device_status_report_test PROPERTIES TIMEOUT 15)

add_executable(
    device_config_snapshot_test
    tests/DeviceConfigSnapshotTest.cc
)
target_link_libraries(
    device_config_snapshot_test
    device_manager_core
    muduo_core
    ${LIBS}
)
target_compile_options(device_config_snapshot_test PRIVATE -Wall -Wextra)

add_test(
    NAME device_config_snapshot_test
    COMMAND device_config_snapshot_test
)
set_tests_properties(device_config_snapshot_test PROPERTIES TIMEOUT 15)

find_program(PYTHON3_EXECUTABLE NAMES python3)
if(PYTHON3_EXECUTABLE)
    add_test(
        NAME device_manager_integration_test
        COMMAND ${PYTHON3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration_test.py
            --server $<TARGET_FILE:device_server>
            --agent $<TARGET_FILE:mock_device_agent>
    )
    set_tests_properties(device_manager_integration_test PROPERTIES TIMEOUT 45)
endif()
