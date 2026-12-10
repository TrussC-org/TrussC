# =============================================================================
# Icon setup helper functions (cross-platform)
# =============================================================================
# trussc_setup_icon(<target>)
# - Look for the project's icon/ folder
# - Use a platform-specific format if one is available
# - Otherwise use the default icon
#
# Supported formats:
#   iOS: .png (resized to 1024x1024 with sips)
#   macOS: .icns, .icon (macOS 26 Tahoe+, requires actool), .png (sips + iconutil)
#   Windows: .ico (or auto-converted from .png)
#   Linux: .png (embedded for every X11 window)
# =============================================================================

# Optional second argument: the icon directory (default: <source dir>/icon).
function(trussc_setup_icon TARGET_NAME)
    if(ARGC GREATER 1)
        set(ICON_DIR "${ARGV1}")
    else()
        set(ICON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/icon")
    endif()
    set(DEFAULT_DIR "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../resources")

    if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
        _trussc_setup_icon_ios(${TARGET_NAME} "${ICON_DIR}" "${DEFAULT_DIR}")
    elseif(APPLE)
        _trussc_setup_icon_macos(${TARGET_NAME} "${ICON_DIR}" "${DEFAULT_DIR}")
    elseif(WIN32)
        _trussc_setup_icon_windows(${TARGET_NAME} "${ICON_DIR}" "${DEFAULT_DIR}")
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        _trussc_setup_icon_linux(${TARGET_NAME} "${ICON_DIR}" "${DEFAULT_DIR}")
    endif()
endfunction()

# -----------------------------------------------------------------------------
# Linux icon setup (PNG embedded in the executable, decoded with stb_image)
# -----------------------------------------------------------------------------
function(_trussc_setup_icon_linux TARGET_NAME ICON_DIR DEFAULT_DIR)
    file(GLOB PNG_FILES CONFIGURE_DEPENDS "${ICON_DIR}/*.png")
    if(PNG_FILES)
        list(GET PNG_FILES 0 PNG_FILE)
    else()
        set(PNG_FILE "${DEFAULT_DIR}/default.png")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PNG_FILE}")
    file(RELATIVE_PATH ICON_NAME "${CMAKE_CURRENT_SOURCE_DIR}" "${PNG_FILE}")
    # Escape assembler paths; the C++ raw strings preserve spaces and UTF-8.
    string(REPLACE "\\" "\\\\" PNG_PATH "${PNG_FILE}")
    string(REPLACE "\"" "\\\"" PNG_PATH "${PNG_PATH}")
    set(ICON_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/${TARGET_NAME}_icon.cpp")
    file(WRITE "${ICON_SOURCE}.in" [=[
asm(R"TCICON(
.pushsection .rodata
.global trussc_linux_icon_start, trussc_linux_icon_end
.hidden trussc_linux_icon_start, trussc_linux_icon_end
trussc_linux_icon_start:
.incbin "@PNG_PATH@"
trussc_linux_icon_end:
.popsection
)TCICON");
extern "C" {
extern const unsigned char trussc_linux_icon_start[], trussc_linux_icon_end[];
}
namespace trussc::internal {
const unsigned char* linuxAppIcon(int& size, const char*& name) {
    size = trussc_linux_icon_end - trussc_linux_icon_start;
    name = R"TCICON(@ICON_NAME@)TCICON";
    return trussc_linux_icon_start;
}
}
]=])
    configure_file("${ICON_SOURCE}.in" "${ICON_SOURCE}" @ONLY)
    set_source_files_properties("${ICON_SOURCE}" PROPERTIES OBJECT_DEPENDS "${PNG_FILE}"
        SKIP_PRECOMPILE_HEADERS ON)
    target_sources(${TARGET_NAME} PRIVATE "${ICON_SOURCE}")
endfunction()

# -----------------------------------------------------------------------------
# iOS icon setup (AppIcon.xcassets with single 1024x1024 PNG)
# -----------------------------------------------------------------------------
function(_trussc_setup_icon_ios TARGET_NAME ICON_DIR DEFAULT_DIR)
    # Generate AppIcon.xcassets in the build tree, never in the user's icon/.
    set(XCASSETS_DIR "${CMAKE_CURRENT_BINARY_DIR}/AppIcon.xcassets")
    set(APPICONSET_DIR "${XCASSETS_DIR}/AppIcon.appiconset")
    file(MAKE_DIRECTORY "${APPICONSET_DIR}")
    set(ICON_FILENAME "icon.png")
    set(ICON_PNG "${APPICONSET_DIR}/${ICON_FILENAME}")
    set(CONVERTED FALSE)
    file(GLOB PROJECT_PNGS CONFIGURE_DEPENDS "${ICON_DIR}/*.png")
    if(PROJECT_PNGS)
        list(GET PROJECT_PNGS 0 PROJECT_PNG)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PROJECT_PNG}")
        _trussc_warn_non_square_png(${TARGET_NAME} "${PROJECT_PNG}")
        find_program(TRUSSC_SIPS_EXECUTABLE sips)
        if(TRUSSC_SIPS_EXECUTABLE)
            _trussc_check_png_conversion("${PROJECT_PNG}" "${ICON_PNG}" PNG_HASH CONVERTED)
            if(NOT CONVERTED)
                execute_process(
                    COMMAND "${TRUSSC_SIPS_EXECUTABLE}" -z 1024 1024 "${PROJECT_PNG}" --out "${ICON_PNG}"
                    RESULT_VARIABLE RESULT
                    OUTPUT_QUIET ERROR_QUIET
                )
                if(RESULT EQUAL 0 AND EXISTS "${ICON_PNG}")
                    file(WRITE "${ICON_PNG}.sha256" "${PNG_HASH}")
                    set(CONVERTED TRUE)
                else()
                    message(WARNING "[${TARGET_NAME}] sips failed to resize PNG; using default TrussC icon")
                endif()
            endif()
            if(CONVERTED)
                message(STATUS "[${TARGET_NAME}] Using iOS icon: ${PROJECT_PNG}")
            endif()
        else()
            message(WARNING "[${TARGET_NAME}] sips not found; using default TrussC icon")
        endif()
    endif()
    if(NOT CONVERTED)
        file(REMOVE "${ICON_PNG}.sha256")
        configure_file("${DEFAULT_DIR}/default-ios.png" "${ICON_PNG}" COPYONLY)
    endif()

    # Generate Contents.json (single size, Xcode 14+)
    file(WRITE "${APPICONSET_DIR}/Contents.json"
"{
  \"images\" : [
    {
      \"filename\" : \"${ICON_FILENAME}\",
      \"idiom\" : \"universal\",
      \"platform\" : \"ios\",
      \"size\" : \"1024x1024\"
    }
  ],
  \"info\" : {
    \"author\" : \"xcode\",
    \"version\" : 1
  }
}
")

    # Add xcassets to target as a bundle resource so Xcode compiles the asset catalog
    set_source_files_properties("${XCASSETS_DIR}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(${TARGET_NAME} PRIVATE "${XCASSETS_DIR}")

    # Tell Xcode to use this icon
    set_target_properties(${TARGET_NAME} PROPERTIES
        XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "AppIcon"
    )
endfunction()

# -----------------------------------------------------------------------------
# macOS icon setup
# -----------------------------------------------------------------------------
function(_trussc_setup_icon_macos TARGET_NAME ICON_DIR DEFAULT_DIR)
    set(FOUND_ANY FALSE)

    # 1. Look for .icns (use the first one if there are multiple)
    file(GLOB ICNS_FILES "${ICON_DIR}/*.icns")
    if(ICNS_FILES)
        list(GET ICNS_FILES 0 ICNS_FILE)
        get_filename_component(ICNS_NAME "${ICNS_FILE}" NAME)
        message(STATUS "[${TARGET_NAME}] Using icon: ${ICNS_NAME}")
        _trussc_apply_macos_icns(${TARGET_NAME} "${ICNS_FILE}")
        set(FOUND_ANY TRUE)
    endif()

    # 2. Look for an .icon folder (for macOS 26 Tahoe)
    file(GLOB ICON_FOLDERS "${ICON_DIR}/*.icon")
    if(ICON_FOLDERS)
        list(GET ICON_FOLDERS 0 ICON_FOLDER)
        get_filename_component(ICON_FOLDER_NAME "${ICON_FOLDER}" NAME)
        _trussc_apply_macos_icon_folder(${TARGET_NAME} "${ICON_FOLDER}" SUCCESS)
        if(SUCCESS)
            message(STATUS "[${TARGET_NAME}] Using Tahoe icon: ${ICON_FOLDER_NAME}")
            set(FOUND_ANY TRUE)
        endif()
    endif()

    # 3. Convert a project PNG only when neither existing format was applied.
    if(NOT FOUND_ANY)
        file(GLOB PNG_FILES CONFIGURE_DEPENDS "${ICON_DIR}/*.png")
        if(PNG_FILES)
            list(GET PNG_FILES 0 PNG_FILE)
            _trussc_warn_non_square_png(${TARGET_NAME} "${PNG_FILE}")
            set(OUTPUT_ICNS "${CMAKE_CURRENT_BINARY_DIR}/${TARGET_NAME}_icon.icns")
            _trussc_convert_png_to_icns(${TARGET_NAME} "${PNG_FILE}" "${OUTPUT_ICNS}" SUCCESS)
            if(SUCCESS)
                get_filename_component(PNG_NAME "${PNG_FILE}" NAME)
                message(STATUS "[${TARGET_NAME}] Using icon from PNG: ${PNG_NAME}")
                _trussc_apply_macos_icns(${TARGET_NAME} "${OUTPUT_ICNS}")
                set(FOUND_ANY TRUE)
            endif()
        endif()
    endif()

    # 4. If nothing was found, use the default
    if(NOT FOUND_ANY)
        message(STATUS "[${TARGET_NAME}] Using default TrussC icon")
        # Default .icns
        if(EXISTS "${DEFAULT_DIR}/default.icns")
            _trussc_apply_macos_icns(${TARGET_NAME} "${DEFAULT_DIR}/default.icns")
        endif()
        # Precompiled Tahoe icon; default builds do not require Xcode.
        # Share the user catalog's path so resource copies see icon changes.
        set(ASSETS_CAR "${CMAKE_CURRENT_BINARY_DIR}/icon_assets/Assets.car")
        configure_file("${DEFAULT_DIR}/Assets.car" "${ASSETS_CAR}" COPYONLY)
        _trussc_apply_macos_icon_assets(${TARGET_NAME} "${ASSETS_CAR}" default)
    endif()

    # Remove the quarantine attribute (only once, at the end)
    add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
        COMMAND xattr -cr "$<TARGET_BUNDLE_DIR:${TARGET_NAME}>"
        # Bump the bundle's mtime so Finder and the Dock pick up a changed icon.
        COMMAND touch "$<TARGET_BUNDLE_DIR:${TARGET_NAME}>"
        COMMENT "Removing quarantine attribute from ${TARGET_NAME}.app"
        VERBATIM
    )
