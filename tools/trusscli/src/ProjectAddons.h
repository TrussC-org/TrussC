#pragma once
#include "ProjectOps.h"
#include "AddonPlatforms.h"
#include <filesystem>
#include <nlohmann/json.hpp>
namespace projectOps {
struct RegistryDependency {
    std::string name;
    std::string url;     // optional: lets a dep point at a non-registry repo
    std::string ref;     // tag, branch, or commit hash
    std::string refKind; // "tag" | "branch" | "commit" | "" (default branch)
};

struct RegistryEntry {
    std::string name;
    std::string owner;          // empty for bundled
    std::string url;            // git clone URL (bundled = informational link, not cloneable)
    bool bundled = false;
    std::string version;
    std::string description;
    std::string author;
    std::string license;
    std::vector<std::string> platforms;
    std::string demoUrl;
    std::vector<RegistryDependency> dependencies;
    int stars = 0;         // GitHub stargazers (0 for bundled / unknown)
};


std::vector<RegistryDependency> parseDependencies(const nlohmann::json& deps);

struct RegistryList {
    std::vector<RegistryEntry> entries;
    std::filesystem::file_time_type mtime{};
};
struct AddonEntry {
    enum class Kind { Official, External, Local, Cloned };
    enum class State { Ready, NotDownloaded, Missing };
    std::string name, owner, ref, displayRef, resolvedCommit, localPath, path;
    Kind kind = Kind::External;
    State state = State::Ready;
    // "explicit" is a C++ keyword.
    bool pinned = false, supportedHere = true, explicitSelection = false;
    std::vector<std::string> platforms, requiredBy;
    std::string description;
};
// Raw project selections retain CLI spelling and order (including decorated specs).
std::vector<std::string> readAddonSelection(const std::string& project);
std::vector<AddonEntry> listAddons(const std::string& project, const std::string& tcRoot);
RegistryList readRegistryCache();
Result refreshRegistry(const LogCallback& log = {});
std::vector<RegistryEntry> officialAddons(const std::string& tcRoot);
std::vector<RegistryEntry> clonedAddons(const std::string& tcRoot);
// CLI compatibility: --cached prefers existing bytes, otherwise fetches silently.
std::vector<RegistryEntry> fetchRegistry(bool allowStaleCache = false);
addonVersions::Lookup registryAddonLookup();
// UpdateInput carries root selection, generation flags and configure presentation.
// Mutations restore persisted settings; settings/requirePlainProject are ignored.
// downloadDependencies allows acquiring dependency repositories and retains the CLI
// convenience of listing bundled dependencies explicitly. False uses cached/local
// dependencies only; a missing dependency fails without downloading it.
Result addAddons(const UpdateInput& project, const std::vector<std::string>& specs,
    bool downloadDependencies, const LogCallback& log = {});
Result removeAddons(const UpdateInput& project, const std::vector<std::string>& names, const LogCallback& log = {});
Result setAddonRef(const UpdateInput& project, const std::string& name, const std::string& ref, const LogCallback& log = {});
Result setAddonLocal(const UpdateInput& project, const std::string& name, const std::string& path, const LogCallback& log = {});
Result refreshAddons(const UpdateInput& project, const std::vector<std::string>& names = {}, const LogCallback& log = {});
bool canPullAddon(const std::string& tcRoot, const std::string& name, std::string* reason = nullptr);
// CLI passthrough preserves the child's stdout/stderr streams.
Result pullAddon(const std::string& tcRoot, const std::string& name,
    const LogCallback& log = {}, CancelHandle* cancel = nullptr, bool inheritOutput = false);
struct AddonTagsResult : Result { std::vector<std::string> tags; };
AddonTagsResult listAddonTags(const std::string& owner, const std::string& name, const LogCallback& log = {});
}
