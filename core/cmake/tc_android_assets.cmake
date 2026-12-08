# Stage plain data files and a content-based build id for Android startup.
file(REMOVE_RECURSE "${ASSETS_DIR}")
file(MAKE_DIRECTORY "${ASSETS_DIR}")
file(GLOB_RECURSE data_files FOLLOW_SYMLINKS LIST_DIRECTORIES false RELATIVE "${DATA_DIR}" "${DATA_DIR}/*")
set(data_exclusions
    "(^|/)\\.DS_Store$" # macOS Finder metadata file
    "(^|/)\\._[^/]*$" # AppleDouble metadata files
    "(^|/)Thumbs\\.db$" # Windows thumbnail cache file
    "(^|/)desktop\\.ini$" # Windows folder settings file
    "(^|/)[^/]*~$" # Editor backup files
    "(^|/)[^/]*\\.swp$" # Editor swap files
    "(^|/)[^/]*\\.swo$" # Editor alternate swap files
    "(^|/)\\.git/" # Git repository directory
    "(^|/)\\.svn/" # Subversion repository directory
    "(^|/)\\.hg/" # Mercurial repository directory
    "(^|/)__pycache__/" # Python bytecode cache directory
)
foreach(exclusion IN LISTS data_exclusions)
    list(FILTER data_files EXCLUDE REGEX "${exclusion}")
endforeach()
list(SORT data_files)
if("${data_files}" STREQUAL "")
    return()
endif()
set(file_list "")
# Include the manifest format so an installed path-only build gets a new id.
set(fingerprints "ascii-assets-v1\n")
set(asset_index 0)
file(MAKE_DIRECTORY "${ASSETS_DIR}/data")
foreach(relative IN LISTS data_files)
    if(relative MATCHES "[\r\n]")
        message(FATAL_ERROR "Android data filenames cannot contain line breaks: ${relative}")
    endif()
    set(asset_name "f${asset_index}")
    get_filename_component(filename "${relative}" NAME)
    if(filename MATCHES "\\.([A-Za-z0-9]+)$")
        string(APPEND asset_name ".${CMAKE_MATCH_1}")
    endif()
    math(EXPR asset_index "${asset_index} + 1")
    configure_file("${DATA_DIR}/${relative}" "${ASSETS_DIR}/data/${asset_name}" COPYONLY)
    file(SHA256 "${ASSETS_DIR}/data/${asset_name}" digest)
    string(APPEND fingerprints "${relative}\n${digest}\n")
    string(APPEND file_list "${asset_name}\t${relative}\n")
endforeach()
string(SHA256 build_id "${fingerprints}")
file(WRITE "${ASSETS_DIR}/trussc-data.manifest" "${build_id}\n${file_list}")
