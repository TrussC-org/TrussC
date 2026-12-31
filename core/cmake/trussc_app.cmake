# =============================================================================
# trussc_app.cmake - TrussC application setup macro
# =============================================================================
#
# Usage:
#   set(TRUSSC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../core")
#   include(${TRUSSC_DIR}/cmake/trussc_app.cmake)
#   trussc_app()
#
# This is all you need to build a TrussC app.
# To use addons, list addon names in addons.make file.
# For project-specific CMake config, create local.cmake in project root.
#
# Options:
#   trussc_app(SOURCES file1.cpp file2.cpp)  # Explicit source files
#   trussc_app(NAME myapp)                    # Explicit project name
#
# Shader compilation:
#   If src/**/*.glsl files exist, they are automatically compiled
#   with sokol-shdc to generate cross-platform shader headers.
#
# =============================================================================

include("${CMAKE_CURRENT_LIST_DIR}/tc_fetch_quiet.cmake")

# CI can share dependency sources across otherwise independent app builds.
# Explicit CMake settings (including -D overrides) always take precedence.
if(DEFINED ENV{TRUSSC_FETCHCONTENT_DIR} AND NOT DEFINED FETCHCONTENT_BASE_DIR)
    set(FETCHCONTENT_BASE_DIR "$ENV{TRUSSC_FETCHCONTENT_DIR}" CACHE PATH
        "Shared FetchContent directory")
endif()
if(DEFINED ENV{TRUSSC_FETCHCONTENT_UPDATES_DISCONNECTED}
        AND NOT DEFINED FETCHCONTENT_UPDATES_DISCONNECTED)
    set(FETCHCONTENT_UPDATES_DISCONNECTED "$ENV{TRUSSC_FETCHCONTENT_UPDATES_DISCONNECTED}" CACHE BOOL
        "Skip FetchContent remote updates")
endif()

# trussc_compile_shaders() (also used by core and addons)
include("${CMAKE_CURRENT_LIST_DIR}/trussc_shaders.cmake")

# Sets <out> to the ccache/sccache executable the target's C++ compiles go
# through, or to "" when none is recognized. ccache does not cache PCH
# compiles, so a cached clean rebuild becomes a full rebuild with a PCH.
# Recognized: a literal launcher (Makefile/Ninja only; Xcode and Visual Studio
# ignore it) and a compiler that resolves to ccache/sccache (e.g. the
# /usr/lib/ccache/g++ symlink). Custom wrappers are not recognized.
function(_tc_app_compiler_cache target out)
    set(_tools "${CMAKE_CXX_COMPILER}")
    get_target_property(_launcher ${target} CXX_COMPILER_LAUNCHER)
    if(_launcher AND CMAKE_GENERATOR MATCHES "Makefiles|Ninja")
        list(GET _launcher 0 _command)
        if(NOT IS_ABSOLUTE "${_command}")
            # NO_CACHE needs CMake 3.21; drop the cache entry by hand instead.
            find_program(_tc_launcher_path NAMES "${_command}")
            if(_tc_launcher_path)
                set(_command "${_tc_launcher_path}")
            endif()
            unset(_tc_launcher_path CACHE)
        endif()
        list(APPEND _tools "${_command}")
    endif()
    foreach(_tool IN LISTS _tools)
        if(EXISTS "${_tool}")
            get_filename_component(_tool "${_tool}" REALPATH)
        endif()
        get_filename_component(_name "${_tool}" NAME_WE)
        if(_name MATCHES "^(ccache|sccache)$")
            set(${out} "${_name}" PARENT_SCOPE)
            return()
        endif()
    endforeach()
    set(${out} "" PARENT_SCOPE)
endfunction()

