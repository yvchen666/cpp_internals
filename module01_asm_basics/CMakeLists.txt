cmake_minimum_required(VERSION 3.14)
project(module01_asm_basics CXX ASM)
set(CMAKE_CXX_STANDARD 11)

include(FetchContent)
FetchContent_Declare(googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.tar.gz)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

add_subdirectory(phase01_registers)
add_subdirectory(phase02_calling_convention)
add_subdirectory(phase03_cpp_to_asm)
add_subdirectory(phase04_inline_asm)
add_subdirectory(phase05_libc_hotpaths)
