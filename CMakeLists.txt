cmake_minimum_required(VERSION 3.14)
project(cpp_internals CXX ASM)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_compile_options(-Wall -Wextra)
enable_testing()

# ── FetchContent: Google Test (shared by all modules) ──────────────────────
include(FetchContent)
FetchContent_Declare(googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

# ── Modules ────────────────────────────────────────────────────────────────
add_subdirectory(module01_asm_basics)
add_subdirectory(module02_cpp_cost)
add_subdirectory(module03_memory_cache)
add_subdirectory(module04_simd)
add_subdirectory(module05_compiler_linker)
add_subdirectory(module06_os_interface)
add_subdirectory(module07_jit)
