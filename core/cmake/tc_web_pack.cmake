# Run in bin/ with a filename target, capturing the loader without rewriting it.
# stdout includes every loader if Emscripten splits a large package into chunks;
# --js-output would instead produce separate JS files needing separate pre-js.
execute_process(
    COMMAND "${PYTHON}" "${PACKAGER}" "${PACKAGE}"
        --preload "${DATA_DIR}@/data" --quiet
    OUTPUT_FILE "${LOADER}.tmp"
    RESULT_VARIABLE result)
if(NOT "${result}" STREQUAL "0")
    file(REMOVE "${LOADER}.tmp")
    message(FATAL_ERROR "Web data packaging failed: ${result}")
endif()
configure_file("${LOADER}.tmp" "${LOADER}" COPYONLY)
file(REMOVE "${LOADER}.tmp")
