#pragma once

#include "EmscriptenSdk.h"
#include "BuildSetup.h"
#include "ProjectState.h"
#include <filesystem>
#include <algorithm>
#include <cctype>

// Compare resolved toolchain files, not SDK versions or path spellings.
inline bool sameWebToolchain(const std::string& first, const std::string& second) {
    auto identity = [](const std::string& value) {
        if (value.empty()) return value;
        std::error_code ec;
        const auto resolved = std::filesystem::weakly_canonical(value, ec);
        auto path = (ec ? std::filesystem::path(value).lexically_normal() : resolved).generic_string();
#ifdef _WIN32
        std::transform(path.begin(), path.end(), path.begin(), [](unsigned char c) { return std::tolower(c); });
#endif
        return path;
    };
    return identity(first) == identity(second);
}

// An environment selection wins. Otherwise reuse the configured SDK, then
// the saved preset; normal detection/acquisition handles absent installations.
inline std::string selectedWebToolchain(const std::string& projectPath) {
    const auto cached = readCMakeCacheValue(
        (std::filesystem::path(projectPath) / "build-web/CMakeCache.txt").string(), "CMAKE_TOOLCHAIN_FILE");
    const auto recorded = cached.empty() ? readPresetState(projectPath).webToolchainFile : cached;
    const auto selected = emscriptenSdk::environmentToolchain();
    std::error_code ec;
    if (std::filesystem::path(recorded).is_absolute() && std::filesystem::is_regular_file(recorded, ec))
        // Keep the recorded spelling for equivalent paths, including a
        // symlinked cache root, so CMake also keeps its compiler state.
        return selected.empty() || sameWebToolchain(recorded, selected)
            ? std::filesystem::path(recorded).generic_string() : selected;
    if (!selected.empty()) return selected;
    // A stale configured SDK must not fall back to another saved compiler.
    return ProjectGenerator::detectEmscriptenToolchain();
}

