cmake_minimum_required(VERSION 3.14)
project(module03_memory_cache CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Common compile flags
add_compile_options(-O2 -march=native -g)

add_subdirectory(phase01_cache_latency)
add_subdirectory(phase02_locality)
add_subdirectory(phase03_aos_soa)
add_subdirectory(phase04_false_sharing)
add_subdirectory(phase05_alignment)
add_subdirectory(phase06_branch_prediction)
add_subdirectory(phase07_prefetch)