endfunction()

# Tell the user once per configure when the icon PNG isn't square.
function(_trussc_warn_non_square_png TARGET_NAME PNG_FILE)
    # PNG IHDR: width and height are big-endian 32-bit at byte offset 16.
    file(READ "${PNG_FILE}" IHDR OFFSET 16 LIMIT 8 HEX)
    string(LENGTH "${IHDR}" IHDR_LENGTH)
    if(NOT IHDR_LENGTH EQUAL 16)
        return()
    endif()
    string(SUBSTRING "${IHDR}" 0 8 WIDTH_HEX)
    string(SUBSTRING "${IHDR}" 8 8 HEIGHT_HEX)
    math(EXPR WIDTH "0x${WIDTH_HEX}")
    math(EXPR HEIGHT "0x${HEIGHT_HEX}")
    if(NOT WIDTH EQUAL HEIGHT)
        get_filename_component(PNG_NAME "${PNG_FILE}" NAME)
        message(WARNING "[${TARGET_NAME}] icon PNG ${PNG_NAME} is not square (${WIDTH}x${HEIGHT}); it will be stretched")
    endif()
endfunction()

# Reuse a successful PNG conversion when its input is unchanged.
function(_trussc_check_png_conversion PNG_FILE OUTPUT_FILE OUT_HASH OUT_REUSABLE)
    file(SHA256 "${PNG_FILE}" PNG_HASH)
    set(${OUT_HASH} "${PNG_HASH}" PARENT_SCOPE)
    set(${OUT_REUSABLE} FALSE PARENT_SCOPE)
    set(STAMP "${OUTPUT_FILE}.sha256")
    if(EXISTS "${OUTPUT_FILE}" AND EXISTS "${STAMP}")
        file(READ "${STAMP}" PREVIOUS_HASH)
        if(PREVIOUS_HASH STREQUAL PNG_HASH)
            set(${OUT_REUSABLE} TRUE PARENT_SCOPE)
            return()
        endif()
    endif()
    file(REMOVE "${STAMP}")
