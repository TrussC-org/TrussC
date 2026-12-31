#pragma once

#include <filesystem>
#include <string>
#include <nlohmann/json.hpp>

// Internal tools helpers shared by build and read-only Hub inspection.
namespace projectOps {
#ifdef __APPLE__
static constexpr const char* kNativePreset = "macos";
#elif defined(_WIN32)
static constexpr const char* kNativePreset = "windows";
#elif defined(__linux__)
static constexpr const char* kNativePreset = "linux";
#else
static constexpr const char* kNativePreset = nullptr;
#endif

// Resolve the concrete preset core without changing project metadata.
inline std::string presetAddonRoot(const std::string& projectPath, const std::string& targetPreset,
                                   std::string root, const nlohmann::json& data) {
    bool hasPresetCore = false;
    if (root.empty() && data.is_object() && data.contains("configurePresets")) {
        for (const auto& preset : data["configurePresets"]) {
            if (preset.value("name", "") != targetPreset || !preset.contains("cacheVariables")) continue;
            hasPresetCore |= preset["cacheVariables"].contains("TRUSSC_DIR");
            auto core = preset["cacheVariables"].value("TRUSSC_DIR", nlohmann::json());
            if (core.is_object()) core = core.value("value", nlohmann::json());
            if (!core.is_string()) continue;
            std::string path = core.get<std::string>();
            const std::string macro = "${sourceDir}";
            if (path.compare(0, macro.size(), macro) == 0) path.replace(0, macro.size(), std::filesystem::absolute(projectPath).generic_string());
            if (path.find('$') != std::string::npos) continue;
            std::filesystem::path corePath(path);
            if (corePath.is_relative()) corePath = std::filesystem::path(projectPath) / corePath;
            root = std::filesystem::absolute(corePath).lexically_normal().parent_path().string();
        }
    }
    // In-tree presets omit TRUSSC_DIR because the generated CMakeLists uses
    // a project-relative core fallback. Find that tree from the project, too.
    // An explicit preset core (even an unresolved macro) keeps precedence.
    if (root.empty() && !hasPresetCore) {
        auto candidate = std::filesystem::absolute(projectPath).lexically_normal();
        while (true) {
            if (std::filesystem::is_regular_file(candidate / "core" / "cmake" / "trussc_app.cmake")) {
                root = candidate.string();
                break;
            }
            if (candidate == candidate.parent_path()) break;
            candidate = candidate.parent_path();
        }
    }
    return root;
}

}
