cmake_minimum_required(VERSION 3.14)
project(phase06_debug_info CXX)
add_executable(debug_demo debug_demo.cpp)
target_compile_options(debug_demo PRIVATE -O0 -g3 -gdwarf-4)
