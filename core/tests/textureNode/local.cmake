# allCoreTests does not merge per-test addons.make files.
if(NOT TARGET tcxHap)
    add_subdirectory("${TRUSSC_DIR}/../addons/tcxHap" "${CMAKE_BINARY_DIR}/textureNode-hap")
endif()
target_link_libraries(${PROJECT_NAME} PRIVATE tcxHap)

# Exercise real TextureNode rendering without an X server on Linux/Mesa.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_library(TC_TEXTURE_NODE_EGL_LIBRARY EGL)
    find_path(TC_TEXTURE_NODE_EGL_INCLUDE EGL/egl.h)
    if(TC_TEXTURE_NODE_EGL_LIBRARY AND TC_TEXTURE_NODE_EGL_INCLUDE)
        target_compile_definitions(${PROJECT_NAME} PRIVATE TC_TEXTURE_NODE_EGL)
        target_include_directories(${PROJECT_NAME} PRIVATE ${TC_TEXTURE_NODE_EGL_INCLUDE})
        target_link_libraries(${PROJECT_NAME} PRIVATE ${TC_TEXTURE_NODE_EGL_LIBRARY})
    endif()
endif()
