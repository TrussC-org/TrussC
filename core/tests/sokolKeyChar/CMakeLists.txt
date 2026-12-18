# Standalone native backend test; no TrussC runtime or graphics context.
cmake_minimum_required(VERSION 3.20)
project(sokolKeyChar CXX)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID)
    include(CheckCXXSourceCompiles)
    set(CMAKE_REQUIRED_LIBRARIES X11 Xcursor Xi GL)
    check_cxx_source_compiles("
        #include <X11/Xlib.h>
        #include <X11/Xcursor/Xcursor.h>
        #include <X11/extensions/XInput2.h>
        #include <GL/glx.h>
        int main() { XOpenDisplay(0); XcursorLibraryLoadCursor(0, 0);
            int a, b; XIQueryVersion(0, &a, &b); glXGetCurrentContext(); }
    " TC_X11_KEY_CHAR_DEPS)
    unset(CMAKE_REQUIRED_LIBRARIES)
endif()
if(TC_X11_KEY_CHAR_DEPS)
    add_executable(sokolKeyChar main.cpp)
    target_compile_features(sokolKeyChar PRIVATE cxx_std_20)
    target_include_directories(sokolKeyChar PRIVATE ../../include/sokol ../../include/tc/app/backend)
    target_link_libraries(sokolKeyChar PRIVATE X11 Xcursor Xi GL)
else()
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/skip.cpp" "#include <cstdio>\nint main() { std::puts(\"SKIP: key character test requires Linux and X11/GLX development libraries\"); }\n")
    add_executable(sokolKeyChar "${CMAKE_CURRENT_BINARY_DIR}/skip.cpp")
endif()
