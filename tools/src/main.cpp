#include "TrussC.h"
#include "Hub.h"
#include "EmbeddedLicenses.h"
#include "ProjectGenerator.h"
#include "ProjectOps.h"
#include "ProjectAddons.h"
#include "ProjectName.h"
#include "GeneratedFile.h"
#include "ProjectState.h"
#include "BuildSetup.h"
#include "BuildPreferences.h"
#include "VsDetector.h"
#include "BuildOutputFilter.h"
#include "ProcessCapture.h"
#include "RunMonitor.h"
#include "ProfileReport.h"
#include "Terminal.h"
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
#include <csignal>
#include <cerrno>
#include <thread>
#include <atomic>
#include <deque>
#include <mutex>
#ifndef _WIN32
#include <spawn.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <signal.h>
extern char** environ;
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

using projectOps::registryAddonLookup;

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

// Same five HEAD objects and separator as tools/CMakeLists.txt. Never inspect
// the working tree or a project's separately selected TrussC version.
static string queryTrusscliSourceId(const string& tcRoot) {
    return trusscVersion::trusscliSourceId(tcRoot);
}

static bool hasTrusscliSourceDrift(const string& tcRoot) {
    return trusscVersion::hasTrusscliSourceDrift(tcRoot, TRUSSCLI_VERSION, TRUSSCLI_SOURCE_ID);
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

    projectOps::CopyInput input;
    input.sourcePath = srcArg;
    input.destinationPath = dstArg;
    input.tcRoot = tcRoot;
    input.executablePath = getExecutablePath();
    input.ide = ideStr;
    input.web = web;
    input.android = android;
    input.ios = ios;
    input.dryRun = dryRun;
    input.noGit = noGit;
    return projectOps::copyProject(input, printProjectMessage).exitCode;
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
#ifdef __APPLE__
    const string script = tcRoot + "/tools/build_mac.command";
#else
    const string script = tcRoot + "/tools/build_linux.sh";
#endif
    vector<string> command{"/bin/bash", script, "--no-deps", "--non-interactive", "--no-launch"};
    if (jobs > 0) {
        command.push_back("--jobs");
        command.push_back(to_string(jobs));
    }
    rc = runInherited(command);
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

    projectOps::UpdateInput input;
    input.projectPath = projectPath;
    input.executablePath = getExecutablePath();
    input.configureOutput = projectConfigureOutput();
    auto result = projectOps::addAddons(input, requestedAddons, true, printProjectMessage);
    if (!result.success) cerr << "Error: " << result.failureReason << "\n";
    return result.success ? 0 : 1;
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

    projectOps::UpdateInput input;
    input.projectPath = projectPath;
    input.executablePath = getExecutablePath();
    input.configureOutput = projectConfigureOutput();
    auto result = projectOps::removeAddons(input, requestedAddons, printProjectMessage);
    if (!result.success) cerr << "Error: " << result.failureReason << "\n";
    return result.success ? 0 : 1;
}

// =============================================================================
// Addon registry
// =============================================================================

using AddonInfo = projectOps::RegistryEntry;
using projectOps::fetchRegistry;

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
    projectOps::UpdateInput input;
    input.projectPath = project;
    input.executablePath = getExecutablePath();
    input.configureOutput = projectConfigureOutput();
    auto result = projectOps::setAddonLocal(input, args[0], args[1] == "--clear" ? "" : args[1], printProjectMessage);
    if (!result.success) cerr << "Error: " << result.failureReason << "\n";
    return result.success ? 0 : 1;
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
    auto deps = projectOps::parseDependencies(meta["dependencies"]);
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
        auto result = projectOps::pullAddon(tcRoot, name, printProjectMessage, nullptr, true);
        if (!result.success) failures++;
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

