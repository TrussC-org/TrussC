#pragma once
#include "api.h"
#if defined(__clang__) && defined(__EMSCRIPTEN__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wuser-defined-warnings"
#endif
inline void libraryHelper() { desktopFunction(); }
inline void addonHelper() { desktopFunction(); }
#if defined(__clang__) && defined(__EMSCRIPTEN__)
#pragma clang diagnostic pop
#endif
