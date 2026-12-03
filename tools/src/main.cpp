#include "TrussC.h"
#include "tcApp.h"
#include "ProjectGenerator.h"
#include "ProjectOps.h"
#include "ProjectName.h"
#include "GeneratedFile.h"
#include "ProjectState.h"
#include "BuildSetup.h"
#include "BuildPreferences.h"
#include "VsDetector.h"
#include "BuildOutputFilter.h"
#include "ProcessCapture.h"
#include "Dist.h"
#include "TrussCVersion.h"
#include "AddonVersions.h"
#include "PromptInput.h"
#include <iostream>
#include <string>
#include <vector>
#include <fstream>
#include <iterator>
#include <sstream>
#include <set>
#include <map>
#include <optional>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <chrono>
#include <atomic>
#include <thread>
#ifndef _WIN32
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <signal.h>
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif
#else
#include <process.h>
#include <io.h>
#include <windows.h>
#endif

// Unit-level builds that do not embed source metadata stay silent.
#ifndef TRUSSCLI_SOURCE_ID
#define TRUSSCLI_SOURCE_ID ""
#endif

using namespace std;
using namespace tc;
using trusscliBuild::parallelBuildArg;
namespace fs = std::filesystem;

static void printProjectMessage(const string& message, projectOps::MessageKind kind) {
    if (kind == projectOps::MessageKind::Output) { cout << message << flush; return; }
    if (kind == projectOps::MessageKind::ErrorOutput) { cerr << message << flush; return; }
    if (kind == projectOps::MessageKind::Warning) cerr << "Warning: " << message << "\n";
    else if (kind == projectOps::MessageKind::Diagnostic) cerr << message << "\n";
    else cout << message << endl;
}

static addonVersions::Lookup registryAddonLookup();

static addonVersions::Paths resolveAddonVersions(const string& project, const string& root, bool fetch, const vector<string>* selection = nullptr);

// =============================================================================
// Helpers
// =============================================================================

#ifdef _WIN32
static fs::path runningExecutablePath() {
    // Use the module path, including when invoked via PATH or the tools/ copy.
    vector<wchar_t> buffer(32768);
    DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
                                     static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) return {};
    error_code ec;
    // Resolve the tools/trusscli.exe symlink to the binary that is locked.
    return fs::canonical(fs::path(wstring(buffer.data(), length)), ec);
}
#endif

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

    ifstream addonsFile(addonsMakePath);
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

static string autoDetectTcRoot() {
    return projectOps::detectTcRoot(getExecutablePath());
}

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

// Check `startPath` (or CWD if empty) and up to five parents above it,
// looking for a TrussC project marker (src/ directory).
// CMakeLists.txt / CMakePresets.json / addons.make
// are generated or optional, so we only rely on src/ here. Non-TrussC projects
// that happen to have src/ are guarded later by signature check in update().
static string autoDetectProjectRoot(const string& startPath) {
    return projectOps::detectProjectRoot(startPath);
}

// Read-only commands share the project selection without acquiring versions.
static string projectTcRoot(const string& projectPath, const string& explicitRoot = "") {
    if (!explicitRoot.empty()) return explicitRoot;
    string root = projectPath.empty() ? "" : trusscVersion::resolve(projectPath, false);
    return root.empty() ? autoDetectTcRoot() : root;
}

// Map IDE name string to enum. Returns true on success.
static bool parseIdeType(const string& s, IdeType& out) {
    return IdeHelper::parseIdeId(s, out);
}

// Parse a -a / --addon / --addons value: accepts a single name or a comma-list.
// Catches the common "stray space after comma" mistake (which the shell has
// already split into two argv elements by the time we see it: the previous
// arg ends with ',' and the next arg looks like a bare name).
static bool parseAddonValue(const string& value,
                            vector<string>& out,
                            string& errMsg) {
    if (value.empty()) {
        errMsg = "addon flag requires a value";
        return false;
    }
    if (value.back() == ',') {
        errMsg = "trailing comma in addon value '" + value +
                 "' — looks like a stray space after a comma. "
                 "Write 'tcxOsc,tcxIME' (no space), or use repeat form '-a tcxOsc -a tcxIME'.";
        return false;
    }
    string current;
    for (char c : value) {
        if (c == ',') {
            if (current.empty()) {
                errMsg = "empty element in addon list '" + value + "'";
                return false;
            }
            out.push_back(current);
            current.clear();
        } else {
            current += c;
        }
    }
    if (!current.empty()) out.push_back(current);
    return true;
}

// =============================================================================
// Doctor: environment checks
// =============================================================================

struct CaptureResult { int exitCode; string output; };

// Windows uses _popen/_pclose (POSIX names without underscore are not available)
#ifdef _WIN32
#define tc_popen  _popen
#define tc_pclose _pclose
// _popen() runs commands via cmd.exe on Windows. /dev/null does not exist
// in cmd.exe, so use NUL instead.
#define TC_DEV_NULL "NUL"
#define TC_WHICH "where"
#else
#define tc_popen  popen
#define tc_pclose pclose
#define TC_DEV_NULL "/dev/null"
#define TC_WHICH "which"
#endif

static CaptureResult captureCommand(const string& cmd) {
    string output;
    FILE* pipe = tc_popen(cmd.c_str(), "r");
    if (!pipe) return {-1, ""};
    char buf[256];
    while (fgets(buf, sizeof(buf), pipe)) output += buf;
    int status = tc_pclose(pipe);
#ifdef _WIN32
    return {status, output};
#else
    return {WIFEXITED(status) ? WEXITSTATUS(status) : -1, output};
#endif
}

static CaptureResult captureCommand(const vector<string>& argv) {
    auto closeFile = [](FILE* file) { fclose(file); };
    unique_ptr<FILE, decltype(closeFile)> errors(fopen(TC_DEV_NULL, "w"), closeFile);
    if (!errors) return {-1, ""};
    string output;
    const int code = runCaptured(argv, [&](const char* data, size_t size) {
        output.append(data, size);
    }, errors.get());
    return {code, std::move(output)};
}

enum class CheckStatus { OK, Warning, Error, Skipped };

struct CheckResult {
    string name;
    CheckStatus status = CheckStatus::OK;
    string detail;
    string hint;
    bool essential = false;
};

#ifdef _WIN32
static CheckResult checkWindowsHeaderDependencies(const string& projectPath) {
    CheckResult r{"Header dependencies", CheckStatus::Skipped,
                  "not checked (no Ninja build yet)", "", false};
    const fs::path dir = fs::absolute(fs::path(projectPath) /
        ProjectGenerator::buildDirForPreset("windows"));
    if (!fs::exists(dir / "build.ninja") || !fs::exists(dir / ".ninja_log")) return r;

    string ninja = readCMakeCacheValue((dir / "CMakeCache.txt").string(), "CMAKE_MAKE_PROGRAM");
    if (ninja.empty()) ninja = "ninja";
    auto [code, output] = captureCommand(vector<string>{ninja, "-C", dir.string(), "-t", "deps"});
    if (code != 0) {
        r.status = CheckStatus::Warning;
        r.detail = "unknown (could not read Ninja dependencies)";
        r.hint = "Check CMAKE_MAKE_PROGRAM in the project's CMakeCache.txt.";
    } else if (hasMainHeaderDependencies(output)) {
        r.status = CheckStatus::OK;
        r.detail = "recorded for main.cpp.obj (last build)";
    } else {
        r.status = CheckStatus::Error;
        r.detail = "none for main.cpp.obj (last build)";
        r.hint = "Run 'trusscli update' and 'trusscli build --debug' in the same console, "
                 "then run doctor again.";
    }
    return r;
}
#endif

static CheckResult checkCMake() {
    CheckResult r{"CMake", CheckStatus::OK, "", "", true};
    auto [code, out] = captureCommand("cmake --version 2>" TC_DEV_NULL);
    if (code != 0 || out.empty()) {
        r.status = CheckStatus::Error;
        r.detail = "not found";
#ifdef __APPLE__
        r.hint = "brew install cmake";
#elif defined(__linux__)
        r.hint = "sudo apt install cmake  (or: sudo dnf install cmake)";
#else
        r.hint = "https://cmake.org/download/";
#endif
        return r;
    }
    // Parse "cmake version X.Y.Z"
    size_t pos = out.find("cmake version ");
    if (pos != string::npos) {
        size_t end = out.find('\n', pos);
        r.detail = out.substr(pos + 14, end - pos - 14);
    } else {
        r.detail = "(version unknown)";
    }
    return r;
}

static CheckResult checkCompiler() {
    CheckResult r{"C++ Compiler", CheckStatus::OK, "", "", true};
#ifdef __APPLE__
    auto [code, out] = captureCommand("clang++ --version 2>/dev/null");
    if (code != 0 || out.empty()) {
        r.status = CheckStatus::Error;
        r.detail = "not found";
        r.hint = "xcode-select --install";
        return r;
    }
    size_t pos = out.find("Apple clang version ");
    if (pos != string::npos) {
        size_t end = out.find(' ', pos + 20);
        r.detail = "Apple Clang " + out.substr(pos + 20, end - pos - 20) + " (C++20)";
    } else {
        r.detail = "(detected)";
    }
#elif defined(__linux__)
    auto [code, out] = captureCommand("g++ --version 2>/dev/null");
    if (code != 0 || out.empty()) {
        auto [code2, out2] = captureCommand("clang++ --version 2>/dev/null");
        if (code2 != 0 || out2.empty()) {
            r.status = CheckStatus::Error;
            r.detail = "not found (need g++ or clang++)";
            r.hint = "sudo apt install g++  (or: sudo apt install clang)";
            return r;
        }
        r.detail = "(clang++)";
        return r;
    }
    size_t pos = out.find(')');
    if (pos != string::npos && pos + 2 < out.size()) {
        size_t end = out.find('\n', pos);
        r.detail = "g++ " + out.substr(pos + 2, end - pos - 2);
    } else {
        r.detail = "(g++)";
    }
#elif defined(_WIN32)
    // Detect MSVC via vswhere instead of running cl.exe directly,
    // because cl.exe is only in PATH inside a Developer Command Prompt.
    auto vsVersions = VsDetector::detectInstalledVersions();
    // Filter out the dummy fallback entry (no vcToolsVersion means not actually found)
    bool found = false;
    for (const auto& vs : vsVersions) {
        if (!vs.vcToolsVersion.empty()) {
            r.detail = vs.displayName + " (MSVC " + vs.vcToolsVersion + ")";
            found = true;
            break;
        }
    }
    if (!found) {
        r.status = CheckStatus::Error;
        r.detail = "not found";
        r.hint = "Install Visual Studio with C++ workload";
    }
#endif
    return r;
}

static CheckResult checkTrussCCore(const string& tcRoot) {
    CheckResult r{"TrussC core", CheckStatus::OK, "found", "", true};
    if (tcRoot.empty() ||
        !fs::exists(tcRoot + "/core/cmake/trussc_app.cmake")) {
        r.status = CheckStatus::Error;
        r.detail = "not found";
        r.hint = "Ensure you're inside a TrussC repo or set TRUSSC_DIR";
    }
    return r;
}

static CheckResult checkPlatformSDK() {
#ifdef __APPLE__
    CheckResult r{"macOS SDK", CheckStatus::OK, "", "", true};
    auto [code, out] = captureCommand("xcrun --show-sdk-version 2>/dev/null");
    if (code != 0 || out.empty()) {
        r.status = CheckStatus::Error;
        r.detail = "not found";
        r.hint = "xcode-select --install";
    } else {
        size_t end = out.find('\n');
        r.detail = out.substr(0, end);
    }
    return r;
#elif defined(__linux__)
    CheckResult r{"Linux build deps", CheckStatus::OK, "", "", true};
    auto [code, out] = captureCommand("pkg-config --exists gl egl 2>/dev/null; echo $?");
    // Simple heuristic: check for development headers
    bool hasGL = fs::exists("/usr/include/GL/gl.h") ||
                 fs::exists("/usr/include/GLES2/gl2.h");
    bool hasEGL = fs::exists("/usr/include/EGL/egl.h");
    if (!hasGL || !hasEGL) {
        r.status = CheckStatus::Error;
        r.detail = "missing OpenGL/EGL development headers";
        r.hint = "sudo apt install libgl1-mesa-dev libegl1-mesa-dev";
    } else {
        r.detail = "GL + EGL headers found";
    }
    return r;
#elif defined(_WIN32)
    CheckResult r{"Windows SDK", CheckStatus::OK, "(detected via MSVC)", "", true};
    return r;
#else
    return {"Platform SDK", CheckStatus::Skipped, "", "", false};
#endif
}

static CheckResult checkEmscripten() {
    CheckResult r{"Emscripten", CheckStatus::OK, "", ""};
    auto [code, out] = captureCommand("emcc --version 2>" TC_DEV_NULL);
    if (code != 0 || out.empty()) {
        r.status = CheckStatus::Error;
        r.detail = "not found";
        r.hint = "https://emscripten.org/docs/getting_started/downloads.html";
    } else {
        size_t pos = out.find("emcc");
        size_t end = out.find('\n', pos);
        r.detail = (pos != string::npos) ? out.substr(pos, end - pos) : "(detected)";
    }
    return r;
}

static CheckResult checkAndroidNDK() {
    CheckResult r{"Android NDK", CheckStatus::OK, "", ""};
    const char* home = std::getenv("ANDROID_HOME");
    if (!home || !fs::exists(string(home))) {
        r.status = CheckStatus::Error;
        r.detail = "ANDROID_HOME not set";
        r.hint = "Set ANDROID_HOME to your Android SDK path";
    } else if (!fs::exists(string(home) + "/ndk")) {
        r.status = CheckStatus::Error;
        r.detail = "NDK directory not found in ANDROID_HOME";
        r.hint = "Install NDK via Android Studio SDK Manager";
    } else {
        r.detail = string(home);
    }
    return r;
}

static CheckResult checkNinja() {
    CheckResult r{"Ninja", CheckStatus::OK, "", ""};
    auto [code, out] = captureCommand("ninja --version 2>" TC_DEV_NULL);
    if (code != 0 || out.empty()) {
        r.status = CheckStatus::Warning;
        r.detail = "not found (optional — cmake uses make as fallback)";
#ifdef __APPLE__
        r.hint = "brew install ninja";
#elif defined(__linux__)
        r.hint = "sudo apt install ninja-build";
#endif
    } else {
        size_t end = out.find('\n');
        r.detail = out.substr(0, end);
    }
    return r;
}

static CheckResult checkGit() {
    CheckResult r{"Git", CheckStatus::OK, "", ""};
    auto [code, out] = captureCommand("git --version 2>" TC_DEV_NULL);
    if (code != 0 || out.empty()) {
        r.status = CheckStatus::Warning;
        r.detail = "not found";
    } else {
        size_t pos = out.find("git version ");
        size_t end = out.find('\n', pos);
        r.detail = (pos != string::npos) ? out.substr(pos + 12, end - pos - 12) : "(detected)";
    }
    return r;
}

// The Visual Studio toolchain the project's "windows" preset pins (ninja,
// MSVC and Windows SDK folders; see ProjectGenerator::writeCMakePresets).
// After a VS update or a move to another VS version these paths are gone.
// One check for both `trusscli doctor` and `trusscli build` (#357).
static CheckResult checkWindowsPresetToolchain(const string& projectPath,
                                               ToolchainCheck* out = nullptr) {
    CheckResult r{"Pinned VS paths", CheckStatus::Skipped, "", "", false};
    fs::path presetsPath = fs::path(projectPath) / "CMakePresets.json";
    error_code ec;
    if (projectPath.empty() || !fs::is_regular_file(presetsPath, ec)) {
        r.detail = "no CMakePresets.json";
        return r;
    }
    ifstream file(presetsPath, ios::binary);
    stringstream ss;
    ss << file.rdbuf();
    ToolchainCheck check = checkPresetToolchain(ss.str(), [](const string& path) {
        error_code e;
        return fs::exists(fs::path(path), e);
    });
    if (out) *out = check;
    if (!check.pinned) {
        r.detail = "no pinned toolchain paths";
        return r;
    }
    if (!check.stale()) {
        r.status = CheckStatus::OK;
        r.detail = "pinned MSVC / SDK / ninja paths exist";
        return r;
    }
    r.status = CheckStatus::Error;
    r.detail = "Visual Studio changed since this project was generated: " +
               check.missing[0] + " is missing";
    if (check.missing.size() > 1) {
        r.detail += " (+" + to_string(check.missing.size() - 1) + " more)";
    }
    r.hint = "'trusscli build' refreshes CMakePresets.json by itself (or run 'trusscli update')";
    return r;
}

// -----------------------------------------------------------------------------
// Version helpers (used by --version and doctor)
// -----------------------------------------------------------------------------

struct SemverParts {
    int major = -1, minor = -1, patch = -1;
    bool ok = false;
};

static SemverParts parseSemver(const string& s) {
    SemverParts p;
    if (sscanf(s.c_str(), "v%d.%d.%d", &p.major, &p.minor, &p.patch) >= 2) {
        p.ok = true;
    }
    return p;
}

// Run `git describe` against a TrussC root. Empty string on failure.
static string queryTrussCVersion(const string& tcRoot) {
    if (tcRoot.empty()) return "";
    // Match only proper version tags (v1.2.3) to avoid stray tags
    auto [code, out] = captureCommand(
        vector<string>{"git", "-C", tcRoot, "describe", "--tags", "--always", "--dirty", "--match", "v[0-9]*"});
    if (code != 0) return "";
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
}

// Same four HEAD objects and separator as tools/CMakeLists.txt. Never inspect
// the working tree or a project's separately selected TrussC version.
static string queryTrusscliSourceId(const string& tcRoot) {
    if (tcRoot.empty() || checkGit().status != CheckStatus::OK) return "";
    // Discard git's stderr; the null device needs no writable temp location.
    auto closeFile = [](FILE* file) { fclose(file); };
    unique_ptr<FILE, decltype(closeFile)> errors(fopen(TC_DEV_NULL, "w"), closeFile);
    if (!errors) return "";
    string output;
    const int code = runCaptured({"git", "-C", tcRoot, "rev-parse",
        "HEAD:tools/src", "HEAD:tools/CMakeLists.txt", "HEAD:tools/addons.make", "HEAD:tools/icon"},
        [&](const char* data, size_t size) { output.append(data, size); }, errors.get());
    if (code != 0) return "";
    istringstream objects(output);
    string id, object;
    for (int i = 0; i < 4; ++i) {
        if (!(objects >> object)) return "";
        if (i) id += '|';
        id += object;
    }
    return id;
}

static bool hasTrusscliSourceDrift(const string& tcRoot) {
    if (string(TRUSSCLI_VERSION) == "unknown" || string(TRUSSCLI_SOURCE_ID).empty()) return false;
    const string current = queryTrusscliSourceId(tcRoot);
    return !current.empty() && current != TRUSSCLI_SOURCE_ID;
}

