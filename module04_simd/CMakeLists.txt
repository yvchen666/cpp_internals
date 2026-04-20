cmake_minimum_required(VERSION 3.14)
project(module04_simd CXX)
set(CMAKE_CXX_STANDARD 11)

include(FetchContent)
FetchContent_Declare(googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.tar.gz)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

# Check AVX2 support
include(CheckCXXCompilerFlag)
check_cxx_compiler_flag("-mavx2" HAVE_AVX2)

add_subdirectory(phase01_sse2)
add_subdirectory(phase02_avx2)
add_subdirectory(phase03_auto_vectorize)
add_subdirectory(phase04_intrinsic_vs_asm)
add_subdirectory(phase05_matmul)
add_subdirectory(phase06_image_processing)
