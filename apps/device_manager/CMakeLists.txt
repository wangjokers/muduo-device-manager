set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    web/index.html web/app.css web/app.js)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/web/index.html" WEB_INDEX)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/web/app.css" WEB_CSS)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/web/app.js" WEB_JS)
configure_file(WebAssets.h.in WebAssets.h @ONLY)
set(DEVICE_MANAGER_SOURCES
    ManagementState.cc
    ManagementHttp.cc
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
    ${CMAKE_CURRENT_BINARY_DIR}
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
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/test-tmp")
set_tests_properties(baseline_loader_test PROPERTIES
    ENVIRONMENT "TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")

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
    set_tests_properties(device_manager_integration_test PROPERTIES
        ENVIRONMENT "TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")
endif()

add_executable(management_state_test tests/ManagementStateTest.cc)
target_link_libraries(management_state_test device_manager_core ${LIBS})
add_test(NAME management_state_test COMMAND management_state_test)
set_tests_properties(management_state_test PROPERTIES TIMEOUT 20)
if(PYTHON3_EXECUTABLE)
    add_test(NAME management_web_integration_test
        COMMAND ${PYTHON3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/ManagementWebIntegrationTest.py
        --server $<TARGET_FILE:device_server>
        --agent $<TARGET_FILE:raspi_device_agent>
        --output ${CMAKE_BINARY_DIR}/web-test-evidence)
    set_tests_properties(management_web_integration_test PROPERTIES TIMEOUT 60)
endif()
