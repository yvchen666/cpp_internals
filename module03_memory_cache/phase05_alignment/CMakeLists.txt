cmake_minimum_required(VERSION 3.14)
project(phase05_alignment CXX)
add_executable(alignment_demo alignment.cpp)
target_compile_options(alignment_demo PRIVATE -O2 -march=native)
