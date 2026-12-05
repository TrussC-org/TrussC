# TrussC
# A cross-platform creative coding framework

cmake_minimum_required(VERSION 3.20)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/tc_fetch_quiet.cmake")

# Start with C/CXX only — OBJC/OBJCXX enabled after project() if on macOS
project(TrussC LANGUAGES C CXX)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/tc_msvc_debug_info.cmake")
# Toolchain variables (ANDROID, APPLE) are available after project()
if(APPLE AND NOT ANDROID)
    enable_language(OBJC OBJCXX)
endif()

# Use C++20
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# TC_ROOT (root directory containing core and addons)
get_filename_component(TC_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(TC_ROOT "${TC_ROOT}" CACHE PATH "TrussC root directory" FORCE)

# =============================================================================
# Version — git tags are the single source of truth
# =============================================================================
# Fallback chain: git describe → .git_archival.txt (GitHub "Download ZIP",
# substituted by git archive via export-subst) → "unknown"
execute_process(
    COMMAND git describe --tags --always --dirty --match "v[0-9]*"
    WORKING_DIRECTORY ${TC_ROOT}
    OUTPUT_VARIABLE TC_VERSION
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
if(NOT TC_VERSION AND EXISTS "${TC_ROOT}/.git_archival.txt")
    file(READ "${TC_ROOT}/.git_archival.txt" _tc_archival)
    if(NOT _tc_archival MATCHES "Format:")   # still contains Format: = unsubstituted checkout
        string(REGEX MATCH "describe: ([^\n]+)" _ "${_tc_archival}")
        set(TC_VERSION "${CMAKE_MATCH_1}")
    endif()
endif()
if(NOT TC_VERSION)
    set(TC_VERSION "unknown")
endif()
message(STATUS "TrussC version: ${TC_VERSION}")

# =============================================================================
# Platform detection
# =============================================================================
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/tc_platform.cmake")
if(TC_PLATFORM_LINUX OR TC_PLATFORM_RASPBIAN)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/tc_linux_jpeg.cmake")
endif()

# =============================================================================
# Library definition (STATIC)
# =============================================================================
# All header files (so the IDE can display the directory structure)
file(GLOB_RECURSE TC_HEADERS
    ${CMAKE_CURRENT_SOURCE_DIR}/include/*.h
    ${CMAKE_CURRENT_SOURCE_DIR}/include/*.hpp
)

# Common source files (platform-independent). CONFIGURE_DEPENDS: every app
# builds TrussC in its own tree (trussc_app.cmake add_subdirectory()s core),
# and a plain glob is evaluated only at configure time, so an existing tree
# would keep building without a .cpp added to core later (and fail to link
# whatever it defines) until something reconfigured it. With CONFIGURE_DEPENDS
# each build re-checks these globs and reconfigures when their result changes.
file(GLOB TC_IMPL_SOURCES     CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/include/impl/*.cpp)
file(GLOB TC_APP_SOURCES      CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/include/tc/app/*.cpp)
file(GLOB TC_COMM_SOURCES     CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/include/tc/comm/*.cpp)
file(GLOB TC_GRAPHICS_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/include/tc/graphics/*.cpp)
file(GLOB TC_NETWORK_SOURCES  CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/include/tc/network/*.cpp)
file(GLOB TC_SOUND_SOURCES    CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/include/tc/sound/*.cpp)
file(GLOB TC_UTILS_SOURCES    CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/include/tc/utils/*.cpp)
# Vendored single-file libs (e.g. lz4 for tc::compress)
file(GLOB TC_VENDOR_SOURCES   CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/include/lz4/*.c)

# TUs that include TrussC.h first; others keep their own leading defines
# (sokol/stb impl, WIN32_LEAN_AND_MEAN).
set(TC_PCH_SOURCES
    include/tc/app/tcBaseApp.cpp
    include/tc/app/tcCommandLine.cpp
    include/tc/app/tcGlobal.cpp
    include/tc/app/tcNode.cpp
    include/tc/app/tcScreenshot.cpp
    include/tc/app/tcWindowRuntime.cpp
    include/tc/graphics/tcFboStencil.cpp
    include/tc/graphics/tcPixels.cpp
    include/tc/graphics/tcRenderContext.cpp
    include/tc/graphics/tcResourceLoadGraphics.cpp
    include/tc/utils/tcAnalyzeImage.cpp
    include/tc/utils/tcAsyncDialog.cpp
    include/tc/utils/tcAudioTools.cpp
    include/tc/utils/tcJsonReflect.cpp
    include/tc/utils/tcMCP.cpp
    include/tc/utils/tcResourceLoad.cpp
    include/tc/utils/tcStandardTools.cpp
    platform/win/tcFbo_win.cpp
    platform/win/tcPlatform_win.cpp
    platform/win/tcStorageBuffer_win.cpp
    platform/win/tcVideoPlayer_win.cpp
    platform/win/tcWindowWin.cpp
)

# Platform-specific source files
if(TC_PLATFORM_EMSCRIPTEN)
    file(GLOB TC_PLATFORM_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/platform/web/*.cpp)
elseif(TC_PLATFORM_IOS)
    file(GLOB TC_PLATFORM_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/platform/ios/*.mm)
    # Shared with macOS: ImageIO loader (HEIC, TIFF, ...), no AppKit in it
    list(APPEND TC_PLATFORM_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/platform/mac/tcPixels_mac.mm)
elseif(TC_PLATFORM_ANDROID)
    file(GLOB TC_PLATFORM_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/platform/android/*.cpp)
elseif(TC_PLATFORM_MACOS)
    file(GLOB TC_PLATFORM_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/platform/mac/*.mm)
elseif(TC_PLATFORM_WINDOWS)
    file(GLOB TC_PLATFORM_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/platform/win/*.cpp)
elseif(TC_PLATFORM_LINUX OR TC_PLATFORM_RASPBIAN)
    file(GLOB TC_PLATFORM_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/platform/linux/*.cpp)
else()
    file(GLOB TC_PLATFORM_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/platform/linux/*.cpp)
endif()

# Omit implementation TUs whose platform guards leave no symbols. Apple's
# libtool warns about empty objects (including the iOS archive).
if(TC_PLATFORM_MACOS OR TC_PLATFORM_IOS OR TC_PLATFORM_ANDROID)
    list(REMOVE_ITEM TC_IMPL_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/include/impl/tcKeepScreenOn.cpp)
endif()
if(NOT TC_PLATFORM_EMSCRIPTEN)
    list(REMOVE_ITEM TC_GRAPHICS_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/include/tc/graphics/tcBoundedFontFetch.cpp)
endif()

# Combine all sources
set(TC_ALL_SOURCES
    ${TC_HEADERS}
    ${TC_IMPL_SOURCES}
    ${TC_APP_SOURCES}
    ${TC_COMM_SOURCES}
    ${TC_GRAPHICS_SOURCES}
    ${TC_NETWORK_SOURCES}
    ${TC_SOUND_SOURCES}
    ${TC_UTILS_SOURCES}
    ${TC_VENDOR_SOURCES}
    ${TC_PLATFORM_SOURCES}
)

# Preserve the directory structure in Xcode / Visual Studio
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${TC_ALL_SOURCES})

add_library(TrussC STATIC ${TC_ALL_SOURCES})

# VS compiles a project's files serially without /MP; Ninja runs one process per file.
if(MSVC AND CMAKE_GENERATOR MATCHES "Visual Studio")
    target_compile_options(TrussC PRIVATE /MP)
endif()

# Highway remains private to the standalone tcSimd implementation TU.
# Source INCLUDE_DIRECTORIES cannot mark vendor headers as system headers.
if(MSVC)
    set_property(SOURCE include/tc/utils/tcSimd.cpp APPEND PROPERTY
        COMPILE_OPTIONS "/external:I${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/highway")
else()
    set_property(SOURCE include/tc/utils/tcSimd.cpp APPEND PROPERTY
        COMPILE_OPTIONS "-isystem" "${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/highway")
endif()

# PRIVATE (not PUBLIC): the core lib's own TUs must not emit TrussC.h's
# /subsystem:windows pragma — a library .drectve overrides the command-line
# /SUBSYSTEM and would flip console tools to the GUI subsystem. The app's own
# TUs never get this define, so GUI apps still pin /subsystem:windows. Addons
# get the same treatment in use_addon.cmake.
if(WIN32)
    target_compile_definitions(TrussC PRIVATE TRUSSC_LIBRARY_TU)
endif()

add_library(tc::TrussC ALIAS TrussC)

# Configuration alone controls the profiler, including multi-config generators.
# PUBLIC keeps inline Node scopes identical in core, apps, addons and reload guests.
target_compile_definitions(TrussC PUBLIC TC_PROFILER=$<IF:$<CONFIG:Release,MinSizeRel>,0,1>)

# Sampling walks frame pointers in core, addons and application callbacks.
if(NOT MSVC AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(TrussC PUBLIC "$<$<AND:$<NOT:$<CONFIG:Release,MinSizeRel>>,$<COMPILE_LANGUAGE:C,CXX,OBJC,OBJCXX>>:-fno-omit-frame-pointer>")
endif()

# ld64 otherwise folds identical functions and may report a different symbol's name.
target_link_options(TrussC PUBLIC "$<$<AND:$<PLATFORM_ID:Darwin>,$<NOT:$<CONFIG:Release,MinSizeRel>>>:LINKER:-no_deduplicate>")

# Other compilers await measurement: .mm/OBJCXX, universal builds, GCC .gch size, Emscripten.
if(MSVC)
    target_precompile_headers(TrussC PRIVATE <TrussC.h>)
    list(TRANSFORM TC_PCH_SOURCES PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/")
    foreach(TC_SOURCE IN LISTS TC_ALL_SOURCES)
        if(NOT TC_SOURCE IN_LIST TC_PCH_SOURCES)
            set_source_files_properties("${TC_SOURCE}" PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
        endif()
    endforeach()
endif()

# Only tcMCP.cpp includes this private build flag. A source COMPILE_DEFINITIONS
# property also rewrites the shared flags.make, rebuilding every core object
# with Makefiles; a private generated header rebuilds just its one consumer.
option(TRUSSC_MCP_DEV "Enable MCP development tools and automatic startup" OFF)
configure_file(cmake/tcMcpBuild.h.in generated/tcMcpBuild.h)
target_include_directories(TrussC PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")

# Only this small TU depends on the git-derived version. A changing PUBLIC
# version string would change cache inputs for every core/app/addon TU.
set_source_files_properties(include/tc/utils/tcVersion.cpp PROPERTIES
    COMPILE_DEFINITIONS "TC_VERSION_STRING=\"${TC_VERSION}\"")
# Callers (including hot-reload guests) use the library's out-of-line accessor.
# Direct header use without CMake keeps the inline "unknown" fallback.
target_compile_definitions(TrussC PUBLIC TC_VERSION_LINKED)

if(NOT TC_PLATFORM_EMSCRIPTEN)
    # Bound (connection bursts): match MCP's default outstanding budget; larger budgets keep a 32-deep kernel queue.
    target_compile_definitions(TrussC PUBLIC CPPHTTPLIB_LISTEN_BACKLOG=32)
endif()

# CI gate: promote uses of [[deprecated]] TrussC API to errors in the
# framework's OWN sources (core lib TUs here; bundled examples/tests get the
# same flag via trussc_app.cmake). Opt-in through -DTC_DEPRECATED_ERRORS=ON or
# the TC_DEPRECATED_ERRORS env var (set in CI) — never on by default, so user
# builds are unaffected. GCC/Clang only: MSVC folds CRT "unsafe function"
# warnings into the same C4996, so /we4996 would misfire on fopen etc.
if(NOT DEFINED TC_DEPRECATED_ERRORS AND DEFINED ENV{TC_DEPRECATED_ERRORS})
    set(TC_DEPRECATED_ERRORS "$ENV{TC_DEPRECATED_ERRORS}")
endif()
if(TC_DEPRECATED_ERRORS)
    target_compile_options(TrussC PRIVATE
        $<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Werror=deprecated-declarations>)
endif()

# iOS: sound sources include ObjC headers (AVFoundation) via miniaudio,
# so they must be compiled as Objective-C++
if(TC_PLATFORM_IOS AND TC_SOUND_SOURCES)
    set_source_files_properties(${TC_SOUND_SOURCES} PROPERTIES LANGUAGE OBJCXX)
endif()

# Include paths.
# SYSTEM: TrussC/sokol/stb are header-only and pulled into every consumer TU.
# Marking them as system includes keeps -Wall/-Wextra in user apps (the opt-in
# TRUSSC_WARNINGS / `trusscli build --warnings`) from drowning in framework /
# third-party header warnings — only the user's own code is flagged.
target_include_directories(TrussC SYSTEM PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/include/sokol
)

# =============================================================================
# Platform-specific configuration
# =============================================================================
if(TC_PLATFORM_EMSCRIPTEN)
    # Owned audio/file/buffer loads contain allocation failures. A vector probe
    # cannot guarantee its later allocation: retain bad_alloc catches in these TUs.
    # Resource preparation/application failures must settle even when the app
    # itself uses Emscripten's default disabled exception catching. Graphics
    # owning helper frames, including Pixels file storage/validation and the
    # shared missing-file/timeout reports in tcGlobal, must also run destructors
    # before a failure reaches the resource guard.
    # With custom app flags disabling the propagated exception support below,
    # Web allocation-failure recovery covers only out-of-line host code.
    # Inline header helpers may be compiled into the app without exception
    # support; allocation failure inside them is a known limitation.
    set_property(SOURCE ${TC_SOUND_SOURCES} platform/web/tcSound_web.cpp
        include/tc/utils/tcResourceLoad.cpp include/tc/graphics/tcResourceLoadGraphics.cpp
        include/tc/graphics/tcPixels.cpp
        include/tc/app/tcGlobal.cpp include/tc/app/tcWindowRuntime.cpp
        include/tc/utils/tcFile.cpp include/tc/utils/tcCompress.cpp
        APPEND PROPERTY COMPILE_OPTIONS -fexceptions)
    # Document/font loaders and reflection also catch allocation failures in
    # shared headers; compile both their callers and the framework with EH.
    target_compile_options(TrussC PUBLIC $<$<COMPILE_LANGUAGE:CXX>:-fexceptions>)
    target_link_options(TrussC INTERFACE -fexceptions)
    if(TC_GRAPHICS_BACKEND STREQUAL "WGPU")
        target_compile_definitions(TrussC PUBLIC SOKOL_WGPU)
        target_compile_options(TrussC PUBLIC --use-port=emdawnwebgpu)
    else()
        target_compile_definitions(TrussC PUBLIC SOKOL_GLES3)
    endif()
    # Emscripten link options are set on the app side (trussc_app.cmake)

elseif(TC_PLATFORM_IOS)
    target_compile_definitions(TrussC PUBLIC SOKOL_METAL)
    target_link_libraries(TrussC PUBLIC
        "-framework Foundation"
        "-framework UIKit"
        "-framework Metal"
        "-framework MetalKit"
        "-framework QuartzCore"
        "-framework CoreGraphics"
        "-framework CoreText"
        "-framework ImageIO"
        "-framework AudioToolbox"
        "-framework AVFoundation"
        "-framework CoreMedia"
        "-framework CoreVideo"
        "-framework UniformTypeIdentifiers"
        "-framework CoreMotion"
        "-framework CoreLocation"
        "-framework MediaPlayer"
    )
    target_compile_options(TrussC PRIVATE -fobjc-arc)

elseif(TC_PLATFORM_MACOS)
    target_compile_definitions(TrussC PUBLIC SOKOL_METAL)
    target_link_libraries(TrussC PUBLIC
        "-framework Metal"
        "-framework MetalKit"
        "-framework Cocoa"
        "-framework UniformTypeIdentifiers"
        "-framework ImageIO"
        "-framework QuartzCore"
        "-framework AudioToolbox"
        "-framework AVFoundation"
        "-framework CoreMedia"
        "-framework CoreVideo"
        "-framework CoreAudio"
        "-framework IOKit"
        "-framework CoreDisplay"
        "-framework CoreLocation"
    )
    target_compile_options(TrussC PRIVATE -fobjc-arc)

elseif(TC_PLATFORM_WINDOWS)
    if(TC_GFX_BACKEND STREQUAL "vulkan")
        find_package(Vulkan)
        if(NOT Vulkan_FOUND)
            message(FATAL_ERROR "Error: Vulkan SDK not found. Install it from https://vulkan.lunarg.com/sdk/home and configure again.\n${Vulkan_NOT_FOUND_MESSAGE}")
        endif()
        target_link_libraries(TrussC PUBLIC Vulkan::Vulkan)
    endif()
    # WIN32_LEAN_AND_MEAN: reduce the weight of including windows.h
    # NOMINMAX: avoid conflicts with std::min / std::max
    target_compile_definitions(TrussC PUBLIC
        SOKOL_${TC_GRAPHICS_BACKEND}
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        _USE_MATH_DEFINES
    )
    # Bake the INCLUDE/LIB environment variable paths from configure time into the build system.
    # In a Ninja+MSVC environment, running cmake --build <dir> (not via a preset) leaves
    # the environment variables unset, causing errors where headers and libraries cannot be found.
    # Visual Studio generators get INCLUDE/LIB from the MSBuild toolset, and baking them would make
    # the shared core vcxproj depend on the configuring shell (vcvars vs IDE), rebuilding all of core.
    if(NOT CMAKE_GENERATOR MATCHES "Visual Studio")
        if(DEFINED ENV{INCLUDE})
            target_include_directories(TrussC SYSTEM PUBLIC $ENV{INCLUDE})
        endif()
        if(DEFINED ENV{LIB})
            target_link_directories(TrussC PUBLIC $ENV{LIB})
        endif()
    endif()
    target_link_libraries(TrussC PUBLIC
        d3d11
        dxgi
        dxguid
        comdlg32
        shell32
        ole32
        dwrite
        # Media Foundation (VideoPlayer)
        mf
        mfplat
        mfuuid
        # DirectWrite for system font name resolution (tc::systemFontPath)
        dwrite
    )
    # MSVC: treat source files as UTF-8
    # /wd4244, /wd4267: disable int/float and size_t/int conversion warnings
    # /bigobj: raise the per-object section limit. Heavily templated TUs
    # (sokol_gl, reflection, addons) can exceed the default 2^16 sections.
    # PUBLIC so consumer app/addon sources get it too.
    target_compile_options(TrussC PUBLIC /utf-8 /wd4244 /wd4267 /bigobj)

elseif(TC_PLATFORM_LINUX)
    target_link_libraries(TrussC PUBLIC PkgConfig::TC_JPEG)
    target_compile_definitions(TrussC PUBLIC SOKOL_${TC_GRAPHICS_BACKEND})
    find_package(X11 REQUIRED)
    if(TC_GFX_BACKEND STREQUAL "vulkan")
        find_package(Vulkan REQUIRED)
        set(_TC_LINUX_GFX_LIBRARIES Vulkan::Vulkan)
    else()
        find_package(OpenGL REQUIRED)
        set(_TC_LINUX_GFX_LIBRARIES ${OPENGL_LIBRARIES})
    endif()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GTK3 REQUIRED gtk+-3.0)
    # FFmpeg for VideoPlayer and audio decoding
    pkg_check_modules(FFMPEG REQUIRED libavcodec libavformat libswscale libavutil libswresample)
    # GStreamer for AAC audio decoding (Sound)
    pkg_check_modules(GSTREAMER REQUIRED gstreamer-1.0 gstreamer-app-1.0 gstreamer-audio-1.0)
    # fontconfig: system font name resolution (TC_FONT_SANS / *_JA defaults)
    pkg_check_modules(FONTCONFIG REQUIRED fontconfig)
    target_include_directories(TrussC PUBLIC
        ${GTK3_INCLUDE_DIRS}
        ${FFMPEG_INCLUDE_DIRS}
        ${GSTREAMER_INCLUDE_DIRS}
        ${FONTCONFIG_INCLUDE_DIRS}
    )
    target_link_libraries(TrussC PUBLIC
        ${X11_LIBRARIES}
        ${X11_Xi_LIB}
        ${X11_Xcursor_LIB}
        ${_TC_LINUX_GFX_LIBRARIES}
        ${GTK3_LIBRARIES}
        ${FFMPEG_LIBRARIES}
        ${GSTREAMER_LIBRARIES}
        ${FONTCONFIG_LIBRARIES}
        pthread
        dl
    )

elseif(TC_PLATFORM_ANDROID)
    target_compile_definitions(TrussC PUBLIC SOKOL_GLES3)
    target_link_libraries(TrussC PUBLIC
        GLESv3
        EGL
        log
        android
        mediandk      # NDK MediaCodec/MediaMuxer for VideoWriter
    )

elseif(TC_PLATFORM_RASPBIAN)
    target_link_libraries(TrussC PUBLIC PkgConfig::TC_JPEG)
    target_compile_definitions(TrussC PUBLIC SOKOL_GLES3)
    find_package(X11 REQUIRED)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(GTK3 REQUIRED gtk+-3.0)
    pkg_check_modules(FFMPEG REQUIRED libavcodec libavformat libswscale libavutil libswresample)
    pkg_check_modules(GSTREAMER REQUIRED gstreamer-1.0 gstreamer-app-1.0 gstreamer-audio-1.0)
    pkg_check_modules(FONTCONFIG REQUIRED fontconfig)
    target_include_directories(TrussC PUBLIC
        ${GTK3_INCLUDE_DIRS}
        ${FFMPEG_INCLUDE_DIRS}
        ${GSTREAMER_INCLUDE_DIRS}
        ${FONTCONFIG_INCLUDE_DIRS}
    )
    target_link_libraries(TrussC PUBLIC
        ${X11_LIBRARIES}
        ${X11_Xi_LIB}
        ${X11_Xcursor_LIB}
        GLESv2
        EGL
        ${GTK3_LIBRARIES}
        ${FFMPEG_LIBRARIES}
        ${GSTREAMER_LIBRARIES}
        ${FONTCONFIG_LIBRARIES}
        pthread
        dl
    )
endif()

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
    set(DEFAULT_DIR "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/resources")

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
    set_source_files_properties("${ICON_SOURCE}" PROPERTIES OBJECT_DEPENDS "${PNG_FILE}")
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
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/resources/windows/app.manifest")
    endif()
endfunction()

# =============================================================================
# Automatically include the addon macros (makes use_addon available)
# =============================================================================
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/use_addon.cmake)

# =============================================================================
# Built-in Shaders (compiled with sokol-shdc)
# =============================================================================
# shaders/*.glsl -> include/tc/gpu/shaders/*.glsl.h (see trussc_shaders.cmake)
# The shared helper pins sokol-shdc and verifies its host-specific SHA-256.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/trussc_shaders.cmake)
trussc_compile_shaders(TrussC "${CMAKE_CURRENT_SOURCE_DIR}/shaders"
    OUTPUT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include/tc/gpu/shaders")
target_link_libraries(TrussC PUBLIC TrussC_shaders)
trussc_shader_object_depends(TrussC TrussC_shaders)

