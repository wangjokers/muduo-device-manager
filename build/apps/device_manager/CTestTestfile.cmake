# CMake generated Testfile for 
# Source directory: /home/yiran/muduo/muduo-core/apps/device_manager
# Build directory: /home/yiran/muduo/muduo-core/build/apps/device_manager
# 
# This file includes the relevant testing commands required for 
# testing this directory and lists subdirectories to be tested as well.
add_test(device_message_codec_test "/home/yiran/muduo/muduo-core/build/apps/device_manager/device_message_codec_test")
set_tests_properties(device_message_codec_test PROPERTIES  _BACKTRACE_TRIPLES "/home/yiran/muduo/muduo-core/apps/device_manager/CMakeLists.txt;30;add_test;/home/yiran/muduo/muduo-core/apps/device_manager/CMakeLists.txt;0;")
add_test(device_manager_integration_test "/home/yiran/.pyenv/shims/python3" "/home/yiran/muduo/muduo-core/apps/device_manager/tests/integration_test.py" "--server" "/home/yiran/muduo/muduo-core/build/apps/device_manager/device_server" "--agent" "/home/yiran/muduo/muduo-core/build/apps/device_manager/mock_device_agent")
set_tests_properties(device_manager_integration_test PROPERTIES  TIMEOUT "45" _BACKTRACE_TRIPLES "/home/yiran/muduo/muduo-core/apps/device_manager/CMakeLists.txt;34;add_test;/home/yiran/muduo/muduo-core/apps/device_manager/CMakeLists.txt;0;")
