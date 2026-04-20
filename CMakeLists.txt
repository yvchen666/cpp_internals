cmake_minimum_required(VERSION 3.14)
project(cpp_internals CXX ASM)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Global compile options
add_compile_options(-Wall -Wextra)

# All 7 modules
add_subdirectory(module01_asm_basics)
add_subdirectory(module02_cpp_cost)
add_subdirectory(module03_memory_cache)
add_subdirectory(module04_simd)
add_subdirectory(module05_compiler_linker)
add_subdirectory(module06_os_interface)
add_subdirectory(module07_jit)

# Enable CTest
enable_testing()
