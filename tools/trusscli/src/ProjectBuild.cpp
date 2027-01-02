#include "EmscriptenSdk.h"
#include "WebToolchain.h"
#include "WebCheckCommands.h"
#include "ProjectOps.h"
#include "PresetRoot.h"
#include "BuildSetup.h"
#include "BuildPreferences.h"
#include "BuildOutputFilter.h"
#include "ProjectName.h"
#include "GeneratedFile.h"
#include "TrussCVersion.h"
#include "WindowsCommand.h"
#include "TrussC.h"
#include <algorithm>
#include <deque>
#include <fstream>
#include <sstream>
#include <streambuf>

using namespace std;
using namespace tc;
namespace fs = std::filesystem;
namespace projectOps {
// Shared parser implemented in ProjectOps.cpp.
vector<string> readProjectAddons(const string& projectPath);

string findCMake() {
#ifdef __APPLE__
    const char* paths[] = {
        "/opt/homebrew/bin/cmake",
        "/usr/local/bin/cmake",
        "/Applications/CMake.app/Contents/bin/cmake",
    };
    for (const char* p : paths) {
        if (fs::exists(p)) return p;
    }
#endif
    return "cmake";
}

// cmake.exe ships inside the Visual Studio install
// (Common7\IDE\CommonExtensions\Microsoft\CMake), not on the system PATH, so a
// trusscli or GUI started outside a developer prompt cannot spawn `cmake`.
// SearchPath instead of `where`: a GUI-subsystem caller must not spawn a shell.
void ensureCMakeOnPath() {
#ifdef _WIN32
    char found[MAX_PATH];
    if (SearchPathA(nullptr, "cmake.exe", nullptr, MAX_PATH, found, nullptr)) return;
    for (const auto& vs : VsDetector::detectInstalledVersions()) {
        if (vs.cmakePath.empty() || !fs::exists(vs.cmakePath)) continue;
        const string binDir = fs::path(vs.cmakePath).parent_path().string();
        const char* current = getenv("PATH");
        const string path = binDir + ";" + (current ? current : "");
        _putenv_s("PATH", path.c_str());
        return;
    }
#endif
}

// Re-pin the Visual Studio toolchain in CMakePresets.json after Visual Studio
// changed (#357): detect VS again and replace only the "windows" preset's
// CMAKE_MAKE_PROGRAM and INCLUDE / LIB / PATH. The targets, web backend, IDE
// (#350), TRUSSC_DIR, the other presets and hand edits stay. build-windows is
// removed so the next configure starts clean. Nothing is changed when no
// usable Visual Studio is found, or when its paths are missing too, so the
// next build tries again. Always prints what it did.
static int refreshWindowsPresets(const string& projectPath, const ToolchainCheck& toolchain, ostream& out, ostream& err) {
    const fs::path presetsPath = fs::path(projectPath) / "CMakePresets.json";
    string presetsText;
    {
        ifstream file(presetsPath, ios::binary);
        stringstream ss;
        ss << file.rdbuf();
        presetsText = ss.str();
    }
    const string missing = toolchain.missing.empty() ? string() : toolchain.missing[0];
    const string changed = "Visual Studio changed since this project was generated (" +
                           missing + " is missing)";

    // The newest install, as `trusscli new` / `update` pick it. Without a VS
    // the detector returns a fallback entry with no MSVC / SDK version.
    vector<VsVersionInfo> installed = VsDetector::detectInstalledVersions();
    if (installed.empty() || !canPinToolchain(installed[0])) {
        err << "Error: " << changed << ", and no Visual Studio with the C++ tools "
                "was found.\n"
             << "Install Visual Studio (Desktop development with C++) and run "
                "'trusscli build' again. CMakePresets.json and "
             << ProjectGenerator::buildDirForPreset(kNativePreset) << " were left as they are.\n";
        return 1;
    }
    const VsVersionInfo& vs = installed[0];

    string repinned = repinWindowsToolchain(presetsText, windowsToolchainPins(vs));
    if (repinned.empty()) {
        err << "Error: " << changed << ", and CMakePresets.json has no readable "
                "\"windows\" preset. Run 'trusscli update' to rewrite it.\n";
        return 1;
    }
    // The detected install's paths must exist, or every build would repeat this
    ToolchainCheck fresh = checkPresetToolchain(repinned, [](const string& path) {
        error_code e;
        return fs::exists(fs::path(path), e);
    });
    if (fresh.stale()) {
        err << "Error: " << changed << ", and the paths of the detected "
             << vs.displayName << " are missing too: " << fresh.missing[0] << "\n"
             << "That Windows SDK / MSVC folder is incomplete: remove the leftover folder or "
                "repair the SDK / Visual Studio install (or drop the \"environment\" block "
                "from the \"windows\" preset). CMakePresets.json was left as it is.\n";
        return 1;
    }

    // Remove the old build folder first: if that fails, the presets stay
    // stale and the next build tries again.
    const string buildDir = ProjectGenerator::buildDirForPreset(kNativePreset);
    error_code ec;
    try {
        removeBuildDirectory(fs::path(projectPath) / buildDir);
    } catch (const fs::filesystem_error& e) {
        ec = e.code();
    }
    if (ec) {
        err << "Error: " << changed << ", and " << buildDir << " could not be removed ("
             << ec.message() << ").\n"
             << "Close programs that use files in it and run 'trusscli build' again.\n";
        return 1;
    }
    writeGeneratedFile(presetsPath, repinned);

    out << "[build] " << changed << ": pinned " << vs.displayName
         << " in CMakePresets.json and removed " << buildDir << "\n";
    out.flush();
    return 0;
}

// Adapt existing byte-oriented build filtering to the operation callback.
class CallbackBuffer : public streambuf {
public:
    explicit CallbackBuffer(function<void(const string&)> callback) : callback_(std::move(callback)) {}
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

static int executeBuild(const BuildInput& input, Result& result, const LogCallback& log,
                        ostream& out, ostream& err, AdviceInput& advice) {
    ProcessOptions processOptions;
    processOptions.cancel = input.cancel;
    processOptions.hideConsole = true; // These children are CMake console tools.
    auto prepareWebToolchain = [&](const string& projectPath) {
        auto detected = selectedWebToolchain(projectPath);
        if (detected.empty()) {
            emscriptenSdk::acquire(input.confirmFetch, log, input.cancel, input.dryRun, input.confirmSdkDownload);
            detected = ProjectGenerator::detectEmscriptenToolchain();
            if (input.dryRun && detected.empty())
                detected = emscriptenSdk::toolchain(emscriptenSdk::cachePath(emscriptenSdk::version())).string();
        }
        if (!input.dryRun) {
            processOptions.environment = emscriptenSdk::environment(detected);
            if (fs::path(detected) == fs::path(emscriptenSdk::cachedToolchain()))
                trusscVersion::markCachedUsed(emscriptenSdk::cachePath(emscriptenSdk::version()));
        }
        return detected;
    };
    struct RestoreCommands {
        ProjectGenerator::CommandRunner previous;
        ~RestoreCommands() { ProjectGenerator::commandRunner = std::move(previous); }
    } restore{std::move(ProjectGenerator::commandRunner)};
    ProjectGenerator::commandRunner = [&](const vector<string>& arguments,
                                           const ProcessOptions& commandOptions) -> pair<int, string> {
        if (result.stopped) return {-1, ""};
        string output;
        auto options = commandOptions;
        auto argv = arguments;
        // Bootstrap can configure Web while regenerating metadata. Acquire at
        // that child boundary too, never merely because Web files are generated.
        if (input.targetPreset == "web") {
            const auto preset = find(argv.begin(), argv.end(), "--preset");
            if (preset != argv.end() && next(preset) != argv.end() && *next(preset) == "web") {
                const auto detected = prepareWebToolchain(options.workingDirectory);
                argv.push_back("-DCMAKE_TOOLCHAIN_FILE=" + detected);
                emscriptenSdk::configurePython(argv, processOptions.environment, detected);
            }
        }
        options.cancel = processOptions.cancel;
        options.hideConsole = processOptions.hideConsole;
        for (const auto& item : processOptions.environment) options.environment[item.first] = item.second;
        const auto child = runProcess(argv, [&](const char* data, size_t size) {
            output.append(data, size);
        }, options);
        result.stopped |= child.stopped;
        return {child.exitCode, std::move(output)};
    };
    const auto& explicitPath = input.update.projectPath;
    const auto& explicitTcRoot = input.update.tcRoot;
    auto targetPreset = input.targetPreset;
    const auto& buildType = input.buildType;
    const bool clean = input.clean, mcp = input.mcp, warnings = input.warnings;
    const bool dryRun = input.dryRun, verbose = input.verbose, rememberType = input.rememberType;
    const int jobs = input.jobs;
    string projectPath = explicitPath.empty() ? detectProjectRoot() : explicitPath;
    if (projectPath.empty()) {
        err << "Error: not inside a TrussC project.\n"
             << "Use 'trusscli build -p <path>' or run from inside a project.\n";
        return 1;
    }

    if (targetPreset == "web" || targetPreset == "android" || targetPreset == "ios")
        ensureTargetEnvironment(input.cancel);
#ifndef __APPLE__
    if (targetPreset == "ios") {
        err << "Error: iOS builds require macOS.\n";
        return 1;
    }
#endif

    // Reject absent targets before any update can rewrite an existing project.
    string cmakeListsPath = projectPath + "/CMakeLists.txt";
    string presetsFile = projectPath + "/CMakePresets.json";
    const bool isCrossTarget = targetPreset == "web" || targetPreset == "android" || targetPreset == "ios";
    if (isCrossTarget && fs::exists(presetsFile) && fs::exists(cmakeListsPath)) {
        // Bound (project presets): cap target-selection metadata at 16 MiB.
        const auto targetPresets = Json::parse(
            trusscVersion::readBounded(presetsFile, 16 * 1024 * 1024), nullptr, false);
        bool hasTarget = false;
        if (targetPresets.is_object() && targetPresets.contains("configurePresets") &&
            targetPresets["configurePresets"].is_array()) {
            for (const auto& preset : targetPresets["configurePresets"]) {
                if (preset.is_object() && preset.value("name", string()) == targetPreset) hasTarget = true;
            }
        }
        if (!hasTarget) {
            err << "Error: this project has no " << targetPreset
                << " target. Run 'trusscli update --" << targetPreset << "' first.\n";
            return 1;
        }
    }

    if (input.confirmFetch && (!explicitTcRoot.empty() ||
        fs::exists(fs::path(projectPath) / ".trussc-version") ||
        !trusscVersion::localPath(projectPath).empty())) {
        vector<string> missing;
        auto probeRoot = explicitTcRoot.empty()
            ? trusscVersion::resolve(projectPath, false, &missing) : explicitTcRoot;
        const bool missingFramework = !missing.empty();
        auto presetPath = fs::path(projectPath) / "CMakePresets.json";
        if (fs::exists(presetPath)) {
            auto data = Json::parse(trusscVersion::readBounded(presetPath, 16 * 1024 * 1024), nullptr, false);
            probeRoot = presetAddonRoot(projectPath, targetPreset.empty() ? string(kNativePreset ? kNativePreset : "") : targetPreset, probeRoot, data);
        }
        if (probeRoot.empty() && !input.update.executablePath.empty()) probeRoot = detectTcRoot(input.update.executablePath);
        auto selection = readProjectAddons(projectPath);
        if (missingFramework) {
            // Bundled addons and remote manifests become known only after update
            // acquires the selected framework. List explicit external selections now.
            selection.erase(remove_if(selection.begin(), selection.end(), [](const string& line) {
                const auto spec = addonVersions::parse(line);
                return spec.owner.empty() && spec.ref.empty();
            }), selection.end());
        }
        if (!selection.empty() && !probeRoot.empty()) {
            ScopedDiagnostics quiet({}); // The ordinary build emits resolver warnings once.
            projectOps::resolveAddons(projectPath, probeRoot, false, input.update.addonLookup, &selection, &missing);
        }
        if (!missing.empty() && dryRun) {
            out << "Not in cache:\n";
            for (const auto& item : missing) out << "  " << item << "\n";
            err << "Error: dry run: sources unavailable; run `trusscli update` to download them.\n";
            return 1;
        }
        if (!missing.empty() && input.confirmFetch(missing)) {
            auto regeneration = input.update;
            regeneration.projectPath = projectPath;
            regeneration.fetchVersion = true;
            if (targetPreset == "web") regeneration.flags.web = true;
            if (targetPreset == "android") regeneration.flags.android = true;
            if (targetPreset == "ios") regeneration.flags.ios = true;
            auto updated = update(regeneration, log);
            if (result.stopped) return -1;
            if (!updated.success) { err << "Error: " << updated.failureReason << "\n"; return 1; }
        }
    }

    // An explicit root affects this build, without changing saved selections.
    string selectedRoot = explicitTcRoot.empty() ? trusscVersion::resolve(projectPath, false)
                                                : trusscVersion::validateLocalPath(explicitTcRoot);
    if (!selectedRoot.empty()) {
        selectedRoot = fs::absolute(selectedRoot).generic_string();
        out << "TrussC: " << selectedRoot;
        if (fs::exists(fs::path(selectedRoot) / ".git") ||
            fs::exists(fs::path(selectedRoot) / ".git_archival.txt")) out << " (" << trusscVersion::commitAt(selectedRoot) << ")";
        out << "\n";
    }


    if (targetPreset.empty()) {
        if (!kNativePreset) {
            err << "Error: cannot detect native platform. Use --web, --android, or --ios.\n";
            return 1;
        }
        targetPreset = kNativePreset;
    }

    // Auto-run update if build files are missing (first-time setup after a
    // minimal git clone that only ships src/), forwarding the requested target.
    if ((!fs::exists(cmakeListsPath) || !fs::exists(presetsFile)) && dryRun) {
        err << "Error: --dry-run needs the project's build files; run 'trusscli update' first.\n";
        return 1;
    }
    if (!fs::exists(cmakeListsPath) || !fs::exists(presetsFile)) {
        out << "[update] Build files not found, running 'trusscli update' first...\n";
        auto regeneration = input.update;
        regeneration.projectPath = projectPath;
        regeneration.fetchVersion = false;
        if (targetPreset == "web") regeneration.flags.web = true;
        if (targetPreset == "android") regeneration.flags.android = true;
        if (targetPreset == "ios") regeneration.flags.ios = true;
        auto updated = update(regeneration, log);
        if (result.stopped) return -1;
        if (!updated.success) { err << "Error: " << updated.failureReason << "\n"; return 1; }
        out << "\n";
    }

    // Safety check (should be generated by update above, but keep this as a
    // belt-and-suspenders guard for edge cases).
    if (!fs::exists(presetsFile)) {
        err << "Error: no CMakePresets.json in " << projectPath << "\n"
             << "Run 'trusscli update' first to generate build files.\n";
        return 1;
    }

    addonVersions::Paths resolvedAddonPaths;
    // Bound (project presets): cap addon-selection metadata at 16 MiB.
    const auto presetData = Json::parse(trusscVersion::readBounded(presetsFile, 16 * 1024 * 1024), nullptr, false);
    string addonRoot = selectedRoot;
    addonRoot = presetAddonRoot(projectPath, targetPreset, addonRoot, presetData);
    advice.frameworkRoot = selectedRoot.empty() ? addonRoot : selectedRoot;
    // Legacy projects leave lookup to CMake, including its preset's core.
    bool resolveAddons = !selectedRoot.empty();
    Json addonVendor = Json::object();
    if (presetData.is_object() && presetData.contains("vendor")) {
        const auto& vendors = presetData["vendor"];
        if (vendors.is_object() && vendors.contains("trussc") && vendors["trussc"].is_object()) addonVendor = vendors["trussc"];
    }
    string effectiveType = buildType.empty() ? "RelWithDebInfo" : buildType;
    const bool nativeBuild = kNativePreset && targetPreset == kNativePreset;
    if (nativeBuild) {
        if (rememberType && buildType.empty()) {
            effectiveType = trusscliBuild::rememberedNativeBuildType(addonVendor);
        }
        if (rememberType && !buildType.empty() && !dryRun && presetData.is_object()) {
            trusscliBuild::storeNativeBuildType(projectPath, buildType);
        }
    } else if (targetPreset == "web") {
        effectiveType = "MinSizeRel";
    } else if (targetPreset == "android") {
        effectiveType = "Release";
    }
    const auto generationState = readPresetState(projectPath);
    const string graphicsChoice = generationState.graphics;
    string backend = effectiveGraphics(graphicsChoice);
    if (nativeBuild && backend == "vulkan") backend += " (experimental)";
    if (targetPreset == "web") backend = generationState.webBackend == 0 ? "web (webgpu)" : "web (webgl)";
    if (targetPreset == "android") backend = "android (gles)";
    if (targetPreset == "ios") backend = "ios (metal)";
    out << "Config: " << effectiveType << ", " << backend << "\n";
    const auto localAddons = addonVendor.value("addonLocalPaths", Json::object());
    const auto savedAddons = addonVendor.value("addonPaths", Json::object());
    for (const auto& line : readProjectAddons(projectPath)) {
        auto spec = addonVersions::parse(line);
        resolveAddons |= !spec.owner.empty() || !spec.ref.empty() || localAddons.contains(spec.name);
        // An unqualified external addon acquired by add/update still uses HEAD.
        resolveAddons |= savedAddons.contains(spec.name) &&
            (addonRoot.empty() || !fs::is_directory(fs::path(addonRoot) / "addons" / spec.name));
    }
    if (resolveAddons) {
        if (addonRoot.empty()) throw runtime_error("addon resolution needs a concrete preset TRUSSC_DIR");
        resolvedAddonPaths = projectOps::resolveAddons(projectPath, addonRoot, false, input.update.addonLookup);
    }

    trusscVersion::markCachedUsed(addonRoot);
    for (const auto& addon : resolvedAddonPaths) trusscVersion::markCachedUsed(addon.second);

    // Windows: the presets pin the Visual Studio toolchain found when they were
    // written. If Visual Studio changed since, rewrite them (same targets and
    // IDE) and drop the native build folder; the configure below then runs on
    // the fresh presets. Same check as `trusscli doctor`.
    if (kNativePreset && targetPreset == kNativePreset) {
        ToolchainCheck toolchain;
        toolchain = checkPresetToolchain(trusscVersion::readBounded(presetsFile, 16 * 1024 * 1024),
            [](const string& path) { error_code ec; return fs::exists(path, ec); });
        if (shouldRefreshPresets(kNativePreset, targetPreset, toolchain)) {
            if (dryRun) {
                out << "[dry-run] would re-pin the Visual Studio paths in CMakePresets.json "
                        "and remove the native build folder\n";
            } else if (int rrc = refreshWindowsPresets(projectPath, toolchain, out, err)) {
                return rrc;
            }
        }
    }

    string cmake = findCMake();

    const string buildJobs = to_string(trusscliBuild::parallelBuildJobs(jobs, false, out));

    // cmake --build --preset <target> --parallel[=N] --config <type> [--clean-first]
    // Ninja does not export --parallel to custom commands. Carry the same
    // budget to the independent core build, without an inherited Make jobserver.
    vector<string> cmd = {cmake, "-E", "env", "--unset=MAKEFLAGS",
        "CMAKE_BUILD_PARALLEL_LEVEL=" + buildJobs,
        cmake, "--build", "--preset", targetPreset, "--parallel=" + buildJobs};
    // --config only affects multi-config generators (Xcode, Visual Studio). The
    // native presets are single-config (Unix Makefiles / Ninja), where --config
    // is silently ignored; there the build type is fixed at configure time by
    // CMAKE_BUILD_TYPE, which we pin below. Kept here so the build type also
    // applies on any future multi-config native preset.
    cmd.push_back("--config"); cmd.push_back(effectiveType);
    if (clean) cmd.push_back("--clean-first");

    // Name shown in the progress line ("Building <project> ...")
    error_code nameEc;
    fs::path projectDir = fs::weakly_canonical(projectPath, nameEc);
    string projectName = projectDir.filename().string();
    if (projectName.empty()) projectName = projectDir.parent_path().filename().string();
    projectName = sanitizeProjectName(projectName);

    // Give the child its directory without changing the caller's directory.
    processOptions.workingDirectory = fs::absolute(projectPath).string();
    const fs::path buildFolder = fs::path(projectPath) / ProjectGenerator::buildDirForPreset(targetPreset);

    // `cmake --build` cannot pass -D and does not configure a build folder
    // that has no cache (or only the cache of a failed configure), so those
    // cases need a configure pass
    // (`cmake --preset`) first. MCP flag changes also require configure;
    // every configure explicitly sets the requested MCP dev option.
    // The launcher resolves the working directory for each child.
    ConfigureInputs cfgIn = inspectBuildFolder(projectPath, targetPreset,
                                               kNativePreset ? kNativePreset : "");
    cfgIn.requestedBuildType = nativeBuild ? effectiveType : buildType;
    cfgIn.mcp = mcp;
    cfgIn.warnings = warnings;
    ConfigurePlan plan = planConfigure(cfgIn);
    if (nativeBuild) {
        const string desired = graphicsChoice == "default" || !validateGraphics(graphicsChoice).empty()
            ? "" : graphicsChoice;
        const string cached = readCMakeCacheValue((buildFolder / "CMakeCache.txt").string(), "TC_GFX_BACKEND");
        if (cached != desired && !plan.configure) {
            plan.configure = true;
            plan.defines.push_back(mcp ? "-DTRUSSC_MCP_DEV=ON" : "-DTRUSSC_MCP_DEV=OFF");
        }
        // Override stale cache values, including a temporary raw CMake override.
        if (plan.configure) plan.defines.push_back("-DTC_GFX_BACKEND=" + desired);
    }
    // Reuse CMake's configured scan (including explicit SOURCES and the
    // platform gate) rather than maintaining a second marker parser here.
    // A changed state makes the check fail and requests reconfiguration;
    // plain cmake --build keeps that same fast-fail behavior. Dry-run must
    // not execute the check, which can touch CMakeLists.txt on a toggle.
    const fs::path hotReloadCheck = buildFolder / "_tc_check_hot_reload.cmake";
    bool hotReloadChanged = false;
    if (!dryRun && !plan.configure && cfgIn.isNative &&
        fs::exists(hotReloadCheck)) {
        auto checkOptions = processOptions;
        checkOptions.workingDirectory = fs::absolute(buildFolder).string();
        // The expected fast-fail is replaced by the configure below.
        const auto checked = runProcess({cmake, "-P", "_tc_check_hot_reload.cmake"}, {}, checkOptions);
        result.stopped |= checked.stopped;
        hotReloadChanged = checked.exitCode != 0;
        if (result.stopped) return checked.exitCode;
    }
    if (hotReloadChanged) {
        out << "[HotReload] Reconfiguring before build...\n";
        plan.defines.push_back(mcp ? "-DTRUSSC_MCP_DEV=ON" : "-DTRUSSC_MCP_DEV=OFF");
        plan.configure = true;
    }
    for (const string& line : plan.messages) out << line << "\n";
    out.flush();   // print before cmake's own output, also through a pipe
    vector<string> cfg = {cmake, "--preset", targetPreset};
    cfg.insert(cfg.end(), plan.defines.begin(), plan.defines.end());
    bool needConfigure = plan.configure;
    bool webToolchainReset = false;
    if (targetPreset == "web") {
        // Resolve/acquire only for the configure/build, after validation and
        // metadata bootstrap. A saved user toolchain is usable without EMSDK.
        const auto previous = readCMakeCacheValue((buildFolder / "CMakeCache.txt").string(), "CMAKE_TOOLCHAIN_FILE");
        error_code toolchainEc;
        const bool missingToolchain = !previous.empty() && !fs::is_regular_file(previous, toolchainEc);
        const auto detected = prepareWebToolchain(projectPath);
        cfg.push_back("-DCMAKE_TOOLCHAIN_FILE=" + detected);
        emscriptenSdk::configurePython(cfg, processOptions.environment, detected);
        const auto python = processOptions.environment.find("EMSDK_PYTHON");
        if (emscriptenSdk::managedToolchain(detected) && python != processOptions.environment.end()) {
            const auto previousPython = readCMakeCacheValue((buildFolder / "CMakeCache.txt").string(), "Python3_EXECUTABLE");
            needConfigure |= previousPython != python->second;
        }
        const bool changedToolchain = !sameWebToolchain(previous, detected);
        needConfigure |= missingToolchain || changedToolchain;
        // CMake retains compiler paths when changing toolchains in an existing
        // cache. Start clean so a removed/moved SDK cannot compile again.
        if (!dryRun && !previous.empty() && (missingToolchain || changedToolchain)) {
            removeBuildDirectory(buildFolder);
            webToolchainReset = true;
        }
    }
    const string addonPathsJson = Json(resolvedAddonPaths).dump();
    const string cachedAddonPaths = readCMakeCacheValue((buildFolder / "CMakeCache.txt").string(), "TRUSSC_ADDON_PATHS");
    bool presetAddonPaths = false;
    if (presetData.is_object() && presetData.contains("configurePresets")) {
        for (const auto& preset : presetData["configurePresets"]) {
            if (preset.contains("cacheVariables") && preset["cacheVariables"].contains("TRUSSC_ADDON_PATHS")) presetAddonPaths = true;
        }
    }
    if ((resolveAddons && !resolvedAddonPaths.empty()) || !cachedAddonPaths.empty() || presetAddonPaths) {
        cfg.push_back("-DTRUSSC_ADDON_PATHS=" + addonPathsJson);
        cfg.push_back("-DTRUSSC_ADDON_ORDER=" + resolvedAddonPaths.order);
        const string cachedOrder = readCMakeCacheValue((buildFolder / "CMakeCache.txt").string(), "TRUSSC_ADDON_ORDER");
        needConfigure = needConfigure || cachedOrder != resolvedAddonPaths.order;
        needConfigure = needConfigure || cachedAddonPaths != addonPathsJson;
    }
    // Reset a previous temporary root using the saved selection or preset.
    // A legacy cache without TRUSSC_DIR continues using CMake's own defaults.
    const string cachedRoot = readCMakeCacheValue((buildFolder / "CMakeCache.txt").string(), "TRUSSC_DIR");
    if (!addonRoot.empty() && (!selectedRoot.empty() || !cachedRoot.empty())) {
        string coreDir = addonRoot + "/core";
        cfg.push_back("-DTRUSSC_DIR=" + coreDir);
        needConfigure = needConfigure || fs::path(cachedRoot) != fs::path(coreDir);
    }
    if (input.checkWeb) {
        // Always refresh the database: source lists and local.cmake settings
        // may have changed since the last check without changing the cache.
        cfg.push_back("-DCMAKE_EXPORT_COMPILE_COMMANDS=ON");
        needConfigure = true;
    }

    if (dryRun) {
        // Print the commands instead of running them (one line each).
        auto printCommand = [&](const vector<string>& argv) {
            out << "[dry-run]";
            for (const string& a : argv) {
                if (a.find_first_of(" \t\"") == string::npos && !a.empty()) out << ' ' << a;
                else out << " \"" << a << '"';
            }
            out << "\n";
        };
        if (needConfigure) printCommand(cfg);
        if (input.checkWeb) out << "[dry-run] check app sources from "
            << (buildFolder / "compile_commands.json").string() << " with -fsyntax-only\n";
        else printCommand(cmd);
        return 0;
    }

    // The full output of configure and build always goes to <build folder>/build.log
    // (overwritten on each build). The screen gets the short form unless --verbose.
    // Both streams of the child arrive as one ordered stream (runCaptured).
    error_code logEc;
    fs::create_directories(buildFolder, logEc);
    const string logDisplay = cfgIn.buildDir + "/build.log";
    ofstream logFile(fs::path(projectPath) / logDisplay, ios::binary | ios::trunc);
    const bool haveLog = logFile.is_open();
    if (!haveLog) log("cannot write " + logDisplay + " (the full output is not saved).", MessageKind::Warning);
    const auto startedAt = chrono::steady_clock::now();
    auto elapsedSeconds = [&]() {
        return chrono::duration<double>(chrono::steady_clock::now() - startedAt).count();
    };
    BuildOutputFilter::Options filterOptions;
    filterOptions.verbose = verbose;
    filterOptions.progress = input.progress;
    filterOptions.project = projectName;
    filterOptions.logDisplayPath = haveLog ? logDisplay : "";
    vector<fs::path> excludedSources = {buildFolder, fs::path(projectPath) / "addons"};
    if (!addonRoot.empty()) {
        excludedSources.push_back(fs::path(addonRoot) / "core");
        excludedSources.push_back(fs::path(addonRoot) / "addons");
    }
    for (const auto& addon : resolvedAddonPaths) excludedSources.push_back(addon.second);
    optional<WebBuildWarnings> webWarnings;
    if (targetPreset == "web") webWarnings.emplace(projectPath, excludedSources, buildFolder);
    bool webSdkSwitchMessageSeen = false;
    string webSdkSwitchTail;
    const string webSdkSwitchReason = "Emscripten SDK location changed";
    auto runFiltered = [&](const vector<string>& argv, BuildOutputFilter::Phase phase) {
        // Only configure/build failures can justify update advice.
        advice.projectPath = projectPath;
        advice.buildDir = ProjectGenerator::buildDirForPreset(targetPreset);
        filterOptions.phase = phase;
        if (input.phase) input.phase(phase == BuildOutputFilter::Phase::Build ?
            OperationPhase::Building : OperationPhase::Configuring);
        if (phase == BuildOutputFilter::Phase::Build) {
            // Written by the configure above (or an earlier one)
            filterOptions.totalFiles = countCompileCommands((buildFolder / "compile_commands.json").string());
        }
        if (phase == BuildOutputFilter::Phase::Build && selectedRoot.empty()) {
            const auto core = readCMakeCacheValue((buildFolder / "CMakeCache.txt").string(), "TRUSSC_DIR");
            if (!core.empty()) {
                fs::path corePath(core);
                if (corePath.is_relative()) corePath = buildFolder / corePath;
                advice.frameworkRoot = corePath.lexically_normal().parent_path();
            }
        }
        BuildOutputFilter filter(out, haveLog ? &logFile : nullptr, filterOptions);
        filter.begin();
        const auto child = runProcess(argv, [&](const char* data, size_t size) {
            if (webWarnings) webWarnings->write(data, size);
            if (webToolchainReset && !webSdkSwitchMessageSeen) {
                webSdkSwitchTail.append(data, size);
                webSdkSwitchMessageSeen = webSdkSwitchTail.find(webSdkSwitchReason) != string::npos;
                // Retain enough for a diagnostic split across child chunks.
                if (webSdkSwitchTail.size() > webSdkSwitchReason.size())
                    webSdkSwitchTail.erase(0, webSdkSwitchTail.size() - webSdkSwitchReason.size());
            }
            filter.write(data, size);
        }, processOptions);
        result.stopped |= child.stopped;
        const int code = child.exitCode;
        filter.end(code, elapsedSeconds());
        advice.failure = filter.failure();
        if (phase == BuildOutputFilter::Phase::Configure)
            advice.failure.stage = BuildOutputFilter::FailureStage::Configure;
        return code;
    };

    int rc = 0;
    if (needConfigure) rc = runFiltered(cfg, BuildOutputFilter::Phase::Configure);
    // Normally the shared-core runner explains the switch. Also explain a
    // project reset when that core already uses the selected SDK (or configure
    // failed before reaching it), without printing a second switch message.
    if (webToolchainReset && !webSdkSwitchMessageSeen)
        out << "[build] Emscripten SDK location changed or the recorded toolchain is missing; configuring "
            << buildFolder.string() << " fresh.\n";
    const auto checkHeaders = buildFolder / "_tc_web_check_headers.cmake";
    if (rc == 0 && input.checkWeb && !result.stopped && fs::exists(checkHeaders))
        rc = runFiltered({cmake, "-P", fs::absolute(checkHeaders).string()}, BuildOutputFilter::Phase::Configure);
    if (rc == 0 && !result.stopped && !(input.cancel && input.cancel->stopRequested())) {
        if (input.checkWeb) {
            ifstream commands(buildFolder / "compile_commands.json");
            if (!commands) throw runtime_error("cannot read Web compile_commands.json");
            const auto database = Json::parse(commands);
            if (!database.is_array()) throw runtime_error("Web compile_commands.json must contain an array");
            size_t checked = 0;
            for (const auto& entry : database) {
                auto directory = fs::path(entry.at("directory").get<string>());
                if (directory.is_relative()) directory = buildFolder / directory;
                auto source = fs::path(entry.at("file").get<string>());
                if (source.is_relative()) source = directory / source;
                if (!webWarnings->includesSource(source)) continue;
                const auto arguments = entry.contains("arguments")
                    ? entry.at("arguments").get<vector<string>>()
                    : splitWebCompileCommand(entry.at("command").get<string>());
                processOptions.workingDirectory = directory.string();
                if (input.phase) input.phase(OperationPhase::Building);
                // Keep every syntax diagnostic visible, using the normal build
                // filter's screen line handling and unchanged raw log output.
                BuildOutputFilter::Options syntaxOptions;
                syntaxOptions.verbose = true;
                BuildOutputFilter filter(out, haveLog ? &logFile : nullptr, syntaxOptions);
                filter.begin();
                const auto child = runProcess(webSyntaxCommand(arguments), [&](const char* data, size_t size) {
                    webWarnings->write(data, size);
                    filter.write(data, size);
                }, processOptions);
                filter.end(child.exitCode, elapsedSeconds());
                result.stopped |= child.stopped;
                rc = child.exitCode;
                ++checked;
                if (rc != 0 || result.stopped || (input.cancel && input.cancel->stopRequested())) break;
            }
            if (!checked) throw runtime_error("no app sources found in Web compile_commands.json");
        } else rc = runFiltered(cmd, BuildOutputFilter::Phase::Build);
    }
#ifdef _WIN32
    // CMake owns this decision and may update it during an automatic reconfigure.
    string hotReloadState;
    ifstream(buildFolder / ".tc_hot_reload_state") >> hotReloadState;
#endif

    if (input.finished) input.finished();
    if (webWarnings) result.webWarnings = webWarnings->finish();
    if (rc != 0) {
        // The short summary already says Failed; --verbose keeps the old line.
        if (verbose) err << "Build failed (exit code " << rc << ").\n";
#ifdef _WIN32
        if (hotReloadState == "ON") {
            log("the guest can use only TrussC and code linked into the guest; "
                "main.cpp functions and host-only libraries are not visible.", MessageKind::Warning);
        }
#endif
    }
    return rc;
}

Result build(const BuildInput& input, const LogCallback& callback) {
    Result result;
    // Bound (long build transcripts): retain at most 2 MiB and 32768 chunks, including the truncation notice.
    constexpr size_t maxLogBytes = 2 * 1024 * 1024, maxLogEntries = 32768;
    const string truncationNotice = "[Earlier build output truncated]\n";
    deque<string> retained;
    size_t retainedBytes = 0;
    bool truncated = false;
    auto log = [&](const string& message, MessageKind kind) {
        if (kind == MessageKind::Warning) result.warnings.push_back(message);
        else {
            const size_t budget = maxLogBytes - truncationNotice.size();
            truncated |= message.size() > budget;
            retained.push_back(message.size() > budget ? message.substr(message.size() - budget) : message);
            retainedBytes += retained.back().size();
            while (retainedBytes > budget || retained.size() >= maxLogEntries) {
                retainedBytes -= retained.front().size();
                retained.pop_front();
                truncated = true;
            }
        }
        if (kind == MessageKind::ErrorOutput) result.failureReason += message;
        if (callback) callback(message, kind);
    };
    ScopedDiagnostics diagnostics(log);
    CallbackBuffer output([&](const string& text) { log(text, MessageKind::Output); });
    CallbackBuffer errors([&](const string& text) { log(text, MessageKind::ErrorOutput); });
    ostream out(&output), err(&errors);
    AdviceInput advice;
    try {
        result.exitCode = executeBuild(input, result, log, out, err, advice);
        result.stopped |= input.cancel && input.cancel->stopRequested();
        result.success = result.exitCode == 0 && !result.stopped;
        if (result.success) {
            result.failureReason.clear();
            if (input.targetPreset == "ios" && !input.dryRun) {
                const fs::path project = input.update.projectPath.empty() ? detectProjectRoot() : input.update.projectPath;
                const string name = sanitizeProjectName(fs::canonical(project).filename().string());
                const fs::path xcode = project / ProjectGenerator::buildDirForPreset("ios") / (name + ".xcodeproj");
                result.artifact = fs::absolute(xcode).string();
                result.message = "Xcode project: " + result.artifact;
                // Xcode chooses a configuration/SDK-specific app directory.
                error_code error;
                const auto root = project / ProjectGenerator::buildDirForPreset("ios");
                for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, error), end;
                     it != end && !error; it.increment(error)) {
                    if (it->path().extension() == ".app") {
                        result.artifact = fs::absolute(it->path()).string();
                        result.message += "\niOS app: " + result.artifact;
                        it.disable_recursion_pending();
                    } else if (it->path().extension() == ".xcodeproj") {
                        it.disable_recursion_pending();
                    }
                }
                log(result.message + "\n", MessageKind::Output);
            }
            if (!input.dryRun && !input.checkWeb) {
                try { recordSuccessfulBuild(advice); }
                catch (const exception& error) { log(error.what(), MessageKind::Warning); }
            }
        }
        if (!result.success && result.failureReason.empty())
            result.failureReason = result.stopped ? "Build stopped" : "Build failed (exit code " + to_string(result.exitCode) + ").";
    } catch (const exception& error) {
        // The Hub owns its neutral SDK cancellation note. Preserve ordinary CLI
        // diagnostics and all errors that were not a user-requested stop.
        if (!(input.confirmSdkDownload && input.cancel && input.cancel->stopRequested()))
            err << "Error: " << error.what() << "\n";
    }
    result.stopped |= input.cancel && input.cancel->stopRequested();
    if (!result.success && !result.stopped) {
        try { result.updateAdvice = adviseUpdate(advice); }
        catch (const exception&) { /* Unreadable evidence does not justify advice. */ }
    }
    if (truncated) result.logLines.push_back(truncationNotice);
    result.logLines.insert(result.logLines.end(), retained.begin(), retained.end());
    return result;
}
} // namespace projectOps