endfunction()

# PNG -> ICNS conversion with the macOS command-line tools (no full Xcode).
function(_trussc_convert_png_to_icns TARGET_NAME PNG_FILE OUTPUT_ICNS OUT_SUCCESS)
    set(${OUT_SUCCESS} FALSE PARENT_SCOPE)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PNG_FILE}")
    find_program(TRUSSC_SIPS_EXECUTABLE sips)
    find_program(TRUSSC_ICONUTIL_EXECUTABLE iconutil)
    foreach(TOOL IN ITEMS SIPS ICONUTIL)
        if(NOT TRUSSC_${TOOL}_EXECUTABLE)
            string(TOLOWER "${TOOL}" TOOL_NAME)
            message(WARNING "[${TARGET_NAME}] ${TOOL_NAME} not found; using default TrussC icon")
            return()
        endif()
    endforeach()

    # Reconfigure when the PNG changes, but reuse a successful unchanged result.
    _trussc_check_png_conversion("${PNG_FILE}" "${OUTPUT_ICNS}" PNG_HASH REUSABLE)
    set(STAMP "${OUTPUT_ICNS}.sha256")
    if(REUSABLE)
        set(${OUT_SUCCESS} TRUE PARENT_SCOPE)
        return()
    endif()
    set(ICONSET "${CMAKE_CURRENT_BINARY_DIR}/${TARGET_NAME}.iconset")
    file(MAKE_DIRECTORY "${ICONSET}")
    foreach(SIZE IN ITEMS 16 32 128 256 512)
        foreach(SCALE IN ITEMS 1 2)
            math(EXPR PIXELS "${SIZE} * ${SCALE}")
            if(SCALE EQUAL 2)
                set(SUFFIX "@2x")
            else()
                set(SUFFIX "")
            endif()
            set(OUTPUT_PNG "${ICONSET}/icon_${SIZE}x${SIZE}${SUFFIX}.png")
            execute_process(
                COMMAND "${TRUSSC_SIPS_EXECUTABLE}" -z ${PIXELS} ${PIXELS} "${PNG_FILE}" --out "${OUTPUT_PNG}"
                RESULT_VARIABLE RESULT
                OUTPUT_QUIET ERROR_QUIET
            )
            if(NOT RESULT EQUAL 0 OR NOT EXISTS "${OUTPUT_PNG}")
                message(WARNING "[${TARGET_NAME}] sips failed to resize PNG; using default TrussC icon")
                return()
            endif()
        endforeach()
    endforeach()
    execute_process(
        COMMAND "${TRUSSC_ICONUTIL_EXECUTABLE}" -c icns "${ICONSET}" -o "${OUTPUT_ICNS}"
        RESULT_VARIABLE RESULT
        OUTPUT_QUIET ERROR_QUIET
    )
    if(NOT RESULT EQUAL 0 OR NOT EXISTS "${OUTPUT_ICNS}")
        message(WARNING "[${TARGET_NAME}] iconutil failed to convert PNG; using default TrussC icon")
        return()
    endif()
    file(WRITE "${STAMP}" "${PNG_HASH}")
    set(${OUT_SUCCESS} TRUE PARENT_SCOPE)
