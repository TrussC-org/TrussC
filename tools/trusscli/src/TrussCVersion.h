#pragma once

#include <filesystem>
#include <string>
#include <stdexcept>
#include <vector>

namespace trusscVersion {
struct Spec {
    std::string owner = "TrussC-org";
    std::string repo = "TrussC";
    std::string ref;
    bool commit = false;
    bool shortCommit = false;
};
struct OldLayoutError : std::runtime_error {
    using std::runtime_error::runtime_error;
};
Spec parse(const std::string& text);
std::string localPath(const std::filesystem::path& project);
std::string validateLocalPath(const std::string& path);
void setLocalPath(const std::filesystem::path& project, const std::string& path);
// Empty means no selection: the caller retains the existing autodetection.
// Fetching is performed by update (including use and caller-approved builds).
// A missing list probes absent cache roots without fetching or accepting them as valid.
std::string resolve(const std::filesystem::path& project, bool fetch, std::vector<std::string>* missing = nullptr);
// Shared cache acquisition for TrussC and external addons. spec must come from parse().
std::string acquire(const Spec& spec, bool fetch, bool addon = false,
                    const std::string& sourceUrl = "", std::vector<std::string>* missing = nullptr);
std::string readBounded(const std::filesystem::path& path, size_t limit);
// Records usage only for acquired cache paths; local folders are ignored.
void markCachedUsed(const std::filesystem::path& path);
// Cache commands share acquisition paths and containment checks.
int cacheCommand(const std::vector<std::string>& args);
// Removes one acquired version and prunes its worktree registration; keeps the bare repo.
void removeCachedVersion(const std::filesystem::path& path, const Spec& spec);
std::string trusscliSourceId(const std::string& root);
bool hasTrusscliSourceDrift(const std::string& root, const std::string& version, const std::string& sourceId);
std::string commitAt(const std::filesystem::path& root);
}
