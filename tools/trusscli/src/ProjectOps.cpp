#include "SchemaVersion.h"
#include "ProjectOps.h"
#include "GeneratedFile.h"
#include "BuildSetup.h"
#include "PresetRoot.h"
#include "OperationLog.h"
#include "TrussCVersion.h"
#include "TrussC.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <streambuf>

using namespace std;
using namespace tc;
namespace fs = std::filesystem;
namespace projectOps {

void collectAddonDependencies(const string& tcRoot,
                                     const string& addonName,
                                     set<string>& seen,
                                     vector<string>& out) {
    string jsonPath = tcRoot + "/addons/" + addonName + "/addon.json";
    if (!fs::exists(jsonPath)) return;
    Json meta;
    try {
        // Bound (installed addon dependencies): cap each manifest at 16 MiB.
        meta = Json::parse(trusscVersion::readBounded(jsonPath, 16 * 1024 * 1024));
        manifestSchema::warn(meta, jsonPath);
    } catch (...) {
        return;
    }
    if (!meta.contains("dependencies") || !meta["dependencies"].is_array()) return;
    for (const auto& d : meta["dependencies"]) {
        string dep;
        if (d.is_string()) dep = d.get<string>();
        else if (d.is_object()) {
            // Version pins remain dependency selections, not project overrides.
            if (d.contains("commit") || d.contains("tag") || d.contains("branch")) continue;
            dep = d.value("name", "");
        }
        if (dep.empty() || dep.find('@') != string::npos || seen.count(dep) ||
            !fs::is_directory(fs::path(tcRoot) / "addons" / dep)) continue;
        seen.insert(dep);
        out.push_back(dep);
        collectAddonDependencies(tcRoot, dep, seen, out);  // transitive
    }
}

static string addonNameFromLine(const string& line) {
    auto start = line.find_first_not_of(" \t\r\n");
    if (start == string::npos || line[start] == '#') return {};
    auto end = line.find_last_not_of(" \t\r\n");
    return line.substr(start, end - start + 1);
}

static string readGuiUpdateFile(const fs::path& path) {
    constexpr size_t limit = 16 * 1024 * 1024;
    if (fs::file_size(path) > limit) {
        throw runtime_error(path.filename().string() + " exceeds the " + to_string(limit) + "-byte limit");
    }
    return trusscVersion::readBounded(path, limit);
}

static string validatePlainProject(const string& projectPath, const ProjectSettings& settings) {
    const string cliRequired =
        "This project uses a pinned TrussC version or external addons. Use "
        "`trusscli update -p <path>` (GUI support is planned for v0.9.1).";
    try {
        if (fs::exists(fs::path(projectPath) / ".trussc-version")) return cliRequired;
        // use-local is currently saved in CMakePresets.json; also honor the
        // user preset location so either override stays untouched.
        for (const char* file : {"CMakePresets.json", "CMakeUserPresets.json"}) {
            auto path = fs::path(projectPath) / file;
            if (!fs::exists(path)) continue;
            // Bound (GUI preset preflight): cap each preset JSON at the CLI's 16 MiB before parsing.
            auto data = Json::parse(readGuiUpdateFile(path), nullptr, false);
            if (!data.is_object() || !data.contains("vendor")) continue;
            const auto& vendor = data["vendor"];
            if (!vendor.is_object() || !vendor.contains("trussc")) continue;
            const auto& trussc = vendor["trussc"];
            if (trussc.contains("localPath") ||
                (trussc.contains("addonLocalPaths") && !trussc["addonLocalPaths"].empty())) {
                return cliRequired;
            }
        }
        auto addonsPath = fs::path(projectPath) / "addons.make";
        istringstream input;
        if (fs::exists(addonsPath)) {
            // Bound (GUI addon preflight): cap addons.make at the CLI's 16 MiB before scanning.
            input.str(readGuiUpdateFile(addonsPath));
        }
        string line;
        while (getline(input, line)) {
            const string name = addonNameFromLine(line);
            if (name.empty()) continue;
            // Unknown lines survive the merge and still require CLI resolution.
            if (find(settings.addons.begin(), settings.addons.end(), name) == settings.addons.end()) return cliRequired;
        }
        if (input.bad()) throw runtime_error("Failed to read " + addonsPath.string());
        vector<string> pending;
        for (size_t i = 0; i < settings.addons.size(); ++i) {
            if (settings.addonSelected[i]) pending.push_back(settings.addons[i]);
        }
        set<string> visited;
        for (size_t i = 0; i < pending.size(); ++i) {
            const string name = pending[i];
            auto spec = addonVersions::parse(name);
            auto installed = fs::path(settings.tcRoot) / "addons" / spec.name;
            if (!spec.owner.empty() || !spec.ref.empty() || !fs::is_directory(installed)) return cliRequired;
            if (!visited.insert(name).second) continue;
            auto manifest = installed / "addon.json";
            if (!fs::exists(manifest)) continue;
            // Bound (installed addon dependencies): cap each manifest at the CLI's 16 MiB before parsing.
            auto meta = Json::parse(readGuiUpdateFile(manifest));
            manifestSchema::warn(meta, manifest.string());
            if (!meta.contains("dependencies")) continue;
            if (!meta["dependencies"].is_array()) throw runtime_error("addon dependencies must be an array: " + name);
            for (const auto& dependency : meta["dependencies"]) {
                // Bound (untrusted dependency graph): cap queued nodes and edges at the CLI's 4096.
                if (pending.size() >= 4096) throw runtime_error("addon dependency graph exceeds the 4096 node/edge limit");
                if (dependency.is_string()) pending.push_back(dependency.get<string>());
                else {
                    if (dependency.contains("commit") || dependency.contains("tag") ||
                        dependency.contains("branch") || dependency.contains("url")) return cliRequired;
                    pending.push_back(dependency.at("name").get<string>());
                }
            }
        }
        return "";
    } catch (const exception& e) {
        return e.what();
    }
}

static string addonOwnerFromURL(const string& url) {
    const string prefix = "https://github.com/";
    if (url.compare(0, prefix.size(), prefix) != 0) return "";
    auto identity = url.substr(prefix.size());
    if (identity.size() >= 4 && identity.substr(identity.size() - 4) == ".git") identity.resize(identity.size() - 4);
    return addonVersions::parse(identity).owner;
}

addonVersions::Paths resolveAddons(const string& project, const string& root,
    bool fetch, const addonVersions::Lookup& lookup, const vector<string>* selection, vector<string>* missing,
    bool inspect, bool fetchDependencies, bool updating) {
    return addonVersions::resolve(project, root, fetch, [&](const addonVersions::Spec& spec, bool mayFetch) {
        addonVersions::Source source;
        // Installed metadata identifies external sources even without a registry.
        auto installed = fs::path(root) / "addons" / spec.name / "addon.json";
        if (spec.owner.empty() && fs::exists(installed)) {
            try {
                // Bound (installed addon metadata): cap each manifest at 16 MiB.
                auto meta = Json::parse(trusscVersion::readBounded(installed, 16 * 1024 * 1024));
                manifestSchema::warn(meta, installed.string());
                if (!inspect || meta.is_object()) {
                    source.owner = meta.value("owner", "");
                    source.url = meta.value("url", "");
                    if (source.owner.empty()) source.owner = addonOwnerFromURL(source.url);
                    if (!source.owner.empty()) return source;
                }
            } catch (const exception&) {
                if (!inspect) throw;
                source = {};
            }
        }
        if (lookup) source = lookup(spec, mayFetch);
        if (source.owner.empty()) source.owner = addonOwnerFromURL(source.url);
        return source;
    }, selection, missing, inspect, fetchDependencies, updating);
}

string detectTcRoot(const fs::path& executablePath) {
    const char* envRoot = std::getenv("TRUSSC_DIR");
    if (envRoot && fs::exists(string(envRoot) + "/core/cmake/trussc_app.cmake")) {
        return string(envRoot);
    }

    // Walk up from the executable looking for core/cmake/trussc_app.cmake.
    // Typically trusscli lives in TRUSSC_ROOT/tools/trusscli/bin/TrussC Hub.app/Contents/MacOS/
    // (Linux/Windows: TRUSSC_ROOT/tools/trusscli/bin/trusscli[.exe])
    // Use canonical() to resolve symlinks — when invoked via /usr/local/bin/trusscli,
    // the raw path would be the symlink location, not the actual binary.
    fs::path searchPath = fs::canonical(executablePath).parent_path();
    #ifdef __APPLE__
    // Climb out of MacOS -> Contents -> .app -> parent dir
    for (int i = 0; i < 3 && searchPath.has_parent_path(); ++i) {
        searchPath = searchPath.parent_path();
    }
    #endif
    for (int i = 0; i < 6 && searchPath.has_parent_path(); ++i) {
        if (fs::exists(searchPath / "core" / "cmake" / "trussc_app.cmake")) {
            return searchPath.string();
        }
        searchPath = searchPath.parent_path();
    }
    return "";
}

string detectProjectRoot(const string& startPath) {
    fs::path searchPath = fs::absolute(
        startPath.empty() ? fs::current_path() : fs::path(startPath));
    for (int i = 0; i <= 5; ++i) {
        if (fs::is_directory(searchPath / "src")) {
            return searchPath.string();
        }
        if (!searchPath.has_parent_path() ||
            searchPath == searchPath.parent_path()) break;
        searchPath = searchPath.parent_path();
    }
    return "";
}

vector<string> readProjectAddons(const string& projectPath) {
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

// Preserve the CLI's ordered stdout/stderr bytes through the operation sink.
class CopyOutputBuffer : public streambuf {
public:
    explicit CopyOutputBuffer(function<void(const string&)> callback) : callback_(std::move(callback)) {}
protected:
    streamsize xsputn(const char* data, streamsize size) override {
        callback_(string(data, static_cast<size_t>(size)));
        return size;
    }
    int_type overflow(int_type value) override {
        if (!traits_type::eq_int_type(value, traits_type::eof())) callback_(string(1, traits_type::to_char_type(value)));
        return traits_type::not_eof(value);
    }
private:
    function<void(const string&)> callback_;
};

static bool isTrussCProject(const fs::path& path) {
    return fs::exists(path / "CMakeLists.txt") && fs::exists(path / "addons.make");
}

// Names the project files that isTrussCProject() found missing.
static string missingProjectFiles(const fs::path& path) {
    const bool cmake = fs::exists(path / "CMakeLists.txt");
    const bool addons = fs::exists(path / "addons.make");
    if (!cmake && !addons) return "CMakeLists.txt and addons.make";
    return cmake ? "addons.make" : "CMakeLists.txt";
}

static pair<int, string> captureCopyCommand(const vector<string>& arguments) {
    string output;
    auto closeFile = [](FILE* file) { fclose(file); };
    unique_ptr<FILE, decltype(closeFile)> errors(tmpfile(), closeFile);
    if (!errors) return {-1, ""};
    ProcessOptions options;
    options.hideConsole = true;
    options.stderrFile = errors.get();
    const auto process = runProcess(arguments, [&](const char* data, size_t size) { output.append(data, size); }, options);
    return {process.exitCode, output};
}

// Returns true if the top-level entry name should be skipped when copying a
// project. Build artifacts, IDE-generated files, CMake caches, and VCS data
// are regenerated or meaningless at the destination.
// Used only when git is unavailable or --no-git is set.
static bool isSkippedInCp(const string& name) {
    // Build artifacts
    if (name == "build" || name == "bin") return true;
    if (name.rfind("build-", 0) == 0) return true;  // build-macos, build-win-msvc-x64, build-web, ...
    if (name.rfind("xcode", 0) == 0) return true;   // xcode, xcode-debug, ... (trussc pattern is 'xcode*/')
    if (name == "vs" || name == "emscripten") return true;
    // CMake generated
    if (name == "CMakePresets.json" || name == "CMakeUserPresets.json") return true;
    if (name == "CMakeCache.txt" || name == "CMakeFiles") return true;
    if (name == "compile_commands.json") return true;
    // TrussC local override (regenerated if present at build time)
    if (name == ".trussc") return true;
    // IDE / LSP caches
    if (name == ".vscode" || name == ".idea" || name == ".vs" || name == ".cache") return true;
    if (name == ".ccls-cache" || name == ".clangd") return true;
    auto endsWith = [&](const string& suffix) {
        return name.size() >= suffix.size() &&
               name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0;
    };
    if (endsWith(".xcodeproj")) return true;
    if (endsWith(".sln")) return true;
    if (endsWith(".vcxproj") || endsWith(".vcxproj.filters") || endsWith(".vcxproj.user")) return true;
    // Generator wrapper scripts
    if (name.rfind("build-web.", 0) == 0) return true;   // build-web.command / .bat / .sh
    // OS cruft
    if (name == ".DS_Store" || name == "Thumbs.db" || name == "desktop.ini") return true;
    // VCS
    if (name == ".git") return true;
    return false;
}

// Returns true if `path` sits inside a git work tree.
static bool isGitWorkTree(const fs::path& path) {
    auto [code, out] = captureCopyCommand(vector<string>{"git", "-C", path.string(),
        "rev-parse", "--is-inside-work-tree"});
    if (code != 0) return false;
    // Expect "true\n"
    return out.rfind("true", 0) == 0;
}

// Lists files under `srcRoot` as relative paths. Respects .gitignore via
// --exclude-standard, and includes both tracked and untracked (but not ignored)
// files. Caller must ensure srcRoot is a git work tree.
// Paths containing newlines would break this parser, but TrussC projects are
// not expected to have such paths.
static vector<string> gitListFiles(const fs::path& srcRoot) {
    // -c: cached (tracked), -o: others (untracked), --exclude-standard: honor .gitignore
    auto [code, out] = captureCopyCommand(vector<string>{"git", "-C", srcRoot.string(),
        "ls-files", "-co", "--exclude-standard"});
    vector<string> files;
    if (code != 0) return files;
    size_t start = 0;
    while (start < out.size()) {
        size_t end = out.find('\n', start);
        if (end == string::npos) end = out.size();
        string line = out.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) files.push_back(std::move(line));
        if (end == out.size()) break;
        start = end + 1;
    }
    return files;
}

// Retain cp's historical addon reader, including its handling of unreadable files.
static vector<string> readCopyAddons(const string& projectPath) {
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

Result copyProject(const CopyInput& input, const LogCallback& log, CancelHandle* cancel) {
    Result result;
    string errors;
    CopyOutputBuffer outputBuffer([&](const string& chunk) {
        if (log) log(chunk, MessageKind::Output);
    });
    CopyOutputBuffer errorBuffer([&](const string& chunk) {
        errors += chunk;
        if (log) log(chunk, MessageKind::ErrorOutput);
    });
    ostream cout(&outputBuffer);
    ostream cerr(&errorBuffer);
    struct RestoreCommands {
        ProjectGenerator::CommandRunner previous;
        ~RestoreCommands() { ProjectGenerator::commandRunner = std::move(previous); }
    } restore{ProjectGenerator::commandRunner};
    if (cancel) {
        ProjectGenerator::commandRunner = [&](const vector<string>& arguments, const ProcessOptions& options) -> pair<int, string> {
            if (cancel->stopRequested()) return {-1, ""};
            auto childOptions = options;
            childOptions.cancel = cancel;
            childOptions.hideConsole = true;
            string output;
            const auto process = runProcess(arguments, [&](const char* data, size_t size) { output.append(data, size); }, childOptions);
            return {process.exitCode, output};
        };
    }
    const auto execute = [&]() -> int {
        if (cancel && cancel->stopRequested()) return 1;
        const auto& srcArg = input.sourcePath;
        const auto& dstArg = input.destinationPath;
        string tcRoot = input.tcRoot;
        const auto& ideStr = input.ide;
        const bool web = input.web;
        const bool android = input.android;
        const bool ios = input.ios;
        const bool dryRun = input.dryRun;
        const bool noGit = input.noGit;
        fs::path srcPath = fs::absolute(srcArg);
        if (!fs::is_directory(srcPath)) {
            cerr << "Error: source '" << srcArg << "' is not a directory\n";
            return 1;
        }
        if (!isTrussCProject(srcPath)) {
            cerr << "Error: source '" << srcArg << "' is not a TrussC project "
                 << "(missing " << missingProjectFiles(srcPath) << ")\n";
            return 1;
        }

        fs::path dstPath = fs::absolute(dstArg);
        if (fs::exists(dstPath)) {
            cerr << "Error: destination '" << dstPath.string() << "' already exists\n";
            return 1;
        }
        // Reject dst inside src (would loop forever if copy happens before exist check
        // is re-evaluated, and is almost certainly a typo).
        {
            fs::path d = dstPath;
            while (d.has_parent_path() && d != d.parent_path()) {
                d = d.parent_path();
                if (fs::exists(d) && fs::exists(srcPath) &&
                    fs::equivalent(d, srcPath)) {
                    cerr << "Error: destination '" << dstPath.string()
                         << "' is inside source '" << srcPath.string() << "'\n";
                    return 1;
                }
            }
        }

        Json sourceSelection = Json::object();
        const auto sourcePresets = srcPath / "CMakePresets.json";
        if (fs::exists(sourcePresets)) {
            const auto data = Json::parse(readGuiUpdateFile(sourcePresets));
            if (data.contains("vendor") && data["vendor"].is_object() &&
                data["vendor"].contains("trussc") && data["vendor"]["trussc"].is_object()) {
                for (const char* key : {"localPath", "addonLocalPaths"}) {
                    if (data["vendor"]["trussc"].contains(key)) sourceSelection[key] = data["vendor"]["trussc"][key];
                }
            }
        }
        // Relative overrides belong to the source project's directory.
        const auto anchorSourcePath = [&](Json& value) {
            if (!value.is_string()) return;
            const fs::path path = value.get<string>();
            if (path.is_relative()) value = (srcPath / path).lexically_normal().generic_string();
        };
        if (sourceSelection.contains("localPath")) anchorSourcePath(sourceSelection["localPath"]);
        if (sourceSelection.contains("addonLocalPaths") && sourceSelection["addonLocalPaths"].is_object()) {
            for (auto& path : sourceSelection["addonLocalPaths"]) anchorSourcePath(path);
        }
        if (!tcRoot.empty()) tcRoot = trusscVersion::validateLocalPath(tcRoot);
        if (tcRoot.empty()) tcRoot = trusscVersion::resolve(srcPath, false);
        if (tcRoot.empty()) tcRoot = detectTcRoot(input.executablePath);
        if (tcRoot.empty()) {
            cerr << "Error: could not detect TrussC root. "
                 << "Use --tc-root <path> or set TRUSSC_DIR.\n";
            return 1;
        }

        // Inherit addon list from source
        vector<string> requestedAddons = readCopyAddons(srcPath.string());
        vector<string> availableAddons;
        scanAddons(tcRoot, availableAddons);
        vector<int> addonSelected(availableAddons.size(), 0);
        vector<string> missingAddons;
        for (const string& want : requestedAddons) {
            bool found = false;
            for (size_t i = 0; i < availableAddons.size(); ++i) {
                if (availableAddons[i] == want) {
                    addonSelected[i] = 1;
                    found = true;
                    break;
                }
            }
            if (!found) missingAddons.push_back(want);
        }
        // Preserve missing addons by appending them as "selected" entries. They
        // won't be in TRUSSC/addons/, but ProjectGenerator::writeAddonsMake will
        // still emit them, so the destination's addons.make mirrors the source's.
        for (const string& m : missingAddons) {
            availableAddons.push_back(m);
            addonSelected.push_back(1);
        }

        string projectName = dstPath.filename().string();
        string projectDir = dstPath.parent_path().string();
        if (projectName.empty()) {
            cerr << "Error: could not derive project name from path '" << dstArg << "'\n";
            return 1;
        }

        bool useGit = !noGit && isGitWorkTree(srcPath);

        cout << "Copying " << srcPath.string() << " -> " << dstPath.string()
             << " [" << (useGit ? "git" : "skip-list")
             << (dryRun ? ", dry-run" : "") << "]\n";

        if (useGit) {
            vector<string> files = gitListFiles(srcPath);
            if (files.empty()) {
                cerr << "Error: `git ls-files` returned nothing under " << srcPath.string()
                     << ". Is this a valid TrussC project?\n";
                return 1;
            }
            if (dryRun) {
                for (const string& f : files) cout << "  " << f << "\n";
                cout << "(" << files.size() << " file" << (files.size() == 1 ? "" : "s") << ")\n";
            } else {
                try {
                    fs::create_directories(projectDir);
                    fs::create_directories(dstPath);
                    for (const string& rel : files) {
                        if (cancel && cancel->stopRequested()) return 1;
                        fs::path from = srcPath / rel;
                        fs::path to = dstPath / rel;
                        // git ls-files may list entries that no longer exist on disk
                        // (rare, but safer to skip than to fail).
                        if (!fs::exists(from)) continue;
                        fs::create_directories(to.parent_path());
                        if (fs::is_symlink(from) || fs::is_regular_file(from)) {
                            fs::copy_file(from, to);
                        } else if (fs::is_directory(from)) {
                            fs::copy(from, to, fs::copy_options::recursive);
                        }
                    }
                } catch (const fs::filesystem_error& e) {
                    cerr << "Error: copy failed: " << e.what() << "\n";
                    return 1;
                }
            }
        } else {
            // Non-git: enumerate top-level entries with the built-in skip list, then
            // special-case bin/data/ so user assets survive even though bin/ is skipped.
            vector<fs::path> toCopy;
            for (const auto& entry : fs::directory_iterator(srcPath)) {
                string name = entry.path().filename().string();
                if (isSkippedInCp(name)) continue;
                toCopy.push_back(entry.path());
            }
            fs::path srcBinData = srcPath / "bin" / "data";
            bool hasBinData = fs::exists(srcBinData);

            if (dryRun) {
                for (const auto& p : toCopy) {
                    string name = p.filename().string();
                    cout << "  " << name << (fs::is_directory(p) ? "/" : "") << "\n";
                }
                if (hasBinData) cout << "  bin/data/ (preserved)\n";
                else            cout << "  bin/data/ (created empty)\n";
            } else {
                try {
                    fs::create_directories(projectDir);
                    fs::create_directories(dstPath);
                    for (const auto& src : toCopy) {
                        if (cancel && cancel->stopRequested()) return 1;
                        fs::copy(src, dstPath / src.filename().string(),
                                 fs::copy_options::recursive);
                    }
                    fs::path dstBinData = dstPath / "bin" / "data";
                    if (hasBinData) {
                        fs::create_directories(dstPath / "bin");
                        fs::copy(srcBinData, dstBinData, fs::copy_options::recursive);
                    } else {
                        fs::create_directories(dstBinData);
                        writeGeneratedFile(dstBinData / ".gitkeep", "");
                    }
                } catch (const fs::filesystem_error& e) {
                    cerr << "Error: copy failed: " << e.what() << "\n";
                    return 1;
                }
            }
        }

        if (dryRun) {
            cout << "\n(dry run) Would regenerate at " << dstPath.string() << ":\n"
                 << "  CMakeLists.txt\n"
                 << "  CMakePresets.json\n"
                 << "  addons.make (" << requestedAddons.size() << " addon"
                 << (requestedAddons.size() == 1 ? "" : "s") << ")\n"
                 << "  IDE files for: " << ideStr << "\n";
            if (!missingAddons.empty()) {
                ostringstream warning;
                warning << "\n(dry run) Warning: these addons are referenced by the source "
                        << "but not present under " << tcRoot << "/addons/:";
                for (const string& name : missingAddons) warning << " " << name;
                warning << "\n";
                cout << warning.str();
            }
            return 0;
        }

        ProjectSettings settings;
        settings.tcRoot = tcRoot;
        settings.projectName = projectName;
        settings.projectDir = projectDir;
        settings.addons = availableAddons;
        settings.addonSelected = addonSelected;
        settings.generateWebBuild = web;
        settings.deferMissingWebSdk = true;
        settings.generateAndroidBuild = android;
        settings.generateIosBuild = ios;
        settings.detectBuildEnvironment();

        if (!IdeHelper::parseIdeId(ideStr, settings.ideType)) {
            cerr << "Error: unknown IDE type '" << ideStr
                 << "'. Valid: vscode, cursor, xcode, vs, cmake\n";
            return 1;
        }

        if (input.keepSettings) {
            applyGenerationOptions(settings, readPresetState(srcPath), {});
        }

        if (!missingAddons.empty()) {
            ostringstream warning;
            warning << "Warning: these addons are referenced by the source but not "
                    << "present under " << tcRoot << "/addons/:";
            for (const string& name : missingAddons) warning << " " << name;
            warning << "\nThey were preserved in addons.make. CMake configure will fail "
                    << "until you clone them (e.g. `trusscli addon clone <name>`).\n";
            cerr << warning.str();
        }

        // Seed source selections before regeneration resolves addons and configures.
        if (!sourceSelection.empty()) {
            Json presets = Json::object();
            const auto destinationPresets = dstPath / "CMakePresets.json";
            if (fs::exists(destinationPresets)) presets = Json::parse(readGuiUpdateFile(destinationPresets));
            for (auto it = sourceSelection.begin(); it != sourceSelection.end(); ++it) {
                presets["vendor"]["trussc"][it.key()] = it.value();
            }
            writeGeneratedFile(destinationPresets, presets.dump(2));
        }
        // Version pins are selections even when excluded by the source's gitignore.
        const auto versionFile = srcPath / ".trussc-version";
        if (fs::exists(versionFile)) {
            fs::copy_file(versionFile, dstPath / ".trussc-version", fs::copy_options::overwrite_existing);
        }
        if (sourceSelection.contains("addonLocalPaths") && !sourceSelection["addonLocalPaths"].empty()) {
            const auto paths = resolveAddons(dstPath.string(), tcRoot, false);
            addonVersions::saveResolved(dstPath, paths);
        }
        if (settings.generateWebBuild || settings.generateAndroidBuild) ensureTargetEnvironment(cancel);
        cout << "Regenerating build files for new location...\n";
        ProjectGenerator gen(settings);
        gen.setLogCallback([&](const string& msg) { cout << msg << endl; });
        string err = gen.update(dstPath.string());
        if (!err.empty()) {
            cerr << "Error: " << err << "\n";
            if (!missingAddons.empty()) {
                cerr << "Note: regen failed, likely due to missing addons above. "
                     << "Files are still at " << dstPath.string() << ". "
                     << "Clone the addons then run `trusscli update -p "
                     << dstPath.string() << "`.\n";
                return input.keepSettings ? 1 : 0;
            }
            return 1;
        }

        cout << "Project copied: " << dstPath.string() << "\n";
        return 0;
    };
    try {
        result.exitCode = execute();
    } catch (const exception& e) {
        cerr << "Error: " << e.what() << "\n";
    }
    result.stopped = cancel && cancel->stopRequested();
    result.success = result.exitCode == 0 && !result.stopped;
    if (!result.success && !result.stopped) {
        auto begin = errors.rfind("Error: ");
        if (begin != string::npos) begin += 7;
        else begin = 0;
        result.failureReason = errors.substr(begin, errors.find_first_of("\r\n", begin) - begin);
        if (result.failureReason.empty()) result.failureReason = "Project copy failed";
    }
    return result;
}

static void parseAddonsMake(const string& projectPath,
                            const vector<string>& availableAddons,
                            vector<int>& addonSelected) {
    addonSelected.assign(availableAddons.size(), 0);
    string addonsMakePath = projectPath + "/addons.make";
    if (!fs::exists(addonsMakePath)) return;

    // Bound (project addons.make): cap the file at the CLI's 16 MiB before scanning.
    istringstream addonsFile(readGuiUpdateFile(addonsMakePath));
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

// Selection precedes update validation, just as in the command-line flow.
static Result selectVersion(UpdateInput input, string value, bool local, bool clear,
                            const LogCallback& callback) {
    Result result;
    string spawnFailure;
    auto log = [&](const string& message, MessageKind kind) {
        if (kind == MessageKind::Warning) result.warnings.push_back(message);
        else result.logLines.push_back(message);
        if (kind == MessageKind::Diagnostic && message.find("Error: failed to spawn '") == 0) {
            spawnFailure = message;
        }
        if (callback) callback(message, kind);
    };
    ScopedDiagnostics diagnostics(log);
    try {
        if (input.projectPath.empty()) input.projectPath = detectProjectRoot();
        if (input.projectPath.empty() || !fs::is_directory(fs::path(input.projectPath) / "src")) {
            result.failureReason = "not inside a TrussC project";
            return result;
        }
        auto versionFile = fs::path(input.projectPath) / ".trussc-version";
        const bool selectingVersion = !local && !clear;
        // Acquire and check the new sources before changing either project selection.
        if (selectingVersion) {
            auto spec = trusscVersion::parse(value);
            auto root = trusscVersion::acquire(spec, true);
            if (spec.shortCommit) value.replace(value.size() - spec.ref.size(), spec.ref.size(), fs::path(root).filename().string());
        }
        if (local) trusscVersion::setLocalPath(input.projectPath, clear ? "" : value);
        else {
            if (clear) fs::remove(versionFile);
            else writeGeneratedFile(versionFile.string(), value + "\n");
            trusscVersion::setLocalPath(input.projectPath, "");
        }
        // The selected TrussC was already fetched; addons still refresh in update.
        input.fetchVersion = true;
        input.versionAcquired = selectingVersion;
        auto configureOutput = input.configureOutput;
        if (configureOutput) {
            input.configureOutput = [&](const string& project, const string& buildDir, const string& output, int code) {
                result.logLines.push_back(output);
                configureOutput(project, buildDir, output, code);
            };
        }
        auto regenerated = update(input, log);
        result.success = regenerated.success;
        result.exitCode = regenerated.exitCode;
        result.failureReason = regenerated.failureReason;
    } catch (const exception& error) {
        result.failureReason = error.what();
    }
    if (!result.success && !spawnFailure.empty() && result.failureReason.find(spawnFailure) == string::npos) {
        result.failureSummary = result.failureReason;
        result.failureReason += "\nDetail: " + spawnFailure;
    }
    return result;
}

Result use(const UseInput& input, const LogCallback& callback) {
    return selectVersion(input.update, input.spec, false, input.clear, callback);
}

Result useLocal(const UseLocalInput& input, const LogCallback& callback) {
    return selectVersion(input.update, input.path, true, input.clear, callback);
}

Result update(const UpdateInput& input, const LogCallback& callback) {
    Result result;
    auto log = [&](const string& message, MessageKind kind = MessageKind::Log) {
        if (kind == MessageKind::Warning) result.warnings.push_back(message);
        else result.logLines.push_back(message);
        if (callback) callback(message, kind);
    };
    ScopedDiagnostics diagnostics(log);
    try {
        string projectPath = input.projectPath.empty() ? detectProjectRoot() : input.projectPath;
        if (input.flags.graphics) {
            result.failureReason = validateGraphics(*input.flags.graphics);
            if (!result.failureReason.empty()) {
                result.failureReason += "\n" + describeGraphics(readPresetState(projectPath).graphics);
                return result;
            }
        }
        if (input.requirePlainProject) {
            ProjectSettings plainSettings = input.settings.value_or(ProjectSettings{});
            if (!input.settings) {
                plainSettings.tcRoot = input.tcRoot;
                scanAddons(plainSettings.tcRoot, plainSettings.addons);
                parseAddonsMake(projectPath, plainSettings.addons, plainSettings.addonSelected);
            }
            result.failureReason = validatePlainProject(projectPath, plainSettings);
            if (!result.failureReason.empty()) return result;
        }
        ProjectSettings settings;
        if (input.settings) {
            settings = *input.settings;
        } else {
            // Match CLI validation order: signature checks precede version writes.
            if (!projectPath.empty()) {
                result.failureReason = ProjectGenerator::validateProject(projectPath);
                if (!result.failureReason.empty()) return result;
            }
            if (projectPath.empty()) {
                result.failureReason = "not inside a TrussC project (no src/ directory found in CWD or any parent).\n"
                    "Use '-p <path>' or run from inside a project.";
                return result;
            }
            if (!fs::is_directory(projectPath)) {
                result.failureReason = "project path '" + projectPath + "' does not exist";
                return result;
            }
            string tcRoot = input.tcRoot.empty()
                ? trusscVersion::resolve(projectPath, input.fetchVersion && !input.versionAcquired)
                : trusscVersion::validateLocalPath(input.tcRoot);
            if (tcRoot.empty()) tcRoot = detectTcRoot(input.executablePath);
            if (tcRoot.empty()) {
                result.failureReason = "could not detect TrussC root. Use --tc-root <path> or set TRUSSC_DIR.";
                return result;
            }
            auto paths = resolveAddons(projectPath, tcRoot, input.fetchVersion, input.addonLookup, nullptr, nullptr, false, true, true);
            if (input.fetchVersion) {
                auto selected = readProjectAddons(projectPath);
                if (expandAddonPins(selected, paths)) writeAddonsMake(projectPath, selected);
            }
            addonVersions::saveResolved(projectPath, paths);
            vector<string> availableAddons;
            scanAddons(tcRoot, availableAddons);
            for (const auto& spec : readProjectAddons(projectPath)) {
                if (find(availableAddons.begin(), availableAddons.end(), spec) == availableAddons.end()) availableAddons.push_back(spec);
            }
            vector<int> selected;
            parseAddonsMake(projectPath, availableAddons, selected);
            auto setup = prepareRegeneration(projectPath, tcRoot, availableAddons, selected, input.flags);
            for (const auto& warning : setup.warnings) log(warning, MessageKind::Warning);
            if (!setup.summary.empty()) log(setup.summary);
            if (!setup.leftoverNotice.empty()) log(setup.leftoverNotice);
            settings = setup.settings;
        }
        // Selecting Web in the Hub writes metadata without acquiring an SDK.
        settings.deferMissingWebSdk = true;
        if (settings.generateWebBuild || settings.generateAndroidBuild) ensureTargetEnvironment();
        ProjectGenerator generator(settings);
        generator.setLogCallback([&](const string& message) { log(message); });
        if (input.configureOutput) {
            generator.setConfigureOutputCallback([&](const string& buildDir, const string& output, int code) {
                result.logLines.push_back(output);
                input.configureOutput(projectPath, buildDir, output, code);
            });
        }
        result.failureReason = generator.update(projectPath, input.requirePlainProject);
        for (const auto& warning : generator.getWarnings()) log(warning, MessageKind::Warning);
        if (!result.failureReason.empty()) return result;
        if (!input.settings) log("Project updated: " + projectPath);
        result.success = true;
        result.exitCode = 0;
    } catch (const exception& error) {
        result.failureReason = error.what();
    }
    return result;
}
}

namespace projectOps {
Result clean(const UpdateInput& input, bool all, const LogCallback& log, CancelHandle* cancel) {
    Result result;
    auto emit = [&](const string& message, MessageKind kind) {
        result.logLines.push_back(message);
        if (log) log(message, kind);
    };
    string projectPath = input.projectPath.empty() ? detectProjectRoot() : input.projectPath;
    if (projectPath.empty()) {
        result.failureReason = "Error: not inside a TrussC project.\n";
        emit(result.failureReason, MessageKind::ErrorOutput);
        return result;
    }
    projectPath = fs::absolute(projectPath).string();
    const bool cmake = fs::exists(fs::path(projectPath) / "CMakeLists.txt");
    const bool addons = fs::exists(fs::path(projectPath) / "addons.make");
    if (!cmake || !addons) {
        const string missing = !cmake && !addons ? "CMakeLists.txt and addons.make" : cmake ? "addons.make" : "CMakeLists.txt";
        result.failureReason = "Error: '" + projectPath + "' is not a TrussC project (missing " + missing + "). Nothing was removed.\n";
        emit(result.failureReason, MessageKind::ErrorOutput);
        return result;
    }

    emit("Cleaning project: " + projectPath + "\n", MessageKind::Output);

    // The native folder and "build", or with --all every preset's folder (the
    // same mapping the presets are written with, so iOS's xcode-ios too)
    int removed = 0;
    for (const string& dir : buildFoldersToClean(kNativePreset ? kNativePreset : "", all)) {
        if (cancel && cancel->stopRequested()) {
            result.stopped = true;
            return result;
        }
        string fullPath = projectPath + "/" + dir;
        if (fs::exists(fullPath)) {
            emit("  Removing " + dir + "/\n", MessageKind::Output);
            removeBuildDirectory(fullPath);
            removed++;
        }
    }
    // With --all, also the build scripts trusscli generated (build-web.sh
    // etc.); only those exact names, and only regular files
    int removedScripts = 0;
    for (const string& script : buildScriptsToClean(all)) {
        if (cancel && cancel->stopRequested()) {
            result.stopped = true;
            return result;
        }
        error_code ec;
        const fs::path fullPath = fs::path(projectPath) / script;
        if (fs::is_regular_file(fullPath, ec)) {
            emit("  Removing " + script + "\n", MessageKind::Output);
            fs::remove(fullPath, ec);
            removedScripts++;
        }
    }

    if (removed == 0 && removedScripts == 0) {
        result.message = "Nothing to clean.";
    } else {
        string what;
        if (removed > 0) {
            what = to_string(removed) + " build director" + (removed == 1 ? "y" : "ies");
        }
        if (removedScripts > 0) {
            if (!what.empty()) what += " and ";
            what += to_string(removedScripts) + " build script" + (removedScripts == 1 ? "" : "s");
        }
        result.message = "Cleaned " + what + ".";
    }
    emit(result.message + "\n", MessageKind::Output);
    result.success = true;
    result.exitCode = 0;
    return result;
}
}
