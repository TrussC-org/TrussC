cmake_minimum_required(VERSION 3.20)
project(transparentWindow)
set(TRUSSC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../..")
include("${TRUSSC_DIR}/cmake/trussc_app.cmake")
trussc_app()
# Keep each backend's browser assets together, so WGPU and GLES3 can coexist.
set_target_properties(transparentWindow PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_BINARY_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_BINARY_DIR}")
if(EMSCRIPTEN)
    configure_file(index.html index.html COPYONLY)
endif()