// Defined with `pack` below; `info licenses` reports the same sources.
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
         << "  licenses                   License files 'trusscli pack' would collect (not in 'all')\n"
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
    return projectOps::readAddonSelection(projectPath);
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
        vector<string> configWarnings;
        const fs::path configPath = dist::configPath(projectDir, configWarnings);
        for (const string& warning : configWarnings) cerr << "Warning: " << warning << "\n";
        if (ifstream file{configPath, ios::binary}) {
            stringstream text;
            text << file.rdbuf();
            vector<string> warnings;
            string error;
            if (!dist::parseConfig(text.str(), config, warnings, error, configPath.filename().string())) {
                cerr << "Error: " << error << "\n";
                return 1;
            }
            for (const string& warning : warnings) cerr << "Warning: " << warning << "\n";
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

// Find the cmake binary. On macOS, PATH may not contain cmake when launched
// from Finder, so check common Homebrew paths as well.
static string findCMake() { return projectOps::findCMake(); }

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

    projectOps::UpdateInput input;
    input.projectPath = explicitPath;
    return projectOps::clean(input, cleanAll, printProjectMessage).exitCode;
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

static int cmdBuild(const vector<string>& args, bool rememberType = true, bool offerFetch = true, bool forRun = false) {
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
    if (result.updateAdvice) cerr << "Hint: " << result.updateAdvice.detail
        << " Try 'trusscli update', then " << (forRun ? "run" : "build") << " again.\n";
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
         << "      --android              Build, adb install, launch, and stream app logs\n"
         << "                            No adb/device: keep the APK, print its path, and exit 0.\n"
         << "                            Multiple devices: set ANDROID_SERIAL. Stop force-stops the app.\n"
         << "      --ios                  Not yet implemented; build --ios and run from Xcode\n"
         << "      --session <backend>    Launch inside a display session (Linux, no desktop).\n"
         << "                             Backends: labwc, x11. Example: --session labwc\n"
         << "                             x11 errors if the display :0 socket or lock file already exists.\n"
         << "      --debug                Debug configuration (-O0 -g)\n"
         << "      --relwithdebinfo       RelWithDebInfo configuration (-O2 -g)\n"
         << "      --release              Release configuration (-O3, no debug info)\n"
         << "                            Native: remember type flags; otherwise reuse the saved type (default RelWithDebInfo).\n"
         << "      --mcp                  Enable MCP development tools for this build\n"
         << "      --profile              Also open the profiler on Tab (implies --mcp; not with --release)\n"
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

static projectOps::CancelHandle* targetRunCancel = nullptr;

static void stopTargetRun(int) {
    if (targetRunCancel) targetRunCancel->requestStop();
}

static char liveProfilerLoop(projectOps::RunMonitor& monitor, const projectOps::ProfileReportInput& base,
                             projectOps::ProfileReportOptions& options, int seconds, bool allowTab,
                             const atomic<bool>* stop, bool* samplerStopped, int interval = 2);
static void interruptWatch(int);

static int cmdRun(const vector<string>& args) {
    string explicitPath;
    string target; // "", "web", "android", "ios"
    string host = "127.0.0.1";
    bool hostSpecified = false;
    string session; // display session backend: "labwc", "x11", ""
    string buildType;  // "" = default; else Debug/Release/RelWithDebInfo
    bool mcp = false;
    bool profile = false;   // console <-> profiler on Tab (implies --mcp)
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
        else if (a == "--profile") { profile = true; mcp = true; }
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

    if (target == "ios") {
        cerr << "Error: 'run --ios' is not yet implemented; use 'trusscli build --ios' and run from Xcode.\n";
        return 1;
    }
    string profileProjectName, profileBuildType = buildType;
    if (profile) {
        // The profiler is compiled out of Release (TC_PROFILER 0): refuse before the build, not after.
        if (!target.empty()) { cerr << "Error: --profile is for native runs only.\n"; return 1; }
        const string projectPath = explicitPath.empty() ? projectOps::detectProjectRoot() : explicitPath;
        if (projectPath.empty()) { cerr << "Error: not inside a TrussC project.\n"; return 1; }
        profileProjectName = sanitizeProjectName(fs::canonical(projectPath).filename().string());
        if (buildType.empty()) {
            // No flag: the remembered type is what the build folder was configured with.
            ifstream cache(projectOps::runMcpInfoPath(projectPath).parent_path() / "CMakeCache.txt");
            for (string line; getline(cache, line);)
                if (line.rfind("CMAKE_BUILD_TYPE:", 0) == 0 && line.find('=') != string::npos) profileBuildType = line.substr(line.find('=') + 1);
        }
        if (profileBuildType == "Release") {
            cerr << "Error: --profile needs a build with the profiler: use --relwithdebinfo (or --debug); --release has none"
                 << (buildType.empty() ? " (the remembered type is Release)" : "") << ".\n";
            return 1;
        }
    }
    {
        projectOps::RunInput input;
        if (target == "web") input.target = projectOps::RunTarget::Web;
        if (target == "android") input.target = projectOps::RunTarget::Android;
        input.host = host;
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
        // --profile: capture the app's output (the Hub's pipe path) so the profiler screen can hold it.
        shared_ptr<projectOps::RunMonitor> monitor;
        mutex heldMutex;
        deque<string> held;
        atomic<bool> profilerShown{false}, appDone{false};
        bool samplerStopped = false, samplerStarted = false;
        if (profile) {
            monitor = make_shared<projectOps::RunMonitor>();
            input.monitor = monitor;
            input.inheritOutput = false;
            input.mcpInfo = true;
        }
        auto output = [&](const string& text, projectOps::MessageKind kind) {
            if (profilerShown && kind != projectOps::MessageKind::Warning) {
                lock_guard lock(heldMutex);
                held.push_back(text);
                if (held.size() > 32768) held.pop_front();
                return;
            }
            printProjectMessage(text, kind);
        };
        projectOps::CancelHandle cancel;
        struct RestoreSignals {
            using Handler = void (*)(int);
            Handler interrupt = SIG_DFL;
            Handler terminate = SIG_DFL;
            bool active = false;
            ~RestoreSignals() {
                if (!active) return;
                std::signal(SIGINT, interrupt);
                std::signal(SIGTERM, terminate);
                targetRunCancel = nullptr;
            }
        } restore;
        if (!target.empty()) {
            targetRunCancel = &cancel;
            restore.interrupt = std::signal(SIGINT, stopTargetRun);
            restore.terminate = std::signal(SIGTERM, stopTargetRun);
            restore.active = true;
        }
        thread keys;
        void (*previousInterrupt)(int) = nullptr;
        if (profile) {
            // Ctrl+C reaches the app itself (same process group); trusscli only has to survive long
            // enough to restore the terminal when run() returns.
            previousInterrupt = std::signal(SIGINT, interruptWatch);
            keys = thread([&] {
                terminal::RawMode raw;
                projectOps::ProfileReportOptions options;
                options.styled = stdoutIsTty() && !getenv("NO_COLOR");
                projectOps::ProfileReportInput base;
                base.appName = profileProjectName;
                base.buildType = profileBuildType;
                while (!appDone) {
                    if (!samplerStarted && monitor->snapshot().state == projectOps::MonitorSnapshot::State::Connected) {
                        monitor->profileVisible(true, 5);
                        monitor->profileTreeVisible(true);
                        monitor->profileAction("start");
                        samplerStarted = true;
                        output("[profile] sampler on, 1000 Hz, 30 s window - press Tab for the profiler\n", projectOps::MessageKind::Output);
                    }
                    const auto key = terminal::readKey(200);
                    if (!key || *key != '\t' || !samplerStarted) continue;
                    profilerShown = true;
                    char reason = 0;
                    {
                        terminal::AlternateScreen screen;
                        reason = liveProfilerLoop(*monitor, base, options, 5, true, &appDone, &samplerStopped);
                    }
                    profilerShown = false;
                    deque<string> lines;
                    { lock_guard lock(heldMutex); lines.swap(held); }
                    if (reason == '\t' || reason == 0) {
                        size_t count = 0;
                        for (const auto& text : lines) count += static_cast<size_t>(std::count(text.begin(), text.end(), '\n'));
                        cout << "[profile] back to console; " << count << " lines arrived while you were away" << (count ? ":" : "") << "\n";
                    }
                    for (const auto& text : lines) printProjectMessage(text, projectOps::MessageKind::Output);
                }
            });
        }
        auto result = projectOps::run(input, output, target.empty() ? nullptr : &cancel);
        if (profile) {
            appDone = true;
            keys.join();
            std::signal(SIGINT, previousInterrupt);
            cout << "App exited (code " << result.exitCode << ")\n";
            // The terminal's "last run" pane: the report once, if the sampler was still on.
            const auto snapshot = monitor->snapshot();
            if (samplerStarted && !samplerStopped && snapshot.profile.samples.value_or(0) > 0) {
                projectOps::ProfileReportOptions options;
                options.styled = stdoutIsTty() && !getenv("NO_COLOR");
                projectOps::ProfileReportInput report;
                report.appName = profileProjectName;
                report.buildType = profileBuildType;
                report.pid = snapshot.pid;
                report.profile = &snapshot.profile;
                report.nodeTree = &snapshot.profileTree;
                report.fps = snapshot.frameFps();
                cout << "\n";
                for (const auto& line : renderProfileReport(report, options)) cout << line << "\n";
            }
        }
        if (result.updateAdvice) cerr << "Hint: " << result.updateAdvice.detail
            << " Try 'trusscli update', then run again.\n";
        return result.exitCode;
    }

}

// =============================================================================
// Subcommand: profile
// =============================================================================

static void printProfileHelp() {
    cout << "Usage: trusscli profile [options]\n"
         << "\n"
         << "Attach to the dev build that 'trusscli run --mcp' launched in this project,\n"
         << "sample it and print one report: your code's call tree, what the rest of the\n"
         << "frame went to, and the threads. Numbers match the TrussC Hub's profiler.\n"
         << "\n"
         << "Options:\n"
         << "      --seconds <N>          Sample for N seconds (default 5, max 30)\n"
         << "      --thread <id|name>     One other thread's call tree (default: main thread)\n"
         << "      --view <v>             callstack (default), nodes, or classes\n"
         << "      --all                  Every frame (TrussC, libraries), not only your code\n"
         << "      --phase <p>            nodes/classes only: all, update, draw, event, present\n"
         << "      --depth <N>            Tree depth (default 4)\n"
         << "      --all-threads          Every thread row (default: the 5 loudest, then +N more)\n"
         << "      --watch                Live view, redrawn every 2 seconds (q quits; s stop/start,\n"
         << "                             r reset, 1 2 3 view, m my code/all). Not a TTY: a dated\n"
         << "                             plain report every --interval seconds until Ctrl+C\n"
         << "      --interval <N>         Watch refresh interval in seconds (default 2, 1-60)\n"
         << "      --json                 Print the raw tc_get_profile reply instead\n"
         << "      --port <port>          Attach to a dev build trusscli did not launch\n"
         << "  -p, --path <path>          Operate on a specific project path\n"
         << "  -h, --help                 Show this help\n"
         << "\n"
         << "The sampler is left as found: started only if it was stopped, then stopped\n"
         << "again. % is the share of one CPU core; ms/frame uses the measured fps.\n";
}

static bool processAlive(int64_t pid) {
    if (pid <= 0) return false;
#ifdef _WIN32
    HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (!handle) return GetLastError() == ERROR_ACCESS_DENIED;
    DWORD code = 0;
    const bool alive = GetExitCodeProcess(handle, &code) && code == STILL_ACTIVE;
    CloseHandle(handle);
    return alive;
#else
    return kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM;
#endif
}

// profile --watch: a redraw per second on the alternate screen; keys change the view.
// Not a TTY: a dated plain report every `seconds` seconds instead (log-file friendly).
static volatile std::sig_atomic_t watchInterrupted = 0;
static void interruptWatch(int) { watchInterrupted = 1; }

// The live screen (profile --watch, and the profiler side of run --profile). Draws into the
// current (alternate) screen until a key ends it: returns 'q' (quit), '\t' (back to the console,
// allowTab only), 'x' (lost the app) or 0 (interrupted / *stop set).
static char liveProfilerLoop(projectOps::RunMonitor& monitor, const projectOps::ProfileReportInput& base,
                             projectOps::ProfileReportOptions& options, int /*seconds*/, bool allowTab,
                             const atomic<bool>* stop, bool* samplerStopped, int interval) {
    using namespace projectOps;
    bool stopPressed = false;
    char result = 0;
    map<string, bool> expanded;
    vector<ProfileLiveRow> rows;
    string selected;
    size_t cursor = 0, offset = 0;
    options.live = true;
    options.expanded = &expanded;
    options.liveRows = &rows;
    auto snapshot = monitor.snapshot();
    vector<ProfileHistoryPoint> history;
    bool showGraphs = true;
    auto nextDraw = chrono::steady_clock::now();
    while (!watchInterrupted && !(stop && stop->load())) {
        const auto now = chrono::steady_clock::now();
        bool redraw = now >= nextDraw;
        if (redraw) {
            snapshot = monitor.snapshot();
            if (snapshot.profile.running.value_or(false)) {
                auto sampleInput = base; sampleInput.profile = &snapshot.profile; sampleInput.fps = snapshot.frameFps();
                history.push_back(profileHistoryPoint(sampleInput));
                if (history.size() > 600) history.erase(history.begin());
            }
            nextDraw = now + chrono::seconds(interval);
        } else {
            const auto wait = chrono::duration_cast<chrono::milliseconds>(nextDraw - now).count();
            if (const auto key = terminal::readKey(static_cast<int>((max)(int64_t(1), (min)(int64_t(200), wait))))) {
                redraw = true;
                const unsigned char k = static_cast<unsigned char>(*key);
                switch (k) {
                    case 'q': case 'Q': result = allowTab ? '\t' : 'q'; break;
                    case '\t': if (allowTab) result = '\t'; else redraw = false; break;
                    case 's': case 'S':
                        if (snapshot.profile.running.value_or(false)) { monitor.profileAction("stop"); stopPressed = true; }
                        else { monitor.profileAction("start"); stopPressed = false; }
                        break;
                    case 'r': case 'R': monitor.profileAction("reset"); history.clear(); break;
                    case '1': options.view = ProfileReportView::Callstack; selected.clear(); cursor = offset = 0; break;
                    case '2': options.view = ProfileReportView::Nodes; selected.clear(); cursor = offset = 0; break;
                    case '3': options.view = ProfileReportView::Classes; selected.clear(); cursor = offset = 0; break;
                    case 'm': case 'M': options.allCode = !options.allCode; break;
                    case 'g': case 'G': showGraphs = !showGraphs; break;
                    case '+': case '-': {
                        const int rates[] = {1, 2, 3, 5, 10};
                        if (k == '+') { for (int rate : rates) if (rate > interval) { interval = rate; break; } }
                        else { for (int i = 4; i >= 0; --i) if (rates[i] < interval) { interval = rates[i]; break; } }
                        nextDraw = now + chrono::seconds(interval); break;
                    }
                    case 'k': case 0xc1: if (cursor) --cursor; selected = cursor < rows.size() ? rows[cursor].path : ""; break;
                    case 'j': case 0xc2: if (cursor + 1 < rows.size()) ++cursor; selected = cursor < rows.size() ? rows[cursor].path : ""; break;
                    case 0x85: cursor = cursor > 10 ? cursor - 10 : 0; selected = rows.empty() ? "" : rows[cursor].path; break;
                    case 0x86: if (!rows.empty()) { cursor = (min)(cursor + 10, rows.size() - 1); selected = rows[cursor].path; } break;
                    case 0xc8: cursor = 0; selected = rows.empty() ? "" : rows[0].path; break;
                    case 0xc6: if (!rows.empty()) { cursor = rows.size() - 1; selected = rows[cursor].path; } break;
                    case 'l': case '\r': case '\n': case 0xc3:
                        if (cursor < rows.size() && rows[cursor].children) { if (!options.userExpansion) { for (const auto& row : rows) if (row.open) expanded[row.path] = true; options.userExpansion = true; } expanded[rows[cursor].path] = true; } break;
                    case 'h': case 0xc4:
                        if (cursor < rows.size()) {
                            if (rows[cursor].children && rows[cursor].open) { if (!options.userExpansion) { for (const auto& row : rows) if (row.open) expanded[row.path] = true; options.userExpansion = true; } expanded[rows[cursor].path] = false; }
                            else if (!rows[cursor].parent.empty()) selected = rows[cursor].parent;
                        } break;
                    default: redraw = false; break;
                }
            }
        }
        if (result) break;
        if (!redraw) continue;
        if (snapshot.state == MonitorSnapshot::State::Exited) { result = 'x'; break; }
        if (snapshot.state != MonitorSnapshot::State::Connected && snapshot.lastSample && snapshot.elapsed - *snapshot.lastSample > 10) { result = 'x'; break; }
        const auto size = terminal::size();
        options.width = (max)(40, size.columns);
        auto input = base; input.profile = &snapshot.profile; input.nodeTree = &snapshot.profileTree; input.fps = snapshot.frameFps();
        rows.clear();
        auto body = renderProfileReport(input, options);
        if (!selected.empty()) {
            auto it = find_if(rows.begin(), rows.end(), [&](const ProfileLiveRow& row) { return row.path == selected; });
            if (it != rows.end()) cursor = static_cast<size_t>(it - rows.begin());
        }
        if (!rows.empty()) { cursor = (min)(cursor, rows.size() - 1); selected = rows[cursor].path; }
        else { cursor = 0; selected.clear(); }
        const bool running = snapshot.profile.running.value_or(false);
        char clock[16]; const auto wall = chrono::system_clock::to_time_t(chrono::system_clock::now());
        strftime(clock, sizeof(clock), "%H:%M:%S", localtime(&wall));
        string title = " " + base.appName + "  " + base.buildType + "  " + (running ? "● sampling" : "● stopped") + "  every " + to_string(interval) + " s";
        if (title.size() + 10 < static_cast<size_t>(options.width)) title += string(options.width - title.size() - 10, ' ');
        title += string(" ") + clock + " ";
        if (options.styled) {
            const auto dot = title.find("●");
            if (dot != string::npos) title.replace(dot, string("●").size(), string(running ? "\x1b[32m●\x1b[30m" : "\x1b[31m●\x1b[30m"));
            title = "\x1b[30;46m" + title + "\x1b[0m";
        }
        vector<string> lines{title};
        auto meters = renderProfileMeters(input, options); lines.insert(lines.end(), meters.begin(), meters.end());
        if (showGraphs && size.rows >= 20) {
            const int graphHeight = size.rows < 28 ? 2 : 3;
            const int graphWidth = (max)(1, options.width - 44);
            auto graph = [&](const string& label, bool frameGraph) {
                vector<double> values;
                const double budget = history.empty() ? 0 : history.back().budgetMs;
                for (const auto& point : history) values.push_back(frameGraph ? point.frameMs : point.cpuPercent);
                const double top = profileGraphTop(values, graphWidth, frameGraph ? 2 : 10);
                auto graphLines = renderProfileGraph(values, graphWidth, graphHeight, top, frameGraph ? budget : 100, options.styled, frameGraph ? budget : 0);
                char info[64]; snprintf(info, sizeof(info), frameGraph ? " %.1f ms  ↑%.1f" : " %.1f%%  ↑%.1f", values.empty() ? 0 : values.back(), top);
                string detail = info;
                if (frameGraph && budget > top) {
                    char hint[40]; snprintf(hint, sizeof(hint), "  budget %.1f ms", budget);
                    detail += options.styled ? string("\x1b[2m") + hint + "\x1b[0m" : hint;
                }
                const int middle = graphHeight / 2;
                for (int i = 0; i < graphHeight; ++i) lines.push_back((i == middle ? label + string(6 - label.size(), ' ') : string(6, ' ')) + graphLines[i] + (i == middle ? detail : ""));
            };
            graph("Frame", true); graph("CPU", false);
            if (size.rows >= 28) {
                string span = "      ← " + to_string((min)(history.size(), static_cast<size_t>(graphWidth)) * static_cast<size_t>(interval)) + " s";
                lines.push_back(options.styled ? "\x1b[2m" + span + "\x1b[0m" : span);
            }
        }
        auto tab = [&](ProfileReportView view, const string& label) { return options.styled && options.view == view ? "\x1b[7m" + label + "\x1b[0m" : label; };
        string tabs = tab(ProfileReportView::Callstack, "1 Callstack") + "  " + tab(ProfileReportView::Nodes, "2 Nodes") + "  " + tab(ProfileReportView::Classes, "3 Classes");
        if (options.view == ProfileReportView::Callstack) tabs += "  m  " + (options.styled && !options.allCode ? string("\x1b[7mmy code\x1b[0m") : "my code") + " | " + (options.styled && options.allCode ? string("\x1b[7mall\x1b[0m") : "all");
        lines.push_back(tabs);
        if (!body.empty()) lines.push_back(body[0]);
        const size_t available = size.rows > static_cast<int>(lines.size()) + 1 ? size.rows - lines.size() - 1 : 0;
        if (cursor < offset) offset = cursor;
        if (available && cursor >= offset + available) offset = cursor - available + 1;
        for (size_t i = offset; i < rows.size() && i < offset + available && i + 1 < body.size(); ++i) {
            string line = body[i + 1];
            if (i == cursor && options.styled) {
                string plain; size_t columns = 0;
                for (size_t p = 0; p < line.size();) {
                    if (line[p] == '\x1b' && p + 1 < line.size() && line[p + 1] == '[') {
                        p = line.find('m', p); if (p == string::npos) break; ++p; continue;
                    }
                    if ((static_cast<unsigned char>(line[p]) & 0xc0) != 0x80) ++columns;
                    plain += line[p++];
                }
                if (columns < static_cast<size_t>(options.width)) plain += string(options.width - columns, ' ');
                line = "\x1b[30;46m" + plain + "\x1b[0m";
            }
            lines.push_back(line);
        }
        if (rows.empty() && body.size() > 1 && available) lines.push_back(body[1]);
        while (lines.size() + 1 < static_cast<size_t>(size.rows)) lines.push_back("");
        vector<pair<string,string>> keys = {{"↑↓", "Move"}, {"→←", "Open/Close"}, {"1-3", "View"}, {"m", "My/All"}, {"g", "Graph"}, {"s", "Stop"}, {"r", "Reset"}, {"+-", "Rate"}, {allowTab ? "Tab" : "q", allowTab ? "Console" : "Quit"}};
        string bar; size_t used = 0;
        for (const auto& item : keys) {
            size_t length = item.first.size() + item.second.size() + 2;
            if (used + length > static_cast<size_t>(options.width)) break;
            bar += options.styled ? "\x1b[37;40m" + item.first + "\x1b[30;46m " + item.second + " \x1b[0m" : item.first + " " + item.second + " "; used += length;
        }
        lines.push_back(bar);
        string frame = "\x1b[H";
        for (size_t i = 0; i < lines.size(); ++i) frame += lines[i] + "\x1b[K" + (i + 1 < lines.size() ? "\n" : "");
        terminal::write(frame);
    }
    options.live = false; options.userExpansion = false; options.expanded = nullptr; options.liveRows = nullptr;
    if (samplerStopped) *samplerStopped = stopPressed;
    return result;
}

static int watchProfile(projectOps::RunMonitor& monitor, projectOps::ProfileReportInput base,
                        projectOps::ProfileReportOptions options, int seconds, bool wasRunning, int interval) {
    using namespace projectOps;
    watchInterrupted = 0;
    const auto previousInterrupt = std::signal(SIGINT, interruptWatch);
    const auto previousTerminate = std::signal(SIGTERM, interruptWatch);
    struct RestoreSignals {
        void (*interrupt)(int); void (*terminate)(int);
        ~RestoreSignals() { std::signal(SIGINT, interrupt); std::signal(SIGTERM, terminate); }
    } restore{previousInterrupt, previousTerminate};
    if (!wasRunning) monitor.profileAction("start");
    auto leaveAsFound = [&] {
        if (wasRunning) return;
        if (!monitor.snapshot().profile.running.value_or(false)) return;
        monitor.profileAction("stop");
        const auto deadline = chrono::steady_clock::now() + chrono::seconds(3);
        while (monitor.snapshot().profile.running.value_or(true) && chrono::steady_clock::now() < deadline)
            this_thread::sleep_for(chrono::milliseconds(100));
    };
    auto render = [&](const MonitorSnapshot& snapshot, ProfileReportInput& input) {
        input.profile = &snapshot.profile;
        input.nodeTree = &snapshot.profileTree;
        input.fps = snapshot.frameFps();
        return renderProfileReport(input, options);
    };
    if (!terminal::interactive()) {
        while (!watchInterrupted) {
            const auto snapshot = monitor.snapshot();
            if (snapshot.state == MonitorSnapshot::State::Exited || snapshot.pid == 0) break;
            const auto now = chrono::system_clock::to_time_t(chrono::system_clock::now());
            char stamp[32];
            strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", localtime(&now));
            cout << "=== " << stamp << "\n";
            for (const auto& line : render(snapshot, base)) cout << line << "\n";
            cout << "\n" << flush;
            for (int i = 0; i < interval * 10 && !watchInterrupted; ++i) this_thread::sleep_for(chrono::milliseconds(100));
        }
        leaveAsFound();
        return 0;
    }
    terminal::RawMode raw;
    char result = 0;
    {
        terminal::AlternateScreen screen;
        result = liveProfilerLoop(monitor, base, options, seconds, false, nullptr, nullptr, interval);
    }
    leaveAsFound();
    if (result == 'x') { cerr << "Lost connection to the app\n"; return 1; }
    return 0;
}

static int cmdProfile(const vector<string>& args) {
    using namespace projectOps;
    string explicitPath, thread, view = "callstack", phase = "all";
    int seconds = 5, depth = 4, port = 0, interval = 2;
    bool allCode = false, json = false, watch = false, allThreads = false;
    auto needValue = [&](size_t& i, const string& opt, string& out) -> bool {
        if (i + 1 >= args.size()) { cerr << "Error: " << opt << " requires a value\n"; return false; }
        out = args[++i];
        return true;
    };
    auto needInt = [&](size_t& i, const string& opt, int& out, int low, int high) -> bool {
        string text;
        if (!needValue(i, opt, text)) return false;
        try { out = stoi(text); } catch (const exception&) { out = low - 1; }
        if (out < low || out > high) {
            cerr << "Error: " << opt << " takes a number from " << low << " to " << high << "\n";
            return false;
        }
        return true;
    };
    for (size_t i = 0; i < args.size(); ++i) {
        const string& a = args[i];
        if (a == "-h" || a == "--help") { printProfileHelp(); return 0; }
        else if (a == "--seconds") { if (!needInt(i, a, seconds, 1, 30)) return 1; }
        else if (a == "--interval") { if (!needInt(i, a, interval, 1, 60)) return 1; }
        else if (a == "--depth") { if (!needInt(i, a, depth, 1, 64)) return 1; }
        else if (a == "--port") { if (!needInt(i, a, port, 1, 65535)) return 1; }
        else if (a == "--thread") { if (!needValue(i, a, thread)) return 1; }
        else if (a == "--view") { if (!needValue(i, a, view)) return 1; }
        else if (a == "--phase") { if (!needValue(i, a, phase)) return 1; }
        else if (a == "--all") allCode = true;
        else if (a == "--all-threads") allThreads = true;
        else if (a == "--watch") watch = true;
        else if (a == "--json") json = true;
        else if (a == "-p" || a == "--path") { if (!needValue(i, a, explicitPath)) return 1; }
        else {
            cerr << "Error: unknown option '" << a << "'\n"
                 << "Run 'trusscli profile --help' for usage.\n";
            return 1;
        }
    }
    ProfileReportOptions options;
    if (view == "callstack") options.view = ProfileReportView::Callstack;
    else if (view == "nodes") options.view = ProfileReportView::Nodes;
    else if (view == "classes") options.view = ProfileReportView::Classes;
    else { cerr << "Error: --view takes callstack, nodes, or classes\n"; return 1; }
    const map<string, ProfileReportPhase> phases = {{"all", ProfileReportPhase::All}, {"update", ProfileReportPhase::Update},
        {"draw", ProfileReportPhase::Draw}, {"event", ProfileReportPhase::Event}, {"present", ProfileReportPhase::Present}};
    if (!phases.count(phase)) { cerr << "Error: --phase takes all, update, draw, event, or present\n"; return 1; }
    options.phase = phases.at(phase);
    options.allCode = allCode;
    options.depth = depth;
    if (allThreads) options.maxThreads = 0;
    options.styled = stdoutIsTty() && !getenv("NO_COLOR");
    if (json) watch = false;  // --json is always one shot

    // Attach: run-mcp.json from `trusscli run --mcp`, or --port for any dev build.
    int64_t pid = 0;
    string token, name, buildType;
    if (port == 0) {
        const string projectPath = explicitPath.empty() ? detectProjectRoot() : explicitPath;
        if (projectPath.empty()) {
            cerr << "Error: not inside a TrussC project.\n"
                 << "Use 'trusscli profile -p <path>' or run from inside a project.\n";
            return 2;
        }
        const auto infoPath = runMcpInfoPath(projectPath);
        const char* missing = "No running app from 'trusscli run --mcp' in this project (--port to attach to another dev build)\n";
        ifstream in(infoPath, ios::binary);
        if (!in) { cerr << missing; return 2; }
        try {
            const auto info = nlohmann::json::parse(in);
            pid = info.value("pid", int64_t{0});
            port = info.value("port", 0);
            token = info.value("token", string{});
            name = info.value("name", string{});
            buildType = info.value("buildType", string{});
        } catch (const exception&) { cerr << missing; return 2; }
        if (!processAlive(pid)) {
            cerr << missing << "(pid " << pid << " has exited)\n";
            return 2;
        }
    }
    auto monitor = make_shared<RunMonitor>();
    auto snapshotWhen = [&](auto predicate, double timeoutSeconds) {
        const auto deadline = chrono::steady_clock::now() + chrono::milliseconds(static_cast<int>(timeoutSeconds * 1000));
        for (;;) {
            auto snapshot = monitor->snapshot();
            if (predicate(snapshot) || chrono::steady_clock::now() >= deadline) return snapshot;
            this_thread::sleep_for(chrono::milliseconds(100));
        }
    };
    if (pid == 0) {
        // --port: ask the app who it is (RunMonitor verifies every answer against the pid).
        monitor->start(0, port, token);
        bool toolError = false;
        nlohmann::json errorBody;
        const auto health = monitor->callTool("tc_get_health", nlohmann::json::object(), &toolError, &errorBody);
        monitor->finish();
        if (!health.is_object() || !health.contains("pid")) {
            if (toolError) cerr << "tc_get_health failed: " << errorBody.dump() << "\n";
            cerr << "Error: no TrussC dev build answers on port " << port << " without a token.\n"
                 << "An app started by 'trusscli run --mcp' has one: run 'trusscli profile' inside its project instead.\n";
            return 2;
        }
        pid = health.value("pid", int64_t{0});
        monitor = make_shared<RunMonitor>();
#ifdef __linux__
        error_code ec;
        const auto exe = fs::read_symlink("/proc/" + to_string(pid) + "/exe", ec);
        if (!ec) name = exe.filename().string();
#endif
    }
    monitor->start(pid, port, token);
    monitor->profileVisible(true, seconds);
    monitor->profileTreeVisible(true);
    auto snapshot = snapshotWhen([](const MonitorSnapshot& s) { return s.state == MonitorSnapshot::State::Connected; }, 12);
    if (snapshot.state != MonitorSnapshot::State::Connected) {
        cerr << "Error: could not connect to " << (name.empty() ? "the app" : name) << " (pid " << pid << ") on port " << port << "\n";
        return 2;
    }
    // The first read tells whether the profiler exists and whether it is already sampling.
    snapshot = snapshotWhen([](const MonitorSnapshot& s) { return s.profileRevision > 0 || s.profileUnsupported; }, 10);
    if (snapshot.profileUnsupported) {
        cerr << "Error: " << (snapshot.profileMessage.empty() ? "the profiler is not available in this build" : snapshot.profileMessage) << "\n";
        return 2;
    }
    const bool wasRunning = snapshot.profile.running.value_or(false);
    if (watch) {
        if (!thread.empty()) { cerr << "Error: --thread is not available with --watch yet\n"; monitor->finish(); return 1; }
        ProfileReportInput input;
        input.appName = name;
        input.buildType = buildType;
        input.pid = pid;
        const int code = watchProfile(*monitor, input, options, seconds, wasRunning, interval);
        monitor->finish();
        return code;
    }
    if (!json) {
        cout << (wasRunning ? "Reading " : "Sampling ") << (name.empty() ? "pid " + to_string(pid) : name + " (pid " + to_string(pid) + ")")
             << " for " << seconds << " s ..." << flush;
    }
    if (!wasRunning) {
        monitor->profileAction("start");
        snapshotWhen([](const MonitorSnapshot& s) { return s.profile.running.value_or(false); }, 5);
    }
    this_thread::sleep_for(chrono::seconds(seconds));
    // --thread resolves against the threads seen while sampling; its tree is read with the stop.
    string threadId;
    if (!thread.empty()) {
        snapshot = snapshotWhen([](const MonitorSnapshot& s) { return !s.profile.threads.empty(); }, 3);
        string error;
        threadId = resolveProfileThread(snapshot.profile, thread, &error);
        if (threadId.empty()) {
            // Leave the sampler as found: the queued stop needs a poll tick before finish() joins.
            if (!wasRunning) {
                monitor->profileAction("stop");
                snapshotWhen([](const MonitorSnapshot& s) { return !s.profile.running.value_or(true); }, 3);
            }
            monitor->finish();
            cerr << "\nError: " << error << "\n";
            return 1;
        }
        monitor->profileThreadTrees({threadId});
    }
    const auto revision = monitor->snapshot().profileRevision;
    if (!wasRunning) monitor->profileAction("stop");  // the stop read carries the tree
    snapshot = snapshotWhen([&](const MonitorSnapshot& s) { return s.profileRevision > revision; }, 15);
    // Frames the app could not name are symbolized on the monitor's thread (addr2line/atos),
    // which bumps the revision once more; give that a moment when there are any.
    function<bool(const vector<ProfileRow>&)> unresolved = [&](const vector<ProfileRow>& rows) {
        for (const auto& row : rows) if (row.name.empty() || row.name == "[unresolved]" || unresolved(row.children)) return true;
        return false;
    };
    if (unresolved(snapshot.profile.callTree)) {
        const auto symbolRevision = snapshot.profileRevision;
        snapshot = snapshotWhen([&](const MonitorSnapshot& s) { return s.profileRevision > symbolRevision; }, 4);
    }
    if (!json) cout << " done.\n\n";
    if (json) {
        const auto reply = monitor->callTool("tc_get_profile", {{"action", "read"}, {"seconds", seconds}, {"topN", 200}, {"tree", true}});
        monitor->finish();
        if (!reply.is_object()) { cerr << "Error: the app did not answer tc_get_profile\n"; return 2; }
        cout << reply.dump(2) << "\n";
        return 0;
    }
    if (!threadId.empty()) {
        snapshot = snapshotWhen([&](const MonitorSnapshot& s) {
            const auto found = s.profileThreadViews.find(threadId);
            return found != s.profileThreadViews.end() && found->second.hasCallTree;
        }, 15);
    }
    monitor->finish();
    ProfileReportInput input;
    input.appName = name;
    input.buildType = buildType;
    input.pid = pid;
    input.profile = &snapshot.profile;
    input.nodeTree = &snapshot.profileTree;
    input.fps = snapshot.frameFps();
    if (!threadId.empty()) {
        const auto found = snapshot.profileThreadViews.find(threadId);
        if (found == snapshot.profileThreadViews.end()) { cerr << "Error: the app did not deliver thread " << threadId << "'s call tree\n"; return 1; }
        input.threadView = &found->second;
        input.threadId = threadId;
    }
    for (const auto& line : renderProfileReport(input, options)) cout << line << "\n";
    if (!options.allCode && options.view == ProfileReportView::Callstack)
        cout << "\n--all: TrussC/library frames   --view nodes|classes   --thread <name>   --json\n";
    return 0;
}

// =============================================================================
// Subcommand: pack
// =============================================================================

static void printDistHelp() {
    cout << "Usage: trusscli pack [options]\n"
         << "\n"
         << "Package the TrussC project in the current directory so it runs on another\n"
         << "machine: a self-contained folder in pack/, optionally archived.\n"
         << "\n"
         << "Options:\n"
         << "      --release              Build as Release instead of RelWithDebInfo (no symbols)\n"
         << "      --archive, --zip       Also write a zip (Windows/macOS) or tar.gz (Linux)\n"
         << "      --installer            Also build an installer: <package>-setup.exe with NSIS\n"
         << "                             (Windows; 'winget install NSIS.NSIS'), or a package for\n"
         << "                             the Linux distribution it runs on (pacman on Arch and\n"
         << "                             derivatives, .deb on Debian/Ubuntu and derivatives)\n"
         << "      --no-build             Package the existing build (refuses a Debug build)\n"
         << "      --dry-run              List what would go into the package, change nothing\n"
         << "      --init                 Write a pack.json template (never overwrites) and stop\n"
         << "  -o, --output <dir>         Output folder (default: pack/ in the project)\n"
         << "      --app-name <name>      With --init: no question; otherwise overrides pack.json\n"
         << "      --app-version <x.y.z>  Same, for the version (a leading 'v' is dropped)\n"
         << "      --app-author <name>    Same, for the author\n"
         << "  -j, --jobs <N>             As in 'trusscli build'\n"
         << "      --verbose              As in 'trusscli build'\n"
         << "  -p, --path <path>          Operate on a specific project path\n"
         << "  -h, --help                 Show this help\n"
         << "\n"
         << "The package is <name>-<version>-<platform>-<arch>/ with the executable, bin/data\n"
         << "(minus pack.json \"exclude\"), pack.json \"include\" entries, the VC++ runtime\n"
         << "DLLs the app imports (Windows), licenses/ and THIRD_PARTY_NOTICES.txt.\n"
         << "Windows .pdb symbols go to <name>-<version>-<platform>-<arch>-symbols/, beside it.\n"
         << "On macOS bin/data goes into the bundle's Contents/Resources/data and the bundle\n"
         << "is signed ad hoc.\n"
         << "On Linux <platform> is the distribution it was built on (arch, ubuntu24.04, ...):\n"
         << "the app uses that distribution's shared libraries and runs where they match.\n"
         << "A Linux package installs the app to /opt/<package>/ with a Start menu entry,\n"
         << "and the package manager installs the libraries it needs.\n"
         << "\n"
         << "Settings come from pack.json in the project folder (optional; see --init):\n"
         << "name, version, author, eulaFile, include, exclude, licenses, and installer\n"
         << "(showEula, showNotices). Your license terms (eulaFile, or EULA.txt in the\n"
         << "project folder) go into the package as EULA.txt. The Windows installer asks\n"
         << "about shortcuts and starting at login.\n"
         << "trusscli collects the license files it finds; checking them is up to you.\n"
         << "More: docs/guides/PACK.md\n";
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

static int cmdDist(const vector<string>& args) {
    string explicitPath, outputDir, appName, appVersion, appAuthor;
    bool appAuthorGiven = false;  // --app-author "" is a valid (empty) author
    bool release = false, archive = false, noBuild = false, dryRun = false, init = false, verbose = false;
    bool installer = false;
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
        else if (a == "--installer") {
#if defined(_WIN32) || defined(__linux__)
            installer = true;
#else
            cerr << "Error: --installer is not available on this platform yet "
                    "(macOS .dmg / .pkg come later). Use --archive.\n";
            return 1;
#endif
        }
        else if (a == "--web" || a == "--android" || a == "--ios") {
            cerr << "Error: pack packages the native build only; " << a << " is not supported yet.\n";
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
                 << "Run 'trusscli pack --help' for usage.\n";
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
    input.inheritOutput = true;
    input.init = init;
    if (stdinIsTty() && stdoutIsTty()) input.prompt = promptString;
    return projectOps::dist(input, printProjectMessage).exitCode;
}

// =============================================================================
// Subcommand: completion
// =============================================================================

static const char* kZshCompletion = R"ZSH(#compdef trusscli

_trusscli() {
    local -a commands addon_commands
    commands=(
        'open:Open a project in TrussC Hub'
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
        'profile:Profile the running dev app in the terminal'
        'pack:Package the project to run on another machine'
        'dist:deprecated alias of pack, removed in v1.0.0'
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
        update|build|run|clean|pack|dist)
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
                pack|dist)   opts=('--release:Release build' '--archive:Also write a zip / tar.gz' '--installer:Also build an installer (setup.exe, pacman package or .deb)' '--zip:Also write a zip / tar.gz' '--no-build:Package the existing build' '--dry-run:List the package contents only' '--init:Write a pack.json template' '-o:Output folder' '--output:Output folder' '--app-name:App name' '--app-version:App version' '--app-author:App author' '-j:Parallel jobs' '--jobs:Parallel jobs' '--verbose:Full build output' '-p:Project path' '--path:Project path') ;;
                update) opts=('--verbose:Full configure output' '-p:Project path' '--path:Project path' '--web:Enable web' '--android:Enable android' '--ios:Enable ios' '--no-web:Disable web' '--no-android:Disable android' '--no-ios:Disable ios' '--graphics:Graphics backend' '--ide:IDE type' '--tc-root:TrussC root') ;;
                build)  opts=('--web:Web build' '--android:Android build' '--ios:iOS build' '--debug:Debug build type' '--relwithdebinfo:RelWithDebInfo build type' '--release:Release build type' '--clean:Clean first' '--dry-run:Print cmake commands only' '--mcp:MCP development build' '--warnings:Enable -Wall -Wextra' '-j:Parallel jobs' '--jobs:Parallel jobs' '-p:Project path' '--path:Project path') ;;
                run)    opts=('--web:Web' '--android:Android' '--ios:iOS' '--session:Display session' '--debug:Debug build type' '--relwithdebinfo:RelWithDebInfo build type' '--release:Release build type' '--mcp:MCP development build' '--warnings:Enable -Wall -Wextra' '-j:Parallel jobs' '--jobs:Parallel jobs' '-p:Project path' '--path:Project path') ;;
                profile) opts=('--seconds:Sample for N seconds' '--thread:Thread id or name' '--view:callstack, nodes, classes' '--all:Every frame, not only your code' '--all-threads:Every thread row' '--watch:Live view' '--interval:Watch refresh interval' '--phase:all, update, draw, event, present' '--depth:Tree depth' '--json:Raw tc_get_profile reply' '--port:Attach to a dev build by port' '-p:Project path' '--path:Project path') ;;
                clean)  opts=('--all:Delete all build dirs' '-p:Project path' '--path:Project path') ;;
            esac
            _describe 'option' opts
            ;;
        open)
            _directories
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
        COMPREPLY=($(compgen -W "open new cp update upgrade addon info doctor clean build run profile pack dist version completion" -- "$cur"))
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
        open)
            COMPREPLY=($(compgen -d -- "$cur"))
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
        update|build|run|clean|pack|dist)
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
                pack|dist)   COMPREPLY=($(compgen -W "--release --archive --zip --installer --no-build --dry-run --init -o --output --app-name --app-version --app-author -j --jobs --verbose -p --path" -- "$cur")) ;;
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
         << "  trusscli                       Launch TrussC Hub\n"
         << "\n"
         << "Commands:\n"
         << "  open <dir>                     Open the project in TrussC Hub (walks up to the folder with src/)\n"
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
         << "  profile                        Profile the running dev app in the terminal\n"
         << "  pack                           Package the project to run on another machine\n"
         << "  dist                           deprecated alias of pack, removed in v1.0.0\n"
         << "  version                        Show version (trusscli + current TrussC)\n"
         << "\n"
         << "Common options (per subcommand):\n"
         << "  -p, --path <path>              Operate on a specific project path\n"
         << "      --tc-root <path>           Path to TrussC root directory\n"
         << "  -h, --help                     Show command-specific help\n"
         << "      --licenses                 Print TrussC and bundled font license notices\n"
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

