cmake_minimum_required(VERSION 3.14)
project(module02_cpp_cost CXX)
set(CMAKE_CXX_STANDARD 11)

include(FetchContent)
FetchContent_Declare(googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.tar.gz)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

add_compile_options(-O2 -g)

add_subdirectory(phase01_value_ref_ptr)
add_subdirectory(phase02_vtable)
add_subdirectory(phase03_template)
add_subdirectory(phase04_exception)
add_subdirectory(phase05_move_rvo)
add_subdirectory(phase06_memory_model)
