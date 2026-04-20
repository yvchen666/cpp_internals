cmake_minimum_required(VERSION 3.14)
project(phase02_locality CXX)
add_executable(matrix_bench matrix.cpp)
target_compile_options(matrix_bench PRIVATE -O2 -march=native)
