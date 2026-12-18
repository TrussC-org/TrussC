#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <nlohmann/json.hpp>

namespace projectOps {
// OS creation identity, independent of wall-clock changes. Empty on failure.
std::string processStartTime(int64_t pid);
bool processIdentityMatches(int64_t pid, const std::string& startTime);
// Publish a complete, owner-readable/writable attachment file beside the run log.
void writeRunMcpInfo(const std::filesystem::path& path, const nlohmann::json& info);
}