static CheckResult checkVersionMismatch(const string& tcRoot) {
    CheckResult r{"Version sync", CheckStatus::OK, "", "", true};
    const string built = TRUSSCLI_VERSION;
    const string current = queryTrussCVersion(tcRoot);

    const string builtId = TRUSSCLI_SOURCE_ID;
    const string currentId = queryTrusscliSourceId(autoDetectTcRoot());
    if (built == "unknown" || builtId.empty() || currentId.empty()) {
        r.status = CheckStatus::Warning;
        r.detail = "could not query trusscli source id (trusscli " + built + " vs TrussC " + current + ")";
        return r;
    }
    if (builtId == currentId) {
        r.detail = "trusscli " + built + " / TrussC " + current + " (source ids match)";
        return r;
    }

    auto a = parseSemver(built);
    auto b = parseSemver(current);

    // Major or minor drift → hard error (ABI / API may have changed)
    if (a.ok && b.ok && (a.major != b.major || a.minor != b.minor)) {
        r.status = CheckStatus::Error;
        r.detail = "trusscli " + built + " vs TrussC " + current;
        r.hint = "Run 'trusscli upgrade' to rebuild trusscli";
        return r;
    }

    // Patch / commit drift only → soft warning
    r.status = CheckStatus::Warning;
    r.detail = "trusscli " + built + " vs TrussC " + current;
    r.hint = "Run 'trusscli upgrade' to sync with the current TrussC";
    return r;
}

static void printVersion() {
    const string built = TRUSSCLI_VERSION;
    cout << "trusscli " << built
         << " (built " << TRUSSCLI_BUILD_DATE << ")\n";

    const string tcRoot = projectTcRoot(autoDetectProjectRoot(""));
    const string current = queryTrussCVersion(tcRoot);
    if (tcRoot.empty()) {
        cout << "TrussC   (not found)\n";
    } else if (current.empty()) {
        cout << "TrussC   (version unknown) at " << tcRoot << "\n";
    } else {
        cout << "TrussC   " << current << " at " << tcRoot << "\n";
    }
    if (hasTrusscliSourceDrift(autoDetectTcRoot())) {
        cout << "  note: TrussC has changed since trusscli was built — "
             << "run 'trusscli upgrade' to sync\n";
    }
}

static void printVersionHelp() {
    cout << "Usage: trusscli version\n"
         << "\n"
         << "Show version (trusscli + current TrussC).\n"
         << "\n"
         << "Options:\n"
         << "  -h, --help                 Show this help\n";
}

// Print the reminder on every command when the binary's HEAD inputs differ.
// Missing source metadata (including tarball installs) stays silent.
static void warnIfVersionDrift(const string& tcRoot) {
    if (!hasTrusscliSourceDrift(tcRoot)) return;
    const string built = TRUSSCLI_VERSION;
    const string current = queryTrussCVersion(tcRoot);

    cerr << "Note: TrussC has changed since trusscli was built "
         << "(trusscli " << built << " vs TrussC " << current << ").\n"
         << "      Run 'trusscli upgrade' to rebuild trusscli in sync.\n";
}

// =============================================================================
// Common helpers for project-based subcommands
// =============================================================================

// Resolve project path + TC_ROOT for commands that operate on an existing
// project (update / add / remove / info / build / run). Prints an error and
// returns non-zero on failure. Both out-params are populated on success.
static int resolveProjectAndTcRoot(const string& explicitPath,
                                   const string& explicitTcRoot,
                                   string& outProjectPath,
                                   string& outTcRoot, bool fetchVersion = false) {
    if (explicitPath.empty()) {
        outProjectPath = autoDetectProjectRoot("");
        if (outProjectPath.empty()) {
            cerr << "Error: not inside a TrussC project "
                 << "(no src/ directory found in CWD or any parent).\n"
                 << "Use '-p <path>' or run from inside a project.\n";
            return 1;
        }
    } else if (!fs::is_directory(explicitPath)) {
        cerr << "Error: project path '" << explicitPath << "' does not exist\n";
        return 1;
    } else {
        outProjectPath = explicitPath;
    }

    if (!explicitTcRoot.empty()) trusscVersion::setLocalPath(outProjectPath, explicitTcRoot);
    outTcRoot = trusscVersion::resolve(outProjectPath, fetchVersion);
    if (outTcRoot.empty()) outTcRoot = autoDetectTcRoot();
    if (outTcRoot.empty()) {
        cerr << "Error: could not detect TrussC root. "
             << "Use --tc-root <path> or set TRUSSC_DIR.\n";
        return 1;
    }
    return 0;
}

// Write an addons.make file containing the selected addon names. Called from
// add / remove after modifying the selection set.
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

// Forward declarations for functions defined later
static string findCMake();
static int parseJobsFlag(const vector<string>& args, size_t& i, int& jobs);
static vector<string> readProjectAddons(const string& projectPath);

// Generator progress stays available to the GUI; the CLI hides routine steps.
static void printGenerationMessage(const string& msg, projectOps::MessageKind kind) {
    if (kind == projectOps::MessageKind::Log) {
        for (const string& prefix : {"Creating project:", "Copying template files", "Writing ",
                "Generating ", "Regenerating ", "Updating ", "Checking: ", "Cleaning ",
                "Removed ", "Not found: ", "Running CMake configure", "Running: ",
                "CMake configure complete", "Project updated:"}) {
            if (msg.rfind(prefix, 0) == 0) return;
        }
        if (msg == "Done!" || msg == "Update complete!") return;
    }
    printProjectMessage(msg, kind);
}

// Shared by new/update and other CLI regeneration commands. GUI output is unchanged.
static projectOps::ConfigureOutputCallback projectConfigureOutput(
        bool verbose = false, vector<string>* results = nullptr) {
    return [verbose, results](const string& projectPath, const string& buildDir,
                              const string& output, int result) {
        const string logDisplay = buildDir + "/build.log";
        const fs::path logPath = fs::path(projectPath) / logDisplay;
        fs::create_directories(logPath.parent_path());
        ofstream logFile(logPath, ios::binary | ios::trunc);
        BuildOutputFilter::Options options;
        options.phase = BuildOutputFilter::Phase::Configure;
        options.verbose = verbose;
        options.logDisplayPath = logFile.is_open() ? logDisplay : "";
        BuildOutputFilter filter(cout, logFile.is_open() ? &logFile : nullptr, options);
        filter.write(output.data(), output.size());
        filter.end(result != 0 ? 1 : 0, -1);
        if (verbose && result != 0) {
            cout << "Failed: configure stopped.";
            if (logFile.is_open()) cout << " Full log: " << logDisplay;
            cout << "\n";
        }
        if (result == 0 && results) {
            string preset = buildDir == "xcode-ios" ? "ios" : buildDir;
            if (preset.rfind("build-", 0) == 0) preset.erase(0, 6);
            const string summary = buildDir == "xcode" ? "Generated Xcode project."
                : buildDir == "vs" ? "Generated Visual Studio project."
                : "Configured (" + preset + ").";
            results->push_back(summary + (logFile.is_open() ? " Full log: " + logDisplay : ""));
        }
    };
}

static string nextProjectCommand(const string& path) {
    if (fs::equivalent(fs::absolute(path), fs::current_path())) return "trusscli run";
    string quoted = path;
    if (path.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_./+-") != string::npos) {
#ifdef _WIN32
        quoted = quoteWindowsArgument(path);
#else
        quoted = "'";
        for (char ch : path) quoted += ch == '\'' ? "'\\''" : string(1, ch);
        quoted += "'";
#endif
    }
    return "cd " + quoted + " && trusscli run";
}

// =============================================================================
// Subcommand: new
// =============================================================================

static void printNewHelp() {
    cout << "Usage: trusscli new <path> [options]\n"
         << "\n"
         << "Create a new TrussC project at <path>. The project name is the last\n"
         << "path component (e.g. `trusscli new ./apps/myApp` creates ./apps/myApp\n"
         << "with name 'myApp').\n"
         << "Project/binary names replace bytes outside ASCII letters, digits, _ . + -\n"
         << "with _; reserved names get app_. The folder keeps its name.\n"
         << "\n"
         << "Options:\n"
         << "      --verbose              Show the full CMake configure output\n"
         << "      --web                  Enable Web (WebAssembly) build\n"
         << "      --android              Enable Android build\n"
         << "      --ios                  Enable iOS build\n"
         << "      --ide <type>           IDE: vscode, cursor, xcode, vs, cmake (default: vscode)\n"
         << "  -a, --addon <name>         Add an addon. Repeatable, comma-list also OK\n"
         << "      --addons <list>        Same as -a, alternative spelling\n"
         << "      --tc-root <path>       Path to TrussC root directory (auto-detected by default)\n"
         << "  -h, --help                 Show this help\n";
}

static int cmdNew(const vector<string>& args) {
    bool verbose = false;
    string positional;
    bool web = false, android = false, ios = false;
    string ideStr = "vscode";
    string tcRoot;
    vector<string> requestedAddons;

    auto needValue = [&](size_t& i, const string& opt, string& out) -> bool {
        if (i + 1 >= args.size()) {
            cerr << "Error: " << opt << " requires a value\n";
            return false;
        }
        out = args[++i];
        return true;
    };

    for (size_t i = 0; i < args.size(); ++i) {
        const string& a = args[i];
        if (a == "-h" || a == "--help") { printNewHelp(); return 0; }
        else if (a == "--verbose") verbose = true;
        else if (a == "--web") web = true;
        else if (a == "--android") android = true;
        else if (a == "--ios") ios = true;
        else if (a == "--ide") {
            if (!needValue(i, a, ideStr)) return 1;
        }
        else if (a == "-a" || a == "--addon" || a == "--addons") {
            string val;
            if (!needValue(i, a, val)) return 1;
            string err;
            if (!parseAddonValue(val, requestedAddons, err)) {
                cerr << "Error: " << err << "\n";
                return 1;
            }
        }
        else if (a == "--tc-root") {
            if (!needValue(i, a, tcRoot)) return 1;
        }
        else if (!a.empty() && a[0] == '-') {
            cerr << "Error: unknown option '" << a << "'\n";
            cerr << "Run 'trusscli new --help' for usage.\n";
            return 1;
        }
        else {
            if (!positional.empty()) {
                cerr << "Error: 'new' takes a single path argument "
                     << "(got '" << positional << "' and '" << a << "')\n";
                return 1;
            }
            positional = a;
        }
    }

    if (positional.empty()) {
        cerr << "Error: 'new' requires a project path\n";
        cerr << "Usage: trusscli new <path> [options]\n";
        return 1;
    }

    bool localOverride = !tcRoot.empty();
    if (tcRoot.empty()) tcRoot = autoDetectTcRoot();
    if (tcRoot.empty()) {
        cerr << "Error: could not detect TrussC root. "
             << "Use --tc-root <path> or set TRUSSC_DIR.\n";
        return 1;
    }

    // Derive name + parent dir from the positional path
    fs::path projPath = fs::absolute(positional).lexically_normal();
    if (projPath.filename().empty()) projPath = projPath.parent_path();
    string projectName = projPath.filename().string();
    string projectDir = projPath.parent_path().string();
    if (projectName.empty()) {
        cerr << "Error: could not derive project name from path '" << positional << "'\n";
        return 1;
    }
    if (fs::exists(projPath) &&
        !(fs::equivalent(projPath, fs::current_path()) && fs::is_empty(projPath))) {
        cerr << "Error: '" << projPath.string() << "' already exists\n";
        return 1;
    }

    // Scan available addons and resolve the requested ones
    vector<string> availableAddons;
    scanAddons(tcRoot, availableAddons);
    vector<int> addonSelected(availableAddons.size(), 0);
    for (const string& want : requestedAddons) {
        bool found = false;
        for (size_t i = 0; i < availableAddons.size(); ++i) {
            if (availableAddons[i] == want) {
                addonSelected[i] = 1;
                found = true;
                break;
            }
        }
        if (!found) {
            cerr << "Error: addon '" << want << "' not found in " << tcRoot << "/addons/\n";
            cerr << "Available addons:\n";
            for (const string& aa : availableAddons) cerr << "  " << aa << "\n";
            return 1;
        }
    }

    ProjectSettings settings;
    settings.tcRoot = tcRoot;
    settings.projectName = projectName;
    settings.projectDir = projectDir;
    settings.addons = availableAddons;
    settings.addonSelected = addonSelected;
    settings.generateWebBuild = web;
    settings.generateAndroidBuild = android;
    settings.generateIosBuild = ios;
    settings.detectBuildEnvironment();

    if (!parseIdeType(ideStr, settings.ideType)) {
        cerr << "Error: unknown IDE type '" << ideStr
             << "'. Valid: vscode, cursor, xcode, vs, cmake\n";
        return 1;
    }

    settings.templatePath = tcRoot + "/examples/templates/emptyExample";
    if (!fs::exists(settings.templatePath)) {
        cerr << "Error: template not found at " << settings.templatePath << "\n";
        return 1;
    }

    ProjectGenerator gen(settings);
    vector<string> configured;
    gen.setLogCallback([&](const string& msg) {
        if (msg.rfind("Visual Studio not found.", 0) == 0) configured.push_back(msg);
        else printGenerationMessage(msg, projectOps::MessageKind::Log);
    });
    auto configureOutput = projectConfigureOutput(verbose, &configured);
    gen.setConfigureOutputCallback([&](const string& buildDir, const string& output, int code) {
        configureOutput(projPath.string(), buildDir, output, code);
    });
    string err = gen.generate();
    if (!err.empty()) {
        cerr << "Error: " << err << "\n";
        return 1;
    }
    if (localOverride) trusscVersion::setLocalPath(projPath, tcRoot);
    cout << "Created " << projectName << " (" << projPath.string() << ")\n";
    for (const auto& line : configured) cout << line << "\n";
    if (configured.empty()) cout << "Build files generated (" << ideStr << ").\n";
    cout << "Next: " << nextProjectCommand(positional) << "\n";
    return 0;
}

// =============================================================================
// Subcommand: cp (duplicate an existing project)
// =============================================================================

