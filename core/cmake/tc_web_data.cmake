# Give file_packager a filename target. emcc's --preload-file instead derives
# the package identity from its absolute -o path, exposing the build machine.
function(tc_web_data target data_dir)
    # trusscli passes -DPython3_EXECUTABLE for the SDK it manages. Otherwise an
    # interpreter the user already chose wins; EMSDK_PYTHON only fills a gap
    # (FindPython3 does not read it, and PATH may hold the Windows alias).
    if(NOT Python3_EXECUTABLE AND DEFINED ENV{EMSDK_PYTHON} AND EXISTS "$ENV{EMSDK_PYTHON}")
        set(Python3_EXECUTABLE "$ENV{EMSDK_PYTHON}")
    endif()
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(loader "${CMAKE_CURRENT_BINARY_DIR}/${target}-data.js")
    set(package "${target}.data")
    set(output_dir "${CMAKE_CURRENT_SOURCE_DIR}/bin")
    file(GLOB_RECURSE data_files CONFIGURE_DEPENDS LIST_DIRECTORIES false "${data_dir}/*")
    # A changed file list must rebuild the loader as well as changed contents.
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${target}-data-files.txt"
        CONTENT "${data_files}")
    add_custom_command(OUTPUT "${loader}" "${output_dir}/${package}"
        COMMAND "${CMAKE_COMMAND}" "-DPYTHON=${Python3_EXECUTABLE}"
            "-DPACKAGER=${EMSCRIPTEN_ROOT_PATH}/tools/file_packager.py"
            "-DPACKAGE=${package}" "-DDATA_DIR=${data_dir}" "-DLOADER=${loader}"
            -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/tc_web_pack.cmake"
        WORKING_DIRECTORY "${output_dir}"
        DEPENDS ${data_files} "${CMAKE_CURRENT_BINARY_DIR}/${target}-data-files.txt"
            "${EMSCRIPTEN_ROOT_PATH}/tools/file_packager.py"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/tc_web_pack.cmake"
        COMMENT "[${target}] Packaging Web data"
        VERBATIM)
    add_custom_target(${target}_web_data DEPENDS "${loader}" "${output_dir}/${package}")
    add_dependencies(${target} ${target}_web_data)
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${loader}")
    # FORCE_FILESYSTEM exports the FS and run-dependency helpers used by the
    # standalone packager, just as emcc's --preload-file does.
    target_link_options(${target} PRIVATE -sFORCE_FILESYSTEM=1 "--pre-js=${loader}")
endfunction()