endfunction()

# Apply a macOS .icns icon
function(_trussc_apply_macos_icns TARGET_NAME ICNS_FILE)
    get_filename_component(ICNS_FILENAME "${ICNS_FILE}" NAME)

    set_target_properties(${TARGET_NAME} PROPERTIES
        MACOSX_BUNDLE_ICON_FILE "${ICNS_FILENAME}"
    )

    set_source_files_properties("${ICNS_FILE}" PROPERTIES
        MACOSX_PACKAGE_LOCATION "Resources"
    )
    target_sources(${TARGET_NAME} PRIVATE "${ICNS_FILE}")
endfunction()

# Apply a macOS .icon folder (macOS 26 Tahoe+, compiled with actool)
function(_trussc_apply_macos_icon_folder TARGET_NAME ICON_FOLDER OUT_SUCCESS)
    set(${OUT_SUCCESS} FALSE PARENT_SCOPE)

    file(GLOB_RECURSE ICON_FILES CONFIGURE_DEPENDS "${ICON_FOLDER}/*")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${ICON_FILES})

    # Prefer the selected Xcode. The CLT actool is a non-working shim.
    execute_process(
        COMMAND xcode-select -p
        OUTPUT_VARIABLE XCODE_DEV_DIR
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE XCODE_SELECT_RESULT
        ERROR_QUIET
    )
    if(XCODE_SELECT_RESULT EQUAL 0 AND XCODE_DEV_DIR MATCHES "/Xcode[^/]*\\.app/Contents/Developer$")
        set(XCODE_DEV_DIRS "${XCODE_DEV_DIR}")
        set(ACTOOL_SOURCE "xcode-select -p")
    else()
        # Prefer the stable app, then other installed Xcode apps in name order.
        set(XCODE_DEV_DIRS "/Applications/Xcode.app/Contents/Developer")
        file(GLOB XCODE_APPS "/Applications/Xcode*.app")
        list(SORT XCODE_APPS)
        foreach(XCODE_APP IN LISTS XCODE_APPS)
            list(APPEND XCODE_DEV_DIRS "${XCODE_APP}/Contents/Developer")
        endforeach()
        list(REMOVE_DUPLICATES XCODE_DEV_DIRS)
        set(ACTOOL_SOURCE "/Applications fallback")
    endif()

    set(ACTOOL_EXECUTABLE "")
    foreach(XCODE_DIR IN LISTS XCODE_DEV_DIRS)
        if(EXISTS "${XCODE_DIR}/usr/bin/actool")
            set(XCODE_DEV_DIR "${XCODE_DIR}")
            set(ACTOOL_EXECUTABLE "${XCODE_DIR}/usr/bin/actool")
            break()
        endif()
    endforeach()
    if(NOT ACTOOL_EXECUTABLE)
        message(STATUS "[${TARGET_NAME}] Skipping .icon folder (requires full Xcode)")
        return()
    endif()
    message(STATUS "[${TARGET_NAME}] Using actool: ${ACTOOL_EXECUTABLE} (${ACTOOL_SOURCE})")

    get_filename_component(ICON_NAME "${ICON_FOLDER}" NAME_WE)
    set(OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/icon_assets")
    set(ASSETS_CAR "${OUTPUT_DIR}/Assets.car")

    # Compile to Assets.car with actool
    file(MAKE_DIRECTORY "${OUTPUT_DIR}")
    set(PARTIAL_PLIST "${OUTPUT_DIR}/partial-info.plist")
    execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env "DEVELOPER_DIR=${XCODE_DEV_DIR}"
            "${ACTOOL_EXECUTABLE}" "${ICON_FOLDER}"
            --compile "${OUTPUT_DIR}"
            --output-format human-readable-text
            --app-icon "${ICON_NAME}"
            --include-all-app-icons
            --target-device mac
            --platform macosx
            --minimum-deployment-target 14.0
            --output-partial-info-plist "${PARTIAL_PLIST}"
        RESULT_VARIABLE RESULT
        OUTPUT_QUIET
        ERROR_QUIET
    )

    if(NOT RESULT EQUAL 0 OR NOT EXISTS "${ASSETS_CAR}")
        message(STATUS "[${TARGET_NAME}] Failed to compile .icon folder with actool")
        return()
    endif()

    _trussc_apply_macos_icon_assets(${TARGET_NAME} "${ASSETS_CAR}" "${ICON_NAME}")
    set(${OUT_SUCCESS} TRUE PARENT_SCOPE)