static void printCpHelp() {
    cout << "Usage: trusscli cp <src> <dst> [options]\n"
         << "\n"
         << "Copy an existing TrussC project to a new location. If <src> is a\n"
         << "git work tree, only git-tracked and non-ignored files are copied\n"
         << "(so .gitignore controls what counts as generated). Otherwise a\n"
         << "built-in skip list for known build/IDE artifacts is used.\n"
         << "Generated build / IDE files are re-created at the destination.\n"
         << "\n"
         << "Options:\n"
         << "  -n, --dry-run              Show what would be copied, don't modify anything\n"
         << "      --no-git               Force the built-in skip list even if <src> is a git repo\n"
         << "      --web                  Enable Web (WebAssembly) build\n"
         << "      --android              Enable Android build\n"
         << "      --ios                  Enable iOS build\n"
         << "      --ide <type>           IDE: vscode, cursor, xcode, vs, cmake (default: vscode)\n"
         << "      --tc-root <path>       Path to TrussC root directory (auto-detected by default)\n"
         << "  -h, --help                 Show this help\n"
         << "\n"
         << "Examples:\n"
         << "  trusscli cp myApp myApp2               Duplicate ./myApp to ./myApp2\n"
         << "  trusscli cp . ../myApp2                Copy current project to sibling dir\n"
         << "  trusscli cp -n ../ref/myApp ./fork     Preview without copying\n";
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
    auto [code, out] = captureCommand(vector<string>{"git", "-C", path.string(),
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
    auto [code, out] = captureCommand(vector<string>{"git", "-C", srcRoot.string(),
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

static int cmdCp(const vector<string>& args) {
    string srcArg, dstArg;
    bool web = false, android = false, ios = false;
    bool dryRun = false, noGit = false;
    string ideStr = "vscode";
    string tcRoot;

    auto needValue = [&](size_t& i, const string& opt, string& out) -> bool {
        if (i + 1 >= args.size()) {
            cerr << "Error: " << opt << " requires a value\n";
            return false;
        }
        out = args[++i];
        return true;
    };

    for (size_t i = 0; i < args.size(); ++i) {
        const string& a = args[i];
        if (a == "-h" || a == "--help") { printCpHelp(); return 0; }
        else if (a == "-n" || a == "--dry-run") dryRun = true;
        else if (a == "--no-git") noGit = true;
        else if (a == "--web") web = true;
        else if (a == "--android") android = true;
        else if (a == "--ios") ios = true;
        else if (a == "--ide") {
            if (!needValue(i, a, ideStr)) return 1;
        }
        else if (a == "--tc-root") {
            if (!needValue(i, a, tcRoot)) return 1;
        }
        else if (!a.empty() && a[0] == '-') {
            cerr << "Error: unknown option '" << a << "'\n";
            cerr << "Run 'trusscli cp --help' for usage.\n";
            return 1;
        }
        else {
            if (srcArg.empty()) srcArg = a;
            else if (dstArg.empty()) dstArg = a;
            else {
                cerr << "Error: 'cp' takes exactly two path arguments "
                     << "(got extra: '" << a << "')\n";
                return 1;
            }
        }
    }

    if (srcArg.empty() || dstArg.empty()) {
        cerr << "Error: 'cp' requires <src> and <dst>\n";
        cerr << "Usage: trusscli cp <src> <dst> [options]\n";
        return 1;
    }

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

    bool localOverride = !tcRoot.empty();
    if (tcRoot.empty()) tcRoot = projectTcRoot(srcPath.string());
    if (tcRoot.empty()) {
        cerr << "Error: could not detect TrussC root. "
             << "Use --tc-root <path> or set TRUSSC_DIR.\n";
        return 1;
    }

    // Inherit addon list from source
    vector<string> requestedAddons = readProjectAddons(srcPath.string());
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
            cout << "\n(dry run) Warning: these addons are referenced by the source "
                 << "but not present under " << tcRoot << "/addons/:\n";
            for (const string& m : missingAddons) cout << "  " << m << "\n";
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
    settings.generateAndroidBuild = android;
    settings.generateIosBuild = ios;
    settings.detectBuildEnvironment();

    if (!parseIdeType(ideStr, settings.ideType)) {
        cerr << "Error: unknown IDE type '" << ideStr
             << "'. Valid: vscode, cursor, xcode, vs, cmake\n";
        return 1;
    }

    if (!missingAddons.empty()) {
        cerr << "Warning: these addons are referenced by the source but not "
             << "present under " << tcRoot << "/addons/:\n";
        for (const string& m : missingAddons) cerr << "  " << m << "\n";
        cerr << "They were preserved in addons.make. CMake configure will fail "
             << "until you clone them (e.g. `trusscli addon clone <name>`).\n";
    }

    cout << "Regenerating build files for new location...\n";
    ProjectGenerator gen(settings);
    gen.setLogCallback([](const string& msg) { cout << msg << endl; });
    string err = gen.update(dstPath.string());
    if (!err.empty()) {
        if (!missingAddons.empty()) {
            cerr << "Note: regen failed, likely due to missing addons above. "
                 << "Files are still at " << dstPath.string() << ". "
                 << "Clone the addons then run `trusscli update -p "
                 << dstPath.string() << "`.\n";
            return 0;
        }
        cerr << "Error: " << err << "\n";
        return 1;
    }

    if (localOverride) trusscVersion::setLocalPath(dstPath, tcRoot);
    cout << "Project copied: " << dstPath.string() << "\n";
    return 0;
}

// =============================================================================
// Subcommand: update (regenerate project build files)
// =============================================================================

static void printUpdateHelp() {
    cout << "Usage: trusscli update [options]\n"
         << "\n"
         << "Regenerate build files (CMakeLists.txt, CMakePresets.json, IDE files)\n"
         << "for the TrussC project in the current directory. The addon list is\n"
         << "read from the existing addons.make.\n"
         << "Project/binary names replace bytes outside ASCII letters, digits, _ . + -\n"
         << "with _; reserved names get app_. The folder keeps its name.\n"
         << "\n"
         << "The IDE, graphics backend, Web / Android / iOS targets and web backend are kept\n"
         << "from the project's CMakePresets.json. Flags change them: --ide switches\n"
         << "the IDE, --web adds a target, --no-web drops it. Without a\n"
         << "CMakePresets.json (e.g. a fresh clone) the defaults apply: vscode,\n"
         << "native only.\n"
         << "A kept target is configured again. Its saved toolchain path is reused\n"
         << "when this shell has no emsdk / NDK set up; if its configure still\n"
         << "fails, that is a warning (fix the toolchain, or drop the target with\n"
         << "--no-web / --no-android / --no-ios). A target passed as a flag must\n"
         << "configure, or update fails.\n"
         << "A dropped target's build folder and build script stay in place;\n"
         << "'trusscli clean --all' removes them.\n"
         << "\n"
         << "Options:\n"
         << "  -p, --path <path>          Operate on a specific project path\n"
         << "      --web                  Enable Web build\n"
         << "      --android              Enable Android build\n"
         << "      --ios                  Enable iOS build\n"
         << "      --no-web               Disable Web build\n"
         << "      --no-android           Disable Android build\n"
         << "      --no-ios               Disable iOS build\n"
         << "      --ide <type>           IDE: vscode, cursor, xcode, vs, cmake\n"
         << "      --graphics [name]      Graphics backend: default, d3d11, opengl, gles, metal, vulkan (choices depend on the platform; run `trusscli update --graphics` to list them)\n"
         << "                             Without a name, list choices; omitted keeps the setting\n"
         << "      --tc-root <path>       Save a local TrussC path (like use-local)\n"
         << "      --verbose              Show the full CMake configure output\n"
         << "  -h, --help                 Show this help\n"
         << "\n"
         << "Graphics backend examples:\n"
         << "  trusscli update --graphics          List choices without changing files\n"
         << "  trusscli update --graphics vulkan   Select experimental Vulkan\n"
         << "  trusscli update --graphics default  Follow the platform default\n"
         << "\n"
         << "The CMake configure output is shortened on screen (its \"-- ...\" lines are\n"
         << "hidden; errors still show) and saved to <build folder>/build.log.\n";
}

static int cmdUpdate(const vector<string>& args, bool fetchVersion = true, bool versionAcquired = false) {
    string projectPath;
    GenerationFlags flags;
    string tcRoot;
    bool listGraphics = false;
    bool verbose = false;   // full configure output on screen

    auto needValue = [&](size_t& i, const string& opt, string& out) -> bool {
        if (i + 1 >= args.size()) {
            cerr << "Error: " << opt << " requires a value\n";
            return false;
        }
        out = args[++i];
        return true;
    };

    for (size_t i = 0; i < args.size(); ++i) {
        const string& a = args[i];
        if (a == "-h" || a == "--help") { printUpdateHelp(); return 0; }
        else if (a == "--verbose") verbose = true;
        else if (a == "-p" || a == "--path") {
            if (!needValue(i, a, projectPath)) return 1;
        }
        else if (a == "--graphics") {
            if (i + 1 < args.size() && args[i + 1].rfind("-", 0) != 0) flags.graphics = args[++i];
            else listGraphics = true;
        }
        else if (a == "--ide") {
            string ideStr;
            if (!needValue(i, a, ideStr)) return 1;
            IdeType ide;
            if (!parseIdeType(ideStr, ide)) {
                cerr << "Error: unknown IDE type '" << ideStr
                     << "'. Valid: vscode, cursor, xcode, vs, cmake\n";
                return 1;
            }
            flags.ide = ide;
        }
        else if (a == "--tc-root") {
            if (!needValue(i, a, tcRoot)) return 1;
        }
        else if (string err; parseTargetFlag(a, flags, err)) {
            if (!err.empty()) {
                cerr << "Error: " << err << "\n";
                return 1;
            }
        }
        else {
            cerr << "Error: unknown argument '" << a << "'\n"
                 << "Run 'trusscli update --help' for usage.\n";
            return 1;
        }
    }

    if (listGraphics) {
        const string path = projectPath.empty() ? projectOps::detectProjectRoot() : projectPath;
        cout << describeGraphics(readPresetState(path).graphics) << "\n";
        return 0;
    }

    projectOps::UpdateInput input;
    input.projectPath = projectPath;
    input.tcRoot = tcRoot;
    input.executablePath = getExecutablePath();
    input.flags = flags;
    input.fetchVersion = fetchVersion;
    input.versionAcquired = versionAcquired;
    input.addonLookup = registryAddonLookup();
    vector<string> configured;
    input.configureOutput = projectConfigureOutput(verbose, &configured);
    auto result = projectOps::update(input, [&](const string& msg, projectOps::MessageKind kind) {
        if (msg.rfind("Project settings:", 0) == 0 &&
            !flags.web && !flags.android && !flags.ios && !flags.ide && !flags.graphics) return;
        if (msg.rfind("Visual Studio not found.", 0) == 0) configured.push_back(msg);
        else printGenerationMessage(msg, kind);
    });
    if (result.success) {
        const auto path = fs::weakly_canonical(projectPath.empty()
            ? projectOps::detectProjectRoot() : projectPath);
        cout << "Updated " << path.filename().string() << ".";
        for (const auto& line : configured) cout << " " << line;
        if (configured.empty()) cout << " Build files generated.";
        cout << "\n";
    }
    if (!result.success) cerr << "Error: " << result.failureReason << "\n";
    return result.success ? 0 : 1;
}

// =============================================================================
static int cmdUse(const vector<string>& args, bool local) {
    string value, projectPath;
    for (size_t i = 0; i < args.size(); ++i) {
        const auto& arg = args[i];
        if (arg == "--help" || arg == "-h") {
            cout << "Usage: trusscli " << (local ? "use-local <path>" : "use [owner/repo@]ref")
                 << " [-p <project>]\n"
                 << "       trusscli " << (local ? "use-local" : "use") << " --clear [-p <project>]\n"
                 << "Save the selection, then run update. "
                 << (local ? "--clear removes only the local path.\n" : "--clear removes both selections.\n");
            return 0;
        }
        if ((arg == "-p" || arg == "--path") && i + 1 < args.size()) projectPath = args[++i];
        else if (value.empty() && (arg == "--clear" || arg.empty() || arg[0] != '-')) value = arg;
        else { cerr << "Error: expected one selection or --clear\n"; return 1; }
    }
    if (value.empty()) { cerr << "Error: a selection or --clear is required\n"; return 1; }
    projectOps::UpdateInput update;
    update.projectPath = projectPath;
    update.executablePath = getExecutablePath();
    update.addonLookup = registryAddonLookup();
    update.configureOutput = projectConfigureOutput();
    projectOps::Result result;
    if (local) result = projectOps::useLocal({update, value, value == "--clear"}, printProjectMessage);
    else result = projectOps::use({update, value, value == "--clear"}, printProjectMessage);
    if (!result.success) {
        cerr << "Error: " << (result.failureSummary.empty() ? result.failureReason : result.failureSummary) << "\n";
    }
    return result.success ? 0 : 1;
}

// =============================================================================
// Subcommand: upgrade (update TrussC itself)
// =============================================================================

static void printUpgradeHelp() {
    cout << "Usage: trusscli upgrade [options]\n"
         << "\n"
         << "Upgrade TrussC to the latest version by pulling the latest code from\n"
         << "the git repository and rebuilding trusscli. The /usr/local/bin symlink\n"
         << "(if present) automatically points to the new binary.\n"
         << "\n"
         << "On Windows, tools/build_win.bat sets up Visual Studio and rebuilds\n"
         << "trusscli. The previous executable is removed on the next start.\n"
         << "\n"
         << "Options:\n"
         << "      --tc-root <path>       Path to TrussC root directory\n"
         << "  -j, --jobs <N>             Run at most N compile jobs in the rebuild\n"
         << "  -h, --help                 Show this help\n";
}

static int cmdUpgrade(const vector<string>& args) {
    string tcRoot;
    int jobs = 0;           // 0 = not given

    for (size_t i = 0; i < args.size(); ++i) {
        const int jobsFlag = parseJobsFlag(args, i, jobs);
        if (jobsFlag < 0) return 1;
        if (jobsFlag > 0) continue;
        const string& a = args[i];
        if (a == "-h" || a == "--help") { printUpgradeHelp(); return 0; }
        else if (a == "--tc-root") {
            if (i + 1 >= args.size()) {
                cerr << "Error: --tc-root requires a value\n";
                return 1;
            }
            tcRoot = args[++i];
        }
        else {
            cerr << "Error: unknown option '" << a << "'\n"
                 << "Run 'trusscli upgrade --help' for usage.\n";
            return 1;
        }
    }

    if (tcRoot.empty()) tcRoot = autoDetectTcRoot();
    if (tcRoot.empty()) {
        cerr << "Error: could not detect TrussC root. Use --tc-root <path>.\n";
        return 1;
    }

    // Step 1: git pull
    cout << "Upgrading TrussC (" << tcRoot << ") ...\n";
    int rc = runInherited({"git", "-C", tcRoot, "pull"});
    if (rc != 0) {
        cerr << "Error: git pull failed (exit code " << rc << ").\n";
        return 1;
    }

    // Step 2: rebuild trusscli
#ifdef _WIN32
    const auto manualInstructions = [&] {
        cerr << "Please rebuild trusscli manually:\n"
             << "  cd " << tcRoot << "\\tools\n"
             << "  build_win.bat\n";
    };
    const fs::path toolsDir = fs::absolute(fs::path(tcRoot) / "tools");
    const fs::path previousDir = fs::current_path();
    const fs::path exePath = runningExecutablePath();
    fs::path oldPath = exePath;
    oldPath += ".old";
    error_code ec;
    if (!exePath.empty()) fs::rename(exePath, oldPath, ec);
    if (exePath.empty() || ec) {
        cerr << "Error: could not rename the running trusscli executable.\n";
        manualInstructions();
        return 1;
    }

    cout << "\nRebuilding trusscli ...\n";
    fs::current_path(toolsDir.parent_path(), ec);
    rc = -1;
    if (!ec) {
        // The batch script handles VS setup. Avoid launching a second GUI.
        _putenv_s("TC_NO_LAUNCH", "1");
        rc = runInherited({"tools\\build_win.bat"});
        fs::current_path(previousDir, ec);
    }
    if (rc == 0) {
        // build_win.bat updates tools/bin and its tools/ link or copy. Also
        // refresh the running location if it was a copy elsewhere.
        const fs::path rebuilt = toolsDir / "bin" / "trusscli.exe";
        if (!fs::equivalent(rebuilt, exePath, ec)) {
            fs::copy_file(rebuilt, exePath, fs::copy_options::overwrite_existing, ec);
            if (ec) rc = -1;
        }
    }
    if (rc != 0) {
        // A failed build may already have produced a replacement executable.
        fs::remove(exePath, ec);
        ec.clear();
        fs::rename(oldPath, exePath, ec);
        cerr << "Error: trusscli rebuild failed (exit code " << rc << ").\n";
        if (ec) cerr << "Could not restore trusscli; previous executable: "
                     << oldPath << " (" << ec.message() << ").\n";
        manualInstructions();
        return 1;
    }
    cout << "\ntrusscli upgraded successfully.\n"
         << "The new version will be used on the next invocation.\n";
    return 0;
#else
    cout << "\nRebuilding trusscli ...\n";
    string cmake = findCMake();
    string toolsDir = tcRoot + "/tools";
    string buildDir = toolsDir + "/build";

    fs::create_directories(buildDir);

    rc = runInherited({cmake, "-S", toolsDir, "-B", buildDir});
    if (rc != 0) {
        cerr << "Error: cmake configure failed.\n";
        return 1;
    }

    string parallelArg = parallelBuildArg(jobs);
    rc = runInherited({cmake, "--build", buildDir, parallelArg});
    if (rc != 0) {
        cerr << "Error: build failed.\n";
        return 1;
    }

    cout << "\ntrusscli upgraded successfully.\n"
         << "The new version will be used on the next invocation.\n";
    return 0;
#endif
}

// =============================================================================
// Subcommand: add
// =============================================================================

static void printAddHelp() {
    cout << "Usage: trusscli addon add <addon> [<addon>...]\n"
         << "\n"
         << "Add one or more addons to the TrussC project in the current directory.\n"
         << "The project is detected by walking up from CWD. The addons.make file\n"
         << "is updated and the build files are regenerated.\n"
         << "External addons accept [owner/]name[@ref] and are fetched into the cache.\n"
         << "Without @ref, update refreshes the remote default branch.\n"
         << "Bundled addons follow TrussC and cannot use @ref.\n"
         << "The IDE and the Web / Android / iOS targets are kept from the\n"
         << "project's CMakePresets.json (change them with 'trusscli update').\n"
         << "A kept target that fails to configure is reported as a warning.\n"
         << "\n"
         << "Options:\n"
         << "  -p, --path <path>          Operate on a specific project path\n"
         << "      --tc-root <path>       Save a local TrussC path (like use-local)\n"
         << "  -h, --help                 Show this help\n"
         << "\n"
         << "Examples:\n"
         << "  trusscli addon add tcxOsc                      Add a single addon\n"
         << "  trusscli addon add tcxOsc tcxImGui tcxBox2d    Add multiple addons at once\n";
}

// Collect the transitive dependency names of a locally-installed addon by
// reading its addon.json `dependencies` field (entries may be plain strings or
// objects with a "name" key). Only names are gathered here — the caller checks
// availability and selects them. `seen` guards against cycles and duplicates;
// pre-seed it with the already-requested addons so they are not re-listed.
static void collectAddonDependencies(const string& root, const string& name, set<string>& seen, vector<string>& out) {
    projectOps::collectAddonDependencies(root, name, seen, out);
}

static int cmdAdd(const vector<string>& args) {
    vector<string> requestedAddons;
    string explicitPath;
    string tcRoot;

    auto needValue = [&](size_t& i, const string& opt, string& out) -> bool {
        if (i + 1 >= args.size()) {
            cerr << "Error: " << opt << " requires a value\n";
            return false;
        }
        out = args[++i];
        return true;
    };

    for (size_t i = 0; i < args.size(); ++i) {
        const string& a = args[i];
        if (a == "-h" || a == "--help") { printAddHelp(); return 0; }
        else if (a == "-p" || a == "--path") {
            if (!needValue(i, a, explicitPath)) return 1;
        }
        else if (a == "--tc-root") {
            if (!needValue(i, a, tcRoot)) return 1;
        }
        else if (!a.empty() && a[0] == '-') {
            cerr << "Error: unknown option '" << a << "'\n"
                 << "Run 'trusscli addon add --help' for usage.\n";
            return 1;
        }
        else {
            requestedAddons.push_back(a);
        }
    }

    if (requestedAddons.empty()) {
        cerr << "Error: 'addon add' requires at least one addon name\n"
             << "Usage: trusscli addon add <addon> [<addon>...]\n";
        return 1;
    }

    string projectPath, resolvedTcRoot;
    if (int rc = resolveProjectAndTcRoot(explicitPath, tcRoot, projectPath, resolvedTcRoot)) {
        return rc;
    }

    // Keep project pins separate from dependency selections: the project wins
    // when a dependency asks for another ref.
    auto selected = readProjectAddons(projectPath);
    for (const auto& want : requestedAddons) {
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
    for (const auto& want : requestedAddons) {
        auto spec = addonVersions::parse(want);
        if (spec.owner.empty() && spec.ref.empty()) collectAddonDependencies(resolvedTcRoot, spec.name, seen, dependencies);
    }
    selected.insert(selected.end(), dependencies.begin(), dependencies.end());
    auto paths = resolveAddonVersions(projectPath, resolvedTcRoot, true, &selected);
    expandAddonPins(selected, paths);
    addonVersions::saveResolved(projectPath, paths);
    writeAddonsMake(projectPath, selected);
    return cmdUpdate({"-p", projectPath}, false);
}

// =============================================================================
// Subcommand: remove
// =============================================================================

static void printRemoveHelp() {
    cout << "Usage: trusscli addon remove <addon> [<addon>...]\n"
         << "\n"
         << "Remove one or more addons from the TrussC project in the current\n"
         << "directory. The project is detected by walking up from CWD. The\n"
         << "addons.make file is updated and the build files are regenerated.\n"
         << "The IDE and the Web / Android / iOS targets are kept from the\n"
         << "project's CMakePresets.json (change them with 'trusscli update').\n"
         << "A kept target that fails to configure is reported as a warning.\n"
         << "\n"
         << "Options:\n"
         << "  -p, --path <path>          Operate on a specific project path\n"
         << "      --tc-root <path>       Save a local TrussC path (like use-local)\n"
         << "  -h, --help                 Show this help\n"
         << "\n"
         << "Examples:\n"
         << "  trusscli addon remove tcxOsc              Remove a single addon\n"
         << "  trusscli addon remove tcxOsc tcxImGui     Remove multiple addons at once\n";
}

static int cmdRemove(const vector<string>& args) {
    vector<string> requestedAddons;
    string explicitPath;
    string tcRoot;

    auto needValue = [&](size_t& i, const string& opt, string& out) -> bool {
        if (i + 1 >= args.size()) {
            cerr << "Error: " << opt << " requires a value\n";
            return false;
        }
        out = args[++i];
        return true;
    };

    for (size_t i = 0; i < args.size(); ++i) {
        const string& a = args[i];
        if (a == "-h" || a == "--help") { printRemoveHelp(); return 0; }
        else if (a == "-p" || a == "--path") {
            if (!needValue(i, a, explicitPath)) return 1;
        }
        else if (a == "--tc-root") {
            if (!needValue(i, a, tcRoot)) return 1;
        }
        else if (!a.empty() && a[0] == '-') {
            cerr << "Error: unknown option '" << a << "'\n"
                 << "Run 'trusscli addon remove --help' for usage.\n";
            return 1;
        }
        else {
            requestedAddons.push_back(a);
        }
    }

    if (requestedAddons.empty()) {
        cerr << "Error: 'addon remove' requires at least one addon name\n"
             << "Usage: trusscli addon remove <addon> [<addon>...]\n";
        return 1;
    }

    string projectPath, resolvedTcRoot;
    if (int rc = resolveProjectAndTcRoot(explicitPath, tcRoot, projectPath, resolvedTcRoot)) {
        return rc;
    }

    vector<string> availableAddons;
    scanAddons(resolvedTcRoot, availableAddons);
    for (const auto& line : readProjectAddons(projectPath)) {
        if (find(availableAddons.begin(), availableAddons.end(), line) == availableAddons.end()) availableAddons.push_back(line);
    }

    // Read current selection
    vector<int> addonSelected;
    parseAddonsMake(projectPath, availableAddons, addonSelected);

    vector<string> removedNow;
    for (const string& want : requestedAddons) {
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

    return cmdUpdate({"-p", projectPath}, false);
}

// =============================================================================
// Addon registry
// =============================================================================

static const char* kRegistryURL =
    "https://raw.githubusercontent.com/TrussC-org/trussc-addons/gh-pages/registry.json";

// A single dependency entry from an addon.json. The ref is one of tag/branch/commit
// (mutually exclusive; commit wins if more than one is set, with a warning).
struct AddonDep {
    string name;
    string url;     // optional: lets a dep point at a non-registry repo
    string ref;     // tag, branch, or commit hash
    string refKind; // "tag" | "branch" | "commit" | "" (default branch)
};

struct AddonInfo {
    string name;
    string owner;          // empty for bundled
    string url;            // git clone URL (bundled = informational link, not cloneable)
    bool bundled = false;
    string version;
    string description;
    string author;
    string license;
    vector<string> platforms;
    string demoUrl;
    vector<AddonDep> dependencies;
    int stars = 0;         // GitHub stargazers (0 for bundled / unknown)
};

// True when stdout is an interactive terminal (not a pipe / redirect).
static bool stdoutIsTty() {
#ifdef _WIN32
    return _isatty(_fileno(stdout)) != 0;
#else
    return isatty(STDOUT_FILENO) != 0;
#endif
}

// Whether the console can safely render the ★ glyph. POSIX terminals are
// UTF-8 in practice; on Windows we only trust it when the output codepage is
// UTF-8, otherwise ★ mojibakes (legacy cp932/cp437 consoles).
static bool consoleSupportsUnicode() {
#ifdef _WIN32
    return GetConsoleOutputCP() == CP_UTF8;
#else
    return true;
#endif
}

// Render a star count for the console. Empty when stars <= 0 so bundled /
// unstarred addons stay clean (matches the website pill). On an interactive
// terminal: a yellow ★ (U+2605 — a single-width BMP glyph that is reliable in
// monospace, unlike the ⭐ emoji whose width is ambiguous and which mojibakes
// on legacy Windows consoles). Falls back to a plain "*N" for pipes,
// redirects, NO_COLOR, or non-UTF-8 consoles.
static string formatStars(int stars) {
    if (stars <= 0) return "";
    bool tty = stdoutIsTty();
    bool color = tty && !getenv("NO_COLOR");
    string glyph = (tty && consoleSupportsUnicode()) ? "★" : "*";
    string sep = (glyph == "*") ? "" : " ";
    if (color) return "\033[33m" + glyph + "\033[0m" + sep + to_string(stars);
    return glyph + sep + to_string(stars);
}

// Format an addon for display:
//   bundled         -> "tcxFoo"
//   third-party     -> "owner/tcxFoo"
static string displayName(const AddonInfo& a) {
    if (a.bundled || a.owner.empty()) return a.name;
    return a.owner + "/" + a.name;
}

// Parse dependencies array — entries may be plain strings or objects.
static vector<AddonDep> parseDependencies(const Json& deps) {
    vector<AddonDep> result;
    if (!deps.is_array()) return result;
    for (const auto& d : deps) {
        AddonDep entry;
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

static void writeRegistryCache(const string& jsonText) {
    string path = registryCachePath();
    if (path.empty()) return;
    try {
        writeGeneratedFile(path, jsonText);
    } catch (...) {
        // Best-effort; cache is optional.
    }
}

// Read cache file, ignoring age. Used by --cached path.
static string readRegistryCache() {
    string path = registryCachePath();
    if (path.empty() || !fs::exists(path)) return "";
    try {
        // Bound (cached registry): cap registry metadata at 16 MiB.
        return trusscVersion::readBounded(path, 16 * 1024 * 1024);
    } catch (...) {
        return "";
    }
}

static vector<AddonInfo> parseRegistry(const string& out) {
    try {
        Json data = Json::parse(out);
        vector<AddonInfo> result;
        for (const auto& a : data["addons"]) {
            AddonInfo info;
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
static vector<AddonInfo> fetchRegistry(bool allowStaleCache = false) {
    string out;
    int code = 0;

    if (allowStaleCache) {
        out = readRegistryCache();
        if (out.empty()) {
            // Cache miss: fall through to network fetch.
            auto [c, o] = captureCommand("curl -sfL \"" + string(kRegistryURL) + "\"");
            code = c;
            out  = o;
            if (code == 0 && !out.empty()) writeRegistryCache(out);
        }
    } else {
        projectOps::diagnostic("Fetching addon registry ...", projectOps::MessageKind::Diagnostic);
        auto [c, o] = captureCommand("curl -sfL \"" + string(kRegistryURL) + "\"");
        code = c;
        out  = o;
        if (code == 0 && !out.empty()) writeRegistryCache(out);
    }

    if (out.empty()) {
        if (!allowStaleCache) {
            projectOps::diagnostic("Error: could not fetch addon registry.\nURL: " + string(kRegistryURL)
                + "\nCheck your network connection.", projectOps::MessageKind::Diagnostic);
        }
        return {};
    }
    return parseRegistry(out);
}

// =============================================================================
// Subcommand: addon list
// =============================================================================

static int cmdAddonList(const vector<string>& args) {
    bool showRemote = false;
    bool namesOnly = false;
    bool useCached = false;
    string explicitPath;
    string tcRoot;

    for (size_t i = 0; i < args.size(); ++i) {
        const string& a = args[i];
        if (a == "-h" || a == "--help") {
            cout << "Usage: trusscli addon list [options]\n"
                 << "\n"
                 << "List addons. By default shows locally available addons and which\n"
                 << "are installed in the current project. Use --remote to also show\n"
                 << "addons available from the registry.\n"
                 << "\n"
                 << "Options:\n"
                 << "      --remote               Include addons from the online registry\n"
                 << "      --names                Output only names, one per line\n"
                 << "                             (for shell completion; non-bundled\n"
                 << "                             entries appear as bare 'name' and\n"
                 << "                             'owner/name' for prefix matching)\n"
                 << "      --cached               Prefer the on-disk registry cache;\n"
                 << "                             avoids a network roundtrip\n"
                 << "                             (used by shell completion)\n"
                 << "  -p, --path <path>          Project path (for installed check)\n"
                 << "      --tc-root <path>       TrussC root directory\n"
                 << "  -h, --help                 Show this help\n";
            return 0;
        }
        else if (a == "--remote") showRemote = true;
        else if (a == "--names") namesOnly = true;
        else if (a == "--cached") useCached = true;
        else if (a == "-p" || a == "--path") {
            if (++i >= args.size()) { cerr << "Error: " << a << " requires a value\n"; return 1; }
            explicitPath = args[i];
        }
        else if (a == "--tc-root") {
            if (++i >= args.size()) { cerr << "Error: --tc-root requires a value\n"; return 1; }
            tcRoot = args[i];
        }
    }

    string projectPath = explicitPath.empty() ? autoDetectProjectRoot("") : explicitPath;
    tcRoot = projectTcRoot(projectPath, tcRoot);
    if (tcRoot.empty()) {
        if (namesOnly) return 0;  // silent for completion path
        cerr << "Error: could not detect TrussC root.\n";
        return 1;
    }

    // --names: minimal output for shell completion.
    if (namesOnly) {
        vector<string> local;
        scanAddons(tcRoot, local);
        set<string> emitted;
        for (const auto& n : local) {
            if (emitted.insert(n).second) cout << n << "\n";
        }
        if (showRemote) {
            // fetchRegistry writes its progress to cerr (when fetching), so
            // cout stays clean for completion consumers.
            auto registry = fetchRegistry(useCached);
            for (const auto& a : registry) {
                if (emitted.insert(a.name).second) cout << a.name << "\n";
                if (!a.bundled && !a.owner.empty()) {
                    string q = a.owner + "/" + a.name;
                    if (emitted.insert(q).second) cout << q << "\n";
                }
            }
        }
        return 0;
    }

    // Scan local addons
    vector<string> localAddons;
    scanAddons(tcRoot, localAddons);

    // Check which are installed in the current project
    vector<string> installedAddons;
    if (!projectPath.empty()) {
        installedAddons = readProjectAddons(projectPath);
    }
    auto isInstalled = [&](const string& name) {
        return find(installedAddons.begin(), installedAddons.end(), name) != installedAddons.end();
    };
    auto isLocal = [&](const string& name) {
        return find(localAddons.begin(), localAddons.end(), name) != localAddons.end();
    };

    // Display local addons
    if (!localAddons.empty()) {
        for (const string& name : localAddons) {
            string status = isInstalled(name) ? "[installed]" : "[available]";
            cout << "  " << status << "   " << name << "\n";
        }
    } else {
        cout << "  (no local addons found)\n";
    }

    // Optionally show remote addons
    if (showRemote) {
        auto registry = fetchRegistry();
        if (registry.empty()) return 1;

        // Index community addons by name to detect name collisions with
        // bundled entries (which we don't want to hide in --remote view).
        bool hasRemote = false;
        for (const auto& addon : registry) {
            // Skip bundled (already shown above as local).
            if (addon.bundled) continue;

            if (!hasRemote) {
                cout << "\n  Remote (use 'trusscli addon clone <name>' to download):\n";
                hasRemote = true;
            }
            // Mark as [installed] only when a local addon shares the exact
            // displayName — bare names collide with bundled (different addons,
            // both want the same dir), so we still surface the option.
            const char* tag = isLocal(addon.name) ? "[conflict] " : "[remote]   ";
            cout << "  " << tag << "  " << displayName(addon);
            if (!addon.version.empty() && addon.version != "unknown") {
                cout << "  " << addon.version;
            }
            const string& lic = addon.license.empty() ? "Unknown" : addon.license;
            cout << "  [" << lic << "]";
            string starStr = formatStars(addon.stars);
            if (!starStr.empty()) cout << "  " << starStr;
            if (!addon.description.empty()) {
                cout << "  " << addon.description;
            }
            cout << "\n";
        }
        if (!hasRemote) {
            cout << "\n  (no community addons in registry)\n";
        }
    }

    return 0;
}

// =============================================================================
// Subcommand: addon clone
// =============================================================================

// Parse "owner/name" or "name". Returns true if a slash was present.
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
static vector<const AddonInfo*> findCandidates(
    const vector<AddonInfo>& registry, const string& query) {
    string owner, name;
    bool qualified = parseOwnerName(query, owner, name);
    vector<const AddonInfo*> result;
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


static addonVersions::Lookup registryAddonLookup() {
    return [registry = vector<AddonInfo>{}, loaded = false](const addonVersions::Spec& spec, bool mayFetch) mutable {
        addonVersions::Source source;
        // Builds read the existing registry cache only. They never consult the network.
        if (!loaded) {
            auto cached = readRegistryCache();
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

static addonVersions::Paths resolveAddonVersions(const string& project, const string& root, bool fetch, const vector<string>* selection) {
    return projectOps::resolveAddons(project, root, fetch, registryAddonLookup(), selection);
}

static int cmdAddonAddLocal(const vector<string>& args) {
    if (args.size() == 1 && (args[0] == "--help" || args[0] == "-h")) {
        cout << "Usage: trusscli addon add-local <name> <path|--clear> [-p <project>]\n";
        return 0;
    }
    if (args.size() != 2 && args.size() != 4) throw runtime_error("usage: trusscli addon add-local <name> <path|--clear> [-p <project>]");
    string explicitPath;
    if (args.size() == 4) {
        if (args[2] != "-p" && args[2] != "--path") throw runtime_error("expected -p <project>");
        explicitPath = args[3];
    }
    string project, root;
    if (int rc = resolveProjectAndTcRoot(explicitPath, "", project, root)) return rc;
    addonVersions::setLocal(project, args[0], args[1] == "--clear" ? "" : args[1]);
    if (args[1] != "--clear") {
        auto selected = readProjectAddons(project);
        if (none_of(selected.begin(), selected.end(), [&](const string& line) {
            return addonVersions::parse(line).name == args[0];
        })) {
            selected.push_back(args[0]);
            writeAddonsMake(project, selected);
        }
    }
    bool resolveShortPin = false;
    if (args[1] == "--clear") {
        for (const auto& line : readProjectAddons(project)) {
            auto spec = addonVersions::parse(line);
            if (spec.name == args[0] && !spec.ref.empty()) {
                // The remote short pin may never have been acquired while overridden.
                resolveShortPin = trusscVersion::parse("placeholder/" + spec.name + "@" + spec.ref).shortCommit;
            }
        }
    }
    return cmdUpdate({"-p", project}, resolveShortPin);
}

static bool promptYesNo(const string& msg, bool defaultYes) {
    cout << msg << (defaultYes ? " [Y/n] " : " [y/N] ") << flush;
    string line;
    if (!trusscli::readPromptLine(line)) return defaultYes;
    if (line.empty()) return defaultYes;
    char c = static_cast<char>(tolower(static_cast<unsigned char>(line[0])));
    return c == 'y';
}

static string promptString(const string& msg) {
    cout << msg << flush;
    string line;
    trusscli::readPromptLine(line);
    return line;
}

// Reject strings git would parse as an option. URLs, refs, branch
// names, etc. legitimately never start with '-'. A registry entry
// or addon.json dependency claiming url="--upload-pack=..." would
// otherwise be passed to git verbatim and run as a flag.
static bool isSafeGitArg(const string& s) {
    return !s.empty() && s.front() != '-';
}

// Run git clone with optional ref pinning.
//   refKind=branch/tag → `git clone -b <ref> -- <url> <dir>`
//   refKind=commit     → clone, then `git checkout <ref>`  (ref validated)
//   refKind=""         → plain clone (default branch)
//
// All forms use `--` to terminate options before the positional URL so
// that a registry-supplied URL starting with '-' cannot be smuggled in
// as a git flag (e.g., --upload-pack=cmd → arbitrary command exec).
// Refs are validated up front since `git checkout` interprets `--` as
// a pathspec separator, not an end-of-options marker, so we cannot use
// the same trick there.
static int gitCloneWithRef(const string& url, const string& ref,
                            const string& refKind, const string& targetDir) {
    if (!isSafeGitArg(url)) {
        cerr << "Error: refusing git clone with unsafe URL: " << url << "\n";
        return 1;
    }
    if (!ref.empty() && !isSafeGitArg(ref)) {
        cerr << "Error: refusing git operation with unsafe ref: " << ref << "\n";
        return 1;
    }
    if ((refKind == "branch" || refKind == "tag") && !ref.empty()) {
        return runInherited({"git", "clone", "-b", ref, "--", url, targetDir});
    }
    int rc = runInherited({"git", "clone", "--", url, targetDir});
    if (rc != 0) return rc;
    if (refKind == "commit" && !ref.empty()) {
        return runInherited({"git", "-C", targetDir, "checkout", ref});
    }
    return 0;
}

// Read and parse addon.json from a cloned addon directory.
static Json readAddonJson(const string& addonDir) {
    string path = addonDir + "/addon.json";
    if (!fs::exists(path)) return Json::object();
    try {
        ifstream f(path);
        stringstream ss;
        ss << f.rdbuf();
        return Json::parse(ss.str());
    } catch (...) {
        return Json::object();
    }
}

// Recursively process an addon's dependencies after it was cloned.
// Prompts the user (y/n) for each dep. Already-processed deps are skipped.
static void processDependencies(
    const string& addonDir,
    const vector<AddonInfo>& registry,
    const string& tcRoot,
    set<string>& processed,
    bool noInteractive) {
    Json meta = readAddonJson(addonDir);
    if (!meta.contains("dependencies")) return;
    auto deps = parseDependencies(meta["dependencies"]);
    if (deps.empty()) return;

    cout << "\nDependencies declared:\n";
    for (const auto& d : deps) {
        cout << "  - " << d.name;
        if (!d.refKind.empty()) cout << " (" << d.refKind << ": " << d.ref << ")";
        cout << "\n";
    }

    for (const auto& dep : deps) {
        if (processed.count(dep.name)) continue;

        // Resolve URL: explicit dep.url wins, else registry lookup.
        string depUrl   = dep.url;
        string depLabel = dep.name;

        if (depUrl.empty()) {
            auto cands = findCandidates(registry, dep.name);
            // If a bundled match exists, the dep is already installed in core.
            bool bundledHit = false;
            const AddonInfo* picked = nullptr;
            for (auto* c : cands) {
                if (c->bundled) { bundledHit = true; break; }
                if (!picked) picked = c;
            }
            if (bundledHit) {
                cout << "  (bundled, already in TrussC) " << dep.name << "\n";
                processed.insert(dep.name);
                continue;
            }
            if (!picked) {
                cerr << "  Warning: dep '" << dep.name
                     << "' not found in registry, skipping\n";
                continue;
            }
            depUrl   = picked->url;
            depLabel = displayName(*picked);
        }

        string targetDir = tcRoot + "/addons/" + dep.name;
        if (fs::exists(targetDir)) {
            cout << "  (already exists) " << dep.name << "\n";
            processed.insert(dep.name);
            continue;
        }

        bool ok = noInteractive
                  ? true
                  : promptYesNo("  Clone dependency '" + depLabel + "'?", true);
        if (!ok) {
            cout << "  Skipped " << dep.name << "\n";
            continue;
        }

        cout << "  Cloning " << depLabel << " ...\n";
        int rc = gitCloneWithRef(depUrl, dep.ref, dep.refKind, targetDir);
        if (rc != 0) {
            cerr << "  Error: git clone failed for " << dep.name << "\n";
            continue;
        }
        processed.insert(dep.name);

        // Recurse.
        processDependencies(targetDir, registry, tcRoot, processed, noInteractive);
    }
}

static int cmdAddonClone(const vector<string>& args) {
    vector<string> queries;
    string tcRoot;
    bool noInteractive = false;

    for (size_t i = 0; i < args.size(); ++i) {
        const string& a = args[i];
        if (a == "-h" || a == "--help") {
            cout << "Usage: trusscli addon clone <addon> [<addon>...]\n"
                 << "\n"
                 << "Clone addon(s) from the registry into the TrussC addons/ folder.\n"
                 << "Accepted addon forms:\n"
                 << "  tcxFoo                 — registry lookup (asks if not found)\n"
                 << "  owner/tcxFoo           — exact GitHub repo\n"
                 << "  https://host/user/repo — direct HTTPS clone URL\n"
                 << "  git@host:user/repo     — direct SSH clone URL\n"
                 << "\n"
                 << "After cloning, dependencies declared in the addon's addon.json\n"
                 << "are offered for installation (y/n).\n"
                 << "\n"
                 << "Options:\n"
                 << "      --no-interactive       Accept dep prompts, fail unknown names\n"
                 << "      --tc-root <path>       TrussC root directory\n"
                 << "  -h, --help                 Show this help\n";
            return 0;
        }
        else if (a == "--no-interactive") noInteractive = true;
        else if (a == "--tc-root") {
            if (++i >= args.size()) { cerr << "Error: --tc-root requires a value\n"; return 1; }
            tcRoot = args[i];
        }
        else if (!a.empty() && a[0] == '-') {
            cerr << "Error: unknown option '" << a << "'\n"; return 1;
        }
        else {
            queries.push_back(a);
        }
    }

    if (queries.empty()) {
        cerr << "Error: 'addon clone' requires at least one addon name\n"
             << "Usage: trusscli addon clone <addon> [<addon>...]\n";
        return 1;
    }

    if (tcRoot.empty()) tcRoot = autoDetectTcRoot();
    if (tcRoot.empty()) {
        cerr << "Error: could not detect TrussC root.\n";
        return 1;
    }

    auto registry = fetchRegistry();
    if (registry.empty()) return 1;

    int failures = 0;
    set<string> processed;

    for (const string& query : queries) {
        // Case A: explicit URL → clone directly. Accepts both forms:
        //   https://github.com/user/repo[.git]
        //   git@github.com:user/repo[.git]   (and any other git-compatible URL)
        bool isHttpUrl = query.find("://") != string::npos;
        bool isSshUrl  = query.compare(0, 4, "git@") == 0
                         && query.find(':') != string::npos;
        if (isHttpUrl || isSshUrl) {
            // Target name = last path component, stripping .git.
            string repo = query;
            auto slash = repo.find_last_of('/');
            if (slash != string::npos) repo = repo.substr(slash + 1);
            if (repo.size() > 4 && repo.substr(repo.size() - 4) == ".git") {
                repo = repo.substr(0, repo.size() - 4);
            }
            if (repo.empty()) {
                cerr << "Error: cannot derive addon name from URL: " << query << "\n";
                failures++;
                continue;
            }
            string targetDir = tcRoot + "/addons/" + repo;
            if (fs::exists(targetDir)) {
                cout << "  (already exists) " << repo << "\n";
                processed.insert(repo);
            } else {
                if (!isSafeGitArg(query)) {
                    cerr << "Error: refusing git clone with unsafe URL: " << query << "\n";
                    failures++;
                    continue;
                }
                cout << "Cloning " << query << " ...\n";
                int rc = runInherited({"git", "clone", "--", query, targetDir});
                if (rc != 0) {
                    cerr << "Error: git clone failed for " << query << "\n";
                    failures++;
                    continue;
                }
                cout << "  Cloned " << repo << " → " << targetDir << "\n";
                processed.insert(repo);
            }
            processDependencies(targetDir, registry, tcRoot, processed, noInteractive);
            continue;
        }

        auto candidates = findCandidates(registry, query);

        // Case B: multiple matches → ambiguity.
        if (candidates.size() > 1) {
            cerr << "Error: '" << query << "' is ambiguous. Multiple matches:\n";
            for (auto* c : candidates) {
                cerr << "  - " << displayName(*c)
                     << " (" << (c->bundled ? "bundled" : "community") << ")\n";
            }
            cerr << "Specify with 'owner/name' form.\n";
            failures++;
            continue;
        }

        const AddonInfo* picked = candidates.empty() ? nullptr : candidates[0];
        string cloneUrl, targetName;

        if (picked) {
            // Case C: single registry match.
            if (picked->bundled) {
                cout << "  (bundled, already part of TrussC) " << picked->name << "\n";
                processed.insert(picked->name);
                continue;
            }
            cloneUrl   = picked->url;
            targetName = picked->name;
        } else {
            // Case D: not in registry.
            string qOwner, qName;
            bool qualified = parseOwnerName(query, qOwner, qName);

            if (qualified) {
                // owner/name form → guess GitHub URL.
                cloneUrl   = "https://github.com/" + qOwner + "/" + qName + ".git";
                targetName = qName;
                cout << "'" << query << "' not in registry. Trying " << cloneUrl << " ...\n";
            } else if (noInteractive) {
                cerr << "Error: '" << query << "' not found in registry "
                     << "(use owner/name or URL, or drop --no-interactive)\n";
                failures++;
                continue;
            } else {
                cout << "'" << query << "' is not in the registry.\n";
                string answer = promptString(
                    "Enter GitHub username or full URL (empty to skip): ");
                if (answer.empty()) {
                    cout << "Skipped " << query << "\n";
                    continue;
                }
                if (answer.find("://") != string::npos) {
                    cloneUrl = answer;
                } else {
                    cloneUrl = "https://github.com/" + answer + "/" + query + ".git";
                }
                targetName = query;
            }
        }

        string targetDir = tcRoot + "/addons/" + targetName;
        if (fs::exists(targetDir)) {
            cout << "  (already exists) " << targetName << " → " << targetDir << "\n";
            processed.insert(targetName);
        } else {
            if (!isSafeGitArg(cloneUrl)) {
                cerr << "Error: refusing git clone with unsafe URL: " << cloneUrl << "\n";
                failures++;
                continue;
            }
            cout << "Cloning " << (picked ? displayName(*picked) : cloneUrl) << " ...\n";
            int rc = runInherited({"git", "clone", "--", cloneUrl, targetDir});
            if (rc != 0) {
                cerr << "Error: git clone failed for " << targetName << "\n";
                failures++;
                continue;
            }
            cout << "  Cloned " << targetName << " → " << targetDir << "\n";
            processed.insert(targetName);
        }

        processDependencies(targetDir, registry, tcRoot, processed, noInteractive);
    }

    return failures > 0 ? 1 : 0;
}

// =============================================================================
// Subcommand: addon pull
// =============================================================================

static int cmdAddonPull(const vector<string>& args) {
    vector<string> addonNames;
    bool pullAll = false;
    string tcRoot;

    for (size_t i = 0; i < args.size(); ++i) {
        const string& a = args[i];
        if (a == "-h" || a == "--help") {
            cout << "Usage: trusscli addon pull [<addon>...] [--all]\n"
                 << "\n"
                 << "Update addon(s) by running git pull in their directory.\n"
                 << "Only affects addons that were cloned via git (have a .git/ folder).\n"
                 << "\n"
                 << "Options:\n"
                 << "      --all                  Pull all git-based addons\n"
                 << "      --tc-root <path>       TrussC root directory\n"
                 << "  -h, --help                 Show this help\n";
            return 0;
        }
        else if (a == "--all") pullAll = true;
        else if (a == "--tc-root") {
            if (++i >= args.size()) { cerr << "Error: --tc-root requires a value\n"; return 1; }
            tcRoot = args[i];
        }
        else if (!a.empty() && a[0] == '-') {
            cerr << "Error: unknown option '" << a << "'\n"; return 1;
        }
        else {
            addonNames.push_back(a);
        }
    }

    if (addonNames.empty() && !pullAll) {
        cerr << "Error: specify addon name(s) or use --all\n"
             << "Usage: trusscli addon pull [<addon>...] [--all]\n";
        return 1;
    }

    if (tcRoot.empty()) tcRoot = autoDetectTcRoot();
    if (tcRoot.empty()) {
        cerr << "Error: could not detect TrussC root.\n";
        return 1;
    }

    string addonsDir = tcRoot + "/addons";
    if (!fs::exists(addonsDir)) {
        cerr << "Error: addons directory not found at " << addonsDir << "\n";
        return 1;
    }

    // If --all, collect all git-based addons
    if (pullAll) {
        addonNames.clear();
        for (const auto& entry : fs::directory_iterator(addonsDir)) {
            if (entry.is_directory() &&
                fs::exists(entry.path() / ".git")) {
                addonNames.push_back(entry.path().filename().string());
            }
        }
        sort(addonNames.begin(), addonNames.end());
        if (addonNames.empty()) {
            cout << "No git-based addons found in " << addonsDir << "\n";
            return 0;
        }
    }

    int failures = 0;
    for (const string& name : addonNames) {
        string addonDir = addonsDir + "/" + name;
        if (!fs::exists(addonDir)) {
            cerr << "  (not found) " << name << "\n";
            failures++;
            continue;
        }
        if (!fs::exists(addonDir + "/.git")) {
            cout << "  (not a git repo, skipping) " << name << "\n";
            continue;
        }
        cout << "Pulling " << name << " ...\n";
        int rc = runInherited({"git", "-C", addonDir, "pull"});
        if (rc != 0) {
            cerr << "  Error: git pull failed for " << name << "\n";
            failures++;
        }
    }

    return failures > 0 ? 1 : 0;
}

// =============================================================================
// Subcommand: addon search
// =============================================================================

static int cmdAddonSearch(const vector<string>& args) {
    string query;

    for (size_t i = 0; i < args.size(); ++i) {
        const string& a = args[i];
        if (a == "-h" || a == "--help") {
            cout << "Usage: trusscli addon search <query>\n"
                 << "\n"
                 << "Search the addon registry by name or description.\n";
            return 0;
        }
        else if (!a.empty() && a[0] == '-') {
            cerr << "Error: unknown option '" << a << "'\n"; return 1;
        }
        else {
            if (!query.empty()) query += " ";
            query += a;
        }
    }

    if (query.empty()) {
        cerr << "Error: 'addon search' requires a search query\n"
             << "Usage: trusscli addon search <query>\n";
        return 1;
    }

    auto registry = fetchRegistry();
    if (registry.empty()) return 1;

    // Case-insensitive search
    string lowerQuery = query;
    transform(lowerQuery.begin(), lowerQuery.end(), lowerQuery.begin(), ::tolower);

    vector<const AddonInfo*> matches;
    for (const auto& a : registry) {
        string lowerName = a.name;
        transform(lowerName.begin(), lowerName.end(), lowerName.begin(), ::tolower);
        string lowerDesc = a.description;
        transform(lowerDesc.begin(), lowerDesc.end(), lowerDesc.begin(), ::tolower);

        if (lowerName.find(lowerQuery) != string::npos ||
            lowerDesc.find(lowerQuery) != string::npos) {
            matches.push_back(&a);
        }
    }

    if (matches.empty()) {
        cout << "No addons matching '" << query << "' found in registry.\n";
        return 0;
    }

    cout << matches.size() << " addon(s) matching '" << query << "':\n\n";
    for (const auto* a : matches) {
        cout << "  " << displayName(*a);
        if (!a->version.empty() && a->version != "unknown") cout << "  " << a->version;
        const string& lic = a->license.empty() ? "Unknown" : a->license;
        cout << "  [" << lic << "]";
        string starStr = formatStars(a->stars);
        if (!starStr.empty()) cout << "  " << starStr;
        if (a->bundled) cout << "  (bundled)";
        cout << "\n";
        if (!a->description.empty()) cout << "    " << a->description << "\n";
        if (!a->author.empty()) cout << "    by " << a->author << "\n";
        if (!a->platforms.empty()) {
            cout << "    platforms: ";
            for (size_t i = 0; i < a->platforms.size(); ++i) {
                if (i) cout << ", ";
                cout << a->platforms[i];
            }
            cout << "\n";
        }
        cout << "    " << a->url << "\n\n";
    }

    return 0;
}

// =============================================================================
// Subcommand: addon (dispatches to add / remove / list / clone / pull / search)
// =============================================================================

static void printAddonHelp() {
    cout << "Usage: trusscli addon <command> [options]\n"
         << "\n"
         << "Manage addons for TrussC projects.\n"
         << "\n"
         << "Commands:\n"
         << "  list                       List addons (local + optionally remote)\n"
         << "  add <addon>...             Add addons to the project\n"
         << "  remove <addon>...          Remove addons from the project\n"
         << "  add-local <name> <path>    Save a local addon path (--clear removes it)\n"
         << "  clone <addon>...           Clone addons from the registry\n"
         << "  pull [<addon>...] [--all]  Update addons via git pull\n"
         << "  search <query>             Search the addon registry\n"
         << "\n"
         << "Run 'trusscli addon <command> --help' for command-specific help.\n";
}

static int cmdAddon(const vector<string>& args) {
    if (args.empty()) {
        printAddonHelp();
        return 0;
    }
    const string& sub = args[0];
    if (sub == "-h" || sub == "--help" || sub == "help") {
        printAddonHelp();
        return 0;
    }
    vector<string> subArgs(args.begin() + 1, args.end());
    if (sub == "list")   return cmdAddonList(subArgs);
    if (sub == "add")    return cmdAdd(subArgs);
    if (sub == "add-local") return cmdAddonAddLocal(subArgs);
    if (sub == "remove") return cmdRemove(subArgs);
    if (sub == "clone")  return cmdAddonClone(subArgs);
    if (sub == "pull")   return cmdAddonPull(subArgs);
    if (sub == "search") return cmdAddonSearch(subArgs);

    cerr << "Error: unknown addon command '" << sub << "'\n"
         << "Run 'trusscli addon --help' for usage.\n";
    return 1;
}

// =============================================================================
// Subcommand: info
// =============================================================================

enum class InfoFormat { Human, Plain, Json };
enum class InfoSection { All, Project, Targets, Addons, Licenses };

// Defined with `dist` below; `info licenses` reports the same sources.
static vector<pair<string, fs::path>> projectAddonDirs(const string& projectPath, const string& tcRoot);

static void printInfoHelp() {
    cout << "Usage: trusscli info [section] [options]\n"
         << "\n"
         << "Show information about the TrussC project in the current directory.\n"
         << "If no project is found, prints framework info instead (TrussC root,\n"
         << "available addons).\n"
         << "\n"
         << "Sections:\n"
         << "  (default)                  All sections\n"
         << "  project                    Project name, path, TrussC root\n"
         << "  targets                    Enabled build targets\n"
         << "  addons                     Addons listed in addons.make\n"
         << "  licenses                   License files 'trusscli dist' would collect (not in 'all')\n"
         << "\n"
         << "Options:\n"
         << "  -p, --path <path>          Operate on a specific project path\n"
         << "      --tc-root <path>       Save a local TrussC path (like use-local)\n"
         << "      --json                 Machine-readable JSON output\n"
         << "      --format <fmt>         Output format: human, plain, json (default: human)\n"
         << "  -h, --help                 Show this help\n"
         << "\n"
         << "Examples:\n"
         << "  trusscli info                    Full human-readable overview\n"
         << "  trusscli info addons             Just the addon list\n"
         << "  trusscli info --json             Full info as JSON\n"
         << "  trusscli info addons --format plain   Grep-friendly addon list\n";
}

// Parse the CMakePresets.json of a project and return the list of configure
// preset names. Returns empty vector on any error.
static vector<string> readEnabledTargets(const string& projectPath) {
    vector<string> out;
    string presetsPath = projectPath + "/CMakePresets.json";
    if (!fs::exists(presetsPath)) return out;
    try {
        ifstream file(presetsPath);
        Json data = Json::parse(file);
        if (data.contains("configurePresets") && data["configurePresets"].is_array()) {
            for (const auto& p : data["configurePresets"]) {
                if (p.contains("name") && p["name"].is_string()) {
                    out.push_back(p["name"].get<string>());
                }
            }
        }
    } catch (...) {
        // Silently ignore parse errors — info is read-only and best-effort.
    }
    return out;
}

// Read the addons listed in addons.make (in order).
static vector<string> readProjectAddons(const string& projectPath) {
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

static int cmdInfo(const vector<string>& args) {
    string explicitPath;
    string tcRoot;
    InfoFormat format = InfoFormat::Human;
    InfoSection section = InfoSection::All;
    bool sectionSet = false;

    auto needValue = [&](size_t& i, const string& opt, string& out) -> bool {
        if (i + 1 >= args.size()) {
            cerr << "Error: " << opt << " requires a value\n";
            return false;
        }
        out = args[++i];
        return true;
    };

    for (size_t i = 0; i < args.size(); ++i) {
        const string& a = args[i];
        if (a == "-h" || a == "--help") { printInfoHelp(); return 0; }
        else if (a == "-p" || a == "--path") {
            if (!needValue(i, a, explicitPath)) return 1;
        }
        else if (a == "--tc-root") {
            if (!needValue(i, a, tcRoot)) return 1;
        }
        else if (a == "--json") {
            format = InfoFormat::Json;
        }
        else if (a == "--format") {
            string v;
            if (!needValue(i, a, v)) return 1;
            if      (v == "human") format = InfoFormat::Human;
            else if (v == "plain") format = InfoFormat::Plain;
            else if (v == "json")  format = InfoFormat::Json;
            else {
                cerr << "Error: unknown --format '" << v << "'. Valid: human, plain, json\n";
                return 1;
            }
        }
        else if (!a.empty() && a[0] == '-') {
            // Accept --format json style
            const string prefix = "--format=";
            if (a.rfind(prefix, 0) == 0) {
                string v = a.substr(prefix.size());
                if      (v == "human") format = InfoFormat::Human;
                else if (v == "plain") format = InfoFormat::Plain;
                else if (v == "json")  format = InfoFormat::Json;
                else {
                    cerr << "Error: unknown --format '" << v << "'. Valid: human, plain, json\n";
                    return 1;
                }
                continue;
            }
            cerr << "Error: unknown option '" << a << "'\n"
                 << "Run 'trusscli info --help' for usage.\n";
            return 1;
        }
        else {
            if (sectionSet) {
                cerr << "Error: 'info' takes a single section argument\n";
                return 1;
            }
            if      (a == "all")     section = InfoSection::All;
            else if (a == "project") section = InfoSection::Project;
            else if (a == "targets") section = InfoSection::Targets;
            else if (a == "addons")  section = InfoSection::Addons;
            else if (a == "licenses") section = InfoSection::Licenses;
            else {
                cerr << "Error: unknown section '" << a << "'. Valid: project, targets, addons, licenses, all\n";
                return 1;
            }
            sectionSet = true;
        }
    }

    // Resolve project path — empty if not inside a project.
    string projectPath;
    if (!explicitPath.empty()) {
        if (!fs::is_directory(explicitPath)) {
            cerr << "Error: project path '" << explicitPath << "' does not exist\n";
            return 1;
        }
        projectPath = explicitPath;
    } else {
        projectPath = autoDetectProjectRoot("");
    }

    // Resolve TC_ROOT.
    string resolvedTcRoot = projectTcRoot(projectPath, tcRoot);
    if (resolvedTcRoot.empty()) {
        cerr << "Error: could not detect TrussC root. Use --tc-root <path> or set TRUSSC_DIR.\n";
        return 1;
    }

    // Gather data.
    string projectName;
    vector<string> targets;
    vector<string> addons;
    bool inProject = !projectPath.empty();
    if (inProject) {
        projectName = fs::canonical(projectPath).filename().string();
        targets = readEnabledTargets(projectPath);
        addons = readProjectAddons(projectPath);
    } else {
        // Framework mode: list available addons from tcRoot
        scanAddons(resolvedTcRoot, addons);
    }

    if (section == InfoSection::Licenses) {
        if (!inProject) {
            cerr << "Error: 'info licenses' needs a project (run it inside one, or use -p).\n";
            return 1;
        }
        const fs::path projectDir = fs::absolute(projectPath);
        dist::Config config;
        if (ifstream file{projectDir / "dist.json", ios::binary}) {
            stringstream text;
            text << file.rdbuf();
            vector<string> warnings;
            string error;
            if (!dist::parseConfig(text.str(), config, warnings, error)) {
                cerr << "Error: " << error << "\n";
                return 1;
            }
        }
        const auto sources = dist::collectLicenses(
            resolvedTcRoot, projectAddonDirs(projectPath, resolvedTcRoot), config.licenses, projectDir);
        if (format == InfoFormat::Json) {
            Json out = Json::array();
            for (const auto& s : sources) {
                Json files = Json::array();
                for (const auto& f : s.files) files.push_back(f.string());
                out.push_back({{"component", s.component}, {"declared", s.declared},
                               {"files", files}, {"note", s.note}});
            }
            cout << out.dump(2) << "\n";
        } else if (format == InfoFormat::Plain) {
            for (const auto& s : sources) {
                if (s.files.empty()) cout << s.component << "\t" << s.declared << "\t\n";
                for (const auto& f : s.files) cout << s.component << "\t" << s.declared << "\t" << f.string() << "\n";
            }
        } else {
            cout << dist::formatLicenseReport(sources);
        }
        return 0;
    }

    // JSON output
    if (format == InfoFormat::Json) {
        Json out = Json::object();
        if (inProject) {
            out["project"] = {
                {"name", projectName},
                {"path", fs::absolute(projectPath).string()},
                {"tc_root", fs::absolute(resolvedTcRoot).string()}
            };
            out["targets"] = targets;
            out["addons"] = addons;
        } else {
            out["project"] = nullptr;
            out["tc_root"] = fs::absolute(resolvedTcRoot).string();
            out["available_addons"] = addons;
        }
        if (section == InfoSection::Addons) {
            cout << (inProject ? out["addons"] : out["available_addons"]).dump(2) << "\n";
        } else if (section == InfoSection::Targets) {
            cout << (inProject ? out["targets"] : Json::array()).dump(2) << "\n";
        } else if (section == InfoSection::Project) {
            cout << (inProject ? out["project"] : Json()).dump(2) << "\n";
        } else {
            cout << out.dump(2) << "\n";
        }
        return 0;
    }

    // Plain output — one value per line, no decoration (grep-friendly)
    if (format == InfoFormat::Plain) {
        if (section == InfoSection::Addons || section == InfoSection::All) {
            for (const string& a : addons) cout << a << "\n";
        }
        if (section == InfoSection::Targets && inProject) {
            for (const string& t : targets) cout << t << "\n";
        }
        if (section == InfoSection::Project && inProject) {
            cout << "name=" << projectName << "\n"
                 << "path=" << fs::absolute(projectPath).string() << "\n"
                 << "tc_root=" << fs::absolute(resolvedTcRoot).string() << "\n";
        }
        return 0;
    }

    // Human output — pretty sections
    if (!inProject) {
        cout << "Not inside a TrussC project.\n\n"
             << "TrussC root: " << fs::absolute(resolvedTcRoot).string() << "\n\n";
        if (section == InfoSection::All || section == InfoSection::Addons) {
            cout << "Available addons (" << addons.size() << "):\n";
            for (const string& a : addons) cout << "  " << a << "\n";
        }
        return 0;
    }

    if (section == InfoSection::All || section == InfoSection::Project) {
        cout << "Project: " << projectName << "\n"
             << "Path:    " << fs::absolute(projectPath).string() << "\n"
             << "TrussC:  " << fs::absolute(resolvedTcRoot).string() << "\n";
    }

    if (section == InfoSection::All || section == InfoSection::Targets) {
        if (section == InfoSection::All) cout << "\n";
        if (targets.empty()) {
            cout << "Targets: (none — run 'trusscli update' to generate CMakePresets.json)\n";
        } else {
            cout << "Targets (" << targets.size() << "):\n";
            for (const string& t : targets) cout << "  " << t << "\n";
        }
    }

    if (section == InfoSection::All || section == InfoSection::Addons) {
        if (section == InfoSection::All) cout << "\n";
        if (addons.empty()) {
            cout << "Addons:  (none)\n";
        } else {
            cout << "Addons (" << addons.size() << "):\n";
            for (const string& a : addons) cout << "  " << a << "\n";
        }
    }

    return 0;
}

// =============================================================================
// Subcommand: doctor
// =============================================================================

static void printDoctorHelp() {
    cout << "Usage: trusscli doctor [options]\n"
         << "\n"
         << "Check your development environment for TrussC build prerequisites.\n"
         << "By default shows only essential checks and any failures. Use --verbose\n"
         << "to see all checks including optional tools and cross-compile targets.\n"
         << "On Windows, inside a project, it also checks that the Visual Studio\n"
         << "paths pinned in CMakePresets.json (MSVC, Windows SDK, ninja) still\n"
         << "exist, and whether the last Ninja build recorded header dependencies\n"
         << "for main.cpp.obj.\n"
         << "\n"
         << "Options:\n"
         << "      --verbose              Show all checks (including OK / optional / skipped)\n"
         << "      --json                 Machine-readable JSON output\n"
         << "  -p, --path <path>          Check against a specific project's target list\n"
         << "      --tc-root <path>       Save a local TrussC path (like use-local)\n"
         << "  -h, --help                 Show this help\n";
}

static int cmdDoctor(const vector<string>& args) {
    bool verbose = false;
    bool jsonOut = false;
    string explicitPath;
    string tcRoot;

    auto needValue = [&](size_t& i, const string& opt, string& out) -> bool {
        if (i + 1 >= args.size()) {
            cerr << "Error: " << opt << " requires a value\n";
            return false;
        }
        out = args[++i];
        return true;
    };

    for (size_t i = 0; i < args.size(); ++i) {
        const string& a = args[i];
        if (a == "-h" || a == "--help") { printDoctorHelp(); return 0; }
        else if (a == "--verbose") verbose = true;
        else if (a == "--json") jsonOut = true;
        else if (a == "-p" || a == "--path") {
            if (!needValue(i, a, explicitPath)) return 1;
        }
        else if (a == "--tc-root") {
            if (!needValue(i, a, tcRoot)) return 1;
        }
        else {
            cerr << "Error: unknown option '" << a << "'\n"
                 << "Run 'trusscli doctor --help' for usage.\n";
            return 1;
        }
    }

    // Detect project targets (if inside a project)
    string projectPath;
    if (!explicitPath.empty()) {
        projectPath = explicitPath;
    } else {
        projectPath = autoDetectProjectRoot("");
    }

    string resolvedTcRoot = projectTcRoot(projectPath, tcRoot);

    vector<string> targets;
    if (!projectPath.empty()) {
        targets = readEnabledTargets(projectPath);
    }
    auto hasTarget = [&](const string& t) {
        return find(targets.begin(), targets.end(), t) != targets.end();
    };

    // Run essential checks
    vector<CheckResult> results;
    results.push_back(checkCMake());
    results.push_back(checkCompiler());
    results.push_back(checkTrussCCore(resolvedTcRoot));
    results.push_back(checkVersionMismatch(resolvedTcRoot));
    results.push_back(checkPlatformSDK());
#ifdef _WIN32
    // The project's pinned VS toolchain (only a Windows preset pins one)
    if (!projectPath.empty()) {
        results.push_back(checkWindowsPresetToolchain(projectPath));
        results.push_back(checkWindowsHeaderDependencies(projectPath));
    }
#endif

    // Cross-compile checks: only run if the project targets them
    bool checkWeb = hasTarget("web");
    bool checkAndroid = hasTarget("android");

    if (checkWeb || verbose) {
        auto r = checkEmscripten();
        if (!checkWeb) r.status = CheckStatus::Skipped;
        results.push_back(r);
    }
    if (checkAndroid || verbose) {
        auto r = checkAndroidNDK();
        if (!checkAndroid) r.status = CheckStatus::Skipped;
        results.push_back(r);
    }

    // Optional tools
    if (verbose) {
        results.push_back(checkNinja());
        results.push_back(checkGit());
    }

    // Count issues
    int errors = 0, warnings = 0;
    for (const auto& r : results) {
        if (r.status == CheckStatus::Error) errors++;
        if (r.status == CheckStatus::Warning) warnings++;
    }

    // JSON output
    if (jsonOut) {
        Json out = Json::array();
        for (const auto& r : results) {
            Json item;
            item["name"] = r.name;
            item["status"] = r.status == CheckStatus::OK      ? "ok"
                           : r.status == CheckStatus::Warning  ? "warning"
                           : r.status == CheckStatus::Error    ? "error"
                           : "skipped";
            item["detail"] = r.detail;
            if (!r.hint.empty()) item["hint"] = r.hint;
            out.push_back(item);
        }
        cout << out.dump(2) << "\n";
        return errors > 0 ? 1 : 0;
    }

    // Human output
    auto statusIcon = [](CheckStatus s) -> const char* {
        switch (s) {
            case CheckStatus::OK:      return "[OK]";
            case CheckStatus::Warning: return "[??]";
            case CheckStatus::Error:   return "[NG]";
            case CheckStatus::Skipped: return "[--]";
        }
        return "[??]";
    };

    for (const auto& r : results) {
        // In default mode: skip OK non-essential items, skip Skipped items
        if (!verbose) {
            if (r.status == CheckStatus::Skipped) continue;
            if (r.status == CheckStatus::OK && !r.essential) continue;
        }

        cout << "  " << statusIcon(r.status)
             << " " << r.name;
        // Pad to align detail; a long name still gets one space before it
        int pad = max(1, 20 - (int)r.name.size());
        cout << string(pad, ' ');
        if (!r.detail.empty()) cout << r.detail;
        cout << "\n";
        if (!r.hint.empty() && (r.status != CheckStatus::OK || verbose)) {
            cout << "       -> " << r.hint << "\n";
        }
    }

    cout << "\n";
    if (errors == 0 && warnings == 0) {
        cout << "No issues found.";
        if (!verbose) cout << " Run 'trusscli doctor --verbose' for full details.";
        cout << "\n";
    } else {
        if (errors > 0) cout << errors << " error(s)";
        if (errors > 0 && warnings > 0) cout << ", ";
        if (warnings > 0) cout << warnings << " warning(s)";
        cout << " found.";
        if (!verbose) cout << " Run 'trusscli doctor --verbose' for full details.";
        cout << "\n";
    }

    return errors > 0 ? 1 : 0;
}

// =============================================================================
// Subcommand: build
// =============================================================================

// Detect the native CMake preset name at compile time.
#if defined(__APPLE__) && !TARGET_OS_IPHONE
static constexpr const char* kNativePreset = "macos";
#elif defined(_WIN32)
static constexpr const char* kNativePreset = "windows";
#elif defined(__linux__)
static constexpr const char* kNativePreset = "linux";
#else
static constexpr const char* kNativePreset = nullptr;
#endif

// Find the cmake binary. On macOS, PATH may not contain cmake when launched
// from Finder, so check common Homebrew paths as well.
static string findCMake() { return projectOps::findCMake(); }

// Ensure a `cmake` executable is resolvable on this process's PATH.
//
// On Windows the Azure Kinect-style situation is common: cmake.exe ships
// *inside* the Visual Studio install (Common7\IDE\CommonExtensions\...\CMake),
// not on the system PATH. The GUI/configure path runs cmake through a VS
// developer prompt (vcvarsall) so it is found there, but `trusscli
// build`/`run`/`upgrade` spawn `cmake` directly — and `doctor` probes it via
// the shell — so without cmake on PATH those all fail ("CMake not found" /
// build exit -1). When cmake is not already resolvable, prepend the newest
// installed VS's cmake bin dir to this process's PATH (inherited by every
// child we spawn). No-op when cmake is already on PATH, so existing,
// properly-configured setups are completely unaffected.
static void ensureCMakeOnPath() {
#ifdef _WIN32
    if (captureCommand("where cmake 2>NUL").exitCode == 0) return;  // already on PATH
    for (const auto& vs : VsDetector::detectInstalledVersions()) {
        if (vs.cmakePath.empty() || !fs::exists(vs.cmakePath)) continue;
        string binDir = fs::path(vs.cmakePath).parent_path().string();
        const char* cur = getenv("PATH");
        string newPath = binDir + ";" + (cur ? cur : "");
        _putenv_s("PATH", newPath.c_str());
        return;
    }
#endif
}

static void printBuildHelp() {
    cout << "Usage: trusscli build [options]\n"
         << "\n"
         << "Build the TrussC project in the current directory. By default builds\n"
         << "for the native platform; use --web / --android / --ios to cross-compile.\n"
         << "\n"
         << "Missing cached sources: list downloads and ask [Y/n], then run update.\n"
         << "Without a terminal on stdin, use --yes or run trusscli update first.\n"
         << "\n"
         << "Options:\n"
         << "      --web                  Build for WebAssembly\n"
         << "      --android              Build for Android\n"
         << "      --ios                  Build for iOS\n"
         << "      --debug                Debug configuration (-O0 -g)\n"
         << "      --relwithdebinfo       RelWithDebInfo configuration (-O2 -g)\n"
         << "      --release              Release configuration (-O3, no debug info)\n"
         << "                            Native: remember type flags; otherwise reuse the saved type (default RelWithDebInfo).\n"
         << "      --clean                Clean before building (--clean-first)\n"
         << "      --mcp                  Enable MCP development tools for this build\n"
         << "      --warnings             Enable -Wall -Wextra on your app's sources\n"
         << "  -y, --yes                  Download missing versions/addons without asking\n"
         << "  -j, --jobs <N>             Run at most N compile jobs at once\n"
         << "      --verbose              Show the full build output on screen\n"
         << "      --tc-root <path>       Save a local TrussC path, then update\n"
         << "      --dry-run              Print the cmake commands instead of running them\n"
         << "  -p, --path <path>          Operate on a specific project path\n"
         << "  -h, --help                 Show this help\n"
         << "\n"
         << "Output: the screen shows one progress line (a dot per 5 %), the warnings\n"
         << "and errors, and a short summary. The full output is always saved to\n"
         << "<build folder>/build.log (overwritten on each build). --verbose also shows\n"
         << "it on screen.\n"
         << "\n"
         << "Without -j the build tool decides the job count (Linux limits it by\n"
         << "available RAM).\n"
         << "\n"
         << "Build type applies to native builds; web/android keep their own\n"
         << "(MinSizeRel / Release). The three build-type flags are mutually exclusive.\n"
         << "\n"
         << "When the target's build folder has no CMake cache (after 'trusscli clean',\n"
         << "or a deleted folder) or only the cache of a failed configure, build\n"
         << "configures it first. On Windows, when Visual Studio changed since the\n"
         << "project was generated (the MSVC, SDK or ninja path in CMakePresets.json\n"
         << "is gone), build detects Visual Studio again, replaces only those paths\n"
         << "in CMakePresets.json and removes build-windows before configuring.\n"
         << "It prints what it did.\n";
}

// =============================================================================
// Subcommand: clean
// =============================================================================

static void printCleanHelp() {
    cout << "Usage: trusscli clean [options]\n"
         << "\n"
         << "Delete build directories for the TrussC project in the current directory.\n"
         << "By default deletes the native platform build directory. Use --all to\n"
         << "delete all build directories (web, android, xcode-ios, etc.) and the\n"
         << "build scripts trusscli generated (build-web.sh / .command / .bat).\n"
         << "\n"
         << "Options:\n"
         << "      --all                  Delete all build directories and generated build scripts\n"
         << "  -p, --path <path>          Operate on a specific project path\n"
         << "  -h, --help                 Show this help\n";
}

static int cmdClean(const vector<string>& args) {
    string explicitPath;
    bool cleanAll = false;

    for (size_t i = 0; i < args.size(); ++i) {
        const string& a = args[i];
        if (a == "-h" || a == "--help") { printCleanHelp(); return 0; }
        else if (a == "--all") cleanAll = true;
        else if (a == "-p" || a == "--path") {
            if (++i >= args.size()) { cerr << "Error: " << a << " requires a value\n"; return 1; }
            explicitPath = args[i];
        }
        else {
            cerr << "Error: unknown option '" << a << "'\n"
                 << "Run 'trusscli clean --help' for usage.\n";
            return 1;
        }
    }

    string projectPath = explicitPath.empty() ? autoDetectProjectRoot("") : explicitPath;
    if (projectPath.empty()) {
        cerr << "Error: not inside a TrussC project.\n";
        return 1;
    }
    projectPath = fs::absolute(projectPath).string();
    if (!isTrussCProject(projectPath)) {
        cerr << "Error: '" << projectPath << "' is not a TrussC project "
             << "(missing " << missingProjectFiles(projectPath) << "). Nothing was removed.\n";
        return 1;
    }

    cout << "Cleaning project: " << projectPath << "\n";

    // The native folder and "build", or with --all every preset's folder (the
    // same mapping the presets are written with, so iOS's xcode-ios too)
    int removed = 0;
    for (const string& dir : buildFoldersToClean(kNativePreset ? kNativePreset : "", cleanAll)) {
        string fullPath = projectPath + "/" + dir;
        if (fs::exists(fullPath)) {
            cout << "  Removing " << dir << "/\n";
            removeBuildDirectory(fullPath);
            removed++;
        }
    }
    // With --all, also the build scripts trusscli generated (build-web.sh
    // etc.); only those exact names, and only regular files
    int removedScripts = 0;
    for (const string& script : buildScriptsToClean(cleanAll)) {
        error_code ec;
        const fs::path fullPath = fs::path(projectPath) / script;
        if (fs::is_regular_file(fullPath, ec)) {
            cout << "  Removing " << script << "\n";
            fs::remove(fullPath, ec);
            removedScripts++;
        }
    }

    if (removed == 0 && removedScripts == 0) {
        cout << "Nothing to clean.\n";
    } else {
        string what;
        if (removed > 0) {
            what = to_string(removed) + " build director" + (removed == 1 ? "y" : "ies");
        }
        if (removedScripts > 0) {
            if (!what.empty()) what += " and ";
            what += to_string(removedScripts) + " build script" + (removedScripts == 1 ? "" : "s");
        }
        cout << "Cleaned " << what << ".\n";
    }
    return 0;
}

// =============================================================================
// Subcommand: build
// =============================================================================

// Map a build-type flag to its CMAKE_BUILD_TYPE value, or nullptr if the
// argument is not one. --debug / --release / --relwithdebinfo are mutually
// exclusive; the default (no flag) is RelWithDebInfo (see trussc_app.cmake).
static const char* buildTypeForFlag(const string& a) {
    if (a == "--debug")          return "Debug";
    if (a == "--release")        return "Release";
    if (a == "--relwithdebinfo") return "RelWithDebInfo";
    return nullptr;
}

// Parse a positive job count ("4"); 0 when the text is not one.
static int parseJobCount(const string& s) {
    if (s.empty() || s.size() > 4) return 0;
    for (char c : s) if (c < '0' || c > '9') return 0;
    return stoi(s);
}

// Recognize -j N, -jN, --jobs N and --jobs=N at args[i]. Returns 1 and stores
// the count (advancing i past a separate value), 0 when args[i] is not a jobs
// flag, -1 after reporting a missing or invalid value.
static int parseJobsFlag(const vector<string>& args, size_t& i, int& jobs) {
    const string& a = args[i];
    string value;
    if (a == "-j" || a == "--jobs") {
        if (i + 1 >= args.size()) {
            cerr << "Error: " << a << " requires a value\n";
            return -1;
        }
        value = args[++i];
    } else if (a.rfind("--jobs=", 0) == 0) {
        value = a.substr(7);
    } else if (a.size() > 2 && a.rfind("-j", 0) == 0) {
        value = a.substr(2);
    } else {
        return 0;
    }
    jobs = parseJobCount(value);
    if (jobs == 0) {
        cerr << "Error: invalid job count '" << value << "' (expected a positive number)\n";
        return -1;
    }
    return 1;
}

static bool stdinIsTty();

static auto confirmBuildFetch(bool yes) {
    return [yes](const vector<string>& missing) {
        cout << "Not in cache:\n";
        for (const auto& identity : missing) cout << "  " << identity << "\n";
        if (yes) return true;
        if (!stdinIsTty()) {
            cerr << "Re-run with --yes, or run `trusscli update`.\n";
            return false;
        }
        for (;;) {
            cout << "Download now? [Y/n] " << flush;
            string answer;
            if (!trusscli::readPromptLine(answer)) return false;
            if (answer.empty() || answer == "y" || answer == "Y") return true;
            if (answer == "n" || answer == "N") return false;
        }
    };
}

static int cmdBuild(const vector<string>& args, bool rememberType = true, bool offerFetch = true) {
    string explicitPath;
    string explicitTcRoot;
    string targetPreset;
    string buildType;       // Empty means use the remembered native type, or RelWithDebInfo.
    bool clean = false;
    bool mcp = false;
    bool warnings = false;
    bool dryRun = false;
    bool verbose = false;   // full build output on screen (the log file is written either way)
    bool yes = false;
    int jobs = 0;           // 0 = not given

    auto needValue = [&](size_t& i, const string& opt, string& out) -> bool {
        if (i + 1 >= args.size()) {
            cerr << "Error: " << opt << " requires a value\n";
            return false;
        }
        out = args[++i];
        return true;
    };

    for (size_t i = 0; i < args.size(); ++i) {
        const int jobsFlag = parseJobsFlag(args, i, jobs);
        if (jobsFlag < 0) return 1;
        if (jobsFlag > 0) continue;
        const string& a = args[i];
        if (a == "-h" || a == "--help") { printBuildHelp(); return 0; }
        else if (a == "--tc-root") {
            if (!needValue(i, a, explicitTcRoot)) return 1;
        }
        else if (a == "--dry-run") dryRun = true;
        else if (a == "-y" || a == "--yes") yes = true;
        else if (a == "--verbose") verbose = true;
        else if (a == "--web")     targetPreset = "web";
        else if (a == "--android") targetPreset = "android";
        else if (a == "--ios")     targetPreset = "ios";
        else if (const char* bt = buildTypeForFlag(a)) {
            if (!buildType.empty() && buildType != bt) {
                cerr << "Error: conflicting build-type flags "
                        "(--debug / --release / --relwithdebinfo are mutually exclusive)\n";
                return 1;
            }
            buildType = bt;
        }
        else if (a == "--clean")   clean = true;
        else if (a == "--mcp") mcp = true;
        else if (a == "--warnings") warnings = true;
        else if (a == "-p" || a == "--path") {
            if (!needValue(i, a, explicitPath)) return 1;
        }
        else {
            cerr << "Error: unknown option '" << a << "'\n"
                 << "Run 'trusscli build --help' for usage.\n";
            return 1;
        }
    }

    projectOps::BuildInput input;
    input.update.projectPath = explicitPath;
    input.update.tcRoot = explicitTcRoot;
    input.update.executablePath = getExecutablePath();
    input.update.addonLookup = registryAddonLookup();
    if (!verbose || !explicitTcRoot.empty()) input.update.configureOutput = projectConfigureOutput();
    input.targetPreset = targetPreset;
    input.buildType = buildType;
    input.clean = clean;
    input.mcp = mcp;
    input.warnings = warnings;
    input.dryRun = dryRun;
    input.verbose = verbose;
    input.rememberType = rememberType;
    input.jobs = jobs;
    if (offerFetch) input.confirmFetch = confirmBuildFetch(yes);
    auto result = projectOps::build(input, printProjectMessage);
    return result.exitCode;
}

// =============================================================================
// Subcommand: run
// =============================================================================

static void printRunHelp() {
    cout << "Usage: trusscli run [options]\n"
         << "\n"
         << "Build and launch the TrussC project in the current directory.\n"
         << "Default: native build + launch. Use --web / --android / --ios to\n"
         << "cross-compile and launch on the appropriate target.\n"
         << "\n"
         << "Missing cached sources: list downloads and ask [Y/n], then run update.\n"
         << "Without a terminal on stdin, use --yes or run trusscli update first.\n"
         << "\n"
         << "Options:\n"
         << "      --web                  Build WASM and serve on localhost\n"
         << "      --host [addr]          With --web: listen on all interfaces, or only addr\n"
         << "                            Native runs warn and ignore this option\n"
         << "      --android              Build, adb install, and launch    [not yet implemented]\n"
         << "      --ios                  Build and run in iOS Simulator    [not yet implemented]\n"
         << "      --session <backend>    Launch inside a display session (Linux, no desktop).\n"
         << "                             Backends: labwc, x11. Example: --session labwc\n"
         << "                             x11 errors if the display :0 socket or lock file already exists.\n"
         << "      --debug                Debug configuration (-O0 -g)\n"
         << "      --relwithdebinfo       RelWithDebInfo configuration (-O2 -g)\n"
         << "      --release              Release configuration (-O3, no debug info)\n"
         << "                            Native: remember type flags; otherwise reuse the saved type (default RelWithDebInfo).\n"
         << "      --mcp                  Enable MCP development tools for this build\n"
         << "      --warnings             Enable -Wall -Wextra on your app's sources\n"
         << "  -y, --yes                  Download missing versions/addons without asking\n"
         << "  -j, --jobs <N>             Run at most N compile jobs at once\n"
         << "      --verbose              Show the full build output on screen\n"
         << "  -p, --path <path>          Operate on a specific project path\n"
         << "  -h, --help                 Show this help\n"
         << "\n"
         << "Only the build is shortened (see 'trusscli build --help'); the app's own\n"
         << "output is not filtered.\n";
}

static int cmdRun(const vector<string>& args) {
    string explicitPath;
    string target; // "", "web", "android", "ios"
    string host = "127.0.0.1";
    bool hostSpecified = false;
    string session; // display session backend: "labwc", "x11", ""
    string buildType;  // "" = default; else Debug/Release/RelWithDebInfo
    bool mcp = false;
    bool warnings = false;
    bool verbose = false;   // full build output on screen
    bool yes = false;
    int jobs = 0;           // 0 = not given

    auto needValue = [&](size_t& i, const string& opt, string& out) -> bool {
        if (i + 1 >= args.size()) {
            cerr << "Error: " << opt << " requires a value\n";
            return false;
        }
        out = args[++i];
        return true;
    };

    for (size_t i = 0; i < args.size(); ++i) {
        const int jobsFlag = parseJobsFlag(args, i, jobs);
        if (jobsFlag < 0) return 1;
        if (jobsFlag > 0) continue;
        const string& a = args[i];
        if (a == "-h" || a == "--help") { printRunHelp(); return 0; }
        else if (a == "-y" || a == "--yes") yes = true;
        else if (a == "--verbose")  verbose = true;
        else if (a == "--web")      target = "web";
        else if (a == "--host") {
            hostSpecified = true;
            host = "0.0.0.0";
            if (i + 1 < args.size() && !args[i + 1].empty() && args[i + 1][0] != '-') {
                host = args[++i];
            }
        }
        else if (a == "--android")  target = "android";
        else if (a == "--ios")      target = "ios";
        else if (a == "--session") {
            if (!needValue(i, a, session)) return 1;
            if (session != "labwc" && session != "x11") {
                cerr << "Error: unknown session backend '" << session << "'\n"
                     << "Available: labwc, x11\n";
                return 1;
            }
        }
        else if (const char* bt = buildTypeForFlag(a)) {
            if (!buildType.empty() && buildType != bt) {
                cerr << "Error: conflicting build-type flags "
                        "(--debug / --release / --relwithdebinfo are mutually exclusive)\n";
                return 1;
            }
            buildType = bt;
        }
        else if (a == "--mcp") mcp = true;
        else if (a == "--warnings") warnings = true;
        else if (a == "-p" || a == "--path") {
            if (!needValue(i, a, explicitPath)) return 1;
        }
        else {
            cerr << "Error: unknown option '" << a << "'\n"
                 << "Run 'trusscli run --help' for usage.\n";
            return 1;
        }
    }

    if (hostSpecified && target != "web") {
        cerr << "Warning: --host is only valid with --web; ignoring it.\n";
    }

    if (target.empty()) {
        projectOps::RunInput input;
        input.build.update.projectPath = explicitPath;
        input.build.update.executablePath = getExecutablePath();
        input.build.update.addonLookup = registryAddonLookup();
        if (!verbose) input.build.update.configureOutput = projectConfigureOutput();
        input.build.buildType = buildType;
        input.build.mcp = mcp;
        input.build.warnings = warnings;
        input.build.verbose = verbose;
        input.build.jobs = jobs;
        input.build.confirmFetch = confirmBuildFetch(yes);
        input.session = session;
        input.inheritOutput = true;
        return projectOps::run(input, printProjectMessage).exitCode;
    }

    string projectPath = explicitPath.empty() ? autoDetectProjectRoot("") : explicitPath;
    if (projectPath.empty()) {
        cerr << "Error: not inside a TrussC project.\n"
             << "Use 'trusscli run -p <path>' or run from inside a project.\n";
        return 1;
    }

    string projectName = sanitizeProjectName(fs::canonical(projectPath).filename().string());

    // Android / iOS: not yet implemented — check before building
    if (target == "android") {
        cerr << "Error: 'run --android' is not yet implemented (adb install + launch).\n"
             << "For now, build with 'trusscli build --android' and deploy manually.\n"
             << "See https://github.com/TrussC-org/TrussC/issues/24\n";
        return 1;
    }
    if (target == "ios") {
        cerr << "Error: 'run --ios' is not yet implemented (xcrun simctl).\n"
             << "For now, build with 'trusscli build --ios' and run from Xcode.\n"
             << "See https://github.com/TrussC-org/TrussC/issues/24\n";
        return 1;
    }

    // --- Build phase ---
    vector<string> buildArgs;
    if (!target.empty()) buildArgs.push_back("--" + target);
    if (!buildType.empty()) {
        // Forward as the matching flag (Debug -> --debug, etc.).
        string flag = buildType;
        transform(flag.begin(), flag.end(), flag.begin(), ::tolower);
        buildArgs.push_back("--" + flag);
    }
    if (mcp) buildArgs.push_back("--mcp");
    if (warnings) buildArgs.push_back("--warnings");
    if (verbose) buildArgs.push_back("--verbose");
    if (yes) buildArgs.push_back("--yes");
    if (jobs > 0) { buildArgs.push_back("-j"); buildArgs.push_back(to_string(jobs)); }
    if (!explicitPath.empty()) { buildArgs.push_back("-p"); buildArgs.push_back(explicitPath); }

    int buildRc = cmdBuild(buildArgs);
    if (buildRc != 0) return buildRc;

    cout << "\n";

    // --- Launch phase ---

    // Web: use emrun or python http.server
    if (target == "web") {
        string htmlPath = projectPath + "/bin/" + projectName + ".html";
        if (!fs::exists(htmlPath)) {
            cerr << "Error: built HTML not found at " << htmlPath << "\n";
            return 1;
        }
        cout << "Launching web server for " << htmlPath << " ...\n";
        auto printNetworkUrl = [&](int port) {
            if (host == "localhost" || isLoopback(host)) return;
            vector<string> addresses;
            if (host == "0.0.0.0" || host == "::") {
                // One line per usable address, like Vite; no guessing which adapter is the LAN.
                for (const auto& entry : listNetworkInterfaces()) {
                    if (entry.isUp && !entry.isLoopback && !isLinkLocal(entry.address)
                        && entry.isIPv4 == (host == "0.0.0.0")) {
                        addresses.push_back(entry.address);
                    }
                }
            } else {
                addresses.push_back(host);
            }
            for (auto address : addresses) {
                if (address.find(':') != string::npos) address = "[" + address + "]";
                cout << "Network: http://" << address << ":" << port << "/"
                     << projectName << ".html\n";
            }
            cout << flush;
        };
        // Try emrun first (Emscripten's built-in server)
        auto [emrunCode, emrunOut] = captureCommand(TC_WHICH " emrun 2>" TC_DEV_NULL);
        if (emrunCode == 0 && !emrunOut.empty()) {
            printNetworkUrl(6931);
            return runInherited({"emrun", "--hostname", host, htmlPath});
        }
        // Fallback: python3 http.server
        cout << "emrun not found, using python3 http.server ...\n";
        string binDir = projectPath + "/bin";
        cout << "Open http://localhost:8000/" << projectName << ".html in your browser.\n";
        printNetworkUrl(8000);
        return runInherited({"python3", "-m", "http.server", "8000", "--bind", host, "-d", binDir});
    }
    return 1;
}

// =============================================================================
// Subcommand: dist
// =============================================================================

static void printDistHelp() {
    cout << "Usage: trusscli dist [options]\n"
         << "\n"
         << "Package the TrussC project in the current directory so it runs on another\n"
         << "machine: a self-contained folder in dist/, optionally archived.\n"
         << "\n"
         << "Options:\n"
         << "      --release              Build as Release instead of RelWithDebInfo (no symbols)\n"
         << "      --archive, --zip       Also write a zip (Windows/macOS) or tar.gz (Linux)\n"
         << "      --installer            Also build an installer: <package>-setup.exe with NSIS\n"
         << "                             (Windows; 'winget install NSIS.NSIS'), or a package for\n"
         << "                             the Linux distribution it runs on (pacman on Arch and\n"
         << "                             derivatives, .deb on Debian/Ubuntu and derivatives)\n"
         << "                             macOS: a signed .pkg installing to /Applications\n"
         << "      --notarize             macOS: Developer ID sign, notarize, staple and verify\n"
         << "      --sign-identity <id>   Developer ID Application name or SHA-1 (macOS)\n"
         << "      --installer-identity <id> Developer ID Installer name or SHA-1 (macOS)\n"
         << "      --notary-profile <name> Keychain profile (macOS; default: AC_PASSWORD)\n"
         << "      --no-build             Package the existing build (refuses a Debug build)\n"
         << "      --dry-run              List what would go into the package, change nothing\n"
         << "      --init                 Write a dist.json template (never overwrites) and stop\n"
         << "  -o, --output <dir>         Output folder (default: dist/ in the project)\n"
         << "      --app-name <name>      With --init: no question; otherwise overrides dist.json\n"
         << "      --app-version <x.y.z>  Same, for the version (a leading 'v' is dropped)\n"
         << "      --app-author <name>    Same, for the author\n"
         << "  -j, --jobs <N>             As in 'trusscli build'\n"
         << "      --verbose              As in 'trusscli build'\n"
         << "  -p, --path <path>          Operate on a specific project path\n"
         << "  -h, --help                 Show this help\n"
         << "\n"
         << "The package is <name>-<version>-<platform>-<arch>/ with the executable, bin/data\n"
         << "(minus dist.json \"exclude\"), dist.json \"include\" entries, the VC++ runtime\n"
         << "DLLs the app imports (Windows), licenses/ and THIRD_PARTY_NOTICES.txt.\n"
         << "Windows .pdb symbols go to <name>-<version>-<platform>-<arch>-symbols/, beside it.\n"
         << "On macOS bin/data goes into the bundle's Contents/Resources/data and the bundle\n"
         << "is signed ad hoc unless --notarize is given. --installer writes a signed .pkg\n"
         << "that installs the app to /Applications. Signing may show a keychain dialog\n"
         << "asking to allow access to the key. Identities come from --sign-identity /\n"
         << "--installer-identity, then TRUSSC_SIGN_IDENTITY / TRUSSC_INSTALLER_IDENTITY,\n"
         << "then detection in the keychain. The profile comes from --notary-profile,\n"
         << "then TRUSSC_NOTARY_PROFILE, then AC_PASSWORD. Store credentials once with:\n"
         << "  xcrun notarytool store-credentials AC_PASSWORD --apple-id <your Apple ID> --team-id <team ID>\n"
         << "(it asks for an app-specific password). Never put credentials or identities\n"
         << "in dist.json. Its optional entitlements path is relative to the project;\n"
         << "the default allows camera and microphone access declared by core.\n"
         << "On Linux <platform> is the distribution it was built on (arch, ubuntu24.04, ...):\n"
         << "the app uses that distribution's shared libraries and runs where they match.\n"
         << "A Linux package installs the app to /opt/<package>/ with a Start menu entry,\n"
         << "and the package manager installs the libraries it needs.\n"
         << "\n"
         << "Settings come from dist.json in the project folder (optional; see --init):\n"
         << "name, version, author, eulaFile, entitlements, include, exclude, licenses, and installer\n"
         << "(showEula, showNotices). Your license terms (eulaFile, or EULA.txt in the\n"
         << "project folder) go into the package as EULA.txt. The Windows installer asks\n"
         << "about shortcuts and starting at login.\n"
         << "trusscli collects the license files it finds; checking them is up to you.\n"
         << "More: docs/guides/DISTRIBUTION.md\n";
}

static bool stdinIsTty() {
#ifdef _WIN32
    return _isatty(_fileno(stdin)) != 0;
#else
    return isatty(STDIN_FILENO) != 0;
#endif
}

// The project's addons (addons.make) with their dependencies, and their folders.
static vector<pair<string, fs::path>> projectAddonDirs(const string& project, const string& root) {
    return projectOps::projectAddonDirs(project, root);
}

#ifdef __APPLE__
static volatile sig_atomic_t distInterrupts = 0;
static void distInterrupt(int) {
    distInterrupts = distInterrupts < 2 ? distInterrupts + 1 : 2;
}

// Convert terminal interrupts into the same cancellation used by the GUI.
class DistInterruptScope {
public:
    projectOps::CancelHandle cancel;
    DistInterruptScope() {
        distInterrupts = 0;
        struct sigaction action = {};
        action.sa_handler = distInterrupt;
        sigemptyset(&action.sa_mask);
        sigaction(SIGINT, &action, &previous_);
        watcher_ = thread([this] {
            while (!finished_) {
                if (distInterrupts > 0) cancel.requestStop();
                if (distInterrupts > 1) cancel.forceStop();
                this_thread::sleep_for(chrono::milliseconds(20));
            }
        });
    }
    ~DistInterruptScope() {
        finished_ = true;
        watcher_.join();
        sigaction(SIGINT, &previous_, nullptr);
    }
private:
    struct sigaction previous_ = {};
    atomic<bool> finished_{false};
    thread watcher_;
};
#endif

static int cmdDist(const vector<string>& args) {
    string explicitPath, outputDir, appName, appVersion, appAuthor;
    bool appAuthorGiven = false;  // --app-author "" is a valid (empty) author
    bool release = false, archive = false, noBuild = false, dryRun = false, init = false, verbose = false;
    bool installer = false, notarize = false;
    string signIdentity, installerIdentity, notaryProfile;
    int jobs = 0;

    auto needValue = [&](size_t& i, const string& opt, string& out) -> bool {
        if (i + 1 >= args.size()) {
            cerr << "Error: " << opt << " requires a value\n";
            return false;
        }
        out = args[++i];
        return true;
    };
    for (size_t i = 0; i < args.size(); ++i) {
        const int jobsFlag = parseJobsFlag(args, i, jobs);
        if (jobsFlag < 0) return 1;
        if (jobsFlag > 0) continue;
        const string& a = args[i];
        if (a == "-h" || a == "--help") { printDistHelp(); return 0; }
        else if (a == "--release") release = true;
        else if (a == "--archive" || a == "--zip") archive = true;
        else if (a == "--no-build") noBuild = true;
        else if (a == "--dry-run") dryRun = true;
        else if (a == "--init") init = true;
        else if (a == "--verbose") verbose = true;
        else if (a == "--installer") installer = true;
        else if (a == "--notarize" || a == "--sign-identity" || a == "--installer-identity" || a == "--notary-profile") {
#ifndef __APPLE__
            cerr << "Error: " << a << " is macOS only\n";
            return 1;
#else
            if (a == "--notarize") notarize = true;
            else if (a == "--sign-identity") {
                if (!needValue(i, a, signIdentity)) return 1;
            } else if (a == "--installer-identity") {
                if (!needValue(i, a, installerIdentity)) return 1;
            } else if (!needValue(i, a, notaryProfile)) return 1;
#endif
        }
        else if (a == "--web" || a == "--android" || a == "--ios") {
            cerr << "Error: dist packages the native build only; " << a << " is not supported yet.\n";
            return 1;
        }
        else if (a == "-o" || a == "--output") { if (!needValue(i, a, outputDir)) return 1; }
        else if (a == "--app-name") { if (!needValue(i, a, appName)) return 1; }
        else if (a == "--app-version") { if (!needValue(i, a, appVersion)) return 1; }
        else if (a == "--app-author") {
            if (!needValue(i, a, appAuthor)) return 1;
            appAuthorGiven = true;
        }
        else if (a == "-p" || a == "--path") { if (!needValue(i, a, explicitPath)) return 1; }
        else {
            cerr << "Error: unknown option '" << a << "'\n"
                 << "Run 'trusscli dist --help' for usage.\n";
            return 1;
        }
    }

    projectOps::DistInput input;
    input.build.update.projectPath = explicitPath;
    input.build.update.executablePath = getExecutablePath();
    input.build.update.addonLookup = registryAddonLookup();
    if (!verbose) input.build.update.configureOutput = projectConfigureOutput();
    input.build.jobs = jobs;
    input.build.verbose = verbose;
    input.outputDir = outputDir;
    input.appName = appName;
    input.appVersion = appVersion;
    input.appAuthor = appAuthor;
    input.appAuthorGiven = appAuthorGiven;
    input.release = release;
    input.archive = archive;
    input.noBuild = noBuild;
    input.dryRun = dryRun;
    input.installer = installer;
    input.notarize = notarize;
    input.signIdentity = signIdentity;
    input.installerIdentity = installerIdentity;
    input.notaryProfile = notaryProfile;
    input.inheritOutput = true;
    input.init = init;
    if (stdinIsTty() && stdoutIsTty()) input.prompt = promptString;
#ifdef __APPLE__
    if (notarize) {
        DistInterruptScope interrupts;
        input.build.cancel = &interrupts.cancel;
        return projectOps::dist(input, printProjectMessage).exitCode;
    }
#endif
    return projectOps::dist(input, printProjectMessage).exitCode;
}

// =============================================================================
// Subcommand: completion
// =============================================================================

static const char* kZshCompletion = R"ZSH(#compdef trusscli

_trusscli() {
    local -a commands addon_commands
    commands=(
        'new:Create a new project'
        'cp:Copy an existing project'
        'update:Regenerate build files'
        'upgrade:Upgrade TrussC (git pull + rebuild)'
        'addon:Manage addons'
        'info:Show project / framework info'
        'doctor:Check development environment'
        'clean:Delete build directories'
        'build:Build the project'
        'run:Build and launch the project'
        'dist:Package the project to run on another machine'
        'version:Show version (trusscli + current TrussC)'
        'completion:Generate shell completion script'
    )
    addon_commands=(
        'list:List addons'
        'add:Add addons to the project'
        'remove:Remove addons from the project'
        'clone:Clone addons from the registry'
        'pull:Update addons via git pull'
        'search:Search the addon registry'
    )

    if (( CURRENT == 2 )); then
        _describe 'command' commands
        return
    fi

    case "$words[2]" in
        addon)
            if (( CURRENT == 3 )); then
                _describe 'addon command' addon_commands
            elif (( CURRENT >= 4 )); then
                case "$words[3]" in
                    add|remove)
                        local -a addons
                        addons=(${(f)"$(ls -d addons/tcx* 2>/dev/null | xargs -n1 basename 2>/dev/null)"})
                        if [[ -n "$addons" ]]; then
                            _describe 'addon' addons
                        fi
                        ;;
                    clone|search)
                        # Names come from the registry (and bundled list).
                        # --cached uses the on-disk registry cache for fast Tab
                        # response; first-time use seeds the cache via network.
                        local -a registry_names
                        registry_names=(${(f)"$(trusscli addon list --names --remote --cached 2>/dev/null)"})
                        if [[ -n "$registry_names" ]]; then
                            _describe 'addon' registry_names
                        fi
                        ;;
                esac
            fi
            ;;
        new)
            _arguments '--verbose[Show the full CMake configure output]' \
                '--web[Enable Web build]' '--android[Enable Android build]' '--ios[Enable iOS build]' \
                '--ide[IDE type]:type:(vscode cursor xcode vs cmake)' \
                '*-a[Add an addon]:addon:' '*--addon[Add an addon]:addon:' \
                '*--addons[Add addons]:addons:' '--tc-root[TrussC root]:path:_files -/' \
                '*:project path:_files -/'
            ;;
        cp)
            case "$words[CURRENT-1]" in
                --tc-root)
                    _files -/
                    return
                    ;;
                --ide)
                    compadd vscode cursor xcode vs cmake
                    return
                    ;;
            esac
            local -a cp_opts
            cp_opts=('-n:Dry run' '--dry-run:Dry run' '--no-git:Use built-in skip list'
                     '--web:Enable web' '--android:Enable android' '--ios:Enable ios'
                     '--ide:IDE type' '--tc-root:TrussC root')
            _describe 'option' cp_opts
            _files -/
            ;;
        update|build|run|clean|dist)
            case "$words[CURRENT-1]" in
                -p|--path|--tc-root)
                    _files -/
                    return
                    ;;
                --ide)
                    compadd vscode cursor xcode vs cmake
                    return
                    ;;
                --graphics)
                    compadd default d3d11 opengl gles metal vulkan
                    return
                    ;;
                --session)
                    compadd labwc x11
                    return
                    ;;
            esac
            local -a opts
            case "$words[2]" in
                dist)   opts=('--release:Release build' '--archive:Also write a zip / tar.gz' '--installer:Also build an installer (signed .pkg, setup.exe, pacman package or .deb)' '--notarize:Sign and notarize (macOS)' '--sign-identity:Developer ID Application identity' '--installer-identity:Developer ID Installer identity' '--notary-profile:Notary keychain profile' '--zip:Also write a zip / tar.gz' '--no-build:Package the existing build' '--dry-run:List the package contents only' '--init:Write a dist.json template' '-o:Output folder' '--output:Output folder' '--app-name:App name' '--app-version:App version' '--app-author:App author' '-j:Parallel jobs' '--jobs:Parallel jobs' '--verbose:Full build output' '-p:Project path' '--path:Project path') ;;
                update) opts=('--verbose:Full configure output' '-p:Project path' '--path:Project path' '--web:Enable web' '--android:Enable android' '--ios:Enable ios' '--no-web:Disable web' '--no-android:Disable android' '--no-ios:Disable ios' '--graphics:Graphics backend' '--ide:IDE type' '--tc-root:TrussC root') ;;
                build)  opts=('--web:Web build' '--android:Android build' '--ios:iOS build' '--debug:Debug build type' '--relwithdebinfo:RelWithDebInfo build type' '--release:Release build type' '--clean:Clean first' '--dry-run:Print cmake commands only' '--mcp:MCP development build' '--warnings:Enable -Wall -Wextra' '-j:Parallel jobs' '--jobs:Parallel jobs' '-p:Project path' '--path:Project path') ;;
                run)    opts=('--web:Web' '--android:Android' '--ios:iOS' '--session:Display session' '--debug:Debug build type' '--relwithdebinfo:RelWithDebInfo build type' '--release:Release build type' '--mcp:MCP development build' '--warnings:Enable -Wall -Wextra' '-j:Parallel jobs' '--jobs:Parallel jobs' '-p:Project path' '--path:Project path') ;;
                clean)  opts=('--all:Delete all build dirs' '-p:Project path' '--path:Project path') ;;
            esac
            _describe 'option' opts
            ;;
        info)
            if (( CURRENT == 3 )); then
                local -a sections
                sections=('project' 'targets' 'addons' 'licenses' 'all')
                _describe 'section' sections
            fi
            ;;
        completion)
            if (( CURRENT == 3 )); then
                _describe 'shell' '(zsh bash)'
            fi
            ;;
    esac
}

