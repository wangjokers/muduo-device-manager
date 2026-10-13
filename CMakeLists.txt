#设置最低版本和项目名称
cmake_minimum_required(VERSION 3.0)
project(muduo-core) #锁定项目的工作目录

#设置全局的c++标准
set (CMAKE_CXX_STANDARD 11) 
set (CMAKE_CXX_STANDARD_REQUIRED True)

enable_testing()

# Keep every generated library inside the selected out-of-source build tree.
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
#设置全局链接库
set(LIBS
    pthread
)

#添加子目录
add_subdirectory(src)
add_subdirectory(example)
add_subdirectory(apps/device_manager)
add_subdirectory(apps/device_agent)

add_executable(logger_concurrency_test tests/LoggerConcurrencyTest.cc)
target_link_libraries(logger_concurrency_test muduo_core ${LIBS})
add_test(NAME logger_concurrency_test COMMAND logger_concurrency_test)
set_tests_properties(logger_concurrency_test PROPERTIES TIMEOUT 20)
