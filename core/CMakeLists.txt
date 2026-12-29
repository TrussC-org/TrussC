# TrussC
# A cross-platform creative coding framework

cmake_minimum_required(VERSION 3.20)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/tc_fetch_quiet.cmake")

# One ordinary configure input restores the invoking app's resolved settings.
include("${CMAKE_BINARY_DIR}/tc_app_settings.cmake" OPTIONAL)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${CMAKE_BINARY_DIR}/tc_app_settings.cmake")

# Start with C/CXX only — OBJC/OBJCXX enabled after project() if on macOS
project(TrussC LANGUAGES C CXX)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/tc_msvc_debug_info.cmake")
# Toolchain variables (ANDROID, APPLE) are available after project()
if(APPLE AND NOT ANDROID)
    enable_language(OBJC OBJCXX)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "iOS" AND CMAKE_GENERATOR STREQUAL "Xcode")
    set_property(GLOBAL PROPERTY XCODE_EMIT_EFFECTIVE_PLATFORM_NAME ON)
endif()

# Default to C++20
if(NOT DEFINED CMAKE_CXX_STANDARD)
    set(CMAKE_CXX_STANDARD 20)
endif()
if(NOT DEFINED CMAKE_CXX_STANDARD_REQUIRED)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()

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

# Common sources: recheck globs so new implementation files trigger configure
# in an existing independent core tree.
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
# A source COMPILE_DEFINITIONS property also changes the shared flags.make;
# configure_file updates this private header only when the version changes.
configure_file(cmake/tcVersionBuild.h.in generated/tcVersionBuild.h @ONLY)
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
    ${CMAKE_CURRENT_BINARY_DIR}/generated/include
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
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/tc_web_paths.cmake")
    tc_web_paths(TrussC PUBLIC)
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
        dwmapi
        advapi32
        dxguid
        comdlg32
        shell32
        ole32
        windowscodecs
        imm32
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

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/trussc_app_helpers.cmake")

# =============================================================================
# Automatically include the addon macros (makes use_addon available)
# =============================================================================
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/use_addon.cmake)

# =============================================================================
# Built-in Shaders (compiled with sokol-shdc)
# =============================================================================
# shaders/*.glsl -> generated/include/tc/gpu/shaders/*.glsl.h in this build tree
# The shared helper pins sokol-shdc and verifies its host-specific SHA-256.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/trussc_shaders.cmake)
trussc_compile_shaders(TrussC "${CMAKE_CURRENT_SOURCE_DIR}/shaders"
    OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/include/tc/gpu/shaders")
target_link_libraries(TrussC PUBLIC TrussC_shaders)
trussc_shader_object_depends(TrussC TrussC_shaders)


# Explicit implementation customization for exceptional consumers.
if(TRUSSC_CORE_DIR)
    include("${TRUSSC_CORE_DIR}/core-local.cmake" OPTIONAL)
endif()
export(TARGETS TrussC TrussC_shaders
    FILE "${CMAKE_CURRENT_BINARY_DIR}/TrussCCoreTargets.cmake")
get_target_property(_tc_shader_headers TrussC_shaders TC_SHADER_HEADERS)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/CoreArtifacts-$<CONFIG>.cmake"
    CONTENT "set(archive [==[$<TARGET_FILE:TrussC>]==])\nset(headers [==[${_tc_shader_headers}]==])\n")
configure_file(cmake/TrussCCoreConfig.cmake.in TrussCCoreConfig.cmake @ONLY)
