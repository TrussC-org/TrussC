# Header-level noise regression test; no graphics or core library required.
cmake_minimum_required(VERSION 3.16)
project(noiseOverloads CXX)
add_executable(noiseOverloads main.cpp)
target_include_directories(noiseOverloads PRIVATE ../../include)
target_compile_features(noiseOverloads PRIVATE cxx_std_20)
if(MSVC)
    target_compile_options(noiseOverloads PRIVATE /W4 /WX /utf-8)
else()
    target_compile_options(noiseOverloads PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
# tcMath.h's existing multidimensional zero initialization triggers Clang's
# missing-braces warning; keep the remaining warnings (including deprecations).
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(noiseOverloads PRIVATE -Wno-missing-braces)
endif()
enable_testing()
add_test(NAME noiseOverloads COMMAND noiseOverloads)

configure_file(diagnostics.cmake.in diagnostics/CMakeLists.txt @ONLY)
# build_all.py runs the binary directly; enforce diagnostics during configure too.
add_subdirectory(${CMAKE_CURRENT_BINARY_DIR}/diagnostics
    ${CMAKE_CURRENT_BINARY_DIR}/diagnostics-build)
add_test(NAME noiseOverloadDiagnostics
    COMMAND ${CMAKE_COMMAND}
        -S ${CMAKE_CURRENT_BINARY_DIR}/diagnostics
        -B ${CMAKE_CURRENT_BINARY_DIR}/diagnostics-build
        -G "${CMAKE_GENERATOR}"
        "-DCMAKE_CXX_COMPILER:FILEPATH=${CMAKE_CXX_COMPILER}"
        "-DCMAKE_CXX_FLAGS:STRING=${CMAKE_CXX_FLAGS}"
        "-DCMAKE_TOOLCHAIN_FILE:FILEPATH=${CMAKE_TOOLCHAIN_FILE}")