compdef _trusscli trusscli
)ZSH";

static const char* kBashCompletion = R"BASH(
_trusscli() {
    local cur prev words cword
    _init_completion 2>/dev/null || {
        COMPREPLY=()
        cur="${COMP_WORDS[COMP_CWORD]}"
        prev="${COMP_WORDS[COMP_CWORD-1]}"
        cword=$COMP_CWORD
    }

    if [[ $cword -eq 1 ]]; then
        COMPREPLY=($(compgen -W "new cp update upgrade addon info doctor clean build run dist version completion" -- "$cur"))
        return
    fi

    case "${COMP_WORDS[1]}" in
        addon)
            if [[ $cword -eq 2 ]]; then
                COMPREPLY=($(compgen -W "list add remove clone pull search" -- "$cur"))
            elif [[ $cword -ge 3 ]]; then
                case "${COMP_WORDS[2]}" in
                    add|remove)
                        local addons=$(ls -d addons/tcx* 2>/dev/null | xargs -n1 basename 2>/dev/null)
                        COMPREPLY=($(compgen -W "$addons" -- "$cur"))
                        ;;
                    clone|search)
                        local names=$(trusscli addon list --names --remote --cached 2>/dev/null)
                        COMPREPLY=($(compgen -W "$names" -- "$cur"))
                        ;;
                esac
            fi
            ;;
        new)
            if [[ $cur == -* ]]; then
                COMPREPLY=($(compgen -W "--verbose --web --android --ios --ide -a --addon --addons --tc-root" -- "$cur"))
            else
                COMPREPLY=($(compgen -d -- "$cur"))
            fi
            ;;
        cp)
            case "$prev" in
                --ide) COMPREPLY=($(compgen -W "vscode cursor xcode vs cmake" -- "$cur")); return ;;
                --tc-root) COMPREPLY=($(compgen -d -- "$cur")); return ;;
            esac
            if [[ $cur == -* ]]; then
                COMPREPLY=($(compgen -W "-n --dry-run --no-git --web --android --ios --ide --tc-root" -- "$cur"))
            else
                COMPREPLY=($(compgen -d -- "$cur"))
            fi
            ;;
        update|build|run|clean|dist)
            case "$prev" in
                -p|--path|--tc-root|-o|--output)
                    COMPREPLY=($(compgen -d -- "$cur"))
                    return
                    ;;
                --ide)
                    COMPREPLY=($(compgen -W "vscode cursor xcode vs cmake" -- "$cur"))
                    return
                    ;;
                --graphics)
                    COMPREPLY=($(compgen -W "default d3d11 opengl gles metal vulkan" -- "$cur"))
                    return
                    ;;
                --session)
                    COMPREPLY=($(compgen -W "labwc x11" -- "$cur"))
                    return
                    ;;
            esac
            case "${COMP_WORDS[1]}" in
                update) COMPREPLY=($(compgen -W "--verbose -p --path --web --android --ios --no-web --no-android --no-ios --graphics --ide --tc-root" -- "$cur")) ;;
                build)  COMPREPLY=($(compgen -W "--web --android --ios --debug --relwithdebinfo --release --clean --dry-run --mcp --warnings -j --jobs -p --path" -- "$cur")) ;;
                run)    COMPREPLY=($(compgen -W "--web --android --ios --session --debug --relwithdebinfo --release --mcp --warnings -j --jobs -p --path" -- "$cur")) ;;
                clean)  COMPREPLY=($(compgen -W "--all -p --path" -- "$cur")) ;;
                dist)   COMPREPLY=($(compgen -W "--release --archive --zip --installer --notarize --sign-identity --installer-identity --notary-profile --no-build --dry-run --init -o --output --app-name --app-version --app-author -j --jobs --verbose -p --path" -- "$cur")) ;;
            esac
            ;;
        info)
            if [[ $cword -eq 2 ]]; then
                COMPREPLY=($(compgen -W "project targets addons licenses all --json --format" -- "$cur"))
            fi
            ;;
        completion)
            if [[ $cword -eq 2 ]]; then
                COMPREPLY=($(compgen -W "zsh bash" -- "$cur"))
            fi
            ;;
    esac
}

