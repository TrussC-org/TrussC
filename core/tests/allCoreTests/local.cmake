# core/tests/allCoreTests: compile every combinable core test into this app.
#
# A test is combined when core/tests/<name>/src/main.cpp exists and the dir
# has no `own-binary` marker (examples/build_all.py uses the same rule).
# Desktop-only fixtures are excluded below on unsupported platforms.
# `daily-only` affects RUN selection in build_all.py, not compilation here:
# every selected test stays registered, and the runner checks the full --list against
# the inventory (including daily-only tests) before selecting PR/daily runs.
# Every .cpp/.c under its src/ is added, and each gets
# TC_CORE_TEST_NAME="<name>", which turns its TC_CORE_TEST_MAIN into a
# registered entry (core/tests/common/tcCoreTest.h). A test's own quoted
# includes resolve relative to its source file, as when it is built alone.
#
# The same selected inventory supplies sources, src/ shaders and local.cmake
# build steps, so plain trusscli builds and build_all.py cannot skip a step.
# Link-time mocks must be own-binary unless reviewed to forward while inactive;
# .github/scripts/tests/test_core_test_build_steps.py guards the reviewed exceptions.

if(EMSCRIPTEN)
    target_link_options(${PROJECT_NAME} PRIVATE -sEXIT_RUNTIME=0
        "--pre-js=${CMAKE_CURRENT_LIST_DIR}/../common/web-args.js")
    set_property(TARGET ${PROJECT_NAME} APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/../common/web-args.js")
endif()

# TC_CORE_TEST_SELECT: a ;-list of the combined tests to compile. Set by
# examples/build_all.py (--shard, CI splits the core tests over several jobs)
# on every configure; empty compiles all of them.
set(TC_CORE_TEST_SELECT "" CACHE STRING "Combined core tests to compile (empty: all)")

get_filename_component(_TC_CORE_TESTS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
file(GLOB _TC_CORE_TEST_DIRS LIST_DIRECTORIES true CONFIGURE_DEPENDS
    "${_TC_CORE_TESTS_DIR}/*")
list(SORT _TC_CORE_TEST_DIRS)

set(_TC_CORE_TEST_NAMES "")
foreach(_TC_DIR IN LISTS _TC_CORE_TEST_DIRS)
    get_filename_component(_TC_NAME "${_TC_DIR}" NAME)
    if(_TC_NAME STREQUAL "allCoreTests"
            OR NOT EXISTS "${_TC_DIR}/src/main.cpp"
            OR EXISTS "${_TC_DIR}/own-binary")
        continue()
    endif()
    # The desktop CLI fixture also compiles tools/trusscli/src (system is unavailable on iOS).
    if(CMAKE_SYSTEM_NAME STREQUAL "iOS" AND _TC_NAME STREQUAL "trusscliPresets")
        continue()
    endif()
    if(TC_CORE_TEST_SELECT AND NOT _TC_NAME IN_LIST TC_CORE_TEST_SELECT)
        continue()
    endif()
    file(GLOB_RECURSE _TC_TEST_SOURCES CONFIGURE_DEPENDS
        "${_TC_DIR}/src/*.cpp" "${_TC_DIR}/src/*.c")
    target_sources(${PROJECT_NAME} PRIVATE ${_TC_TEST_SOURCES})
    set_source_files_properties(${_TC_TEST_SOURCES} PROPERTIES
        COMPILE_DEFINITIONS "TC_CORE_TEST_NAME=\"${_TC_NAME}\"")
    source_group("tests/${_TC_NAME}" FILES ${_TC_TEST_SOURCES})
    list(APPEND _TC_CORE_TEST_NAMES "${_TC_NAME}")
endforeach()

# local.cmake files use their test's source directory and the combined app's
# target. A function keeps path/settings variables local to each test.
function(_tc_core_test_build_steps _TC_TEST_DIR _TC_TEST_NAME)
    set(CMAKE_CURRENT_SOURCE_DIR "${_TC_TEST_DIR}")
    if(EXISTS "${_TC_TEST_DIR}/local.cmake")
        include("${_TC_TEST_DIR}/local.cmake")
    endif()
    # Match trussc_app()'s automatic shader step for each test's own src/.
    trussc_compile_shaders(${_TC_TEST_NAME} "${_TC_TEST_DIR}/src")
    target_link_libraries(${PROJECT_NAME} PRIVATE ${_TC_TEST_NAME}_shaders)
endfunction()

# All sources are present before build steps run (including source properties).
foreach(_TC_NAME IN LISTS _TC_CORE_TEST_NAMES)
    _tc_core_test_build_steps("${_TC_CORE_TESTS_DIR}/${_TC_NAME}" "${_TC_NAME}")
endforeach()

# Include shaders declared by local.cmake in MSVC/Ninja's object dependencies,
# just as trussc_app() does for its app and addon shaders.
get_target_property(_TC_CORE_LINKS ${PROJECT_NAME} LINK_LIBRARIES)
foreach(_TC_LINK IN LISTS _TC_CORE_LINKS)
    if(_TC_LINK MATCHES "_shaders$" AND TARGET "${_TC_LINK}")
        trussc_shader_object_depends(${PROJECT_NAME} ${_TC_LINK})
    endif()
endforeach()

list(LENGTH _TC_CORE_TEST_NAMES _TC_CORE_TEST_COUNT)
message(STATUS "[${PROJECT_NAME}] ${_TC_CORE_TEST_COUNT} core tests: ${_TC_CORE_TEST_NAMES}")