endfunction()

# Bundle an asset catalog and name its icon, keeping any legacy .icns key.
function(_trussc_apply_macos_icon_assets TARGET_NAME ASSETS_CAR ICON_NAME)
    set_source_files_properties("${ASSETS_CAR}" PROPERTIES
        MACOSX_PACKAGE_LOCATION "Resources"
    )
    target_sources(${TARGET_NAME} PRIVATE "${ASSETS_CAR}")

    # Add CFBundleIconName to Info.plist (post-build with PlistBuddy)
    add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
        COMMAND sh -c "/usr/libexec/PlistBuddy -c \"Delete :CFBundleIconName\" \"$1\" 2>/dev/null || true"
            sh "$<TARGET_BUNDLE_DIR:${TARGET_NAME}>/Contents/Info.plist"
        COMMAND /usr/libexec/PlistBuddy -c "Add :CFBundleIconName string ${ICON_NAME}" "$<TARGET_BUNDLE_DIR:${TARGET_NAME}>/Contents/Info.plist"
        COMMENT "Adding CFBundleIconName to Info.plist for Tahoe icon"
        VERBATIM
    )
endfunction()

# -----------------------------------------------------------------------------
# Windows icon setup
# -----------------------------------------------------------------------------
function(_trussc_setup_icon_windows TARGET_NAME ICON_DIR DEFAULT_DIR)
    # 1. Look for .ico
    file(GLOB ICO_FILES "${ICON_DIR}/*.ico")
    if(ICO_FILES)
        list(GET ICO_FILES 0 ICON_FILE)
        get_filename_component(ICON_NAME "${ICON_FILE}" NAME)
        message(STATUS "[${TARGET_NAME}] Using icon: ${ICON_NAME}")
        _trussc_apply_windows_icon(${TARGET_NAME} "${ICON_FILE}")
        return()
    endif()

    # 2. Try converting from .png
    file(GLOB PNG_FILES CONFIGURE_DEPENDS "${ICON_DIR}/*.png")
    if(PNG_FILES)
        list(GET PNG_FILES 0 PNG_FILE)
        _trussc_warn_non_square_png(${TARGET_NAME} "${PNG_FILE}")
        set(OUTPUT_ICO "${CMAKE_CURRENT_BINARY_DIR}/${TARGET_NAME}_icon.ico")

        _trussc_convert_png_to_ico(${TARGET_NAME} "${PNG_FILE}" "${OUTPUT_ICO}" SUCCESS)
        if(SUCCESS)
            get_filename_component(PNG_NAME "${PNG_FILE}" NAME)
            message(STATUS "[${TARGET_NAME}] Using icon from PNG: ${PNG_NAME}")
            _trussc_apply_windows_icon(${TARGET_NAME} "${OUTPUT_ICO}")
            return()
        endif()
    endif()

    # 3. Use the default
    message(STATUS "[${TARGET_NAME}] Using default TrussC icon")
    _trussc_apply_windows_icon(${TARGET_NAME} "${DEFAULT_DIR}/default.ico")
