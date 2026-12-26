# Only for running this fixture against main, which has no atexit state.
option(TC_DIRECT_EXIT_GPU_MAIN_COMPARISON "Build the same GPU fixture against main without the counter" OFF)
if(TC_DIRECT_EXIT_GPU_MAIN_COMPARISON)
    target_compile_definitions(${PROJECT_NAME} PRIVATE TC_DIRECT_EXIT_GPU_MAIN_COMPARISON)
endif()
# Wrap real Linux native binds in this binary, including unbinding calls.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID AND NOT TC_DIRECT_EXIT_GPU_MAIN_COMPARISON)
    if(TC_GRAPHICS_BACKEND STREQUAL "GLES3")
        target_link_options(${PROJECT_NAME} PRIVATE "LINKER:--wrap=eglMakeCurrent")
    elseif(TC_GRAPHICS_BACKEND STREQUAL "GLCORE")
        target_link_options(${PROJECT_NAME} PRIVATE
            "LINKER:--wrap=glXMakeCurrent" "LINKER:--wrap=glXMakeContextCurrent")
    endif()
endif()
