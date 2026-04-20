cmake_minimum_required(VERSION 3.14)
project(phase01_registers CXX ASM)

# Test executable
add_executable(phase01_test test.cpp basics.s)
target_link_libraries(phase01_test PRIVATE gtest gtest_main)
target_compile_options(phase01_test PRIVATE -g)

# Allow running with: ctest or ./phase01_test
add_test(NAME phase01_registers COMMAND phase01_test)
