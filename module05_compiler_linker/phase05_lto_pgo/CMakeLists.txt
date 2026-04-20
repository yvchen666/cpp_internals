cmake_minimum_required(VERSION 3.14)
project(phase05_lto_pgo CXX)
# See Makefile for LTO/PGO build instructions
add_executable(no_lto_demo a.cpp b.cpp)
add_executable(lto_demo a.cpp b.cpp)
target_compile_options(no_lto_demo PRIVATE -O2)
target_compile_options(lto_demo PRIVATE -O2 -flto)
target_link_options(lto_demo PRIVATE -flto)
