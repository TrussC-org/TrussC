#pragma once

#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace trusscliArchive {

// Keep the lookup platform-independent so it can be checked with a fake root.
// Never search PATH: Git for Windows' tar interprets drive letters as hosts.
inline std::filesystem::path findSystemTar(const char* root = std::getenv("SystemRoot")) {
    if (root && *root) {
        const auto candidate = std::filesystem::path(root) / "System32" / "tar.exe";
        std::error_code ec;
        if (std::filesystem::is_regular_file(candidate, ec)) return candidate;
    }
    return {};
}

inline std::string tarExecutable() {
#ifdef _WIN32
    const auto path = findSystemTar();
    if (path.empty()) throw std::runtime_error("%SystemRoot%\\System32\\tar.exe not found");
    return path.string();
#else
    return "tar";
#endif
}

} // namespace trusscliArchive
