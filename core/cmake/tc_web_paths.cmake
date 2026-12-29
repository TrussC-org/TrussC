# __FILE__ can survive optimization in assertion/log strings, even without DWARF.
# Apply to the core and propagate to app/addon translation units on the Web.
function(tc_web_paths target visibility)
    set(web_home "$ENV{HOME}")
    if(web_home STREQUAL "")
        set(web_home "$ENV{USERPROFILE}")
    endif()
    if(NOT web_home STREQUAL "")
        file(TO_CMAKE_PATH "${web_home}" web_home)
        target_compile_options(${target} ${visibility} "-ffile-prefix-map=${web_home}=.")
    endif()
    target_compile_options(${target} ${visibility}
        "-ffile-prefix-map=${TC_ROOT}=trussc"
        "-ffile-prefix-map=${CMAKE_SOURCE_DIR}=app"
        "-ffile-prefix-map=${CMAKE_BINARY_DIR}=build")
endfunction()
