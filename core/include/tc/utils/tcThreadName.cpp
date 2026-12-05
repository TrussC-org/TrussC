#include "tcThreadName.h"
#include "tcTypeName.h"
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__) || defined(__APPLE__)
#include <pthread.h>
#endif
namespace trussc {
namespace internal { void logTruncatedThreadName(const std::string&, size_t); }

namespace internal {
std::string normalizeThreadName(const std::string& name) {
#if defined(__linux__)
    // Bound (Linux pthread name): comm allows 16 bytes including the terminating NUL.
    constexpr size_t limit = 15;
#elif defined(__APPLE__)
    // Bound (macOS pthread name): the OS allows 64 bytes including the terminating NUL.
    constexpr size_t limit = 63;
#else
    return name;
#endif
#if defined(__linux__) || defined(__APPLE__)
    if (name.size() > limit) {
        logTruncatedThreadName(name, limit);
        // The first excluded byte is inside a code point iff it is a UTF-8
        // continuation byte. Back up to that code point's leading byte.
        size_t end = limit;
        while (end && (static_cast<unsigned char>(name[end]) & 0xc0) == 0x80) --end;
        return name.substr(0, end);
    }
    return name;
#endif
}
std::string defaultThreadName(const char* type) {
    auto name = demangleTypeName(type);
    // Strip scopes only outside template arguments.
    size_t start = 0; int depth = 0;
    for (size_t i = 0; i + 1 < name.size(); ++i) {
        if (name[i] == '<') ++depth;
        if (name[i] == '>') --depth;
        if (!depth && name[i] == ':' && name[i + 1] == ':') start = i + 2;
    }
    name.erase(0, start);
    if (name.starts_with("class ")) name.erase(0, 6);
    if (name.starts_with("struct ")) name.erase(0, 7);
    return name.empty() || name == "Thread" ? "tc-thread" : name;
}
void applyThreadName(const std::string& name) {
#if defined(__linux__)
    pthread_setname_np(pthread_self(), name.c_str());
#elif defined(__APPLE__)
    pthread_setname_np(name.c_str());
#elif defined(_WIN32)
    using SetDescription = HRESULT (WINAPI*)(HANDLE, PCWSTR);
    static const auto set = reinterpret_cast<SetDescription>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadDescription"));
    if (set) {
        const int count = MultiByteToWideChar(CP_UTF8, 0, name.c_str(), -1, nullptr, 0);
        if (count > 0) {
            std::wstring wide(static_cast<size_t>(count), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, name.c_str(), -1, wide.data(), count);
            set(GetCurrentThread(), wide.c_str());
        }
    }
#else
    (void)name;
#endif
}
} // namespace internal
void setCurrentThreadName(const std::string& name) {
    // Keep a calling-thread record even on platforms without OS naming support.
    thread_local std::string recorded;
    recorded = internal::normalizeThreadName(name);
    internal::applyThreadName(recorded);
}

} // namespace trussc
