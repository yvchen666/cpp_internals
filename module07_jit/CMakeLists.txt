cmake_minimum_required(VERSION 3.14)
project(module07_jit CXX)
set(CMAKE_CXX_STANDARD 11)

include(FetchContent)
FetchContent_Declare(googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.tar.gz)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

add_subdirectory(phase01_mmap_exec)
add_subdirectory(phase02_x86_encoding)
add_subdirectory(phase03_expr_jit)
add_subdirectory(phase04_reg_alloc)
add_subdirectory(phase05_mini_jit)
