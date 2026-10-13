set(DEVICE_AGENT_SOURCES
    ConfigSnapshotAdapter.cc
    NetworkStatus.cc
    SystemStatus.cc
)

add_library(device_agent_core STATIC ${DEVICE_AGENT_SOURCES})
target_include_directories(device_agent_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/apps/device_manager
)
target_compile_options(device_agent_core PRIVATE -Wall -Wextra)

add_executable(
    raspi_device_agent
    raspi_device_agent.cc
    ${CMAKE_SOURCE_DIR}/apps/device_manager/ConfigSnapshotProtocol.cc
    ${CMAKE_SOURCE_DIR}/apps/device_manager/DeviceProtocol.cc
)
target_include_directories(raspi_device_agent PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/apps/device_manager
)
target_link_libraries(raspi_device_agent device_agent_core ${LIBS})
target_compile_options(raspi_device_agent PRIVATE -Wall -Wextra)

add_executable(
    system_status_test
    tests/SystemStatusTest.cc
)
target_link_libraries(system_status_test device_agent_core ${LIBS})
target_compile_options(system_status_test PRIVATE -Wall -Wextra)

add_test(NAME system_status_test COMMAND system_status_test)

add_executable(
    network_status_test
    tests/NetworkStatusTest.cc
)
target_link_libraries(network_status_test device_agent_core ${LIBS})
target_compile_options(network_status_test PRIVATE -Wall -Wextra)

add_test(NAME network_status_test COMMAND network_status_test)

find_program(PYTHON3_EXECUTABLE NAMES python3)
if(PYTHON3_EXECUTABLE)
    add_test(
        NAME raspi_config_snapshot_integration_test
        COMMAND
            ${PYTHON3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/RaspiConfigSnapshotIntegrationTest.py
            --server $<TARGET_FILE:device_server>
            --agent $<TARGET_FILE:raspi_device_agent>
    )
    set_tests_properties(
        raspi_config_snapshot_integration_test
        PROPERTIES TIMEOUT 15
    )
    set_tests_properties(raspi_config_snapshot_integration_test PROPERTIES
        ENVIRONMENT "TMPDIR=${CMAKE_BINARY_DIR}/test-tmp")
endif()
