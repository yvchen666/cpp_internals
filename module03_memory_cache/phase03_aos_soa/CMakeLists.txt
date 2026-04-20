cmake_minimum_required(VERSION 3.14)
project(phase03_aos_soa CXX)
add_executable(particles_bench particles.cpp)
target_compile_options(particles_bench PRIVATE -O2 -march=native)