complete -o default -F _trusscli trusscli
)BASH";

static int cmdCompletion(const vector<string>& args) {
    if (args.empty() || args[0] == "-h" || args[0] == "--help") {
        cout << "Usage: trusscli completion <shell>\n"
             << "\n"
             << "Generate shell completion script. Add to your shell config:\n"
             << "\n"
             << "  # zsh (~/.zshrc)\n"
             << "  eval \"$(trusscli completion zsh)\"\n"
             << "\n"
             << "  # bash (~/.bashrc)\n"
             << "  eval \"$(trusscli completion bash)\"\n";
        return args.empty() ? 1 : 0;
    }
    if (args[0] == "zsh") {
        cout << kZshCompletion;
        return 0;
    }
    if (args[0] == "bash") {
        cout << kBashCompletion;
        return 0;
    }
    cerr << "Error: unknown shell '" << args[0] << "'. Available: zsh, bash\n";
    return 1;
}

// =============================================================================
// Top-level help
// =============================================================================

static void printTopHelp() {
    cout << "trusscli — TrussC project tool\n"
         << "\n"
         << "Usage:\n"
         << "  trusscli <command> [options]\n"
         << "  trusscli                       Launch the GUI (TrussC Project Generator)\n"
         << "\n"
         << "Commands:\n"
         << "  new <path>                     Create a new project at <path>\n"
         << "  cp <src> <dst>                 Copy an existing project to <dst>\n"
         << "  use <spec>                     Select a shared TrussC version\n"
         << "  use-local <path>               Select a local TrussC checkout\n"
         << "  update                         Regenerate build files for the project in CWD\n"
         << "  upgrade                        Upgrade TrussC (git pull + rebuild trusscli)\n"
         << "  addon <command>                Manage addons: list, add, add-local, remove, clone, pull, search\n"
         << "  cache <command>                Manage cached versions: list, remove, autoremove, clear\n"
         << "  cache remove <spec>            Remove one cached TrussC version\n"
         << "  cache remove --addon <spec>    Remove one cached external addon version\n"
         << "  info [section]                 Show project / framework info\n"
         << "  doctor                         Check development environment\n"
         << "  clean                          Delete build directories\n"
         << "  build                          Build the project\n"
         << "  run                            Build and launch the project\n"
         << "  dist                           Package the project to run on another machine\n"
         << "  version                        Show version (trusscli + current TrussC)\n"
         << "\n"
         << "Common options (per subcommand):\n"
         << "  -p, --path <path>              Operate on a specific project path\n"
         << "      --tc-root <path>           Path to TrussC root directory\n"
         << "  -h, --help                     Show command-specific help\n"
         << "  -v, --version                  Show version (trusscli + current TrussC)\n"
         << "\n"
         << "Examples:\n"
         << "  trusscli new myApp                        Create ./myApp\n"
         << "  trusscli new ./apps/myApp --web           Create with Web build enabled\n"
         << "  trusscli new myApp -a tcxOsc -a tcxIME    With addons\n"
         << "  trusscli addon add tcxOsc                 Add an addon to existing project\n"
         << "  trusscli addon remove tcxOsc              Remove an addon\n"
         << "  trusscli addon clone tcxGPT               Download an addon from the registry\n"
         << "  trusscli update                           Regenerate the project in CWD\n"
         << "  trusscli update -p ./apps/myApp           Regenerate a specific project\n"
         << "\n"
         << "Run 'trusscli <command> --help' for command-specific help.\n";
}

