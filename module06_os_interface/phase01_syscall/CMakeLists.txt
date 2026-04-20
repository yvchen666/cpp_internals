cmake_minimum_required(VERSION 3.14)
project(phase01_syscall CXX ASM)

# Assemble the pure-asm hello (links without libc)
add_executable(hello_syscall hello_syscall.s)
set_target_properties(hello_syscall PROPERTIES
    LINK_FLAGS "-nostdlib -static")

# C++ test using inline asm syscalls
add_executable(test_syscall test_syscall.cpp)
target_link_libraries(test_syscall PRIVATE gtest gtest_main)
target_compile_options(test_syscall PRIVATE -O2)
add_test(NAME phase01_syscall COMMAND test_syscall)
