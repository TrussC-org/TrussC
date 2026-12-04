#pragma once
#include <nlohmann/json.hpp>
#include <array>
#include <optional>
#include <string>
#include <vector>

namespace projectOps {
struct ProfileRow {
    std::string id, type, name, module, address;
    std::optional<double> self, total, instances;
    std::optional<bool> alive;
    std::array<std::optional<double>, 7> byPhase{};
    std::vector<ProfileRow> children;
};
struct ProfileView {
    std::optional<bool> supported, running, truncated;
    std::optional<double> schemaVersion, seconds, sampleHz, samples, dropped, unattributed;
    std::string status;
    std::vector<ProfileRow> functions, nodes, classes;
};
std::string shortFunctionName(const std::string& demangled) noexcept;
ProfileView parseProfile(const nlohmann::json& json, int topN = 200);
std::vector<ProfileRow> parseNodeTree(const nlohmann::json& json);
std::vector<ProfileRow> joinProfileTree(const std::vector<ProfileRow>& tree, const ProfileView& profile);
std::optional<double> profileMilliseconds(double samples, std::optional<double> sampleHz,
                                          std::optional<double> seconds, std::optional<double> fps);
std::optional<double> profilePercent(double samples, std::optional<double> totalSamples);
}
