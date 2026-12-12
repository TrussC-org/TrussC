#pragma once

// Build information recorded at the start of the latest trussc_app() build,
// including builds without source changes. Accessors are runtime functions,
// not constant expressions. Without trussc_app(), strings are "unknown" and
// numbers are 0. Hot reload guests read the host's build information.
// Calendar fields use the build machine's local time; timestamp() is UTC
// Unix seconds.

#include <cstdint>

namespace trussc {

struct BuildInfo {
    static const char* date();       // "2026-04-23"
    static const char* time();       // "15:30:45"
    static const char* dateTime();   // "2026-04-23 15:30:45"
    static int64_t timestamp();      // Unix seconds
    static int year();
    static int month();              // 1-12
    static int day();                // 1-31
    static int hour();               // 0-23
    static int minute();             // 0-59
    static int second();             // 0-59
};

} // namespace trussc