# App PCH: on by default, off when a compiler cache is recognized.
# set(TRUSSC_APP_PCH ON/OFF) in local.cmake overrides both.
function(_tc_app_precompile_headers target)
    if(DEFINED TRUSSC_APP_PCH)
        set(_pch "${TRUSSC_APP_PCH}")
    else()
        _tc_app_compiler_cache(${target} _cache)
        if(_cache)
            set(_pch OFF)
            if(NOT target STREQUAL "guest")
                message(STATUS "[${target}] App PCH off: ${_cache} is in use (set TRUSSC_APP_PCH in local.cmake to override)")
            endif()
        else()
            set(_pch ON)
        endif()
    endif()
    if(_pch)
        target_precompile_headers(${target} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:<TrussC.h$<ANGLE-R>>")
    endif()
endfunction()

macro(trussc_app)
    # Resolve source-relative core paths before deriving any app/core paths.
    get_filename_component(TRUSSC_DIR "${TRUSSC_DIR}" ABSOLUTE
        BASE_DIR "${CMAKE_SOURCE_DIR}")

    # Keep the binary deployment target and Info.plist minimum consistent,
    # including manual macOS builds that do not use the generated preset.
    if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS" AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
        set(CMAKE_OSX_DEPLOYMENT_TARGET "14.0" CACHE STRING "Minimum macOS version" FORCE)
    endif()

    # Set default build type to RelWithDebInfo
    if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
        set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
    endif()

    # Parse arguments
    set(_options "")
    set(_oneValueArgs NAME DISPLAY_NAME)
    set(_multiValueArgs SOURCES)
    cmake_parse_arguments(_TC_APP "${_options}" "${_oneValueArgs}" "${_multiValueArgs}" ${ARGN})

    # Project name (use folder name if not specified)
    # Test for a non-empty string: a name such as "x-NOTFOUND" is false in if(VAR).
    if(NOT "${_TC_APP_NAME}" STREQUAL "")
        set(_TC_PROJECT_NAME ${_TC_APP_NAME})
    else()
        get_filename_component(_TC_PROJECT_NAME ${CMAKE_CURRENT_SOURCE_DIR} NAME)
    endif()

    # Display name for GUI (Finder/Dock on macOS, app menu on iOS).
    # Defaults to the project name; override with DISPLAY_NAME when the binary
    # name should differ from the human-readable name (e.g. a CLI tool whose
    # GUI mode shows a friendlier label).
    if(_TC_APP_DISPLAY_NAME)
        set(MACOSX_BUNDLE_DISPLAY_NAME "${_TC_APP_DISPLAY_NAME}")
    else()
        set(MACOSX_BUNDLE_DISPLAY_NAME "${_TC_PROJECT_NAME}")
    endif()

    # Check for target collision (for batch builds)
    if(TARGET ${_TC_PROJECT_NAME})
        get_filename_component(_TC_PARENT_DIR ${CMAKE_CURRENT_SOURCE_DIR} DIRECTORY)
        get_filename_component(_TC_PARENT_NAME ${_TC_PARENT_DIR} NAME)
        set(_TC_PROJECT_NAME "${_TC_PARENT_NAME}_${_TC_PROJECT_NAME}")
        message(STATUS "Target name collision detected. Renamed to: ${_TC_PROJECT_NAME}")
    endif()

    # Set languages based on platform
    if(APPLE)
        project(${_TC_PROJECT_NAME} LANGUAGES C CXX OBJC OBJCXX)
    else()
        project(${_TC_PROJECT_NAME} LANGUAGES C CXX)
    endif()

    # MSVC RelWithDebInfo should inline like Release while keeping symbols.
    # Set this in the app scope before forwarding to core.
    if(MSVC)
        foreach(_tc_lang C CXX)
            string(REPLACE "/Ob1" "/Ob2" CMAKE_${_tc_lang}_FLAGS_RELWITHDEBINFO
                "${CMAKE_${_tc_lang}_FLAGS_RELWITHDEBINFO}")
        endforeach()
    endif()

    # Set flags in the app scope before forwarding to core.
    include("${TRUSSC_DIR}/cmake/tc_msvc_debug_info.cmake")

    # Default to C++20
    if(NOT DEFINED CMAKE_CXX_STANDARD)
        set(CMAKE_CXX_STANDARD 20)
    endif()
    if(NOT DEFINED CMAKE_CXX_STANDARD_REQUIRED)
        set(CMAKE_CXX_STANDARD_REQUIRED ON)
    endif()

    # Independent shared core; capture before the hot-reload block.
    if(NOT TARGET TrussC)
        include("${TRUSSC_DIR}/cmake/tc_core_setup.cmake")
    endif()

    # Source files (auto-collect from src/ recursively if not specified)
    if(_TC_APP_SOURCES)
        set(_TC_SOURCES "")
        foreach(_TC_SOURCE IN LISTS _TC_APP_SOURCES)
            file(TO_CMAKE_PATH "${_TC_SOURCE}" _TC_SOURCE)
            get_filename_component(_TC_SOURCE "${_TC_SOURCE}" ABSOLUTE
                BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
            list(APPEND _TC_SOURCES "${_TC_SOURCE}")
        endforeach()
    else()
        # CONFIGURE_DEPENDS on the compiled files: an existing build tree
        # re-globs on each build, so a newly added src/*.cpp is picked up
        # without a manual reconfigure (#375). Headers stay a plain glob: they
        # are only listed for the IDE, and compiler depfiles already track them.
        # A CONFIGURE_DEPENDS glob over *.h would also reconfigure after every
        # generated src/**/*.glsl.h.
        file(GLOB_RECURSE _TC_SOURCES CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/*.mm"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/*.m"
        )
        file(GLOB_RECURSE _TC_HEADERS
            "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
            "${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp"
        )
        list(APPEND _TC_SOURCES ${_TC_HEADERS})
        # Exclude Objective-C/C++ files on non-Apple platforms
        if(NOT APPLE)
            list(FILTER _TC_SOURCES EXCLUDE REGEX ".*\\.mm$")
            list(FILTER _TC_SOURCES EXCLUDE REGEX ".*\\.m$")
        endif()
    endif()

    # Preserve directory structure in Xcode / Visual Studio
    source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/src" PREFIX "src" FILES ${_TC_SOURCES})

    # =========================================================================
    # Hot Reload detection
    # Scan source files for TC_HOT_RELOAD macro. If found on a supported
    # platform, split the build into Host (EXE) + Guest (shared library).
    #
    # A state file (.tc_hot_reload_state) in the build dir tracks the
    # previous detection result. A pre-build custom command re-scans the
    # sources; if the result changed (or the state file doesn't exist),
    # it touches CMakeLists.txt to force cmake to reconfigure automatically.
    # This means: adding or removing TC_HOT_RELOAD → just rebuild, no
    # manual reconfig needed.
    # =========================================================================
    # The decision (platform gate + scan rule) lives in
    # tc_hot_reload_scan.cmake, shared with the pre-build check below so the
    # two can never disagree (#234, #329).
    # TRUSSC_DIR may be relative or use backslashes; the generated check below
    # runs from the build directory, so give it an absolute path.
    string(REPLACE "\\" "/" _TC_HR_TRUSSC_DIR "${TRUSSC_DIR}")
    # cmake_path(ABSOLUTE_PATH) crashes on some non-ASCII paths on Windows.
    get_filename_component(_TC_HR_TRUSSC_DIR "${_TC_HR_TRUSSC_DIR}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    include("${_TC_HR_TRUSSC_DIR}/cmake/tc_hot_reload_scan.cmake")
    # Hot reload is unavailable on Android / Emscripten / iOS: TC_HOT_RELOAD in
    # source is a no-op there. Computed once here and baked into the pre-build
    # check, which runs in cmake -P mode where these variables are undefined.
    set(_TC_HR_PLATFORM_SUPPORTED "TRUE")
    if(EMSCRIPTEN OR ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "iOS")
        set(_TC_HR_PLATFORM_SUPPORTED "FALSE")
    endif()
    tc_hot_reload_decide(_TC_HOT_RELOAD ${_TC_HR_PLATFORM_SUPPORTED} ${_TC_SOURCES})

    # Save the detection result to the state file
    set(_TC_HR_STATE_FILE "${CMAKE_BINARY_DIR}/.tc_hot_reload_state")
    file(WRITE "${_TC_HR_STATE_FILE}" "${_TC_HOT_RELOAD}")

    # Generate a CMake script that re-scans sources at build time and
    # triggers reconfig if the result changed. Using a CMake script (rather
    # than a shell script) keeps this cross-platform — Windows doesn't ship
    # `sh` by default.
    #
    # The check uses the same tc_hot_reload_decide() with the platform flag
    # computed above. If it disagreed with the configure step on an
    # unsupported platform, it would spot TC_HOT_RELOAD in .cpp, decide
    # CURRENT="ON", and fail the build forever with "state changed".
    set(_TC_HR_CHECK_SCRIPT "${CMAKE_BINARY_DIR}/_tc_check_hot_reload.cmake")
    set(_TC_HR_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src")
    set(_TC_HR_CMAKELISTS "${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt")
    # Same file set as the configure scan: the explicit SOURCES list when one
    # was passed, else every .cpp under src/ (recursively, re-globbed on each
    # build so a macro added to a new file is still seen).
    if(_TC_APP_SOURCES)
        set(_TC_HR_EXPLICIT_SOURCES "${_TC_SOURCES}")
    else()
        set(_TC_HR_EXPLICIT_SOURCES "")
    endif()
    # Bracket arguments preserve native Windows paths (and explicit source
    # lists) without interpreting backslashes as CMake string escapes.
    file(WRITE "${_TC_HR_CHECK_SCRIPT}"
"# Auto-generated by trussc_app.cmake -- checks if TC_HOT_RELOAD state changed.
set(STATE_FILE [==[${_TC_HR_STATE_FILE}]==])
set(SRC_DIR    [==[${_TC_HR_SRC_DIR}]==])
set(CMAKELISTS [==[${_TC_HR_CMAKELISTS}]==])
set(PLATFORM_SUPPORTED ${_TC_HR_PLATFORM_SUPPORTED})
set(EXPLICIT_SOURCES [==[${_TC_HR_EXPLICIT_SOURCES}]==])
include([==[${_TC_HR_TRUSSC_DIR}/cmake/tc_hot_reload_scan.cmake]==])

set(PREV \"\")
if(EXISTS \"\${STATE_FILE}\")
    file(READ \"\${STATE_FILE}\" PREV)
    string(STRIP \"\${PREV}\" PREV)
endif()

# Same files, the same platform gate and the same rule as the configure step
# (#234, #329). On an unsupported platform this is OFF without scanning.
if(EXPLICIT_SOURCES)
    set(_CPPS \"\${EXPLICIT_SOURCES}\")
else()
    file(GLOB_RECURSE _CPPS \"\${SRC_DIR}/*.cpp\")
endif()
tc_hot_reload_decide(CURRENT \${PLATFORM_SUPPORTED} \${_CPPS})

if(NOT \"\${PREV}\" STREQUAL \"\${CURRENT}\")
    if(CURRENT STREQUAL \"ON\")
        message(\"\")
        message(\"  [HotReload] TC_HOT_RELOAD detected.\")
    else()
        message(\"\")
        message(\"  [HotReload] TC_HOT_RELOAD removed.\")
    endif()
    message(\"  Use 'trusscli build' for automatic reconfig, or build again with cmake.\")
    message(\"\")
    file(TOUCH \"\${CMAKELISTS}\")
    message(FATAL_ERROR \"hot reload state changed -- reconfigure required\")
endif()
")

    # Add a pre-build check that runs every build (cost: ~5ms scan)
    add_custom_target(_tc_hot_reload_check ALL
        COMMAND ${CMAKE_COMMAND} -P "${_TC_HR_CHECK_SCRIPT}"
        COMMENT ""
        VERBATIM
    )

    # Clean up old guest libraries when hot reload is disabled
    if(NOT _TC_HOT_RELOAD)
        file(GLOB _TC_OLD_GUESTS "${CMAKE_BINARY_DIR}/libguest.*")
        if(_TC_OLD_GUESTS)
            file(REMOVE ${_TC_OLD_GUESTS})
            message(STATUS "[${_TC_PROJECT_NAME}] Cleaned up old hot reload guest library")
        endif()
    endif()

    # Create target
    if(_TC_HOT_RELOAD)
        message(STATUS "[${_TC_PROJECT_NAME}] Hot reload enabled — building Host + Guest")
        # Windows DLLs cannot import host data without dllimport. Route profiler
        # scope access through a function in the app's guest and addons alike.
        # INTERFACE: the shared core is an imported target, and core itself sits
        # in the host, where the inline slot is fine.
        if(WIN32)
            target_compile_definitions(TrussC INTERFACE TC_PROFILE_SCOPE_CALL)
        endif()

        # Split sources: main.cpp → Host, everything else → Guest
        set(_TC_HOST_SOURCES "")
        set(_TC_GUEST_SOURCES "")
        foreach(_src ${_TC_SOURCES})
            get_filename_component(_fname "${_src}" NAME)
            if(_fname STREQUAL "main.cpp")
                list(APPEND _TC_HOST_SOURCES "${_src}")
            else()
                list(APPEND _TC_GUEST_SOURCES "${_src}")
            endif()
        endforeach()

        if(NOT _TC_HOST_SOURCES)
            message(FATAL_ERROR "[${_TC_PROJECT_NAME}] Hot reload requires main.cpp in src/")
        endif()

        # Guest: shared library with user code
        add_library(guest SHARED ${_TC_GUEST_SOURCES})
        add_dependencies(guest tc_core_ready)
        target_include_directories(guest PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/src"
        )
        target_compile_features(guest PRIVATE cxx_std_20)
        target_compile_definitions(guest PRIVATE TC_HOT_RELOAD_BUILD TC_HOT_RELOAD_GUEST TRUSSC_SHOW_CONSOLE)
        # Guest does NOT link to TrussC (symbols are resolved from the Host at
        # runtime), but it still needs TrussC's PUBLIC compile settings
        # (/utf-8, Windows SDK includes, SOKOL_D3D11, etc.).
        get_target_property(_TC_PUB_OPTS TrussC INTERFACE_COMPILE_OPTIONS)
        if(_TC_PUB_OPTS)
            target_compile_options(guest PRIVATE ${_TC_PUB_OPTS})
        endif()
        get_target_property(_TC_PUB_DEFS TrussC INTERFACE_COMPILE_DEFINITIONS)
        if(_TC_PUB_DEFS)
            target_compile_definitions(guest PRIVATE ${_TC_PUB_DEFS})
        endif()
        get_target_property(_TC_PUB_INCS TrussC INTERFACE_INCLUDE_DIRECTORIES)
        if(_TC_PUB_INCS)
            target_include_directories(guest PRIVATE ${_TC_PUB_INCS})
        endif()
        get_target_property(_TC_SYS_INCS TrussC INTERFACE_SYSTEM_INCLUDE_DIRECTORIES)
        if(_TC_SYS_INCS)
            target_include_directories(guest SYSTEM PRIVATE ${_TC_SYS_INCS})
        endif()
        get_target_property(_TC_PUB_LINK_DIRS TrussC INTERFACE_LINK_DIRECTORIES)
        if(_TC_PUB_LINK_DIRS)
            target_link_directories(guest PRIVATE ${_TC_PUB_LINK_DIRS})
        endif()
        # Windows: all targets embed debug info in Debug/RelWithDebInfo.
        # Keep guest debug info in other configurations too, and preserve its
        # link-time PDB settings for hot reload.
        if(MSVC)
            target_compile_options(guest PRIVATE /Z7)
            set_target_properties(guest PROPERTIES LINK_FLAGS "/DEBUG /PDBALTPATH:none")
        endif()
        # GCC/Clang Guest: disable optimization to speed up reload iterations.
        # Host and TrussC keep the project's configured optimization level.
        # GCC/Clang use the last -O flag. MSVC keeps configured optimization:
        # appending /Od would emit D9025 when overriding /O2.
        if(NOT MSVC)
            target_compile_options(guest PRIVATE -O0)
        endif()

        # Guest: precompile TrussC.h. Apply after local.cmake, like the host.
        # Linux/GCC: disable STB_GNU_UNIQUE bindings for the Guest. GCC's
        # default -fgnu-unique-symbols marks Meyer's singletons (inline
        # function static locals like `static Foo& instance(){ static Foo f; }`)
        # as STB_GNU_UNIQUE, which glibc's loader treats as unloadable —
        # dlclose() does not destroy them and a subsequent dlopen() reuses
        # the same memory. On hot reload this leaves stale, "already
        # initialized" state behind in the new Guest, e.g. tcxImGui's
        # tcx::imgui::Manager singleton keeps initialized_=true so simgui_setup()
        # short-circuits and ImGui::CreateContext() never runs — the next
        # ImGui::GetIO() then dereferences a NULL GImGui and crashes.
        # macOS/Windows use different binding rules and aren't affected.
        # Clang does not emit STB_GNU_UNIQUE by default.
        if(NOT APPLE AND NOT WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
            target_compile_options(guest PRIVATE -fno-gnu-unique)
        endif()
        # Guest: resolve TrussC symbols at runtime from the Host process.
        # macOS/Linux use flat namespace lookup; Windows uses import library.
        if(APPLE)
            target_link_options(guest PRIVATE -undefined dynamic_lookup)
            # The guest bypasses TrussC's PUBLIC link usage requirements.
            target_link_options(guest PRIVATE "$<$<AND:$<PLATFORM_ID:Darwin>,$<NOT:$<CONFIG:Release,MinSizeRel>>>:LINKER:-no_deduplicate>")
        elseif(WIN32)
            # Windows: Guest imports Host symbols via a separate library (below).
        else()
            # Linux: analogue of macOS `-undefined dynamic_lookup`. The guest
            # deliberately leaves TrussC/sokol symbols unresolved at link time;
            # dlopen(..., RTLD_NOW) resolves them against the Host's dynamic
            # symbol table (Host is linked with -rdynamic and --whole-archive
            # TrussC). `ignore-in-shared-libs` is NOT enough here because the
            # symbols live in a static archive on the Host, not in a .so.
            target_link_options(guest PRIVATE -Wl,--unresolved-symbols=ignore-all)
        endif()
        # Guest output directory (multi-config generators append <config>/).
        set_target_properties(guest PROPERTIES
            LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}"
        )

        # Host: executable with main.cpp + TrussC core
        add_executable(${PROJECT_NAME} ${_TC_HOST_SOURCES})
        # The guest is built and loaded in the host's configuration (#794).
        # Multi-config generators (Visual Studio, Xcode, Ninja Multi-Config)
        # put it in <buildDir>/<config>/; single-config ones in <buildDir>/.
        get_property(_tc_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
        if(_tc_multi_config)
            set(_tc_multi_config 1)
        else()
            set(_tc_multi_config 0)
        endif()
        # Relative to the project root, so a copied or moved tree finds its own
        # build directory rather than the original one.
        file(RELATIVE_PATH _tc_rel_build "${CMAKE_SOURCE_DIR}" "${CMAKE_BINARY_DIR}")
        target_compile_definitions(${PROJECT_NAME} PRIVATE
            TC_HOT_RELOAD_BUILD TC_HOT_RELOAD_CONFIG="$<CONFIG>"
            TC_HOT_RELOAD_MULTI_CONFIG=${_tc_multi_config}
            TC_HOT_RELOAD_CORE_LIB="$<TARGET_FILE:TrussC>"
            TC_HOT_RELOAD_BUILD_DIR="${_tc_rel_build}")
        set_target_properties(${PROJECT_NAME} PROPERTIES ENABLE_EXPORTS TRUE)
        # Force-load ALL symbols from libTrussC.a into the Host (not just the ones
        # main.cpp uses) AND export them in the dynamic symbol table. This makes
        # every TrussC function visible to the Guest at runtime.
        if(APPLE)
            target_link_options(${PROJECT_NAME} PRIVATE
                -Wl,-force_load,$<TARGET_FILE:TrussC>
                -Wl,-export_dynamic)
        elseif(WIN32)
            # Windows Hot Reload:
            # Export all symbols from TrussC.lib out of the Host so the Guest DLL can link them.
            # WINDOWS_EXPORT_ALL_SYMBOLS does not scan symbols in a static lib, so
            # extract the symbols from TrussC.lib with dumpbin and generate a .def file.
            set(_TC_DEF_SCRIPT "${CMAKE_BINARY_DIR}/_tc_gen_exports.cmake")
            set(_TC_DEF_FILE "${CMAKE_BINARY_DIR}/trussc_exports_$<CONFIG>.def")
            file(WRITE "${_TC_DEF_SCRIPT}"
"# Extract all exported symbols from TrussC.lib and generate the .def
set(LIB_FILE \"\${LIB_FILE}\")
set(DEF_FILE \"\${DEF_FILE}\")
set(DUMPBIN \"\${DUMPBIN}\")

execute_process(
    COMMAND \${DUMPBIN} /LINKERMEMBER:1 \${LIB_FILE}
    RESULT_VARIABLE DUMP_RC
    OUTPUT_VARIABLE DUMP_OUT
    ERROR_QUIET
    OUTPUT_STRIP_TRAILING_WHITESPACE
)

if(NOT DUMP_RC EQUAL 0)
    message(FATAL_ERROR \"dumpbin failed: \${DUMP_RC}\")
endif()

# Extract symbol names from the public symbols section
# A symbol line is \"  <hex offset> symbol-name\" at the start of a line.
# dumpbin doesn't zero-pad the offset, so it can be any number of digits.
set(SYMBOLS \"\")
# Lines are matched after a newline, so give the first line one too.
set(DUMP_OUT \"\\n\${DUMP_OUT}\")
# Drop the '     8E9 public symbols' count line; it has the same layout.
string(REGEX REPLACE \"\\n *[0-9A-Fa-f]+ public symbols\" \"\" DUMP_OUT \"\${DUMP_OUT}\")
string(REGEX MATCHALL \"\\n *[0-9A-Fa-f]+ [?_@A-Za-z][^ \\n]*\" ENTRIES \"\${DUMP_OUT}\")
foreach(ENTRY \${ENTRIES})
    string(REGEX MATCH \"^\\n *[0-9A-Fa-f]+ (.+)\" _ \"\${ENTRY}\")
    if(CMAKE_MATCH_1)
        set(SYM \"\${CMAKE_MATCH_1}\")
        # Filter: skip symbols that cannot be exported
        if(SYM MATCHES \"^__imp_\")
            # Import thunk
        elseif(SYM MATCHES \"^[?][?]_[GE]\")
            # Scalar/vector deleting destructors cause LNK4102 when exported.
            # Virtual deletion uses the vtable to reach the destructor body
            # in the defining module, without a named guest import.
        elseif(SYM MATCHES \"^[.]\")
            # Section name (.CRT$XCU, .rdata, etc.)
        elseif(SYM MATCHES \"/\")
            # dumpbin header metadata (time/date, etc.)
        elseif(SYM MATCHES \"^__NULL_IMPORT\")
            # NULL import descriptor
        elseif(SYM MATCHES \"^__IMPORT_DESCRIPTOR\")
            # Import descriptor
        elseif(SYM MATCHES \"_NULL_THUNK_DATA$\")
            # NULL thunk data
        elseif(SYM MATCHES \"^_RTC_\")
            # Internal symbol for runtime checks
        elseif(SYM MATCHES \"^(size|mode|uid|gid)$\")
            # Archive member header metadata ('    2A4B8 size', '       0 mode'), not symbols.
        else()
            list(APPEND SYMBOLS \"\${SYM}\")
        endif()
    endif()
endforeach()

list(REMOVE_DUPLICATES SYMBOLS)

# Write out the .def file
file(WRITE \"\${DEF_FILE}\" \"EXPORTS\\n\")
foreach(SYM \${SYMBOLS})
    file(APPEND \"\${DEF_FILE}\" \"    \${SYM}\\n\")
endforeach()

list(LENGTH SYMBOLS SYM_COUNT)
message(\"  [HotReload] Generated \${DEF_FILE} with \${SYM_COUNT} symbols\")
")
            # Detect the path to dumpbin.exe
            get_filename_component(_TC_MSVC_BIN_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)
            find_program(_TC_DUMPBIN dumpbin HINTS "${_TC_MSVC_BIN_DIR}")
            if(NOT _TC_DUMPBIN)
                message(FATAL_ERROR
                    "[HotReload] dumpbin.exe not found. Hot Reload on Windows "
                    "requires the MSVC toolchain (looked near "
                    "${_TC_MSVC_BIN_DIR}). Open a Visual Studio Developer "
                    "Prompt or run vcvarsall.bat before configuring.")
            endif()

            # Generate the .def after TrussC.lib is built
            add_custom_command(
                OUTPUT "${_TC_DEF_FILE}"
                COMMAND ${CMAKE_COMMAND}
                    -DLIB_FILE=$<TARGET_FILE:TrussC>
                    -DDEF_FILE=${_TC_DEF_FILE}
                    -DDUMPBIN=${_TC_DUMPBIN}
                    -P "${_TC_DEF_SCRIPT}"
                DEPENDS tc_core_ready "$<TARGET_FILE:TrussC>"
                COMMENT "[HotReload] Generating export definitions from TrussC.lib"
                VERBATIM
            )
            add_custom_target(_tc_gen_exports DEPENDS "${_TC_DEF_FILE}")
            add_dependencies(${PROJECT_NAME} _tc_gen_exports)

            # Pass /DEF: and /WHOLEARCHIVE to the Host
            target_link_options(${PROJECT_NAME} PRIVATE
                /DEF:${_TC_DEF_FILE}
                /WHOLEARCHIVE:$<TARGET_FILE:TrussC>
            )
            # Build the Guest's import library from the same exports, without
            # linking the Host target. That target-level dependency would
            # recompile main.cpp after an app-header/shader edit and try to
            # relink the running EXE (which Windows locks).
            # Both lib.exe and llvm-lib can create imports before the EXE exists.
            set(_TC_HOST_IMPORT_LIB "${CMAKE_BINARY_DIR}/trussc_host_import_$<CONFIG>.lib")
            set(_TC_HOST_IMPORT_DEF "${CMAKE_BINARY_DIR}/trussc_host_import_$<CONFIG>.def")
            set(_TC_HOST_IMPORT_SCRIPT "${CMAKE_BINARY_DIR}/_tc_host_import_$<CONFIG>.cmake")
            # llvm-lib ignores /NAME. Put the actual EXE name in the .def
            # instead, including any configuration-specific name/postfix.
            # Read the core exports at build time, after their producer ran.
            file(GENERATE OUTPUT "${_TC_HOST_IMPORT_SCRIPT}" CONTENT
"file(READ \"${_TC_DEF_FILE}\" _tc_exports)
file(WRITE \"${_TC_HOST_IMPORT_DEF}\" \"NAME \\\"$<TARGET_FILE_NAME:${PROJECT_NAME}>\\\"\\n\${_tc_exports}\")
")
            add_custom_command(
                OUTPUT "${_TC_HOST_IMPORT_LIB}"
                BYPRODUCTS "${_TC_HOST_IMPORT_DEF}"
                COMMAND ${CMAKE_COMMAND} -P "${_TC_HOST_IMPORT_SCRIPT}"
                COMMAND ${CMAKE_AR} /NOLOGO
                    /DEF:${_TC_HOST_IMPORT_DEF}
                    /OUT:${_TC_HOST_IMPORT_LIB}
                    /MACHINE:${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}
                DEPENDS _tc_gen_exports "${_TC_DEF_FILE}" "${_TC_HOST_IMPORT_SCRIPT}"
                COMMENT "[HotReload] Generating Guest import library"
                VERBATIM
            )
            add_custom_target(_tc_host_import DEPENDS "${_TC_HOST_IMPORT_LIB}")
            add_dependencies(guest _tc_host_import)
            target_link_libraries(guest PRIVATE "${_TC_HOST_IMPORT_LIB}")
        else()
            target_link_options(${PROJECT_NAME} PRIVATE
                -Wl,--whole-archive $<TARGET_FILE:TrussC> -Wl,--no-whole-archive
                -rdynamic)
        endif()

        # A normal Host build also builds the Guest on every platform, while
        # a reload's --target guest never builds the Host.
        add_dependencies(${PROJECT_NAME} guest)

    elseif(ANDROID)
        add_library(${PROJECT_NAME} SHARED ${_TC_SOURCES})
    else()
        add_executable(${PROJECT_NAME} ${_TC_SOURCES})
    endif()

    # Link TrussC
    target_link_libraries(${PROJECT_NAME} PRIVATE tc::TrussC)

    # The app's own src/ is an include root, so projects organized into
    # subfolders can include across them as "subdir/File.h". The hot-reload
    # guest target already gets this; keep the normal build consistent.
    target_include_directories(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")

    # C4996 ([[deprecated]] and CRT deprecations) is normally level 3.
    # Show it at MSVC's default /W1 without raising other warning levels.
    # The CRT "use the _s version" / POSIX-name notices share C4996; keep them
    # hidden as before. Defined empty, so an app's own plain
    # `#define _CRT_SECURE_NO_WARNINGS` is an identical redefinition (no C4005).
    # PRIVATE keeps this policy on app sources, including hot-reload code.
    if(MSVC)
        foreach(_tc_target ${PROJECT_NAME} guest)
            if(TARGET ${_tc_target})
                target_compile_options(${_tc_target} PRIVATE /w14996)
                target_compile_definitions(${_tc_target} PRIVATE
                    _CRT_SECURE_NO_WARNINGS= _CRT_NONSTDC_NO_WARNINGS=)
            endif()
        endforeach()
    endif()

    # Opt-in compiler warnings on the USER's own sources (`trusscli build
    # --warnings` passes -DTRUSSC_WARNINGS=ON). TrussC / sokol / stb headers are
    # SYSTEM includes (see core/CMakeLists.txt), so only the app's code is
    # flagged. No -Werror here — warnings must not break a user's build.
    if(TRUSSC_WARNINGS)
        set(_TC_WARN_FLAGS
            $<$<CXX_COMPILER_ID:MSVC>:/W4>
            $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall>
            $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wextra>)
        target_compile_options(${PROJECT_NAME} PRIVATE ${_TC_WARN_FLAGS})
        if(TARGET guest)
            target_compile_options(guest PRIVATE ${_TC_WARN_FLAGS})
        endif()
    endif()

    # CI gate for the repo's OWN bundled projects (examples/tests): uses of
    # [[deprecated]] TrussC API become errors so stale API can't ship in
    # examples. Opt-in via -DTC_DEPRECATED_ERRORS=ON or the
    # TC_DEPRECATED_ERRORS env var (set in CI); never on for user builds.
    # GCC/Clang only — MSVC's C4996 also covers CRT "unsafe" warnings.
    if(NOT DEFINED TC_DEPRECATED_ERRORS AND DEFINED ENV{TC_DEPRECATED_ERRORS})
        set(TC_DEPRECATED_ERRORS "$ENV{TC_DEPRECATED_ERRORS}")
    endif()
    if(TC_DEPRECATED_ERRORS)
        set(_TC_DEPR_FLAG
            $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Werror=deprecated-declarations>)
        target_compile_options(${PROJECT_NAME} PRIVATE ${_TC_DEPR_FLAG})
        if(TARGET guest)
            target_compile_options(guest PRIVATE ${_TC_DEPR_FLAG})
        endif()
    endif()

    # Silence the macOS ld-prime "ignoring duplicate libraries" warning. It
    # fires on the legitimate diamond dependency (app -> TrussC and
    # app -> addon -> TrussC), where libTrussC.a appears twice in the link
    # line. The flag only exists on the new linker, so probe before adding —
    # classic ld would fail the check and we skip it.
    if(APPLE)
        include(CheckLinkerFlag)
        check_linker_flag(CXX "-Wl,-no_warn_duplicate_libraries" _TC_HAS_NO_WARN_DUP_LIBS)
        if(_TC_HAS_NO_WARN_DUP_LIBS)
            target_link_options(${PROJECT_NAME} PRIVATE -Wl,-no_warn_duplicate_libraries)
        endif()
    endif()

    # Only this small source carries the time. The producer runs before app
    # compilation on every build, and preserves the file when content matches.
    # One path for every configuration: Xcode needs a source path without
    # generator expressions, and each build rewrites the time anyway.
    set(_tc_build_info "${CMAKE_CURRENT_BINARY_DIR}/tc_build_info/tc_build_info.cpp")
    add_custom_target(${PROJECT_NAME}_build_info
        COMMAND "${CMAKE_COMMAND}" "-DOUTPUT=${_tc_build_info}"
            -P "${TRUSSC_DIR}/cmake/tc_build_info.cmake"
        BYPRODUCTS "${_tc_build_info}"
        VERBATIM)
    add_dependencies(${PROJECT_NAME} ${PROJECT_NAME}_build_info)
    target_sources(${PROJECT_NAME} PRIVATE "${_tc_build_info}")
    # Keep this translation unit tiny even if the app enables a PCH or unity.
    set_source_files_properties("${_tc_build_info}" PROPERTIES
        GENERATED ON SKIP_PRECOMPILE_HEADERS ON SKIP_UNITY_BUILD_INCLUSION ON)

    # Ensure the hot reload check runs BEFORE any compilation starts.
    # If the check fails (state changed), the build stops immediately
    # with a clear message — no wasted compilation time.
    if(TARGET _tc_hot_reload_check)
        add_dependencies(${PROJECT_NAME} _tc_hot_reload_check)
        if(TARGET guest)
            add_dependencies(guest _tc_hot_reload_check)
        endif()
    endif()

    # Addons: in normal builds they're linked into the project executable.
    # In hot-reload builds they live inside the guest .dylib instead — addon-held
    # state (audio engines, OSC sockets, ImGui context, ...) is then destroyed
    # and recreated alongside the user's tcApp on each reload. This avoids the
    # "setup() runs twice → double-registered handlers" footgun, at the cost
    # of not preserving addon state across reloads (acceptable: just edit, save,
    # see the new app spin up clean).
    #
    # TrussC core is NOT moved into the guest — it stays force-loaded in the
    # host so audio threads, the OSC service, GPU resource pools etc. survive
    # reloads as singletons. Only addons (and the user's own code) reset.
    if(TARGET guest)
        _tc_project_addons(_TC_ADDON_LINES)
        if(_TC_ADDON_LINES)
            foreach(_TC_LINE ${_TC_ADDON_LINES})
                string(STRIP "${_TC_LINE}" _TC_LINE)
                if(_TC_LINE AND NOT _TC_LINE MATCHES "^#")
                    # Create the addon's CMake target (without linking to host).
                    _tc_load_addon(${_TC_LINE})
                    if(TARGET ${_TC_LINE})
                        # Compile-time: propagate headers / defs / options.
                        # Headers go to BOTH host and guest because the host's
                        # main.cpp typically transitively includes the user's
                        # tcApp.h, which may pull in addon headers. The host
                        # never CALLS addon code so it doesn't need to link
                        # the static lib — only see the declarations.
                        get_target_property(_TC_A_INCS ${_TC_LINE} INTERFACE_INCLUDE_DIRECTORIES)
                        if(_TC_A_INCS)
                            target_include_directories(guest PRIVATE ${_TC_A_INCS})
                            target_include_directories(${PROJECT_NAME} PRIVATE ${_TC_A_INCS})
                        endif()
                        get_target_property(_TC_A_SYS_INCS ${_TC_LINE} INTERFACE_SYSTEM_INCLUDE_DIRECTORIES)
                        if(_TC_A_SYS_INCS)
                            target_include_directories(guest        SYSTEM PRIVATE ${_TC_A_SYS_INCS})
                            target_include_directories(${PROJECT_NAME} SYSTEM PRIVATE ${_TC_A_SYS_INCS})
                        endif()
                        get_target_property(_TC_A_DEFS ${_TC_LINE} INTERFACE_COMPILE_DEFINITIONS)
                        if(_TC_A_DEFS)
                            target_compile_definitions(guest        PRIVATE ${_TC_A_DEFS})
                            target_compile_definitions(${PROJECT_NAME} PRIVATE ${_TC_A_DEFS})
                        endif()
                        get_target_property(_TC_A_OPTS ${_TC_LINE} INTERFACE_COMPILE_OPTIONS)
                        if(_TC_A_OPTS)
                            target_compile_options(guest        PRIVATE ${_TC_A_OPTS})
                            target_compile_options(${PROJECT_NAME} PRIVATE ${_TC_A_OPTS})
                        endif()

                        # Link-time: link the addon static lib's archive file
                        # directly into the GUEST only. Using $<TARGET_FILE:..>
                        # skips CMake's transitive resolution, so the addon's
                        # PUBLIC TrussC dependency does NOT pull TrussC into
                        # the guest .dylib — TrussC stays a singleton in the
                        # host, addon code in the guest leaves TrussC symbols
                        # unresolved at link time, and dyld resolves them
                        # against the host process at dlopen time.
                        get_target_property(_TC_A_TYPE ${_TC_LINE} TYPE)
                        if(_TC_A_TYPE STREQUAL "STATIC_LIBRARY")
                            # Linux requires every object file linked into a
                            # shared library to be position-independent. Static
                            # libs default to non-PIC on Linux/GCC, so the
                            # guest .so link fails with "relocation R_X86_64_PC32
                            # ... can not be used when making a shared object;
                            # recompile with -fPIC". Forcing PIC on the addon
                            # target itself is harmless on macOS/Windows.
                            set_target_properties(${_TC_LINE} PROPERTIES
                                POSITION_INDEPENDENT_CODE ON)
                            target_link_libraries(guest PRIVATE $<TARGET_FILE:${_TC_LINE}>)
                            add_dependencies(guest ${_TC_LINE})
                        endif()
                        # INTERFACE_LIBRARY (header-only addons): nothing to link.
                    endif()
                endif()
            endforeach()
        endif()
    else()
        # Normal build: link addons into the project executable.
        apply_addons(${PROJECT_NAME})
    endif()

    # Include project-local CMake config if it exists
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/local.cmake")
        include("${CMAKE_CURRENT_SOURCE_DIR}/local.cmake")
        message(STATUS "[${PROJECT_NAME}] Loaded local.cmake")
    endif()

    # Apply after local.cmake so one project-local switch controls both targets.
    # Restrict the PCH to C++: C and Objective-C sources retain their language.
    _tc_app_precompile_headers(${PROJECT_NAME})
    if(TARGET guest)
        _tc_app_precompile_headers(guest)
    endif()

    # Names and Info.plist local.cmake may set (the CMake target stays ${PROJECT_NAME}):
    #   TC_OUTPUT_NAME  - file name of the built desktop app: bin/<name>.app, <name>.exe or <name>
    #                     (web, Android and iOS keep the project name)
    #   TC_DISPLAY_NAME - human-readable name (Finder/Dock on macOS, app menu on iOS);
    #                     overrides trussc_app(DISPLAY_NAME ...)
    #   TC_INFO_PLIST   - Info.plist template for macOS / iOS, relative to the project
    #                     (start from ${TRUSSC_DIR}/resources/Info.plist.in)
    set(_TC_DESKTOP_BUILD TRUE)
    if(EMSCRIPTEN OR ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "iOS")
        set(_TC_DESKTOP_BUILD FALSE)
    endif()
    if(_TC_DESKTOP_BUILD AND NOT "${TC_OUTPUT_NAME}" STREQUAL "")
        set_target_properties(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "${TC_OUTPUT_NAME}")
    endif()
    if(NOT "${TC_DISPLAY_NAME}" STREQUAL "")
        set(MACOSX_BUNDLE_DISPLAY_NAME "${TC_DISPLAY_NAME}")
    endif()
    if(NOT "${TC_INFO_PLIST}" STREQUAL "")
        get_filename_component(_TC_INFO_PLIST "${TC_INFO_PLIST}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        if(NOT EXISTS "${_TC_INFO_PLIST}")
            message(FATAL_ERROR "[${PROJECT_NAME}] TC_INFO_PLIST not found: ${_TC_INFO_PLIST}")
        endif()
    elseif(CMAKE_SYSTEM_NAME STREQUAL "iOS")
        set(_TC_INFO_PLIST "${TRUSSC_DIR}/resources/Info-iOS.plist.in")
    else()
        set(_TC_INFO_PLIST "${TRUSSC_DIR}/resources/Info.plist.in")
    endif()
    # trusscli reads this to find the built app (run, dist, IDE launch configs).
    get_target_property(_TC_OUTPUT_NAME ${PROJECT_NAME} OUTPUT_NAME)
    if(NOT _TC_OUTPUT_NAME)
        set(_TC_OUTPUT_NAME "${PROJECT_NAME}")
    endif()
    if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
        set(TC_APP_OUTPUT_NAME "${_TC_OUTPUT_NAME}" CACHE INTERNAL "File name of the built app")
    endif()

    # Bundle identifier for macOS / iOS. local.cmake may set TC_BUNDLE_ID
    # (e.g. "com.example.myApp"); otherwise com.trussc.<project> is used.
    if(TC_BUNDLE_ID)
        set(_TC_BUNDLE_ID "${TC_BUNDLE_ID}")
    else()
        set(_TC_BUNDLE_ID "com.trussc.${PROJECT_NAME}")
    endif()

    # The shader interface exists even for shader-less apps. Hot reload's
    # guest bypasses TrussC's transitive links, so link its requirements too.
    trussc_compile_shaders(${PROJECT_NAME} "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(${PROJECT_NAME} PRIVATE TrussC_shaders ${PROJECT_NAME}_shaders)
    set(_TC_APP_SHADER_TARGETS TrussC_shaders ${PROJECT_NAME}_shaders)
    foreach(_TC_SHADER_ADDON IN LISTS _TC_LOADED_ADDONS)
        if(TARGET ${_TC_SHADER_ADDON}_shaders)
            list(APPEND _TC_APP_SHADER_TARGETS ${_TC_SHADER_ADDON}_shaders)
        endif()
    endforeach()
    if(EMSCRIPTEN)
        # --check-web needs the same generated headers as an app compile, but
        # must not build tc_core_ready (which compiles the entire core).
        set(_TC_WEB_CHECK_HEADERS "")
        foreach(_TC_SHADER_TARGET IN LISTS _TC_APP_SHADER_TARGETS)
            get_target_property(_TC_SHADER_SCRIPT ${_TC_SHADER_TARGET} TC_SHADER_GENERATE_SCRIPT)
            if(_TC_SHADER_SCRIPT)
                string(APPEND _TC_WEB_CHECK_HEADERS "include([==[${_TC_SHADER_SCRIPT}]==])\n")
            endif()
        endforeach()
        file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/_tc_web_check_headers.cmake"
            CONTENT "${_TC_WEB_CHECK_HEADERS}")
    endif()
    if(NOT TARGET guest)
        # Under hot reload only the guest gets these: on Windows a guest
        # build also builds the host (it links the host's import library),
        # and dirty host objects would relink the running executable.
        trussc_shader_object_depends(${PROJECT_NAME} ${_TC_APP_SHADER_TARGETS})
    endif()
    if(TARGET guest)
        target_link_libraries(guest PRIVATE TrussC_shaders ${PROJECT_NAME}_shaders)
        # Include shaders from all loaded addons, including addon dependencies.
        # Linking archives by file and copying INTERFACE properties above do
        # not carry these transitive generation requirements.
        foreach(_TC_SHADER_ADDON IN LISTS _TC_LOADED_ADDONS)
            if(TARGET ${_TC_SHADER_ADDON}_shaders)
                target_link_libraries(${PROJECT_NAME} PRIVATE ${_TC_SHADER_ADDON}_shaders)
                target_link_libraries(guest PRIVATE ${_TC_SHADER_ADDON}_shaders)
            endif()
        endforeach()
        trussc_shader_object_depends(guest ${_TC_APP_SHADER_TARGETS})
    endif()

    # Output settings
    if(ANDROID)
        if(NOT "$ENV{USERPROFILE}" STREQUAL "")
            set(_USER_DIR "$ENV{USERPROFILE}")
        else()
            set(_USER_DIR "$ENV{HOME}")
        endif()

        string(REPLACE "\\" "/" ANDROID_HOME $ENV{ANDROID_HOME})

        # Android: build .so, then package into APK via post-build script
        set(_TC_APK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/bin/android")
        set(_TC_APK_STAGING "${CMAKE_CURRENT_BINARY_DIR}/apk_staging")
        set(_TC_LIB_DIR "${_TC_APK_STAGING}/lib/arm64-v8a")

        # Generate AndroidManifest.xml from template.
        # The package segment must be a valid Java identifier: only [A-Za-z0-9_]
        # and must start with a letter/underscore. Sanitise the project name so
        # hyphenated names (e.g. "example-basic") don't produce an invalid
        # package like com.trussc.example-basic.
        string(REGEX REPLACE "[^a-zA-Z0-9_]" "_" _TC_SAFE_NAME "${PROJECT_NAME}")
        string(REGEX REPLACE "^([^a-zA-Z_])" "app\\1" _TC_SAFE_NAME "${_TC_SAFE_NAME}")
        set(TC_APP_PACKAGE "com.trussc.${_TC_SAFE_NAME}")
        set(TC_APP_LIB_NAME "${PROJECT_NAME}")
        # Allow projects to ship their own manifest under android/. If
        # AndroidManifest.xml.in is present, it's run through configure_file
        # (so @TC_APP_PACKAGE@ / @TC_APP_LIB_NAME@ still expand); a plain
        # AndroidManifest.xml is copied as-is. Falls back to the framework
        # default, which carries every permission the core APIs might need.
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/android/AndroidManifest.xml.in")
            set(_TC_MANIFEST_TEMPLATE "${CMAKE_CURRENT_SOURCE_DIR}/android/AndroidManifest.xml.in")
            message(STATUS "[${PROJECT_NAME}] Using project-local android/AndroidManifest.xml.in")
        elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/android/AndroidManifest.xml")
            set(_TC_MANIFEST_TEMPLATE "${CMAKE_CURRENT_SOURCE_DIR}/android/AndroidManifest.xml")
            message(STATUS "[${PROJECT_NAME}] Using project-local android/AndroidManifest.xml")
        else()
            set(_TC_MANIFEST_TEMPLATE "${TRUSSC_DIR}/resources/android/AndroidManifest.xml.in")
        endif()
        # Core Java (the opt-in foreground service) is compiled into every APK.
        # Project/addon Java uses the same javac/d8 packaging path.
        set(_TC_JAVA_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android/java")
        set(_TC_RES_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android/res")

        # Collect android/java and android/res from the project AND every
        # loaded addon. An addon may ship `<addon>/android/java/*.java`
        # (e.g. a DeviceAdminReceiver) and `<addon>/android/res/`; these are
        # compiled and packaged alongside the project's own.
        #
        # Manifest entries are NOT injected: the app's AndroidManifest.xml is
        # the single source of truth (so the app can deliberately restrict
        # which permissions ship). Instead, an addon may *advertise* the
        # manifest lines it needs by shipping `<addon>/android/manifest/*.xml`
        # fragments. At configure time those are gathered into a single
        # advisory file and surfaced via a message — the user pastes (and
        # trims) them into their own manifest by hand.
        set(_TC_ANDROID_JAVA_DIRS "${TRUSSC_DIR}/resources/android/java")
        set(_TC_ANDROID_RES_DIRS "")
        set(_TC_ANDROID_MANIFEST_HINTS "")  # "<addon>|<fragment-path>" pairs
        if(EXISTS "${_TC_JAVA_SRC_DIR}")
            list(APPEND _TC_ANDROID_JAVA_DIRS "${_TC_JAVA_SRC_DIR}")
        endif()
        if(EXISTS "${_TC_RES_DIR}")
            list(APPEND _TC_ANDROID_RES_DIRS "${_TC_RES_DIR}")
        endif()
        foreach(_TC_A ${_TC_LOADED_ADDONS})
            _tc_addon_path("${_TC_A}" _TC_AP)
            if(EXISTS "${_TC_AP}/android/java")
                list(APPEND _TC_ANDROID_JAVA_DIRS "${_TC_AP}/android/java")
                message(STATUS "[${PROJECT_NAME}] Addon Java: ${_TC_A}/android/java")
            endif()
            if(EXISTS "${_TC_AP}/android/res")
                list(APPEND _TC_ANDROID_RES_DIRS "${_TC_AP}/android/res")
                message(STATUS "[${PROJECT_NAME}] Addon res: ${_TC_A}/android/res")
            endif()
            if(EXISTS "${_TC_AP}/android/manifest")
                file(GLOB _TC_MF "${_TC_AP}/android/manifest/*.xml")
                foreach(_TC_MFF ${_TC_MF})
                    list(APPEND _TC_ANDROID_MANIFEST_HINTS "${_TC_A}|${_TC_MFF}")
                endforeach()
            endif()
        endforeach()

        if(_TC_ANDROID_JAVA_DIRS)
            set(TC_APP_HAS_CODE "true")
        else()
            set(TC_APP_HAS_CODE "false")
        endif()
        set(_TC_MANIFEST_OUT "${CMAKE_CURRENT_BINARY_DIR}/AndroidManifest.xml")
        configure_file("${_TC_MANIFEST_TEMPLATE}" "${_TC_MANIFEST_OUT}" @ONLY)

        # Advisory: addons that ship manifest fragments don't edit the app
        # manifest themselves. Gather them into one file and tell the user, so
        # they can copy in only what they want (e.g. drop a permission they'd
        # rather not request).
        if(_TC_ANDROID_MANIFEST_HINTS)
            set(_TC_MANIFEST_HINT_OUT "${CMAKE_CURRENT_BINARY_DIR}/REQUIRED_MANIFEST_SNIPPET.xml")
            set(_TC_HINT_BODY "<!-- Manifest lines requested by addons. Paste the parts you want\n     into your app's android/AndroidManifest.xml. Nothing here is\n     applied automatically. -->\n")
            set(_TC_HINT_ADDONS "")
            foreach(_TC_PAIR ${_TC_ANDROID_MANIFEST_HINTS})
                string(REPLACE "|" ";" _TC_PARTS "${_TC_PAIR}")
                list(GET _TC_PARTS 0 _TC_HA)
                list(GET _TC_PARTS 1 _TC_HF)
                file(READ "${_TC_HF}" _TC_HFC)
                string(APPEND _TC_HINT_BODY "\n<!-- from ${_TC_HA} -->\n${_TC_HFC}\n")
                list(APPEND _TC_HINT_ADDONS "${_TC_HA}")
            endforeach()
            file(WRITE "${_TC_MANIFEST_HINT_OUT}" "${_TC_HINT_BODY}")
            list(REMOVE_DUPLICATES _TC_HINT_ADDONS)
            string(REPLACE ";" ", " _TC_HINT_ADDONS_STR "${_TC_HINT_ADDONS}")
            message(NOTICE "[${PROJECT_NAME}] Addon(s) request AndroidManifest entries: ${_TC_HINT_ADDONS_STR}")
            message(NOTICE "[${PROJECT_NAME}]   Review and copy as needed: ${_TC_MANIFEST_HINT_OUT}")
        endif()

        # Output .so directly into staging
        file(MAKE_DIRECTORY "${_TC_LIB_DIR}")
        set_target_properties(${PROJECT_NAME} PROPERTIES
            LIBRARY_OUTPUT_DIRECTORY "${_TC_LIB_DIR}"
            LIBRARY_OUTPUT_DIRECTORY_DEBUG "${_TC_LIB_DIR}"
            LIBRARY_OUTPUT_DIRECTORY_RELEASE "${_TC_LIB_DIR}"
            LIBRARY_OUTPUT_DIRECTORY_RELWITHDEBINFO "${_TC_LIB_DIR}"
        )

        set(ANDROID_BUILD_TOOLS_DIR "${ANDROID_HOME}/build-tools")
        FILE(GLOB children RELATIVE "${ANDROID_BUILD_TOOLS_DIR}" "${ANDROID_BUILD_TOOLS_DIR}/*")
        set(ANDROID_BUILD_TOOLS_LATEST_VERSION "")
        FOREACH(child ${children})
            IF(IS_DIRECTORY ${ANDROID_BUILD_TOOLS_DIR}/${child})
            set(ANDROID_BUILD_TOOLS_LATEST_VERSION "${child}")
            ENDIF()
        ENDFOREACH()
        if(NOT ANDROID_BUILD_TOOLS_LATEST_VERSION STREQUAL "")
            set(ANDROID_BUILD_TOOLS_DIR "${ANDROID_HOME}/build-tools/${ANDROID_BUILD_TOOLS_LATEST_VERSION}")
        endif()

        # Post-build: package APK (if Android SDK build-tools available)
        find_program(_TC_AAPT aapt HINTS "${ANDROID_BUILD_TOOLS_DIR}")
        find_program(_TC_ZIPALIGN zipalign HINTS "${ANDROID_BUILD_TOOLS_DIR}")
        find_program(_TC_APKSIGNER apksigner HINTS "${ANDROID_BUILD_TOOLS_DIR}")
        if("${_TC_APKSIGNER}" MATCHES "NOTFOUND$")
            if(EXISTS "${ANDROID_BUILD_TOOLS_DIR}/apksigner.bat")
                set(_TC_APKSIGNER "${ANDROID_BUILD_TOOLS_DIR}/apksigner.bat")
            endif()
        endif()

        if(_TC_AAPT AND _TC_ZIPALIGN AND _TC_APKSIGNER AND EXISTS "${_USER_DIR}/.android/debug.keystore")
            # Find android.jar
            set(_TC_ANDROID_JAR_PARENT_DIR "${ANDROID_HOME}/platforms")
            FILE(GLOB children RELATIVE "${_TC_ANDROID_JAR_PARENT_DIR}" "${_TC_ANDROID_JAR_PARENT_DIR}/*")
            set(ANDROID_PLATFORM_JAR_LATEST_VERSION "")
            FOREACH(child ${children})
                IF(IS_DIRECTORY ${_TC_ANDROID_JAR_PARENT_DIR}/${child})
                    IF(${child} MATCHES "^android-")
                        set(ANDROID_PLATFORM_JAR_LATEST_VERSION "${child}")
                    ENDIF()
                ENDIF()
            ENDFOREACH()
            if(NOT ANDROID_PLATFORM_JAR_LATEST_VERSION STREQUAL "")
                set(_TC_ANDROID_JAR "${ANDROID_HOME}/platforms/${ANDROID_PLATFORM_JAR_LATEST_VERSION}/android.jar")
            endif()

            if(NOT EXISTS "${_TC_ANDROID_JAR}")
                message(FATAL_ERROR "[${PROJECT_NAME}] ${ANDROID_HOME}/platforms/android-XXX/android.jar not found")
            endif()

            file(MAKE_DIRECTORY "${_TC_APK_DIR}")
            set(_TC_UNSIGNED "${CMAKE_CURRENT_BINARY_DIR}/unsigned.apk")
            set(_TC_ALIGNED "${CMAKE_CURRENT_BINARY_DIR}/aligned.apk")
            set(_TC_APK_OUT "${_TC_APK_DIR}/${PROJECT_NAME}.apk")

            # Compile core, project and addon Java together; package optional resources.
            set(_TC_PRE_CMDS)
            set(_TC_AAPT_EXTRA_ARGS)
            if(_TC_ANDROID_JAVA_DIRS)
                find_program(_TC_JAVAC javac HINTS "$ENV{JAVA_HOME}/bin")
                find_program(_TC_D8 d8 HINTS "${ANDROID_BUILD_TOOLS_DIR}")
                if(NOT _TC_JAVAC OR "${_TC_JAVAC}" MATCHES "NOTFOUND$")
                    message(FATAL_ERROR "[${PROJECT_NAME}] javac not found but android/java/ exists")
                endif()
                if(NOT _TC_D8 OR "${_TC_D8}" MATCHES "NOTFOUND$")
                    message(FATAL_ERROR "[${PROJECT_NAME}] d8 not found in ${ANDROID_BUILD_TOOLS_DIR} but android/java/ exists")
                endif()

                find_program(_TC_JAR jar HINTS "$ENV{JAVA_HOME}/bin")
                if(NOT _TC_JAR OR "${_TC_JAR}" MATCHES "NOTFOUND$")
                    message(FATAL_ERROR "[${PROJECT_NAME}] jar (from JDK) not found")
                endif()

                # Glob .java across the project + all contributing addons.
                set(_TC_JAVA_SRCS "")
                foreach(_TC_JD ${_TC_ANDROID_JAVA_DIRS})
                    file(GLOB_RECURSE _TC_JD_SRCS "${_TC_JD}/*.java")
                    list(APPEND _TC_JAVA_SRCS ${_TC_JD_SRCS})
                endforeach()
                set(_TC_CLASSES_DIR "${CMAKE_CURRENT_BINARY_DIR}/java_classes")
                set(_TC_CLASSES_JAR "${CMAKE_CURRENT_BINARY_DIR}/classes.jar")
                # classes.dex is dropped at the apk_staging root — aapt will
                # then bundle it into the APK alongside lib/arm64-v8a/*.so.
                list(APPEND _TC_PRE_CMDS
                    COMMAND ${CMAKE_COMMAND} -E rm -rf "${_TC_CLASSES_DIR}"
                    COMMAND ${CMAKE_COMMAND} -E make_directory "${_TC_CLASSES_DIR}"
                    COMMAND ${_TC_JAVAC}
                        -d "${_TC_CLASSES_DIR}"
                        -classpath "${_TC_ANDROID_JAR}"
                        -source 1.8 -target 1.8
                        ${_TC_JAVA_SRCS}
                    COMMAND ${_TC_JAR} cf "${_TC_CLASSES_JAR}" -C "${_TC_CLASSES_DIR}" .
                    COMMAND ${_TC_D8}
                        --output "${_TC_APK_STAGING}"
                        --lib "${_TC_ANDROID_JAR}"
                        --no-desugaring
                        "${_TC_CLASSES_JAR}"
                )
                message(STATUS "[${PROJECT_NAME}] Java compile enabled (${_TC_ANDROID_JAVA_DIRS})")
            endif()
            # aapt accepts repeated -S; pass each project/addon res dir.
            foreach(_TC_RD ${_TC_ANDROID_RES_DIRS})
                list(APPEND _TC_AAPT_EXTRA_ARGS -S "${_TC_RD}")
                message(STATUS "[${PROJECT_NAME}] Android res dir enabled (${_TC_RD})")
            endforeach()

            # Data changes must also trigger packaging when no C++ source changed.
            file(GLOB_RECURSE _TC_ANDROID_DATA FOLLOW_SYMLINKS CONFIGURE_DEPENDS LIST_DIRECTORIES false
                "${CMAKE_CURRENT_SOURCE_DIR}/bin/data/*")
            set_property(TARGET ${PROJECT_NAME} APPEND PROPERTY LINK_DEPENDS ${_TC_ANDROID_DATA})
            # A changed file list (including deletion of the last file) forces a relink.
            file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/android-data-files.txt"
                CONTENT "${_TC_ANDROID_DATA}")
            set_property(TARGET ${PROJECT_NAME} APPEND PROPERTY LINK_DEPENDS
                "${CMAKE_CURRENT_BINARY_DIR}/android-data-files.txt"
                "${_TC_HR_TRUSSC_DIR}/cmake/tc_android_assets.cmake")
            set(_TC_ASSETS_DIR "${CMAKE_CURRENT_BINARY_DIR}/apk_assets")
            add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
                ${_TC_PRE_CMDS}
                COMMAND ${CMAKE_COMMAND}
                    "-DDATA_DIR=${CMAKE_CURRENT_SOURCE_DIR}/bin/data"
                    "-DASSETS_DIR=${_TC_ASSETS_DIR}"
                    -P "${_TC_HR_TRUSSC_DIR}/cmake/tc_android_assets.cmake"
                # Override aapt's default ignore rules; no staged name is .DS_Store.
                COMMAND ${_TC_AAPT} package -f
                    -A "${_TC_ASSETS_DIR}"
                    --ignore-assets ".DS_Store"
                    -0 png -0 jpg -0 jpeg -0 ogg -0 mp3 -0 wav -0 mp4 -0 ttf -0 otf
                    -M "${_TC_MANIFEST_OUT}"
                    -I "${_TC_ANDROID_JAR}"
                    ${_TC_AAPT_EXTRA_ARGS}
                    -F "${_TC_UNSIGNED}"
                    "${_TC_APK_STAGING}"
                COMMAND ${_TC_ZIPALIGN} -f 4 "${_TC_UNSIGNED}" "${_TC_ALIGNED}"
                COMMAND ${_TC_APKSIGNER} sign
                    --ks "${_USER_DIR}/.android/debug.keystore"
                    --ks-pass pass:android --key-pass pass:android
                    --out "${_TC_APK_OUT}" "${_TC_ALIGNED}"
                COMMENT "[${PROJECT_NAME}] Packaging APK → ${_TC_APK_OUT}"
                VERBATIM
            )
            message(STATUS "[${PROJECT_NAME}] APK auto-packaging enabled")
        else()
            message(STATUS "[${PROJECT_NAME}] Android SDK build-tools not found — APK packaging disabled (build .so only)")
        endif()

    elseif(EMSCRIPTEN)
        # Emscripten: HTML output
        include("${TRUSSC_DIR}/cmake/tc_web_paths.cmake")
        tc_web_paths(${PROJECT_NAME} PRIVATE)
        set_target_properties(${PROJECT_NAME} PROPERTIES
            SUFFIX ".html"
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/bin"
        )
        # Both backends share a shell; only WebGPU builds require navigator.gpu.
        if(NOT DEFINED TC_WEB_BACKEND OR TC_WEB_BACKEND STREQUAL "WGPU")
            set(TC_WEB_REQUIRES_WEBGPU true)
        else()
            set(TC_WEB_REQUIRES_WEBGPU false)
        endif()
        set(_TC_SHELL_FILE "${CMAKE_CURRENT_BINARY_DIR}/trussc-shell.html")
        configure_file("${TC_ROOT}/core/platform/web/shell.html" "${_TC_SHELL_FILE}" @ONLY)
        set_property(TARGET ${PROJECT_NAME} APPEND PROPERTY LINK_DEPENDS "${_TC_SHELL_FILE}")
        # Hex encoding preserves project-name identity without JS/path escaping.
        string(HEX "${PROJECT_NAME}" _TC_WEB_APP_ID)
        configure_file("${TC_ROOT}/core/platform/web/userdata.js.in"
            "${CMAKE_CURRENT_BINARY_DIR}/trussc-userdata.js" @ONLY)
        set_property(TARGET ${PROJECT_NAME} APPEND PROPERTY LINK_DEPENDS
            "${CMAKE_CURRENT_BINARY_DIR}/trussc-userdata.js")
        # Common Emscripten link options
        target_link_options(${PROJECT_NAME} PRIVATE
            -sALLOW_MEMORY_GROWTH=1
            -sALLOW_TABLE_GROWTH=1
            -sFETCH=1
            -lidbfs.js
            --pre-js=${CMAKE_CURRENT_BINARY_DIR}/trussc-userdata.js
            -sASYNCIFY=1
            --shell-file=${_TC_SHELL_FILE}
        )
        # Emscripten 6.x flipped GROWABLE_ARRAYBUFFERS on by default, which backs
        # the wasm heap with a resizable ArrayBuffer. Current browsers reject
        # views over resizable buffers in TextDecoder and WebGL2 texture uploads,
        # so apps die at runtime (WGPU: inside the emdawnwebgpu JS bindings;
        # WebGL2: texSubImage2D). Force the pre-6.x grow-and-detach behavior.
        if(EMSCRIPTEN_VERSION VERSION_GREATER_EQUAL "6.0")
            target_link_options(${PROJECT_NAME} PRIVATE -sGROWABLE_ARRAYBUFFERS=0)
        endif()
        # Backend-specific link options
        # TC_WEB_BACKEND is set in core/CMakeLists.txt (defaults to WGPU)
        if(NOT DEFINED TC_WEB_BACKEND)
            set(TC_WEB_BACKEND "WGPU")
        endif()
        if(TC_WEB_BACKEND STREQUAL "WGPU")
            target_link_options(${PROJECT_NAME} PRIVATE --use-port=emdawnwebgpu)
        else()
            target_link_options(${PROJECT_NAME} PRIVATE
                -sMIN_WEBGL_VERSION=2
                -sMAX_WEBGL_VERSION=2
            )
        endif()
        # Auto-preload bin/data folder if it exists and is non-empty
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/bin/data")
            file(GLOB _TC_DATA_FILES "${CMAKE_CURRENT_SOURCE_DIR}/bin/data/*")
            if(_TC_DATA_FILES)
                include("${TRUSSC_DIR}/cmake/tc_web_data.cmake")
                tc_web_data(${PROJECT_NAME} "${CMAKE_CURRENT_SOURCE_DIR}/bin/data")
                message(STATUS "[${PROJECT_NAME}] Preloading data folder for Emscripten")
            endif()
        endif()
    elseif(CMAKE_SYSTEM_NAME STREQUAL "iOS")
        set_target_properties(${PROJECT_NAME} PROPERTIES
            MACOSX_BUNDLE TRUE
            MACOSX_BUNDLE_BUNDLE_NAME "${MACOSX_BUNDLE_DISPLAY_NAME}"
            MACOSX_BUNDLE_GUI_IDENTIFIER "${_TC_BUNDLE_ID}"
            MACOSX_BUNDLE_BUNDLE_VERSION "1.0"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "1.0"
            MACOSX_BUNDLE_INFO_PLIST "${_TC_INFO_PLIST}"
            XCODE_GENERATE_SCHEME TRUE
            XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
            XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${_TC_BUNDLE_ID}"
        )
        # Code signing: always allow automatic signing, let user pick team in Xcode
        set_target_properties(${PROJECT_NAME} PROPERTIES
            XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "Apple Development"
            XCODE_ATTRIBUTE_CODE_SIGN_STYLE "Automatic"
            XCODE_ATTRIBUTE_CODE_SIGNING_REQUIRED "YES"
            XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED "YES"
        )
        if(TRUSSC_IOS_TEAM_ID)
            set_target_properties(${PROJECT_NAME} PROPERTIES
                XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "${TRUSSC_IOS_TEAM_ID}"
            )
        endif()
        # Copy data folder into app bundle
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/bin/data")
            file(GLOB_RECURSE _TC_DATA_FILES "${CMAKE_CURRENT_SOURCE_DIR}/bin/data/*")
            foreach(_data_file ${_TC_DATA_FILES})
                file(RELATIVE_PATH _rel_path "${CMAKE_CURRENT_SOURCE_DIR}/bin/data" "${_data_file}")
                get_filename_component(_rel_dir "${_rel_path}" DIRECTORY)
                set_source_files_properties("${_data_file}" PROPERTIES
                    MACOSX_PACKAGE_LOCATION "data/${_rel_dir}")
                target_sources(${PROJECT_NAME} PRIVATE "${_data_file}")
            endforeach()
        endif()
        trussc_setup_icon(${PROJECT_NAME})
    elseif(APPLE)
        set_target_properties(${PROJECT_NAME} PROPERTIES
            MACOSX_BUNDLE TRUE
            MACOSX_BUNDLE_BUNDLE_NAME "${MACOSX_BUNDLE_DISPLAY_NAME}"
            MACOSX_BUNDLE_GUI_IDENTIFIER "${_TC_BUNDLE_ID}"
            XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${_TC_BUNDLE_ID}"
            MACOSX_BUNDLE_BUNDLE_VERSION "1.0"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "1.0"
            MACOSX_BUNDLE_INFO_PLIST "${_TC_INFO_PLIST}"
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/bin"
            RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_CURRENT_SOURCE_DIR}/bin"
            RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_CURRENT_SOURCE_DIR}/bin"
            RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_CURRENT_SOURCE_DIR}/bin"
            RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_CURRENT_SOURCE_DIR}/bin"
            # Xcode: Generate scheme and set as default target
            XCODE_GENERATE_SCHEME TRUE
            XCODE_SCHEME_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        )
        trussc_setup_icon(${PROJECT_NAME})
    else()
        set_target_properties(${PROJECT_NAME} PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/bin"
            RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_CURRENT_SOURCE_DIR}/bin"
            RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_CURRENT_SOURCE_DIR}/bin"
            RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO "${CMAKE_CURRENT_SOURCE_DIR}/bin"
            RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL "${CMAKE_CURRENT_SOURCE_DIR}/bin"
        )
        # Visual Studio: Set as startup project
        set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT ${PROJECT_NAME})
        # Windows/Linux: Setup icon
        trussc_setup_icon(${PROJECT_NAME})
        # Windows: application manifest (UTF-8 process code page, long paths)
        trussc_setup_manifest(${PROJECT_NAME})
    endif()

    # =========================================================================
    # Addon-contributed runtime files (registered via tc_addon_bundle_file).
    # apply_addons() above runs in this same scope, so addons have already
    # appended to the GLOBAL property by now. We do the actual copy here, in the
    # app target's own directory, to avoid cross-directory target mutation.
    #   - macOS : copied into App.app/Contents/<dest> (e.g. Resources/default.metallib)
    #   - Win/Linux : copied next to the executable (DLL / .so co-location)
    # =========================================================================
    get_property(_TC_BUNDLE_FILES GLOBAL PROPERTY TC_ADDON_BUNDLE_FILES)
    if(_TC_BUNDLE_FILES)
        foreach(_TC_ENTRY IN LISTS _TC_BUNDLE_FILES)
            string(FIND "${_TC_ENTRY}" "|" _TC_SEP)
            string(SUBSTRING "${_TC_ENTRY}" 0 ${_TC_SEP} _TC_DEST)
            math(EXPR _TC_AFTER "${_TC_SEP} + 1")
            string(SUBSTRING "${_TC_ENTRY}" ${_TC_AFTER} -1 _TC_PATH)
            get_filename_component(_TC_FNAME "${_TC_PATH}" NAME)
            if(CMAKE_SYSTEM_NAME STREQUAL "iOS" OR EMSCRIPTEN OR ANDROID)
                # Not handled on these targets for now.
            elseif(APPLE)
                add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E make_directory
                        "$<TARGET_BUNDLE_CONTENT_DIR:${PROJECT_NAME}>/${_TC_DEST}"
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "${_TC_PATH}"
                        "$<TARGET_BUNDLE_CONTENT_DIR:${PROJECT_NAME}>/${_TC_DEST}/${_TC_FNAME}"
                    COMMENT "[${PROJECT_NAME}] Bundling addon runtime file: ${_TC_FNAME} -> Contents/${_TC_DEST}"
                    VERBATIM)
            elseif(WIN32 OR (UNIX AND NOT APPLE))
                add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "${_TC_PATH}" "$<TARGET_FILE_DIR:${PROJECT_NAME}>/${_TC_FNAME}"
                    COMMENT "[${PROJECT_NAME}] Copying addon runtime file: ${_TC_FNAME}"
                    VERBATIM)
            endif()
        endforeach()
    endif()

    message(STATUS "[${PROJECT_NAME}] TrussC app configured")
endmacro()
