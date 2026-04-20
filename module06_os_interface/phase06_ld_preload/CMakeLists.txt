cmake_minimum_required(VERSION 3.14)
project(phase06_ld_preload CXX)

# Build the hook as a shared library
add_library(malloc_hook SHARED malloc_hook.cpp)
target_link_libraries(malloc_hook PRIVATE dl)
target_compile_options(malloc_hook PRIVATE -O2 -fPIC)

# Build the test application
add_executable(test_app test_app.cpp)
target_compile_options(test_app PRIVATE -O2)
