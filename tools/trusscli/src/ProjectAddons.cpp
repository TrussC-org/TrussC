#include "SchemaVersion.h"
#include "ProjectAddons.h"
#include "GeneratedFile.h"
#include "TrussCVersion.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <set>
using namespace std;
namespace fs = std::filesystem;
using Json = nlohmann::json;
namespace projectOps {
// curl is called directly, not through a shell: no quoting, and a GUI caller
// never spawns cmd.exe (curl ships with Windows 10 and later).
static pair<int, string> fetchUrl(const string& url) {
    string output;
    ProcessOptions options;
    options.stderrFile = stderr;
    auto result = runProcess({"curl", "-sfL", "--connect-timeout", "10", "--max-time", "60", url},
        [&](const char* data, size_t size) { output.append(data, size); }, options);
    return {result.exitCode, output};
}
static const char* kRegistryURL =
    "https://raw.githubusercontent.com/TrussC-org/trussc-addons/gh-pages/registry.json";

// Parse dependencies array — entries may be plain strings or objects.
vector<RegistryDependency> parseDependencies(const Json& deps) {
    vector<RegistryDependency> result;
    if (!deps.is_array()) return result;
    for (const auto& d : deps) {
        RegistryDependency entry;
        if (d.is_string()) {
            entry.name = d.get<string>();
        } else if (d.is_object()) {
            entry.name = d.value("name", "");
            entry.url  = d.value("url", "");
            // commit > tag > branch (warn on multiple)
            if (d.contains("commit")) {
                entry.ref = d.value("commit", "");
                entry.refKind = "commit";
            } else if (d.contains("tag")) {
                entry.ref = d.value("tag", "");
                entry.refKind = "tag";
            } else if (d.contains("branch")) {
                entry.ref = d.value("branch", "");
                entry.refKind = "branch";
            }
        }
        if (!entry.name.empty()) result.push_back(entry);
    }
    return result;
}

// Path for the registry cache. Used by completion to avoid a network roundtrip
// on every Tab press. Returns empty string if no usable home directory is found.
static string registryCachePath() {
#ifdef _WIN32
    const char* base = getenv("LOCALAPPDATA");
    if (!base || !*base) base = getenv("USERPROFILE");
    if (!base || !*base) return "";
    return string(base) + "\\trusscli\\registry.json";
#else
    const char* xdg = getenv("XDG_CACHE_HOME");
    if (xdg && *xdg) return string(xdg) + "/trusscli/registry.json";
    const char* home = getenv("HOME");
    if (!home || !*home) return "";
    return string(home) + "/.cache/trusscli/registry.json";
#endif
}

static void writeRegistryCache(const string& jsonText, bool required) {
    string path = registryCachePath();
    if (path.empty()) {
        if (required) throw runtime_error("could not locate addon registry cache");
        return;
    }
    try {
        writeGeneratedFile(path, jsonText);
        // Hub uses this timestamp for its 24-hour refresh interval, even when
        // the downloaded registry is identical and the writer keeps its bytes.
        fs::last_write_time(path, fs::file_time_type::clock::now());
    } catch (...) {
        if (required) throw;
        // Best-effort for CLI listings; refresh reports a cache write failure.
    }
}

// Read cache file, ignoring age. Used by --cached path.
static string readRegistryCacheText() {
    string path = registryCachePath();
    if (path.empty() || !fs::exists(path)) return "";
    try {
        // Bound (cached registry): cap registry metadata at 16 MiB.
        return trusscVersion::readBounded(path, 16 * 1024 * 1024);
    } catch (...) {
        return "";
    }
}

static vector<RegistryEntry> parseRegistry(const string& out) {
    try {
        Json data = Json::parse(out);
        vector<RegistryEntry> result;
        for (const auto& a : data["addons"]) {
            RegistryEntry info;
            info.name        = a.value("name", "");
            info.owner       = a.value("owner", "");
            info.url         = a.value("url", "");
            info.bundled     = a.value("bundled", false);
            info.version     = a.value("version", "unknown");
            info.description = a.value("description", "");
            info.author      = a.value("author", "");
            info.license     = a.value("license", "");
            info.demoUrl     = a.value("demo_url", "");
            info.stars       = a.value("stars", 0);
            if (a.contains("platforms") && a["platforms"].is_array()) {
                for (const auto& p : a["platforms"]) {
                    if (p.is_string()) info.platforms.push_back(p.get<string>());
                }
            }
            if (a.contains("dependencies")) {
                info.dependencies = parseDependencies(a["dependencies"]);
            }
            result.push_back(std::move(info));
        }
        return result;
    } catch (...) {
        projectOps::diagnostic("Error: failed to parse registry JSON.", projectOps::MessageKind::Diagnostic);
        return {};
    }
}

// Fetch the addon registry from GitHub. Returns empty vector on network error.
// If allowStaleCache is true, falls back to (and prefers) the on-disk cache
// without hitting the network — used by shell completion for low latency.
static string fetchRegistryText(bool allowStaleCache, bool requireCache = false) {
    if (allowStaleCache) {
        auto cached = readRegistryCacheText();
        if (!cached.empty()) return cached;
    } else {
        projectOps::diagnostic("Fetching addon registry ...", projectOps::MessageKind::Diagnostic);
    }
    auto [code, out] = fetchUrl(kRegistryURL);
    auto data = Json::parse(out, nullptr, false);
    if (code != 0 || !data.is_object() || !data.contains("addons") || !data.at("addons").is_array()) {
        if (!allowStaleCache) {
            projectOps::diagnostic("Error: could not fetch addon registry.\nURL: " + string(kRegistryURL)
                + "\nCheck your network connection.", projectOps::MessageKind::Diagnostic);
        }
        return {};
    }
    writeRegistryCache(out, requireCache);
    return out;
}

vector<RegistryEntry> fetchRegistry(bool allowStaleCache) {
    auto text = fetchRegistryText(allowStaleCache);
    return text.empty() ? vector<RegistryEntry>{} : parseRegistry(text);
}

static bool parseOwnerName(const string& s, string& owner, string& name) {
    auto pos = s.find('/');
    if (pos == string::npos) {
        owner.clear();
        name = s;
        return false;
    }
    owner = s.substr(0, pos);
    name  = s.substr(pos + 1);
    return true;
}

// Find registry entries matching a query.
//   "owner/name" → exact match (at most 1)
//   "name"       → all entries with that name (bundled + community)
static vector<const RegistryEntry*> findCandidates(
    const vector<RegistryEntry>& registry, const string& query) {
    string owner, name;
    bool qualified = parseOwnerName(query, owner, name);
    vector<const RegistryEntry*> result;
    for (const auto& a : registry) {
        if (a.name != name) continue;
        if (qualified) {
            if (a.owner == owner) result.push_back(&a);
        } else {
            result.push_back(&a);
        }
    }
    return result;
}


addonVersions::Lookup registryAddonLookup() {
    return [registry = vector<RegistryEntry>{}, loaded = false](const addonVersions::Spec& spec, bool mayFetch) mutable {
        addonVersions::Source source;
        // Builds read the existing registry cache only. They never consult the network.
        if (!loaded) {
            auto cached = readRegistryCacheText();
            if (!cached.empty()) { registry = parseRegistry(cached); loaded = true; }
            else if (mayFetch && spec.owner.empty()) { registry = fetchRegistry(); loaded = true; }
        }
        auto candidates = findCandidates(registry, spec.owner.empty() ? spec.name : spec.owner + "/" + spec.name);
        if (candidates.size() > 1) throw runtime_error("ambiguous addon " + spec.name + "; specify owner/name");
        if (candidates.size() == 1) {
            source.owner = candidates[0]->owner;
            source.url = candidates[0]->url;
        }
        return source;
    };
}

vector<string> readAddonSelection(const string& projectPath) {
    vector<string> out;
    string path = projectPath + "/addons.make";
    if (!fs::exists(path)) return out;
    ifstream f(path);
    string line;
    while (getline(f, line)) {
        size_t start = line.find_first_not_of(" \t");
        if (start == string::npos) continue;
        size_t end = line.find_last_not_of(" \t\r\n");
        string name = line.substr(start, end - start + 1);
        if (name.empty() || name[0] == '#') continue;
        out.push_back(name);
    }
    return out;
}

static vector<string> readProjectAddons(const string& projectPath) {
    vector<string> out;
    string path = projectPath + "/addons.make";
    if (!fs::exists(path)) return out;
    // Bound (project addon selection): cap addons.make at 16 MiB before materializing it.
    istringstream f(trusscVersion::readBounded(path, 16 * 1024 * 1024));
    string line;
    while (getline(f, line)) {
        size_t start = line.find_first_not_of(" \t");
        if (start == string::npos) continue;
        size_t end = line.find_last_not_of(" \t\r\n");
        string name = line.substr(start, end - start + 1);
        if (name.empty() || name[0] == '#') continue;
        out.push_back(name);
    }
    return out;
}

static void writeAddonsMake(const string& projectPath,
                            const vector<string>& selectedAddons) {
    string path = projectPath + "/addons.make";
    ostringstream out;
    out << "# TrussC addons - one addon per line\n";
    for (const string& name : selectedAddons) {
        out << name << "\n";
    }
    writeGeneratedFile(path, out.str());
}

// Save only commit IDs resolved by remote acquisition, never local overrides.
static bool expandAddonPins(vector<string>& selected, const addonVersions::Paths& paths) {
    bool changed = false;
    for (auto& line : selected) {
        auto spec = addonVersions::parse(line);
        auto resolved = paths.resolvedPins.find(spec.name);
        if (resolved == paths.resolvedPins.end()) continue;
        const auto& ref = resolved->second;
        line.replace(line.size() - spec.ref.size(), spec.ref.size(), ref);
        changed = true;
    }
    return changed;
}


static void scanAddons(const string& tcRoot, vector<string>& addons) {
    addons.clear();
    if (tcRoot.empty()) return;
    string addonsPath = tcRoot + "/addons";
    if (!fs::exists(addonsPath)) return;
    for (const auto& entry : fs::directory_iterator(addonsPath)) {
        if (entry.is_directory()) {
            string name = entry.path().filename().string();
            if (name.substr(0, 3) == "tcx") addons.push_back(name);
        }
    }
    sort(addons.begin(), addons.end());
}

static void parseAddonsMake(const string& projectPath,
                            const vector<string>& availableAddons,
                            vector<int>& addonSelected) {
    addonSelected.assign(availableAddons.size(), 0);
    string addonsMakePath = projectPath + "/addons.make";
    if (!fs::exists(addonsMakePath)) return;

    // Bound (project addons.make): cap the file at the CLI's 16 MiB before scanning.
    istringstream addonsFile(trusscVersion::readBounded(addonsMakePath, 16 * 1024 * 1024));
    string line;
    while (getline(addonsFile, line)) {
        size_t start = line.find_first_not_of(" \t");
        if (start == string::npos) continue;
        size_t end = line.find_last_not_of(" \t\r\n");
        string name = line.substr(start, end - start + 1);
        if (name.empty() || name[0] == '#') continue;
        for (size_t i = 0; i < availableAddons.size(); ++i) {
            if (availableAddons[i] == name) { addonSelected[i] = 1; break; }
        }
    }
}

static Result regenerate(UpdateInput input, bool fetch, const LogCallback& log) {
    // Addon mutations restore the persisted generation settings, like the CLI.
    input.settings.reset();
    input.requirePlainProject = false;
    input.fetchVersion = fetch;
    if (!input.addonLookup) input.addonLookup = registryAddonLookup();
    return update(input, log);
}

// Capture diagnostics before mutation as well as during regeneration.
template<class Work> static Result operation(const LogCallback& log, Work work) {
    Result captured;
    auto sink = [&](const string& message, MessageKind kind) {
        if (kind == MessageKind::Warning) captured.warnings.push_back(message);
        else captured.logLines.push_back(message);
        if (log) log(message, kind);
    };
    ScopedDiagnostics diagnostics(sink);
    try {
        auto result = work(sink);
        for (const auto& line : result.logLines) {
            if (find(captured.logLines.begin(), captured.logLines.end(), line) == captured.logLines.end())
                captured.logLines.push_back(line);
        }
        result.logLines = std::move(captured.logLines);
        result.warnings = std::move(captured.warnings);
        return result;
    } catch (const exception& e) {
        captured.failureReason = e.what();
        return captured;
    }
}

static string addonRoot(const UpdateInput& input) {
    if (!input.tcRoot.empty()) return input.tcRoot;
    auto root = trusscVersion::resolve(input.projectPath, false);
    if (root.empty()) root = detectTcRoot(input.executablePath);
    if (root.empty()) throw runtime_error("could not detect TrussC root. Use --tc-root <path> or set TRUSSC_DIR.");
    return root;
}

Result addAddons(const UpdateInput& input, const vector<string>& specs, bool downloadDependencies, const LogCallback& callback) {
    return operation(callback, [&](const LogCallback& log) {
        const auto& projectPath = input.projectPath;
        const auto resolvedTcRoot = addonRoot(input);
        // Keep project pins separate from dependency selections: the project wins
        // when a dependency asks for another ref.
        auto selected = readProjectAddons(projectPath);
        for (const auto& want : specs) {
            auto spec = addonVersions::parse(want);
            auto existing = find_if(selected.begin(), selected.end(), [&](const string& line) {
                return addonVersions::parse(line).name == spec.name;
            });
            if (existing == selected.end()) selected.push_back(want);
            else *existing = want;
        }
        // Preserve the existing bundled-addon convenience of listing dependencies.
        vector<string> dependencies;
        set<string> seen;
        for (const auto& line : selected) seen.insert(addonVersions::parse(line).name);
        for (const auto& want : specs) {
            auto spec = addonVersions::parse(want);
            if (spec.owner.empty() && spec.ref.empty()) collectAddonDependencies(resolvedTcRoot, spec.name, seen, dependencies);
        }
        if (downloadDependencies) selected.insert(selected.end(), dependencies.begin(), dependencies.end());
        auto paths = resolveAddons(projectPath, resolvedTcRoot, true,
            input.addonLookup ? input.addonLookup : registryAddonLookup(), &selected, nullptr, false, downloadDependencies);
        expandAddonPins(selected, paths);
        addonVersions::saveResolved(projectPath, paths);
        writeAddonsMake(projectPath, selected);
        // Mirror removeAddons: say what changed before the regenerate output.
        ostringstream summary;
        summary << "Added " << specs.size() << " addon(s): ";
        for (size_t i = 0; i < specs.size(); ++i) {
            if (i > 0) summary << ", ";
            summary << specs[i];
        }
        if (downloadDependencies && !dependencies.empty()) {
            summary << "\nAdded dependencies: ";
            for (size_t i = 0; i < dependencies.size(); ++i) {
                if (i > 0) summary << ", ";
                summary << dependencies[i];
            }
        }
        diagnostic(summary.str() + "\n", MessageKind::Output);
        return regenerate(input, false, log);
    });
}
Result removeAddons(const UpdateInput& input, const vector<string>& names, const LogCallback& callback) {
    return operation(callback, [&](const LogCallback& log) {
        const auto& projectPath = input.projectPath;
        const auto resolvedTcRoot = addonRoot(input);
        ostringstream cout;
        vector<string> availableAddons;
        scanAddons(resolvedTcRoot, availableAddons);
        for (const auto& line : readProjectAddons(projectPath)) {
            if (find(availableAddons.begin(), availableAddons.end(), line) == availableAddons.end()) availableAddons.push_back(line);
        }

        // Read current selection
        vector<int> addonSelected;
        parseAddonsMake(projectPath, availableAddons, addonSelected);

        vector<string> removedNow;
        for (const string& want : names) {
            bool found = false;
            for (size_t i = 0; i < availableAddons.size(); ++i) {
                if (addonVersions::parse(availableAddons[i]).name == addonVersions::parse(want).name) {
                    found = true;
                    if (addonSelected[i]) {
                        addonSelected[i] = 0;
                        removedNow.push_back(want);
                        break;
                    }
                    // A decorated selection with the same name may appear later.
                    continue;
                }
            }
            if (!found) {
                // Unknown addon name. Could be a typo — warn but don't fail.
                cout << "  (unknown addon, not in " << resolvedTcRoot << "/addons/) " << want << "\n";
            }
        }

        // Build the new addons list in the order they appear in availableAddons
        vector<string> selectedNames;
        for (size_t i = 0; i < availableAddons.size(); ++i) {
            if (addonSelected[i]) selectedNames.push_back(availableAddons[i]);
        }

        writeAddonsMake(projectPath, selectedNames);

        if (removedNow.empty()) {
            cout << "No changes to addons.make. Regenerating build files anyway...\n";
        } else {
            cout << "Removed " << removedNow.size() << " addon(s): ";
            for (size_t i = 0; i < removedNow.size(); ++i) {
                if (i > 0) cout << ", ";
                cout << removedNow[i];
            }
            cout << "\n";
        }

        diagnostic(cout.str(), MessageKind::Output);
        return regenerate(input, false, log);
    });
}
Result setAddonLocal(const UpdateInput& input, const string& name, const string& path, const LogCallback& callback) {
    return operation(callback, [&](const LogCallback& log) {
        const auto& project = input.projectPath;
        addonVersions::setLocal(project, name, path.empty() ? "" : path);
        if (!path.empty()) {
            auto selected = readProjectAddons(project);
            if (none_of(selected.begin(), selected.end(), [&](const string& line) {
                return addonVersions::parse(line).name == name;
            })) {
                selected.push_back(name);
                writeAddonsMake(project, selected);
            }
        }
        bool resolveShortPin = false;
        if (path.empty()) {
            for (const auto& line : readProjectAddons(project)) {
                auto spec = addonVersions::parse(line);
                if (spec.name == name && !spec.ref.empty()) {
                    // The remote short pin may never have been acquired while overridden.
                    resolveShortPin = trusscVersion::parse("placeholder/" + spec.name + "@" + spec.ref).shortCommit;
                }
            }
        }
        return regenerate(input, resolveShortPin, log);
    });
}

RegistryList readRegistryCache() {
    RegistryList result;
    error_code ec;
    auto path = registryCachePath();
    if (!path.empty() && fs::exists(path)) result.mtime = fs::last_write_time(path, ec);
    auto text = readRegistryCacheText();
    if (!text.empty()) result.entries = parseRegistry(text);
    return result;
}

Result refreshRegistry(const LogCallback& callback) {
    return operation(callback, [&](const LogCallback&) {
        Result result;
        auto text = fetchRegistryText(false, true);
        result.success = !text.empty();
        result.exitCode = result.success ? 0 : 1;
        if (!result.success) result.failureReason = "could not refresh addon registry";
        return result;
    });
}

static Json readJson(const fs::path& path) {
    try {
        if (!fs::is_regular_file(path)) return Json::object();
        auto data = Json::parse(trusscVersion::readBounded(path, 16 * 1024 * 1024));
        if (path.filename() == "addon.json") manifestSchema::warn(data, path.string());
        return data.is_object() ? data : Json::object();
    } catch (const exception&) {
        return Json::object();
    }
}

static vector<RegistryEntry> installedAddons(const string& tcRoot, bool cloned) {
    vector<RegistryEntry> result;
    auto root = fs::path(tcRoot) / "addons";
    error_code ec;
    fs::directory_iterator dir(root, ec), end;
    for (; !ec && dir != end; dir.increment(ec)) {
        if (!dir->is_directory(ec) || ec) continue;
        bool hasGit = fs::exists(dir->path() / ".git", ec);
        if (ec || hasGit != cloned) continue;
        if (!cloned && !fs::is_regular_file(dir->path() / "addon.json", ec)) continue;
        auto meta = readJson(dir->path() / "addon.json");
        auto name = dir->path().filename().string();
        meta["name"] = name;
        meta["bundled"] = !cloned;
        auto parsed = parseRegistry(Json{{"addons", Json::array({meta})}}.dump());
        if (!parsed.empty()) result.push_back(std::move(parsed.front()));
        else {
            RegistryEntry entry;
            entry.name = name;
            entry.bundled = !cloned;
            result.push_back(std::move(entry));
        }
    }
    sort(result.begin(), result.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    return result;
}

vector<RegistryEntry> officialAddons(const string& tcRoot) {
    return installedAddons(tcRoot, false);
}

vector<RegistryEntry> clonedAddons(const string& tcRoot) {
    return installedAddons(tcRoot, true);
}

vector<AddonEntry> listAddons(const string& project, const string& tcRoot) {
    vector<string> missing;
    auto paths = resolveAddons(project, tcRoot, false, registryAddonLookup(), nullptr, &missing, true);
    set<string> explicitNames;
    set<string> plainNames;
    for (const auto& line : readProjectAddons(project)) {
        auto selection = addonVersions::parse(line);
        explicitNames.insert(selection.name);
        if (selection.owner.empty() && selection.ref.empty()) plainNames.insert(selection.name);
    }
    auto presets = readJson(fs::path(project) / "CMakePresets.json");
    auto vendor = presets.value("vendor", Json::object());
    vendor = vendor.is_object() ? vendor.value("trussc", Json::object()) : Json::object();
    if (!vendor.is_object()) vendor = Json::object();
    auto locals = vendor.value("addonLocalPaths", Json::object());
    auto saved = vendor.value("addonPaths", Json::object());
    auto registry = readRegistryCache().entries;
    vector<AddonEntry> result;
    for (const auto& item : paths.specs) {
        const auto& spec = item.second;
        AddonEntry entry;
        entry.name = spec.name;
        entry.owner = spec.owner;
        entry.ref = spec.ref;
        entry.pinned = !spec.ref.empty();
        entry.displayRef = spec.ref;
        if (entry.pinned) {
            auto version = trusscVersion::parse(spec.ref);
            if (version.commit || version.shortCommit) entry.displayRef = spec.ref.substr(0, 7);
        }
        entry.explicitSelection = explicitNames.count(spec.name) != 0;
        entry.requiredBy = paths.requiredBy[spec.name];
        auto installed = fs::path(tcRoot) / "addons" / spec.name;
        bool bundled = fs::is_directory(installed) && !fs::exists(installed / ".git");
        if (!fs::exists(installed) && spec.owner.empty() && spec.ref.empty() && saved.contains(spec.name) && saved.at(spec.name).is_string()) {
            bundled = fs::path(saved.at(spec.name).get<string>()).lexically_normal() == fs::absolute(installed).lexically_normal();
        }
        for (const auto& cached : registry) {
            if (cached.name != spec.name || (!spec.owner.empty() && cached.owner != spec.owner)) continue;
            if (entry.owner.empty() && !cached.bundled) entry.owner = cached.owner;
            entry.description = cached.description;
            entry.platforms = cached.platforms;
            bundled |= cached.bundled && spec.owner.empty();
            break;
        }
        entry.kind = bundled ? AddonEntry::Kind::Official : AddonEntry::Kind::External;
        auto selectedPath = paths.find(spec.name);
        // A plain name resolved to a git clone in TrussC/addons: nothing updates
        // it automatically, so it is not "latest".
        const bool clonedHere = plainNames.count(spec.name) && selectedPath != paths.end()
            && fs::path(selectedPath->second).lexically_normal() == installed.lexically_normal()
            && fs::exists(installed / ".git");
        if (clonedHere) entry.kind = AddonEntry::Kind::Cloned;
        if (locals.is_object() && locals.contains(spec.name) && locals.at(spec.name).is_string()) {
            entry.kind = AddonEntry::Kind::Local;
            entry.localPath = locals.at(spec.name).get<string>();
        }
        auto resolved = paths.find(spec.name);
        if (resolved != paths.end()) entry.path = resolved->second;
        else if (bundled) entry.path = installed.generic_string();
        bool exists = !entry.path.empty() && fs::is_directory(entry.path);
        entry.state = exists ? AddonEntry::State::Ready :
            (entry.kind == AddonEntry::Kind::External ? AddonEntry::State::NotDownloaded : AddonEntry::State::Missing);
        if (exists) {
            auto meta = readJson(fs::path(entry.path) / "addon.json");
            if (meta.contains("description")) {
                entry.description = meta.at("description").is_string() ? meta.at("description").get<string>() : "";
            }
            if (meta.contains("platforms")) {
                entry.platforms.clear();
                if (meta.at("platforms").is_array()) {
                    for (const auto& platform : meta.at("platforms")) {
                        if (platform.is_string()) entry.platforms.push_back(platform.get<string>());
                    }
                }
            }
        }
        // Full commit paths and existing cached refs report the last remote acquisition.
        if (entry.kind != AddonEntry::Kind::Official && saved.contains(spec.name) && saved.at(spec.name).is_string()) {
            auto savedPath = fs::path(saved.at(spec.name).get<string>());
            auto ref = savedPath.filename().string();
            if (ref.size() == 40 && trusscVersion::parse(ref).commit && entry.kind != AddonEntry::Kind::Local) entry.resolvedCommit = ref;
            else if (entry.kind != AddonEntry::Kind::Local && fs::is_directory(savedPath)) entry.resolvedCommit = trusscVersion::commitAt(savedPath);
        }
#ifdef _WIN32
        const string platform = "windows";
#elif defined(__APPLE__)
        const string platform = "macos";
#else
        const string platform = "linux";
#endif
        entry.supportedHere = entry.platforms.empty() || find(entry.platforms.begin(), entry.platforms.end(), platform) != entry.platforms.end();
        result.push_back(std::move(entry));
    }
    return result;
}

Result setAddonRef(const UpdateInput& input, const string& name, const string& ref, const LogCallback& callback) {
    return operation(callback, [&](const LogCallback& log) {
        auto target = addonVersions::parse(name);
        auto selected = readProjectAddons(input.projectPath);
        auto root = addonRoot(input);
        auto installed = fs::path(root) / "addons" / target.name;
        if (fs::is_directory(installed) && !fs::exists(installed / ".git")) {
            throw runtime_error("bundled addon " + target.name + " cannot use @ref; its version follows TrussC");
        }
        auto existing = find_if(selected.begin(), selected.end(), [&](const string& line) {
            return addonVersions::parse(line).name == target.name;
        });
        if (existing == selected.end()) throw runtime_error("addon is not selected: " + target.name);
        auto spec = addonVersions::parse(*existing);
        string line = (spec.owner.empty() ? "" : spec.owner + "/") + spec.name + (ref.empty() ? "" : "@" + ref);
        addonVersions::parse(line);
        *existing = line;
        auto paths = resolveAddons(input.projectPath, root, true,
            input.addonLookup ? input.addonLookup : registryAddonLookup(), &selected);
        expandAddonPins(selected, paths);
        addonVersions::saveResolved(input.projectPath, paths);
        writeAddonsMake(input.projectPath, selected);
        return regenerate(input, false, log);
    });
}

Result refreshAddons(const UpdateInput& input, const vector<string>& names, const LogCallback& callback) {
    return operation(callback, [&](const LogCallback& log) {
        auto root = addonRoot(input);
        auto lookup = input.addonLookup ? input.addonLookup : registryAddonLookup();
        for (const auto& entry : listAddons(input.projectPath, root)) {
            if (entry.kind != AddonEntry::Kind::External || entry.pinned) continue;
            if (!names.empty() && none_of(names.begin(), names.end(), [&](const string& name) {
                return addonVersions::parse(name).name == entry.name;
            })) continue;
            auto spec = addonVersions::parse((entry.owner.empty() ? "" : entry.owner + "/") + entry.name);
            auto source = lookup(spec, true);
            auto owner = spec.owner.empty() ? source.owner : spec.owner;
            if (owner.empty()) throw runtime_error("unknown owner for addon " + spec.name + "; qualify owner/name or run `trusscli update`");
            trusscVersion::acquire(trusscVersion::parse(owner + "/" + spec.name + "@HEAD"), true, true, source.url);
        }
        return regenerate(input, false, log);
    });
}

AddonTagsResult listAddonTags(const string& owner, const string& name, const LogCallback& callback) {
    AddonTagsResult result;
    auto status = operation(callback, [&](const LogCallback&) {
        auto spec = addonVersions::parse(owner + "/" + name);
        if (spec.owner.empty() || !spec.ref.empty()) throw runtime_error("expected owner/name");
        auto source = registryAddonLookup()(spec, false);
        auto url = source.url.empty() ? "https://github.com/" + owner + "/" + name + ".git" : source.url;
        if (const char* base = getenv("TRUSSC_GITHUB_BASE_URL")) {
            string root = base;
            while (!root.empty() && root.back() == '/') root.pop_back();
            url = root + "/" + owner + "/" + name + ".git";
        }
        if (url.front() == '-') throw runtime_error("invalid addon repository URL");
        string output;
        ProcessOptions options;
        options.stderrFile = stderr;
        options.timeout = chrono::seconds(30);
        // Test-only override, in seconds, for offline timeout regression tests.
        if (const char* timeout = getenv("TRUSSCLI_TEST_LSREMOTE_TIMEOUT")) {
            char* end = nullptr;
            auto seconds = strtol(timeout, &end, 10);
            if (end != timeout && !*end && seconds > 0 && seconds <= 30) options.timeout = chrono::seconds(seconds);
        }
        options.environment["GIT_TERMINAL_PROMPT"] = "0";
        options.environment["GCM_INTERACTIVE"] = "never";
        options.environment["GIT_ASKPASS"] = "";
        options.environment["SSH_ASKPASS"] = "";
        if (!getenv("GIT_SSH_COMMAND")) options.environment["GIT_SSH_COMMAND"] = "ssh -o BatchMode=yes -o ConnectTimeout=10";
        auto process = runProcess({"git", "ls-remote", "--tags", "--refs", "--", url},
            [&](const char* data, size_t size) { output.append(data, size); }, options);
        if (process.timedOut) throw runtime_error("could not list addon tags: timed out");
        if (process.exitCode != 0) throw runtime_error("could not list addon tags: " + output);
        istringstream lines(output);
        string commit, tag;
        while (lines >> commit >> tag) {
            const string prefix = "refs/tags/";
            if (tag.rfind(prefix, 0) == 0) result.tags.push_back(tag.substr(prefix.size()));
        }
        Result success;
        success.success = true;
        success.exitCode = 0;
        return success;
    });
    static_cast<Result&>(result) = std::move(status);
    return result;
}
}

namespace projectOps {
static bool addonGitAvailable() {
    static const bool available = !findExecutable("git").empty();
    return available;
}

bool canPullAddon(const string& tcRoot, const string& name, string* reason) {
    error_code ec;
    if (!fs::is_directory(fs::path(tcRoot) / "addons" / name, ec) ||
        !fs::exists(fs::path(tcRoot) / "addons" / name / ".git", ec)) {
        if (reason) *reason = "Not a git clone";
        return false;
    }
    if (!addonGitAvailable()) {
        if (reason) *reason = "Git not found";
        return false;
    }
    if (reason) reason->clear();
    return true;
}

Result pullAddon(const string& tcRoot, const string& name, const LogCallback& log,
    CancelHandle* cancel, bool inheritOutput) {
    Result result;
    auto emit = [&](const string& message, MessageKind kind = MessageKind::Output) {
        result.logLines.push_back(message);
        if (log) log(message, kind);
    };
    const auto addonDir = fs::path(tcRoot) / "addons" / name;
    if (!fs::exists(addonDir)) {
        result.failureReason = "  (not found) " + name;
        emit(result.failureReason + "\n", MessageKind::ErrorOutput);
        return result;
    }
    if (!fs::exists(addonDir / ".git")) {
        emit("  (not a git repo, skipping) " + name + "\n");
        result.success = true;
        result.exitCode = 0;
        return result;
    }
    emit("Pulling " + name + " ...\n");
    ProcessOptions options;
    options.cancel = cancel;
    options.inheritOutput = inheritOutput;
    string output;
    if (addonGitAvailable()) {
        auto process = runProcess({"git", "-C", addonDir.string(), "pull"},
            [&](const char* bytes, size_t size) {
                const string chunk(bytes, size);
                output += chunk;
                emit(chunk);
            }, options);
        result.success = process.exitCode == 0;
        result.stopped = process.stopped;
    }
    result.exitCode = result.success ? 0 : 1;
    if (!result.success) {
        const string summary = "  Error: git pull failed for " + name;
        result.failureReason = output.empty() ? summary : output;
        emit(summary + "\n", MessageKind::ErrorOutput);
    }
    return result;
}
}
