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
    bool stub = false;
    double idle = 0;
    std::vector<std::string> collapsed;
    std::array<std::optional<double>, 7> byPhase{};
    std::vector<ProfileRow> children;
};
struct ProfileView {
    std::optional<bool> supported, running, truncated;
    std::optional<double> schemaVersion, seconds, sampleHz, samples, dropped, unattributed;
    std::string status;
    std::vector<ProfileRow> functions, nodes, classes;
    std::vector<ProfileRow> callTree;
    bool hasCallTree = false;
};
enum class ProfileSource { app, trussc, addon, library, system };
bool isIdleFunction(const std::string& name);
double idleSamples(const ProfileView& profile);
ProfileSource profileSource(const ProfileRow& row, const std::string& executable);
std::string classQualifier(const std::string& name);
std::vector<ProfileRow> foldStubs(std::vector<ProfileRow> functions);
// The pane knows the executable, so dotted names and framework binaries need no inference.
std::vector<ProfileRow> foldStubs(std::vector<ProfileRow> functions, const std::string& executable);
std::vector<ProfileRow> prepareCallTree(std::vector<ProfileRow> tree);
std::vector<ProfileRow> ownCodeTree(const std::vector<ProfileRow>& tree, const std::string& executable);
std::vector<ProfileRow> collapseCallChains(std::vector<ProfileRow> roots, const std::string& executable);
std::string shortFunctionName(const std::string& demangled) noexcept;
ProfileView parseProfile(const nlohmann::json& json, int topN = 200);
std::vector<ProfileRow> parseNodeTree(const nlohmann::json& json);
std::vector<ProfileRow> joinProfileTree(const std::vector<ProfileRow>& tree, const ProfileView& profile);
std::optional<double> profileMilliseconds(double samples, std::optional<double> sampleHz,
                                          std::optional<double> seconds, std::optional<double> fps);
std::optional<double> profilePercent(double samples, std::optional<double> totalSamples);
}
