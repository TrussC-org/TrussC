#pragma once

#include "OperationLog.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <string>
#include <vector>

namespace projectOps {
inline constexpr std::array<const char*, 6> addonPlatformNames = {
    "macos", "windows", "linux", "web", "ios", "android"
};

inline bool addonSupportsCurrentPlatform(const std::vector<std::string>& platforms) {
#ifdef _WIN32
    const std::string platform = "windows";
#elif defined(__APPLE__)
    const std::string platform = "macos";
#else
    // Raspberry Pi uses the same OS name as other Linux hosts.
    const std::string platform = "linux";
#endif
    return platforms.empty() || std::find(platforms.begin(), platforms.end(), platform) != platforms.end();
}

inline void warnAddonPlatforms(const nlohmann::json& data, const std::string& name) {
    const auto platforms = data.find("platforms");
    if (platforms == data.end() || !platforms->is_array()) return;
    std::string unknown;
    for (const auto& value : *platforms) {
        if (!value.is_string()) continue;
        const auto token = value.get<std::string>();
        if (std::find(addonPlatformNames.begin(), addonPlatformNames.end(), token) == addonPlatformNames.end()) {
            if (!unknown.empty()) unknown += ", ";
            unknown += "'" + token + "'";
        }
    }
    if (!unknown.empty()) diagnosticOnce("addon-platforms:" + name,
        name + " lists unknown addon platforms: " + unknown +
        "; accepted names: macos, windows, linux, web, ios, android", MessageKind::Warning);
}
}
