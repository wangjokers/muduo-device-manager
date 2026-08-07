function(add_muduo_example target source)
    add_executable(${target} ${source})
    target_link_libraries(${target} muduo_core ${LIBS})
    target_compile_options(${target} PRIVATE -std=c++11 -Wall)
endfunction()

add_muduo_example(testserver testserver.cc)
add_muduo_example(http_health_server http_health_server.cc)
add_muduo_example(framed_echo_server framed_echo_server.cc)
