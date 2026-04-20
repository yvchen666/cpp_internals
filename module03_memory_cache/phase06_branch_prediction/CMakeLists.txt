cmake_minimum_required(VERSION 3.14)
project(phase06_branch_prediction CXX)
add_executable(branch_bench branch_bench.cpp)
target_compile_options(branch_bench PRIVATE -O2 -march=native)
