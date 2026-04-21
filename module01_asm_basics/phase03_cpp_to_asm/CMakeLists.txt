cmake_minimum_required(VERSION 3.14)
project(phase03_cpp_to_asm CXX)
# mappings.cpp has its own standalone main for manual inspection
# verify.cpp includes all needed definitions for unit testing
add_executable(m01_p03_test verify.cpp)
target_link_libraries(m01_p03_test PRIVATE gtest gtest_main)
target_compile_options(m01_p03_test PRIVATE -O2 -g)
add_test(NAME phase03_cpp_asm COMMAND m01_p03_test)
