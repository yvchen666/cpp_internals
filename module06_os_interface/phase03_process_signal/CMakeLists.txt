cmake_minimum_required(VERSION 3.14)
project(phase03_process_signal CXX)
add_executable(signal_demo signal_demo.cpp)
target_compile_options(signal_demo PRIVATE -O0 -g)
# Note: this program intentionally segfaults (caught by handler)
# Run manually: ./signal_demo
