cmake_minimum_required(VERSION 3.20)
project(trusscli)

# CLI builds default to MinSizeRel (smallest binary); user app defaults stay in trussc_app.cmake.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE MinSizeRel CACHE STRING "Build type" FORCE)
endif()

# Default path (for TrussC repository)
set(TRUSSC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../core")

# Override with local config if exists
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.trussc")
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/.trussc" TRUSSC_DIR)
    string(STRIP "${TRUSSC_DIR}" TRUSSC_DIR)
endif()

include(${TRUSSC_DIR}/cmake/trussc_app.cmake)

# One executable serves the CLI and TrussC Hub.
# Bake version info from the trusscli source repo (also the TrussC repo,
# since trusscli is part of the TrussC monorepo)
execute_process(
    COMMAND git describe --tags --always --dirty --match "v[0-9]*"
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..
    OUTPUT_VARIABLE TRUSSCLI_VERSION_STR
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)
if(NOT TRUSSCLI_VERSION_STR)
    set(TRUSSCLI_VERSION_STR "unknown")
endif()
# HEAD only: unrelated commits and working-tree edits do not change this id.
execute_process(
    COMMAND git rev-parse HEAD:tools/src HEAD:tools/CMakeLists.txt HEAD:tools/addons.make HEAD:tools/icon HEAD:tools/gui2
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/..
    RESULT_VARIABLE TRUSSCLI_SOURCE_ID_RESULT
    OUTPUT_VARIABLE TRUSSCLI_SOURCE_ID_STR
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)
if(NOT TRUSSCLI_SOURCE_ID_RESULT STREQUAL "0" OR TRUSSCLI_VERSION_STR STREQUAL "unknown")
    set(TRUSSCLI_SOURCE_ID_STR "")
endif()
string(REPLACE "\n" "|" TRUSSCLI_SOURCE_ID_STR "${TRUSSCLI_SOURCE_ID_STR}")
string(TIMESTAMP TRUSSCLI_BUILD_DATE_STR "%Y-%m-%d")
trussc_app(
    NAME trusscli
    DISPLAY_NAME "TrussC Hub"
)
# Keep terminal output for CLI commands; Hub detaches an Explorer-owned console.
target_compile_definitions(trusscli PRIVATE TRUSSC_SHOW_CONSOLE)

# These are only read in main.cpp. Directory-wide definitions also reach
# TrussC and addons, changing their compile commands on each commit/day.
set_source_files_properties(src/main.cpp PROPERTIES COMPILE_DEFINITIONS
    "TRUSSCLI_VERSION=\"${TRUSSCLI_VERSION_STR}\";TRUSSCLI_BUILD_DATE=\"${TRUSSCLI_BUILD_DATE_STR}\";TRUSSCLI_SOURCE_ID=\"${TRUSSCLI_SOURCE_ID_STR}\"")

# Allow callers to place build output outside the source tree.
if(DEFINED CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    set_target_properties(trusscli PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
endif()
set(output_configs ${CMAKE_CONFIGURATION_TYPES} Debug Release RelWithDebInfo MinSizeRel ${CMAKE_BUILD_TYPE})
list(REMOVE_DUPLICATES output_configs)
foreach(config IN LISTS output_configs)
    string(TOUPPER "${config}" config_upper)
    set(prop "RUNTIME_OUTPUT_DIRECTORY_${config_upper}")
    if(DEFINED CMAKE_${prop})
        set_target_properties(trusscli PROPERTIES ${prop} "${CMAKE_${prop}}")
    elseif(DEFINED CMAKE_RUNTIME_OUTPUT_DIRECTORY)
        # Drop trussc_app's per-config default so the caller's general path wins.
        set_property(TARGET trusscli PROPERTY ${prop})
    endif()
endforeach()
if(APPLE)
    target_link_options(trusscli PRIVATE "$<$<CONFIG:MinSizeRel>:-Wl,-dead_strip>")
    add_custom_command(TARGET trusscli POST_BUILD
        COMMAND "$<$<CONFIG:MinSizeRel>:${CMAKE_STRIP}>"
                "$<$<CONFIG:MinSizeRel>:-x>" "$<$<CONFIG:MinSizeRel>:$<TARGET_FILE:trusscli>>"
        COMMAND_EXPAND_LISTS VERBATIM)
elseif(MSVC)
    # MinSizeRel's standard /O1 /DNDEBUG flags omit /Zi and /DEBUG (and PDBs).
    target_link_options(trusscli PRIVATE "$<$<CONFIG:MinSizeRel>:/DEBUG:NONE>")
elseif(UNIX)
    target_link_options(trusscli PRIVATE "$<$<CONFIG:MinSizeRel>:-s>")
endif()

# RunProfile and its asynchronous address symbolizer (src/*.cpp is also auto-discovered).
target_sources(trusscli PRIVATE src/RunProfile.cpp src/AddressSymbolizer.cpp)

# Keep Hub sources together while compiling them into the CLI target.
file(GLOB hub_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/gui2/src/*.cpp")
target_sources(trusscli PRIVATE ${hub_sources})
target_include_directories(trusscli PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/gui2/src")
set_source_files_properties(gui2/src/main.cpp PROPERTIES COMPILE_DEFINITIONS
    "TRUSSCLI_VERSION=\"${TRUSSCLI_VERSION_STR}\";TRUSSCLI_SOURCE_ID=\"${TRUSSCLI_SOURCE_ID_STR}\"")
if(APPLE)
    # OUTPUT_NAME keeps CMake's bundle, icon and post-build paths consistent.
    set_target_properties(trusscli PROPERTIES
        OUTPUT_NAME "TrussC Hub"
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/gui2/Info.plist.in")
elseif(WIN32)
    target_link_libraries(trusscli PRIVATE shell32 ole32 uuid dwmapi)
    # Version numbers come from git describe (vX.Y.Z-N-g...): X.Y.Z plus the
    # commit count since the tag; 0.0.0.0 when the version is unknown.
    set(HUB_VERSION_MAJOR 0)
    set(HUB_VERSION_MINOR 0)
    set(HUB_VERSION_PATCH 0)
    set(HUB_VERSION_BUILD 0)
    if(TRUSSCLI_VERSION_STR MATCHES "^v?([0-9]+)\\.([0-9]+)\\.([0-9]+)(-([0-9]+))?")
        set(HUB_VERSION_MAJOR ${CMAKE_MATCH_1})
        set(HUB_VERSION_MINOR ${CMAKE_MATCH_2})
        set(HUB_VERSION_PATCH ${CMAKE_MATCH_3})
        if(CMAKE_MATCH_5)
            set(HUB_VERSION_BUILD ${CMAKE_MATCH_5})
        endif()
    endif()
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/src/Hub.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/Hub.rc" @ONLY)
    target_sources(trusscli PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/Hub.rc")
endif()
