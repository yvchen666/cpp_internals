cmake_minimum_required(VERSION 3.14)
project(phase07_prefetch CXX)
add_executable(prefetch_demo prefetch_demo.cpp)
target_compile_options(prefetch_demo PRIVATE -O2 -march=native)
