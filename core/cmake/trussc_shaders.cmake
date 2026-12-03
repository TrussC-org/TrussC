# =============================================================================
# trussc_shaders.cmake - shader compilation with sokol-shdc
# =============================================================================
#
# Usage:
#   trussc_compile_shaders(<target> <source dir> [OUTPUT_DIR <dir>])
#
# Name sources using dispatch or storage buffers *.compute.glsl to select
# compute targets (GLES 310ES), including vertex/fragment-only programs.
# Plain *.glsl graphics sources keep GLES 300ES, including WebGL2.
# Compiles every *.glsl under <source dir> (recursively) with sokol-shdc into
# <name>.glsl.h, next to the source, or in OUTPUT_DIR when given. The INTERFACE
# library <target>_shaders carries the output include directory and a dependency
# on <target>_shaders_gen, which builds the headers. Consumers link the library
# to inherit both. The library exists even when <source dir> has no *.glsl.
#
# Used by core (built-in shaders), trussc_app() (src/ of the app) and addons
# (e.g. tcxHap, tcxLut).
# =============================================================================

include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/tc_acquire_shdc.cmake")

function(trussc_compile_shaders _TC_TARGET _TC_SOURCE_DIR)
    cmake_parse_arguments(_TC_SHADERS "" "OUTPUT_DIR" "" ${ARGN})

    add_library(${_TC_TARGET}_shaders INTERFACE)
    if(_TC_SHADERS_OUTPUT_DIR)
        set(_TC_SHADER_INCLUDE_DIR "${_TC_SHADERS_OUTPUT_DIR}")
    else()
        set(_TC_SHADER_INCLUDE_DIR "${_TC_SOURCE_DIR}")
    endif()
    target_include_directories(${_TC_TARGET}_shaders INTERFACE "${_TC_SHADER_INCLUDE_DIR}")

    # CONFIGURE_DEPENDS: an existing build tree re-globs on each build, so a
    # newly added shader gets its sokol-shdc command (and its header) without
    # a manual reconfigure (#366).
    file(GLOB_RECURSE _TC_SHADER_SOURCES CONFIGURE_DEPENDS "${_TC_SOURCE_DIR}/*.glsl")
    if(NOT _TC_SHADER_SOURCES)
        return()
    endif()

    # Select sokol-shdc binary based on host platform
    # sokol-tools-bin master HEAD when pinned (2026-11-10T18:18:51Z), including the
    # metal_sim and wgsl outputs used below. Update the commit and all five
    # hashes together; record the version in docs/LICENSE.md.
    set(_TC_SOKOL_SHDC_COMMIT "2428a421bb4c2d765c43cb77167b6e1d6e0d498f")
    set(_TC_SOKOL_SHDC_SHA256_osx "b27a6cf91b95774829e72896bd824307efd1ad7c7ea92fd1a347f30c0f176d2e")
    set(_TC_SOKOL_SHDC_SHA256_osx_arm64 "fb4491a0386db41944544075061e35f5dfdd960155f10ebd0a84059803ddb770")
    set(_TC_SOKOL_SHDC_SHA256_linux "f1a5b91e55696d4e4f615b5d1cf524ac2636fc9a052dac6d568d448e2af86b39")
    set(_TC_SOKOL_SHDC_SHA256_linux_arm64 "df5241ba3140afc30e816e0bff1309eaa25b6e3e022166d3297d056770f6f686")
    set(_TC_SOKOL_SHDC_SHA256_win32 "5faecfe8dd5efcc6e8453d2ae631aeb389e37fb0c4dcb70e5dc9178b8e20f5d9")
    set(_TC_SOKOL_SHDC_BASE_URL "https://raw.githubusercontent.com/floooh/sokol-tools-bin/${_TC_SOKOL_SHDC_COMMIT}/bin")
    if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin")
        if(CMAKE_HOST_SYSTEM_PROCESSOR STREQUAL "arm64")
            set(_TC_SOKOL_SHDC_DIR "osx_arm64")
        else()
            set(_TC_SOKOL_SHDC_DIR "osx")
        endif()
    elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
        set(_TC_SOKOL_SHDC_DIR "win32")
    else()
        if(CMAKE_HOST_SYSTEM_PROCESSOR STREQUAL "aarch64")
            set(_TC_SOKOL_SHDC_DIR "linux_arm64")
        else()
            set(_TC_SOKOL_SHDC_DIR "linux")
        endif()
    endif()
    set(_TC_SOKOL_SHDC_EXPECTED_HASH "${_TC_SOKOL_SHDC_SHA256_${_TC_SOKOL_SHDC_DIR}}")
    # Windows uses .exe extension
    if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
        set(_TC_SOKOL_SHDC_EXT ".exe")
    else()
        set(_TC_SOKOL_SHDC_EXT "")
    endif()
    set(_TC_SOKOL_SHDC_URL "${_TC_SOKOL_SHDC_BASE_URL}/${_TC_SOKOL_SHDC_DIR}/sokol-shdc${_TC_SOKOL_SHDC_EXT}")

    # One shared copy in core/tools/sokol-shdc (this file is in core/cmake)
    get_filename_component(_TC_SOKOL_SHDC_TOOLS_DIR
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tools/sokol-shdc" ABSOLUTE)
    set(_TC_SOKOL_SHDC "${_TC_SOKOL_SHDC_TOOLS_DIR}/sokol-shdc${_TC_SOKOL_SHDC_EXT}")

    trussc_acquire_shdc("${_TC_SOKOL_SHDC}" "${_TC_SOKOL_SHDC_URL}"
        "${_TC_SOKOL_SHDC_EXPECTED_HASH}" "${_TC_SOKOL_SHDC_DIR}" "${_TC_SOKOL_SHDC_COMMIT}")

    # Output languages: Metal (macOS/iOS/iOS-simulator), HLSL (Windows),
    # GLSL 4.30 (Linux desktop, SOKOL_GLCORE), GLSL ES3 (Android/RasPi/
    # WebGL2), WGSL (Web/WebGPU), SPIR-V (Vulkan). metal_sim keeps apps runnable
    # on the iOS simulator (sg_query_backend() reports SG_BACKEND_METAL_SIMULATOR
    # there; without it shader lookup returns null sources and crashes in
    # sg_make_shader).
    # glsl430 is required for GLCORE — without it every custom shader on
    # Linux desktop fails with "Failed to get shader desc" (issue #193).
    # Headers are shared in-source across build trees. Always emit every backend
    # so a GL build cannot leave a later Vulkan build with missing shader code.
    # sokol-shdc's --ifdef keeps unused backends out of compiled consumers.
    set(_TC_GRAPHICS_SLANG "metal_macos:metal_ios:metal_sim:hlsl5:glsl430:glsl300es:wgsl:spirv_vk")
    set(_TC_COMPUTE_SLANG "metal_macos:metal_ios:metal_sim:hlsl5:glsl430:glsl310es:wgsl:spirv_vk")

    if(_TC_SHADERS_OUTPUT_DIR)
        file(MAKE_DIRECTORY "${_TC_SHADERS_OUTPUT_DIR}")
    endif()

    # Headers live in source folders shared by apps (core, addons). Generate
    # into this build tree and copy only changed content: an unchanged header
    # must keep its timestamp so another app's build cannot recompile core or
    # relink a running hot reload host. Ninja also restats unchanged outputs.
    set(_TC_SHADER_TMP_DIR "${CMAKE_CURRENT_BINARY_DIR}/tc_shaders/${_TC_TARGET}")

    # Shared shader blocks use a separate extension so they are not compiled
    # as programs. Rebuild consumers when an included block changes.
    file(GLOB_RECURSE _TC_SHADER_INCLUDES CONFIGURE_DEPENDS "${_TC_SOURCE_DIR}/*.glslinc")

    set(_TC_SHADER_OUTPUTS "")
    set(_TC_SHADER_RULE_OUTPUTS "")
    foreach(_shader_src ${_TC_SHADER_SOURCES})
        get_filename_component(_shader_name ${_shader_src} NAME)
        if(_shader_name MATCHES "\\.compute\\.glsl$")
            set(_TC_SOKOL_SLANG "${_TC_COMPUTE_SLANG}")
        else()
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_shader_src}")
            file(READ "${_shader_src}" _TC_SHADER_CODE)
            string(REGEX REPLACE "/\\*([^*]|\\*+[^*/])*\\*+/|//[^\n]*" " " _TC_SHADER_CODE "${_TC_SHADER_CODE}")
            # After stripping comments, match the whole word buffer followed by a block name and {.
            if(_TC_SHADER_CODE MATCHES "(^|[^A-Za-z0-9_])buffer[ \t\r\n]+[A-Za-z_][A-Za-z0-9_]*[ \t\r\n]*\\{")
                string(REGEX REPLACE "\\.glsl$" ".compute.glsl" _TC_COMPUTE_NAME "${_shader_name}")
                message(FATAL_ERROR "${_shader_src}: uses storage buffers; rename to ${_TC_COMPUTE_NAME}")
            endif()
            set(_TC_SOKOL_SLANG "${_TC_GRAPHICS_SLANG}")
        endif()
        if(_TC_SHADERS_OUTPUT_DIR)
            set(_shader_out "${_TC_SHADERS_OUTPUT_DIR}/${_shader_name}.h")
        else()
            set(_shader_out "${_shader_src}.h")
        endif()
        list(APPEND _TC_SHADER_OUTPUTS ${_shader_out})

        # -o is the file name only, from the folder it is written to:
        # sokol-shdc puts its command line in the header, which then reads
        # the same in every build tree and with every generator.
        file(RELATIVE_PATH _shader_rel "${_TC_SOURCE_DIR}" "${_shader_src}")
        get_filename_component(_shader_rel_dir "${_shader_rel}" DIRECTORY)
        set(_shader_tmp_dir "${_TC_SHADER_TMP_DIR}/${_shader_rel_dir}")
        file(MAKE_DIRECTORY "${_shader_tmp_dir}")
        set(_shader_rule_output "${_shader_out}")
        set(_shader_byproducts "${_shader_tmp_dir}/${_shader_name}.h")
        set(_shader_stamp_command "")
        if(NOT CMAKE_GENERATOR MATCHES "Ninja")
            # Make/VS/Xcode do not restat unchanged headers. A stamp also keeps
            # CMake's changed-rule cleanup from deleting a shared header when
            # another app configures this build tree with different rule paths.
            set(_shader_rule_output "${_shader_tmp_dir}/${_shader_name}.stamp")
            list(APPEND _shader_byproducts "${_shader_out}")
            set(_shader_stamp_command COMMAND ${CMAKE_COMMAND} -E touch "${_shader_rule_output}")
            # Reconfigure if a header is deleted, then invalidate its stamp.
            # Make does not rebuild a missing BYPRODUCT on its own.
            file(GLOB _shader_existing_header CONFIGURE_DEPENDS "${_shader_out}")
            if(NOT _shader_existing_header)
                file(REMOVE "${_shader_rule_output}")
            endif()
        endif()
        list(APPEND _TC_SHADER_RULE_OUTPUTS "${_shader_rule_output}")
        add_custom_command(
            OUTPUT ${_shader_rule_output}
            BYPRODUCTS ${_shader_byproducts}
            COMMAND ${_TC_SOKOL_SHDC} -i ${_shader_src} -o ${_shader_name}.h -l ${_TC_SOKOL_SLANG} --ifdef
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_shader_name}.h ${_shader_out}
            ${_shader_stamp_command}
            WORKING_DIRECTORY ${_shader_tmp_dir}
            DEPENDS ${_shader_src} ${_TC_SHADER_INCLUDES} "${_TC_SOKOL_SHDC}"
                "${CMAKE_CURRENT_FUNCTION_LIST_FILE}"
            COMMENT "[${_TC_TARGET}] Compiling shader: ${_shader_name}"
            VERBATIM
        )
    endforeach()

    add_custom_target(${_TC_TARGET}_shaders_gen DEPENDS ${_TC_SHADER_RULE_OUTPUTS})
    # MSBuild hashes long default tlog names using the solution path (#1224).
    # A short, fixed name lets solutions sharing this build tree use one tlog.
    # Other generators ignore VS_GLOBAL_* properties.
    set_property(TARGET ${_TC_TARGET}_shaders_gen PROPERTY VS_GLOBAL_TLogLocation
        "${CMAKE_CURRENT_BINARY_DIR}/tc_shaders/${_TC_TARGET}/$(Platform)/$(Configuration)/tc.tlog/")
    add_dependencies(${_TC_TARGET}_shaders ${_TC_TARGET}_shaders_gen)
    set_property(TARGET ${_TC_TARGET}_shaders PROPERTY TC_SHADER_HEADERS ${_TC_SHADER_OUTPUTS})
    message(STATUS "[${_TC_TARGET}] Shader compilation enabled for ${_TC_SHADER_SOURCES}")