endfunction()

# Apply a Windows icon (via an .rc file)
function(_trussc_apply_windows_icon TARGET_NAME ICON_FILE)
    # Generate the .rc file
    get_filename_component(ICON_FILENAME "${ICON_FILE}" NAME)
    set(RC_FILE "${CMAKE_CURRENT_BINARY_DIR}/${TARGET_NAME}_icon.rc")

    file(WRITE "${RC_FILE}" "#pragma code_page(65001)\nIDI_ICON1 ICON \"${ICON_FILE}\"\n")

    target_sources(${TARGET_NAME} PRIVATE "${RC_FILE}")
endfunction()

# PNG -> ICO conversion (using ImageMagick)
function(_trussc_convert_png_to_ico TARGET_NAME PNG_FILE OUTPUT_ICO OUT_SUCCESS)
    set(${OUT_SUCCESS} FALSE PARENT_SCOPE)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PNG_FILE}")

    # Windows' convert.exe is a disk utility, not ImageMagick.
    if(CMAKE_HOST_WIN32)
        get_filename_component(MAGICK_TOOL_NAME "${MAGICK_EXECUTABLE}" NAME)
        string(TOLOWER "${MAGICK_TOOL_NAME}" MAGICK_TOOL_NAME)
        if(MAGICK_TOOL_NAME STREQUAL "convert" OR MAGICK_TOOL_NAME STREQUAL "convert.exe")
            unset(MAGICK_EXECUTABLE CACHE)
            unset(MAGICK_EXECUTABLE)
        endif()
    endif()
    find_program(MAGICK_EXECUTABLE magick)
    if(NOT MAGICK_EXECUTABLE AND NOT CMAKE_HOST_WIN32)
        find_program(MAGICK_EXECUTABLE convert)
    endif()
    if(NOT MAGICK_EXECUTABLE)
        if(CMAKE_HOST_WIN32)
            message(WARNING "[${TARGET_NAME}] ImageMagick 7 (magick) not found; using default TrussC icon")
        else()
            message(WARNING "[${TARGET_NAME}] ImageMagick (magick or convert) not found; using default TrussC icon")
        endif()
        return()
    endif()

    # Reconfigure when the PNG changes, but reuse a successful unchanged result.
    _trussc_check_png_conversion("${PNG_FILE}" "${OUTPUT_ICO}" PNG_HASH REUSABLE)
    set(STAMP "${OUTPUT_ICO}.sha256")
    if(REUSABLE)
        set(${OUT_SUCCESS} TRUE PARENT_SCOPE)
        return()
    endif()

    execute_process(
        COMMAND "${MAGICK_EXECUTABLE}" "${PNG_FILE}" -define icon:auto-resize=256,128,64,48,32,16 "${OUTPUT_ICO}"
        RESULT_VARIABLE RESULT
        OUTPUT_QUIET ERROR_QUIET
    )

    if(NOT RESULT EQUAL 0 OR NOT EXISTS "${OUTPUT_ICO}")
        get_filename_component(TOOL_NAME "${MAGICK_EXECUTABLE}" NAME)
        message(WARNING "[${TARGET_NAME}] ${TOOL_NAME} failed to convert PNG; using default TrussC icon")
        return()
    endif()
    file(WRITE "${STAMP}" "${PNG_HASH}")
    set(${OUT_SUCCESS} TRUE PARENT_SCOPE)
endfunction()

# =============================================================================
# trussc_setup_manifest(<target>)
# Windows: add TrussC's application manifest (resources/windows/app.manifest)
# to an executable. CMake hands .manifest sources to the manifest tool, which
# merges them with the linker's default manifest and embeds the result.
#   - activeCodePage UTF-8: the process ANSI code page becomes UTF-8
#     (Windows 10 1903+), so narrow strings are UTF-8 for fs::path(string),
#     path::string(), fopen, getenv and the -A Win32 APIs, in TrussC, addons
#     and third-party libraries alike. Older Windows ignores the setting.
#   - longPathAware: paths beyond MAX_PATH work where the system allows it
#     (LongPathsEnabled).
# No-op on other platforms.
# =============================================================================
function(trussc_setup_manifest TARGET_NAME)
    if(WIN32)
        target_sources(${TARGET_NAME} PRIVATE
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../resources/windows/app.manifest")
    endif()
endfunction()