static int cmdOpen(const vector<string>& args) {
    if (args.empty() || args[0] == "--help" || args[0] == "-h") {
        cout << "Usage: trusscli open <dir>\n";
        return args.empty() ? 1 : 0;
    }
    if (args.size() != 1) {
        cerr << "Usage: trusscli open <dir>\n";
        return 1;
    }
    const string& dir = args[0];
    if (!fs::exists(utf8ToPath(dir))) {
        cerr << "Error: '" << dir << "' does not exist\n";
        return 1;
    }
    const string root = projectOps::detectProjectRoot(dir);
    if (root.empty()) {
        cerr << "Error: not inside a TrussC project (no src/ directory found in '" << dir << "' or any parent)\n";
        return 1;
    }
#ifdef __linux__
    const char* display = std::getenv("DISPLAY");
    const char* wayland = std::getenv("WAYLAND_DISPLAY");
    if ((!display || !*display) && (!wayland || !*wayland)) {
        cerr << "Error: no display server found (DISPLAY and WAYLAND_DISPLAY are unset).\n"
             << "Run 'trusscli --help' for CLI usage.\n";
        return 1;
    }
#endif
    error_code ec;
    fs::path executable = fs::canonical(getExecutablePath(), ec);
    if (ec) executable.clear();
    if (executable.empty()) {
        cerr << "Error: could not resolve the running executable\n";
        return 1;
    }
#ifdef __APPLE__
    fs::path hub = executable.parent_path().parent_path().parent_path();
#else
    fs::path hub = executable;
#endif
#ifdef _WIN32
    string command = quoteWindowsArgument(pathToUtf8(hub)) + " --hub-open " + quoteWindowsArgument(root);
    wstring wideCommand = utf8ToPath(command).wstring();
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(hub.c_str(), wideCommand.data(), nullptr, nullptr, FALSE,
                        DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP, nullptr, nullptr, &startup, &process)) {
        cerr << "Error: failed to launch TrussC Hub\n";
        return 1;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
#else
#ifdef __APPLE__
    string program = "/usr/bin/open";
    string bundle = hub.string();
    vector<char*> arguments{program.data(), const_cast<char*>("-n"), bundle.data(), const_cast<char*>("--args"), const_cast<char*>("--hub-open"), const_cast<char*>(root.c_str()), nullptr};
#else
    string program = hub.string();
    vector<char*> arguments{program.data(), const_cast<char*>("--hub-open"), const_cast<char*>(root.c_str()), nullptr};
#endif
    pid_t pid;
    posix_spawn_file_actions_t files;
    posix_spawn_file_actions_init(&files);
    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
#ifdef __linux__
    // The Hub outlives this shell: its own session (no SIGHUP when the terminal
    // closes) and no log output interleaved with the prompt.
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSID);
    posix_spawn_file_actions_addopen(&files, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&files, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&files, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
#endif
    int result = posix_spawn(&pid, program.c_str(), &files, &attributes, arguments.data(), environ);
    posix_spawn_file_actions_destroy(&files);
    posix_spawnattr_destroy(&attributes);
    if (result != 0) {
        cerr << "Error: failed to launch TrussC Hub: " << strerror(result) << "\n";
        return 1;
    }
#endif
    cout << "Opening " << root << " in TrussC Hub\n";
    return 0;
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

    // No args or a private detached launch opens the Hub in this process.
    if (args.empty() || args[0] == "--hub-open") {
        if (!args.empty() && args.size() != 2) {
            cerr << "Error: --hub-open requires a directory\n";
            return 1;
        }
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
        return runHub(args.empty() ? args : vector<string>{args[1]});
    }

    // Top-level help (also accept bare `help` for friendliness)
    const string& first = args[0];
    if (first == "-h" || first == "--help" || first == "help") {
        printTopHelp();
        return 0;
    }
    if (first == "--licenses") {
        auto print = [](const embeddedLicenses::Notice& notice) {
            cout.write(reinterpret_cast<const char*>(notice.data), notice.size);
        };
        print(embeddedLicenses::TrussC);
        cout << "\n## Inter\n\n";
        print(embeddedLicenses::Inter);
        cout << "\n## JetBrains Mono\n\n";
        print(embeddedLicenses::JetBrainsMono);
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

    if (first == "open") return cmdOpen(vector<string>(args.begin() + 1, args.end()));

    // Nudge the user to re-sync when the TrussC source drifted from the revision
    // trusscli was built from. Skipped for commands that either report this
    // themselves (doctor), act on it (upgrade), or must keep output machine-clean
    // (completion).
    if (first != "cache" && first != "upgrade" && first != "doctor" && first != "completion") {
        warnIfVersionDrift(autoDetectTcRoot());
    }

    // On Windows, make sure `cmake` is resolvable before any subcommand that
    // spawns or probes it (build/run/upgrade/doctor). No-op if already on PATH.
    projectOps::ensureCMakeOnPath();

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
    if (first == "profile")    return cmdProfile(subArgs);
    if (first == "dist") {
        cerr << "dist is deprecated; use trusscli pack (removed in v1.0.0)\n";
        return cmdDist(subArgs);
    }
    if (first == "pack")       return cmdDist(subArgs);
    if (first == "completion") return cmdCompletion(subArgs);

    cerr << "Error: unknown command '" << first << "'\n"
         << "Run 'trusscli --help' for usage.\n";
    return 1;
} catch (const std::exception& e) {
    cerr << "Error: " << e.what() << "\n";
    return 1;
}