// =============================================================================
// main: subcommand dispatch
// =============================================================================

#ifdef _WIN32
// Private helper entry point; not part of the CLI help or project-ops API.
int trusscliInternalCtrlBreak(const char* argument);
#endif

int main(int argc, char* argv[]) try {
#ifdef _WIN32
    if (argc >= 2 && strcmp(argv[1], "--internal-ctrl-break") == 0)
        return argc == 3 ? trusscliInternalCtrlBreak(argv[2]) : 1;
#endif
    projectOps::ScopedDiagnostics consoleDiagnostics(printProjectMessage);
#ifdef _WIN32
    // Best effort: an earlier process may still have the old image locked.
    const fs::path exePath = runningExecutablePath();
    if (!exePath.empty()) {
        fs::path oldPath = exePath;
        oldPath += ".old";
        error_code ec;
        fs::remove(oldPath, ec);
        // A tools/ copy can become a symlink to tools/bin after upgrading.
        if (exePath.filename() == "trusscli.exe" &&
            exePath.parent_path().filename() == "bin" &&
            exePath.parent_path().parent_path().filename() == "tools") {
            fs::remove(exePath.parent_path().parent_path() / "trusscli.exe.old", ec);
        }
    }
#endif
    vector<string> args(argv + 1, argv + argc);

    // No args → launch the GUI (TrussC Project Generator)
    if (args.empty()) {
        #ifdef __linux__
        const char* display = std::getenv("DISPLAY");
        const char* wayland = std::getenv("WAYLAND_DISPLAY");
        if ((!display || display[0] == '\0') &&
            (!wayland || wayland[0] == '\0')) {
            cerr << "Error: no display server found "
                 << "(DISPLAY and WAYLAND_DISPLAY are unset).\n"
                 << "Run 'trusscli --help' for CLI usage.\n";
            return 1;
        }
        #endif
        warnIfVersionDrift(autoDetectTcRoot());
        ProjectGenerator::runChildrenHidden = true;
        WindowSettings settings;
        settings.title = "TrussC Project Generator";
        settings.width = 500;
        settings.height = 600;
        return runApp<tcApp>(settings);
    }

    // Top-level help (also accept bare `help` for friendliness)
    const string& first = args[0];
    if (first == "-h" || first == "--help" || first == "help") {
        printTopHelp();
        return 0;
    }
    if (first == "-v" || first == "--version" || first == "version") {
        for (size_t i = 1; i < args.size(); ++i) {
            if (args[i] == "-h" || args[i] == "--help") {
                printVersionHelp();
                return 0;
            }
        }
        printVersion();
        return 0;
    }

    // Nudge the user to re-sync when the TrussC source drifted from the revision
    // trusscli was built from. Skipped for commands that either report this
    // themselves (doctor), act on it (upgrade), or must keep output machine-clean
    // (completion).
    if (first != "cache" && first != "upgrade" && first != "doctor" && first != "completion") {
        warnIfVersionDrift(autoDetectTcRoot());
    }

    // On Windows, make sure `cmake` is resolvable before any subcommand that
    // spawns or probes it (build/run/upgrade/doctor). No-op if already on PATH.
    ensureCMakeOnPath();

    // Dispatch
    vector<string> subArgs(args.begin() + 1, args.end());
    if ((first == "info" || first == "doctor" || first == "addon") &&
        find(subArgs.begin(), subArgs.end(), "--help") == subArgs.end() &&
        find(subArgs.begin(), subArgs.end(), "-h") == subArgs.end()) {
        auto flag = find(subArgs.begin(), subArgs.end(), "--tc-root");
        if (flag != subArgs.end() && flag + 1 != subArgs.end()) {
            string project = autoDetectProjectRoot("");
            for (size_t i = 0; i + 1 < subArgs.size(); ++i) {
                if (subArgs[i] == "-p" || subArgs[i] == "--path") project = subArgs[i + 1];
            }
            if (!project.empty()) {
                auto* savedOutput = cout.rdbuf(cerr.rdbuf());
                int rc = cmdUse({*(flag + 1), "-p", project}, true);
                cout.rdbuf(savedOutput);
                if (rc) return rc;
                // Legacy addon clone/pull still consume the explicit root.
                if (first != "addon") subArgs.erase(flag, flag + 2);
            }
        }
    }
    if (first == "cache") return trusscVersion::cacheCommand(subArgs);
    if (first == "new")     return cmdNew(subArgs);
    if (first == "cp")      return cmdCp(subArgs);
    if (first == "update")  return cmdUpdate(subArgs);
    if (first == "use") return cmdUse(subArgs, false);
    if (first == "use-local") return cmdUse(subArgs, true);
    if (first == "upgrade") return cmdUpgrade(subArgs);
    if (first == "addon")  return cmdAddon(subArgs);
    if (first == "info")   return cmdInfo(subArgs);
    if (first == "doctor") return cmdDoctor(subArgs);
    if (first == "clean")  return cmdClean(subArgs);
    if (first == "build")      return cmdBuild(subArgs);
    if (first == "run")        return cmdRun(subArgs);
    if (first == "dist")       return cmdDist(subArgs);
    if (first == "completion") return cmdCompletion(subArgs);

    cerr << "Error: unknown command '" << first << "'\n"
         << "Run 'trusscli --help' for usage.\n";
    return 1;
} catch (const std::exception& e) {
    cerr << "Error: " << e.what() << "\n";
    return 1;
}
