cmake_minimum_required(VERSION 3.14)
project(module06_os_interface CXX ASM)
set(CMAKE_CXX_STANDARD 11)

include(FetchContent)
FetchContent_Declare(googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.tar.gz)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

add_subdirectory(phase01_syscall)
add_subdirectory(phase02_mmap_allocator)
add_subdirectory(phase03_process_signal)
add_subdirectory(phase04_thread_sync)
add_subdirectory(phase05_stack_unwind)
add_subdirectory(phase06_ld_preload)
