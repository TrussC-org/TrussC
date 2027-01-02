#pragma once

#include "BuildOutputFilter.h"
#include "EmscriptenDownload.h"
#include "AddonVersions.h"
#include "ProjectState.h"
#include "OperationLog.h"
#include "ProcessCapture.h"
#include "WebBuildWarnings.h"
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

// Project operations shared by command-line and graphical interfaces.
namespace projectOps {
// Diagnostic messages retain unprefixed stderr presentation in the CLI
// (registry progress/errors); graphical callers choose their own presentation.
using LogCallback = DiagnosticCallback;
using ConfigureOutputCallback = std::function<void(const std::string& projectPath,
    const std::string& buildDir, const std::string& output, int result)>;

struct UpdateInput {
    std::string projectPath;
    std::string tcRoot; // An explicit local override, saved like use-local.
    std::filesystem::path executablePath; // Root autodetection when no version is selected.
    GenerationFlags flags;
    bool fetchVersion = true;
    bool versionAcquired = false;
    bool requirePlainProject = false;
    // The GUI supplies its current selection and generation settings. Other
    // callers restore settings from the project and apply flags instead.
    std::optional<ProjectSettings> settings;
    addonVersions::Lookup addonLookup; // Optional registry lookup.
    ConfigureOutputCallback configureOutput;
};

// CLI defaults stay explicit; graphical duplication restores source presets.
struct CopyInput {
    std::string sourcePath;
    std::string destinationPath;
    std::string tcRoot;
    std::filesystem::path executablePath;
    std::string ide = "vscode";
    bool web = false;
    bool android = false;
    bool ios = false;
    bool dryRun = false;
    bool noGit = false;
    bool keepSettings = false;
};

struct UseInput {
    UpdateInput update; // Regeneration context and presentation callbacks.
    std::string spec;
    bool clear = false;
};

struct UseLocalInput {
    UpdateInput update;
    std::string path;
    bool clear = false;
};

enum class OperationPhase { Configuring, Building, Starting, Running };
using PhaseCallback = std::function<void(OperationPhase)>;

struct BuildInput {
    UpdateInput update; // Root detection, regeneration and addon lookup.
    std::string targetPreset; // Empty selects the native desktop preset.
    std::string buildType;
    bool clean = false;
    bool mcp = false;
    bool warnings = false;
    bool checkWeb = false; // Configure Web, then syntax-check only the app sources.
    bool dryRun = false;
    bool verbose = false;
    bool rememberType = true;
    int jobs = 0;
    // Empty keeps builds offline; approval runs the ordinary update operation.
    std::function<bool(const std::vector<std::string>&)> confirmFetch;
    emscriptenSdk::ConfirmDownload confirmSdkDownload; // Optional GUI presentation of SDK consent.
    CancelHandle* cancel = nullptr;
    PhaseCallback phase; // Worker-thread notifications; callers marshal UI state.
    BuildOutputFilter::ProgressCallback progress;
    std::function<void()> finished; // Worker-thread notification after a real build attempt.
};

enum class RunTarget { Native, Web, Android };

class RunMonitor;
struct RunInput {
    std::shared_ptr<RunMonitor> monitor; // Optional tools-layer GUI monitor.
    BuildInput build; // run() supplies cancellation for build and launch.
    RunTarget target = RunTarget::Native;
    std::string host = "127.0.0.1"; // Web server bind address; --host without a value uses 0.0.0.0.
    std::string session; // Linux display session: empty, "x11", or "labwc".
    // Session startup and teardown are not covered by CancelHandle Stop, and the GUI does not let users pick a session (the session path is only for starting a display server on devices like a Raspberry Pi).
    bool inheritOutput = false; // Native CLI apps keep their terminal streams.
};

// Native distribution settings. Front ends supply interactive --init prompts.
struct DistInput {
    BuildInput build; // Includes optional confirmFetch and CancelHandle hooks.
    std::string outputDir;
    std::string appName, appVersion, appAuthor;
    bool appAuthorGiven = false;
    bool release = false, archive = false, noBuild = false, dryRun = false, installer = false;
    bool inheritOutput = false; // CLI packaging tools keep their terminal streams.
    bool init = false;
    std::function<std::string(const std::string&)> prompt; // Empty uses --init defaults.
};

struct UpdateAdvice {
    enum class Reason { None, AddonsChanged, FrameworkChanged, GeneratedFilesStale };
    Reason reason = Reason::None;
    std::string detail;
    explicit operator bool() const { return reason != Reason::None; }
};

struct AdviceInput {
    std::filesystem::path projectPath, buildDir, frameworkRoot;
    BuildOutputFilter::Failure failure;
};

UpdateAdvice adviseUpdate(const AdviceInput& input);
void recordSuccessfulBuild(const AdviceInput& input);

struct Result {
    UpdateAdvice updateAdvice;
    bool success = false;
    bool stopped = false;
    bool builtOnly = false; // Successful build without an available Android deployment.
    std::string artifact; // APK, or iOS app/Xcode project.
    std::string message; // Presentable successful-operation detail.
    int exitCode = 1;
    std::string failureReason;
    // Original final error when a separately logged spawn diagnostic enriches
    // failureReason. The CLI keeps its existing two-message presentation.
    std::string failureSummary;
    std::vector<std::string> warnings;
    std::vector<WebBuildWarning> webWarnings; // App call sites only; compiler warnings remain in the log.
    std::vector<std::string> logLines;
};

Result copyProject(const CopyInput& input, const LogCallback& log = {}, CancelHandle* cancel = nullptr);
Result use(const UseInput& input, const LogCallback& log = {});
Result useLocal(const UseLocalInput& input, const LogCallback& log = {});
Result update(const UpdateInput& input, const LogCallback& log = {});
Result clean(const UpdateInput& input, bool all, const LogCallback& log = {}, CancelHandle* cancel = nullptr);
Result build(const BuildInput& input, const LogCallback& log = {});
// Supplying a cancel handle isolates the build and app process groups/jobs.
// Native StillRunning asks the caller to confirm forceStop(). Web Stop ends
// the server tree; Android Stop force-stops the app and ends logcat.
Result run(const RunInput& input, const LogCallback& log = {}, CancelHandle* cancel = nullptr);
// Where a GUI run (captured output) writes the app's output: next to build.log in
// the native build folder; the CLI writes none.
std::filesystem::path runMonitorLogPath(const std::string& projectPath);
// Where `trusscli run --mcp` notes the running app ({pid, startTime, port, token, name}) for `trusscli profile`.
std::filesystem::path runMcpInfoPath(const std::string& projectPath);
Result dist(const DistInput& input, const LogCallback& log = {});
void collectAddonDependencies(const std::string& root, const std::string& name,
    std::set<std::string>& seen, std::vector<std::string>& out);
std::vector<std::pair<std::string, std::filesystem::path>> projectAddonDirs(
    const std::string& project, const std::string& root);
// Pure Android metadata helpers, also usable by front ends and tests.
std::vector<std::string> parseAndroidDevices(const std::string& output);
std::string androidPackageName(const std::string& projectName);
std::string findAndroidAdb();
std::string findCMake();
// Windows: when cmake is not on PATH, prepend the newest Visual Studio's bundled
// cmake bin dir to this process's PATH (inherited by every child). Call once at
// startup from each entry point. No-op elsewhere or when cmake already resolves.
void ensureCMakeOnPath();
std::string detectProjectRoot(const std::string& startPath = "");
std::string detectTcRoot(const std::filesystem::path& executablePath);
addonVersions::Paths resolveAddons(const std::string& project, const std::string& root,
    bool fetch, const addonVersions::Lookup& lookup = {},
    const std::vector<std::string>* selection = nullptr,
    std::vector<std::string>* missing = nullptr, bool inspect = false,
    bool fetchDependencies = true, bool updating = false);
}
