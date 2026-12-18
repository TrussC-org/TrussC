# Invoked at build time by trussc_compile_shaders. A restored tree's timestamps
# cannot prove freshness; record the content of every input after success.
function(trussc_generate_shader source output temporary stamp compiler slang rule target)
    set(fingerprint "${source};${output};${compiler};${slang}")
    foreach(input IN ITEMS "${source}" "${compiler}" "${rule}" "${CMAKE_CURRENT_FUNCTION_LIST_FILE}" ${ARGN})
        file(SHA256 "${input}" digest)
        string(APPEND fingerprint ";${input}:${digest}")
    endforeach()
    string(SHA256 fingerprint "${fingerprint}")
    if(EXISTS "${stamp}" AND EXISTS "${output}")
        file(READ "${stamp}" previous)
        if(previous STREQUAL fingerprint)
            return()
        endif()
    endif()

    get_filename_component(name "${source}" NAME)
    message(STATUS "[${target}] Compiling shader: ${name}")
    # Invalidate first: failed generation/copy must be retried next build.
    file(REMOVE "${stamp}")
    execute_process(COMMAND "${compiler}" -i "${source}" -o "${name}.h" -l "${slang}" --ifdef
        WORKING_DIRECTORY "${temporary}" RESULT_VARIABLE result)
    if(NOT "${result}" STREQUAL "0")
        message(FATAL_ERROR "Shader compilation failed (${result}): ${source}")
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${temporary}/${name}.h" "${output}"
        RESULT_VARIABLE result)
    if(NOT "${result}" STREQUAL "0")
        message(FATAL_ERROR "Shader header copy failed (${result}): ${output}")
    endif()
    file(WRITE "${stamp}" "${fingerprint}")
endfunction()
