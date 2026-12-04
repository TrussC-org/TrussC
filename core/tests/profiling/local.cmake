# ELF naming does not require exporting the static busy fixture.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID)
    add_library(profilingElfGuest SHARED "${CMAKE_CURRENT_LIST_DIR}/fixtures/elfGuest.cpp")
    # Keep the fixture with the executable, not in a disposable build tree.
    set_target_properties(profilingElfGuest PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY "$<TARGET_FILE_DIR:${PROJECT_NAME}>")
    add_dependencies(${PROJECT_NAME} profilingElfGuest)
    set_property(SOURCE "${CMAKE_CURRENT_LIST_DIR}/src/main.cpp" APPEND PROPERTY
        COMPILE_DEFINITIONS TC_PROFILING_ELF_GUEST="$<TARGET_FILE:profilingElfGuest>")
    add_library(profilingElfStrippedGuest SHARED "${CMAKE_CURRENT_LIST_DIR}/fixtures/elfStrippedGuest.cpp")
    set_target_properties(profilingElfStrippedGuest PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY "$<TARGET_FILE_DIR:${PROJECT_NAME}>")
    if(CMAKE_STRIP)
        add_custom_command(TARGET profilingElfStrippedGuest POST_BUILD
            COMMAND "${CMAKE_STRIP}" --strip-unneeded "$<TARGET_FILE:profilingElfStrippedGuest>"
            VERBATIM)
    else()
        target_link_options(profilingElfStrippedGuest PRIVATE -Wl,-s)
    endif()
    add_dependencies(${PROJECT_NAME} profilingElfStrippedGuest)
    set_property(SOURCE "${CMAKE_CURRENT_LIST_DIR}/src/main.cpp" APPEND PROPERTY
        COMPILE_DEFINITIONS TC_PROFILING_ELF_STRIPPED_GUEST="$<TARGET_FILE:profilingElfStrippedGuest>")
endif()
