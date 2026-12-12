set(TC_DISPLAY_NAME "TrussC Hub")

# One executable serves the CLI and TrussC Hub.
# Bake version info from the trusscli source repo (also the TrussC repo,
# since trusscli is part of the TrussC monorepo)
execute_process(
    COMMAND git describe --tags --always --dirty --match "v[0-9]*"
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/../..
    OUTPUT_VARIABLE TRUSSCLI_VERSION_STR
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)
if(NOT TRUSSCLI_VERSION_STR)
    set(TRUSSCLI_VERSION_STR "unknown")
endif()
# HEAD only: unrelated commits and working-tree edits do not change this id.
execute_process(
    COMMAND git rev-parse HEAD:tools/trusscli
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/../..
    RESULT_VARIABLE TRUSSCLI_SOURCE_ID_RESULT
    OUTPUT_VARIABLE TRUSSCLI_SOURCE_ID_STR
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)
if(NOT TRUSSCLI_SOURCE_ID_RESULT STREQUAL "0" OR TRUSSCLI_VERSION_STR STREQUAL "unknown")
    set(TRUSSCLI_SOURCE_ID_STR "")
endif()
string(TIMESTAMP TRUSSCLI_BUILD_DATE_STR "%Y-%m-%d")
# Keep terminal output for CLI commands; Hub detaches an Explorer-owned console.
target_compile_definitions(trusscli PRIVATE TRUSSC_SHOW_CONSOLE)

# These are only read in main.cpp. Directory-wide definitions also reach
# TrussC and addons, changing their compile commands on each commit/day.
set_source_files_properties(src/main.cpp PROPERTIES COMPILE_DEFINITIONS
    "TRUSSCLI_VERSION=\"${TRUSSCLI_VERSION_STR}\";TRUSSCLI_BUILD_DATE=\"${TRUSSCLI_BUILD_DATE_STR}\";TRUSSCLI_SOURCE_ID=\"${TRUSSCLI_SOURCE_ID_STR}\"")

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

function(embed_bytes path symbol type)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    file(READ "${path}" hex HEX)
    # Wrap the generated initializer at eight bytes per line.
    string(REGEX REPLACE "(................)" "\\1\n" hex "${hex}")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
    # A sentinel allows empty inputs while keeping the reported size exact.
    string(APPEND embedded_source
        "static const unsigned char ${symbol}Bytes[] = {\n${bytes}0};\n"
        "const ${type} ${symbol}{${symbol}Bytes, sizeof(${symbol}Bytes) - 1};\n")
    set(embedded_source "${embedded_source}" PARENT_SCOPE)
endfunction()

set(embedded_source "#include \"EmbeddedFonts.h\"\n#include \"EmbeddedLicenses.h\"\nnamespace gui2::embeddedFonts {\n")
foreach(face IN ITEMS Inter-Regular Inter-SemiBold JetBrainsMono-Regular JetBrainsMono-Medium)
    string(REPLACE "-" "" symbol "${face}")
    embed_bytes("${CMAKE_CURRENT_SOURCE_DIR}/fonts/${face}.ttf" "${symbol}" Face)
endforeach()
string(APPEND embedded_source "}\nnamespace embeddedLicenses {\n")
embed_bytes("${CMAKE_CURRENT_SOURCE_DIR}/../../docs/LICENSE.md" TrussC Notice)
embed_bytes("${CMAKE_CURRENT_SOURCE_DIR}/fonts/Inter-LICENSE.txt" Inter Notice)
embed_bytes("${CMAKE_CURRENT_SOURCE_DIR}/fonts/JetBrainsMono-OFL.txt" JetBrainsMono Notice)
string(APPEND embedded_source "}\n")
set(embedded_cpp "${CMAKE_CURRENT_BINARY_DIR}/EmbeddedResources.cpp")
file(CONFIGURE OUTPUT "${embedded_cpp}" CONTENT "${embedded_source}" @ONLY)
target_sources(trusscli PRIVATE "${embedded_cpp}")
target_include_directories(trusscli PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/hub")
set_source_files_properties(src/hub/main.cpp PROPERTIES COMPILE_DEFINITIONS
    "TRUSSCLI_VERSION=\"${TRUSSCLI_VERSION_STR}\";TRUSSCLI_SOURCE_ID=\"${TRUSSCLI_SOURCE_ID_STR}\"")
if(APPLE)
    set(TC_OUTPUT_NAME "TrussC Hub")
    set(TC_INFO_PLIST "Info.plist.in")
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
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/Hub.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/Hub.rc" @ONLY)
    target_sources(trusscli PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/Hub.rc")
endif()
