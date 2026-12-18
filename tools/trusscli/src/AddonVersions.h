#pragma once
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace addonVersions {
struct Spec { std::string owner, name, ref; };
Spec parse(const std::string& text);
struct Source { std::string owner, url; };
using Lookup = std::function<Source(const Spec&, bool)>;
struct Paths : std::map<std::string, std::string> {
    std::map<std::string, Spec> specs; // Effective selections, including dependencies.
    std::map<std::string, std::vector<std::string>> requiredBy;
    std::string order; // CMake list, parents before dependencies.
    std::map<std::string, std::string> resolvedPins; // Full commit IDs from remote acquisition only.
};
// An optional missing list probes absent cache roots offline; manifests in absent roots
// become available only when update acquires those sources.
// inspect tolerates absent local folders for read-only addon rows; build resolution
// retains strict validation. specs/requiredBy share the resolver's chosen graph.
Paths resolve(const std::filesystem::path& project, const std::filesystem::path& trussc,
              bool fetch, const Lookup& lookup, const std::vector<std::string>* selection = nullptr,
              std::vector<std::string>* missing = nullptr, bool inspect = false, bool fetchDependencies = true, bool updating = false);
void setLocal(const std::filesystem::path& project, const std::string& name, const std::string& path);
void saveResolved(const std::filesystem::path& project, const Paths& paths);
}
