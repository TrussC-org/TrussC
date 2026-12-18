# ELF naming does not require exporting the static busy fixture.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID)
    add_library(profilingElfGuest SHARED EXCLUDE_FROM_ALL "${CMAKE_CURRENT_LIST_DIR}/fixtures/elfGuest.cpp")
    # Keep the fixture with the executable, not in a disposable build tree.
    set_target_properties(profilingElfGuest PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY "$<TARGET_FILE_DIR:${PROJECT_NAME}>")
    set_property(SOURCE "${CMAKE_CURRENT_LIST_DIR}/src/main.cpp" APPEND PROPERTY
        COMPILE_DEFINITIONS TC_PROFILING_ELF_GUEST="$<TARGET_FILE:profilingElfGuest>")
    add_library(profilingElfStrippedGuest SHARED EXCLUDE_FROM_ALL "${CMAKE_CURRENT_LIST_DIR}/fixtures/elfStrippedGuest.cpp")
    set_target_properties(profilingElfStrippedGuest PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY "$<TARGET_FILE_DIR:${PROJECT_NAME}>")
    if(CMAKE_STRIP)
        add_custom_command(TARGET profilingElfStrippedGuest POST_BUILD
            COMMAND "${CMAKE_STRIP}" --strip-unneeded "$<TARGET_FILE:profilingElfStrippedGuest>"
            VERBATIM)
    else()
        target_link_options(profilingElfStrippedGuest PRIVATE -Wl,-s)
    endif()
    set_property(SOURCE "${CMAKE_CURRENT_LIST_DIR}/src/main.cpp" APPEND PROPERTY
        COMPILE_DEFINITIONS TC_PROFILING_ELF_STRIPPED_GUEST="$<TARGET_FILE:profilingElfStrippedGuest>")
    foreach(generation 0 1)
        add_library(profilingReload${generation} SHARED EXCLUDE_FROM_ALL
            "${CMAKE_CURRENT_LIST_DIR}/fixtures/reloadSymbols.cpp")
        target_compile_definitions(profilingReload${generation} PRIVATE GENERATION=${generation})
        target_compile_options(profilingReload${generation} PRIVATE -O0)
        set_target_properties(profilingReload${generation} PROPERTIES
            LIBRARY_OUTPUT_DIRECTORY "$<TARGET_FILE_DIR:${PROJECT_NAME}>")
        set_property(SOURCE "${CMAKE_CURRENT_LIST_DIR}/src/main.cpp" APPEND PROPERTY
            COMPILE_DEFINITIONS TC_PROFILING_RELOAD_${generation}="$<TARGET_FILE:profilingReload${generation}>")
    endforeach()
    add_custom_target(profilingFixtures DEPENDS
        "$<$<NOT:$<CONFIG:Release,MinSizeRel>>:profilingReload0>"
        "$<$<NOT:$<CONFIG:Release,MinSizeRel>>:profilingReload1>"
        "$<$<NOT:$<CONFIG:Release,MinSizeRel>>:profilingElfGuest>"
        "$<$<NOT:$<CONFIG:Release,MinSizeRel>>:profilingElfStrippedGuest>")
    add_dependencies(${PROJECT_NAME} profilingFixtures)
endif()
# A separate guest TU exercises the same accessor branch as hot-reload DLLs.
# Its guest define differs from the app PCH; compile this fixture without it.
target_sources(${PROJECT_NAME} PRIVATE
    "$<$<NOT:$<CONFIG:Release,MinSizeRel>>:${CMAKE_CURRENT_LIST_DIR}/fixtures/scopeGuest.cpp>")
set_source_files_properties("${CMAKE_CURRENT_LIST_DIR}/fixtures/scopeGuest.cpp" PROPERTIES
    COMPILE_DEFINITIONS TC_HOT_RELOAD_GUEST
    SKIP_PRECOMPILE_HEADERS ON)
