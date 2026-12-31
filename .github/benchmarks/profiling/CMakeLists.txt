cmake_minimum_required(VERSION 3.20)
project(profiler-benchmark)
if(NOT TRUSSC_DIR)
    get_filename_component(TRUSSC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../core" ABSOLUTE)
endif()
include("${TRUSSC_DIR}/cmake/trussc_app.cmake")
trussc_app(NAME profiler-benchmark)
set_target_properties(profiler-benchmark PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}/bin")
if(EXISTS "${TRUSSC_DIR}/include/tc/utils/tcProfiler.h")
    target_compile_definitions(profiler-benchmark PRIVATE TC_BENCH_PROFILE_API=1)
endif()
