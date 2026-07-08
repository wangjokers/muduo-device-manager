set(DEVICE_AGENT_SOURCES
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
