#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace projectOps {
std::optional<std::pair<std::string, int>> parseAtosLocation(const std::string& atosLine);
std::string findProjectSource(const std::filesystem::path& project, const std::string& basename,
                              const std::vector<std::string>& preferred);
std::optional<std::pair<std::string, int>> locateAddress(int64_t pid, const std::string& address);
}
