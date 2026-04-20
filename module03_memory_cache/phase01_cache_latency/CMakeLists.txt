cmake_minimum_required(VERSION 3.14)
project(phase01_cache_latency CXX)
add_executable(latency_bench latency_bench.cpp)
target_compile_options(latency_bench PRIVATE -O2 -march=native)
