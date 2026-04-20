cmake_minimum_required(VERSION 3.14)
project(phase01_pipeline CXX)
# This phase uses Makefile, not cmake targets
# But we add a custom target so it shows up in the build
add_custom_target(phase01_pipeline_demo
    COMMAND make pipeline
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "Running pipeline demo"
)
