cmake_minimum_required(VERSION 3.14)
project(phase02_vtable CXX)
add_executable(phase02_test test.cpp)
target_link_libraries(phase02_test PRIVATE gtest gtest_main)
target_compile_options(phase02_test PRIVATE -O0 -g)  # O0 to see vtable clearly
add_test(NAME phase02_vtable COMMAND phase02_test)
