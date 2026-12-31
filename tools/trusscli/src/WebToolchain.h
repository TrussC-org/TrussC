#pragma once

#include "BuildSetup.h"
#include "ProjectState.h"
#include <filesystem>

// Build/run reuse the configured SDK, then the saved preset, while it exists.
inline std::string selectedWebToolchain(const std::string& projectPath) {
    const auto cached = readCMakeCacheValue(
        (std::filesystem::path(projectPath) / "build-web/CMakeCache.txt").string(), "CMAKE_TOOLCHAIN_FILE");
    const auto recorded = cached.empty() ? readPresetState(projectPath).webToolchainFile : cached;
    std::error_code ec;
    if (std::filesystem::path(recorded).is_absolute() && std::filesystem::is_regular_file(recorded, ec))
        return std::filesystem::path(recorded).generic_string();
    // A stale configured SDK must not fall back to another saved compiler.
    return ProjectGenerator::detectEmscriptenToolchain();
}

