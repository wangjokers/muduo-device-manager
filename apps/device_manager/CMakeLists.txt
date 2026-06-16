set(DEVICE_MANAGER_SOURCES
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
