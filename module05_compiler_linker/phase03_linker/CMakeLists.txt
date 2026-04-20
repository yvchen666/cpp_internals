cmake_minimum_required(VERSION 3.14)
project(phase03_linker CXX)
add_executable(got_plt_demo got_plt_demo.cpp)
target_compile_options(got_plt_demo PRIVATE -O2 -g)