endfunction()

# trussc_shader_object_depends(<consumer> <name>_shaders ...)
# Ninja with an MSVC-style compiler records header dependencies relative to
# the build tree (../src/x.glsl.h), while a header generated outside the build
# tree is an absolute node in build.ninja. Ninja sees two files, so an edited
# shader regenerates its header but recompiles the consumer only on the next
# build. Naming the headers as OBJECT_DEPENDS puts the generated node itself
# in front of each of the consumer's objects. Other setups record the
# absolute path already and are left alone. It reads the consumer's SOURCES
# at call time, so call it after the target's sources are complete. Core,
# apps and the addon loader call it; an addon does not call it itself.
function(trussc_shader_object_depends _TC_CONSUMER)
    if(NOT CMAKE_GENERATOR MATCHES "Ninja" OR NOT (MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC"))
        return()
    endif()
    set(_TC_HEADERS "")
    foreach(_TC_SHADERS IN LISTS ARGN)
        get_target_property(_TC_SHADER_HEADERS ${_TC_SHADERS} TC_SHADER_HEADERS)
        if(_TC_SHADER_HEADERS)
            list(APPEND _TC_HEADERS ${_TC_SHADER_HEADERS})
        endif()
    endforeach()
    if(NOT _TC_HEADERS)
        return()
    endif()
    get_target_property(_TC_SOURCES ${_TC_CONSUMER} SOURCES)
    get_target_property(_TC_SOURCE_DIR ${_TC_CONSUMER} SOURCE_DIR)
    foreach(_TC_SOURCE IN LISTS _TC_SOURCES)
        if(_TC_SOURCE MATCHES "\\.(c|cc|cpp|cxx)$" AND NOT _TC_SOURCE MATCHES "\\$<")
            # The loader calls this from the app's directory for an addon
            # target, so resolve relative sources against the target's own.
            if(NOT IS_ABSOLUTE "${_TC_SOURCE}")
                set(_TC_SOURCE "${_TC_SOURCE_DIR}/${_TC_SOURCE}")
            endif()
            set_property(SOURCE "${_TC_SOURCE}" TARGET_DIRECTORY ${_TC_CONSUMER}
                APPEND PROPERTY OBJECT_DEPENDS ${_TC_HEADERS})
        endif()
    endforeach()
endfunction()
