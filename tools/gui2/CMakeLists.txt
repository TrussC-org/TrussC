# Reuse the configured tools dependencies; trussc_app's check targets are
# directory-global, so a second invocation would collide with the CLI's.
file(GLOB shared_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../src/*.cpp")
list(FILTER shared_sources EXCLUDE REGEX "/(main|tcApp)\\.cpp$")
add_executable(trusscli-gui2 src/main.cpp src/ProjectHub.cpp ${shared_sources})
foreach(prop LINK_LIBRARIES LINK_OPTIONS INCLUDE_DIRECTORIES COMPILE_DEFINITIONS COMPILE_OPTIONS)
    get_target_property(value trusscli ${prop})
    # The CLI's console-subsystem switch must not reach the GUI.
    if(value AND prop STREQUAL "COMPILE_DEFINITIONS")
        list(REMOVE_ITEM value TRUSSC_SHOW_CONSOLE)
    endif()
    if(value)
        set_property(TARGET trusscli-gui2 PROPERTY ${prop} "${value}")
    endif()
endforeach()
target_include_directories(trusscli-gui2 PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../src")
target_compile_features(trusscli-gui2 PRIVATE cxx_std_20)
target_compile_definitions(trusscli-gui2 PRIVATE
    TRUSSCLI_VERSION="${TRUSSCLI_VERSION_STR}"
    TRUSSCLI_SOURCE_ID="${TRUSSCLI_SOURCE_ID_STR}")
add_dependencies(trusscli-gui2 _tc_hot_reload_check)
# Same icon as trusscli for now.
trussc_setup_icon(trusscli-gui2 "${CMAKE_CURRENT_SOURCE_DIR}/../icon")
foreach(prop RUNTIME_OUTPUT_DIRECTORY RUNTIME_OUTPUT_DIRECTORY_RELEASE
             RUNTIME_OUTPUT_DIRECTORY_DEBUG RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO
             RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL)
    if(DEFINED CMAKE_${prop})
        set_target_properties(trusscli-gui2 PROPERTIES ${prop} "${CMAKE_${prop}}")
    else()
        set_target_properties(trusscli-gui2 PROPERTIES ${prop} "${CMAKE_CURRENT_SOURCE_DIR}/../bin")
    endif()
endforeach()
if(APPLE)
    set_target_properties(trusscli-gui2 PROPERTIES MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in"
        MACOSX_BUNDLE_GUI_IDENTIFIER "org.trussc.trusscli-gui2"
        MACOSX_BUNDLE_BUNDLE_NAME "TrussC Hub")
elseif(WIN32)
    target_link_libraries(trusscli-gui2 PRIVATE shell32 ole32 uuid dwmapi)
    trussc_setup_manifest(trusscli-gui2)
endif()
