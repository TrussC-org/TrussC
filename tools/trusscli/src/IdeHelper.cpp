#include "IdeHelper.h"
#include "ProjectName.h"
#include "GeneratedFile.h"
#include "ProcessCapture.h"
#ifdef _WIN32
#include "VsDetector.h"
#include <windows.h>
#include <shellapi.h>
#endif
#include <cstdlib>
#include <fstream>
#include <sstream>

using namespace std;

// Called on the Hub's launch worker, including all filesystem/CLI discovery.
// Some launchers remain alive for the editor's lifetime: observe only startup.
static string launchEditor(const vector<string>& argv, projectOps::ProcessOptions options) {
    options.inheritOutput = true;
    // Bound (startup feedback): observe failures for five seconds without waiting for editor lifetime.
    options.detachAfter = chrono::seconds(5);
#ifdef _WIN32
    options.waitForExit = true;
    options.noConsole = options.hideConsole;
#endif
    const auto result = projectOps::runProcess(argv, {}, options);
    if (result.exitCode == 0) return {};
    return argv.front() + (result.exitCode == -1 ? " could not be started" : " exited with code " + to_string(result.exitCode));
}

#ifdef _WIN32
// devenv.exe of the newest Visual Studio installation that has one, or empty.
static fs::path findDevenv() {
    for (const auto& vs : VsDetector::detectInstalledVersions()) {   // newest first
        if (vs.installPath.empty()) continue;
        const fs::path devenv = fs::path(vs.installPath) / "Common7" / "IDE" / "devenv.exe";
        error_code error;
        if (fs::is_regular_file(devenv, error)) return devenv;
    }
    return {};
}
#endif

string IdeHelper::openInIde(IdeType ideType, const string& projectPath) {
    const string path = fs::absolute(projectPath).string();
    vector<string> argv;
    projectOps::ProcessOptions options;
    const bool isFile = fs::is_regular_file(path);
    options.workingDirectory = isFile ? fs::path(path).parent_path().string() : path;
    options.inheritOutput = true;

#ifdef __APPLE__
    switch (ideType) {
        case IdeType::VSCode:
            argv = {"open", "-a", "Visual Studio Code", path};
            break;
        case IdeType::Cursor:
            argv = {"open", "-a", "Cursor", path};
            break;
        case IdeType::Xcode: {
            if (isFile) { argv = {"open", "-a", "Xcode", path}; break; }
            // Find and open xcode/*.xcodeproj
            string xcodePath = path + "/xcode";
            if (fs::exists(xcodePath)) {
                for (const auto& entry : fs::directory_iterator(xcodePath)) {
                    string name = entry.path().filename().string();
                    if (name.find(".xcodeproj") != string::npos) {
                        argv = {"open", entry.path().string()};
                        break;
                    }
                }
            }
            if (argv.empty()) {
                return "Xcode project not found. Run Update first.";
            }
            break;
        }
        case IdeType::VisualStudio:
            return "Visual Studio is not available on macOS";
        case IdeType::CMakeOnly:
            argv = isFile ? vector<string>{"open", path} : vector<string>{"open", "-a", "Terminal", path};
            break;
    }
#elif defined(_WIN32)
    // Windows programs such as explorer.exe ignore mixed-slash paths, so pass backslashes.
    const fs::path nativePath = fs::path(path).make_preferred();
    switch (ideType) {
        case IdeType::VSCode:
        case IdeType::Cursor: {
            options.hideConsole = true;
            const string name = (ideType == IdeType::VSCode) ? "code" : "cursor";
            return launchEditor({name, nativePath.string()}, options);
        }
        case IdeType::Xcode:
            return "Xcode is not available on Windows";
        case IdeType::VisualStudio: {
            // A solution file is opened by devenv.exe itself: explorer.exe asks "Choose an app"
            // for .slnx when the user has no explicit association.
            fs::path solution;
            if (isFile) solution = nativePath;
            else {
                const fs::path vsPath = nativePath / "vs";
                error_code error;
                if (fs::exists(vsPath, error)) {
                    for (const auto& entry : fs::directory_iterator(vsPath, error)) {
                        if (entry.path().filename().string().find(".sln") != string::npos) {
                            solution = fs::path(entry.path()).make_preferred();
                            break;
                        }
                    }
                }
                if (solution.empty()) return "Visual Studio project not found. Run Update first.";
            }
            const fs::path devenv = findDevenv();
            if (!devenv.empty()) {
                const string problem = launchEditor({devenv.string(), solution.string()}, options);
                if (!problem.empty()) return "Failed to start Visual Studio: " + problem;
                return "";
            }
            // No devenv.exe found: let Windows open it with the registered application.
            const wstring wideSolution = solution.wstring();
            const wstring wideDirectory = fs::path(options.workingDirectory).wstring();
            const auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", wideSolution.c_str(), nullptr,
                wideDirectory.empty() ? nullptr : wideDirectory.c_str(), SW_SHOWNORMAL));
            if (result <= 32)
                return "Failed to open " + solution.filename().string() + ": Visual Studio (devenv.exe) was not found and no application is registered for it (ShellExecute code " + to_string(static_cast<long long>(result)) + ")";
            return "";
        }
        case IdeType::CMakeOnly:
            if (isFile) { return launchEditor({"explorer.exe", nativePath.string()}, options); }
            // Start an interactive terminal in the project directory.
            argv = {"cmd.exe", "/k"};
            options.newConsole = true;
            break;
    }
#else
    // Observe startup failures on the worker; a running editor is left alone.
    string problem;
    switch (ideType) {
        case IdeType::VSCode:
        case IdeType::Cursor:
            problem = launchEditor({ideType == IdeType::VSCode ? "code" : "cursor", path}, options);
            break;
        case IdeType::Xcode:
            return "Xcode is not available on Linux";
        case IdeType::VisualStudio:
            return "Visual Studio is not available on Linux";
        case IdeType::CMakeOnly:
            if (isFile) { problem = launchEditor({"xdg-open", path}, options); break; }
            problem = launchEditor({"x-terminal-emulator", "--working-directory=" + path}, options);
            if (!problem.empty()) problem = launchEditor({"gnome-terminal", "--working-directory=" + path}, options);
            break;
    }
    if (!problem.empty()) return "Failed to open project in " + string(getIdeName(ideType)) + ": " + problem;
    return "";
#endif

    return argv.empty() ? string{} : launchEditor(argv, options);
}

string IdeHelper::openFileInProject(IdeType ideType, const string& projectPath, const string& filePath, int line) {
    if (ideType != IdeType::VSCode && ideType != IdeType::Cursor) return openInIde(ideType, filePath);
    const bool vscode = ideType == IdeType::VSCode;
    string cli = vscode ? "code" : "cursor";
#ifdef __APPLE__
    // Apps started from Finder get a minimal PATH, so look for the editor's CLI
    // where its installer and Homebrew put it, then inside the app bundle.
    const string bundle = vscode ? "Visual Studio Code.app" : "Cursor.app";
    const string bundleCli = "/Contents/Resources/app/bin/" + cli;
    // The bundle's own CLI comes first: a "code" shim on PATH can belong to another
    // editor (Cursor installs one), so PATH shims count only if they lead into this bundle.
    const char* home = getenv("HOME");
    vector<string> candidates = {"/Applications/" + bundle + bundleCli};
    if (home) candidates.push_back(string(home) + "/Applications/" + bundle + bundleCli);
    candidates.push_back("/usr/local/bin/" + cli);
    candidates.push_back("/opt/homebrew/bin/" + cli);
    cli.clear();
    for (size_t i = 0; i < candidates.size(); ++i) {
        std::error_code error;
        if (!fs::is_regular_file(candidates[i], error)) continue;
        if (i >= candidates.size() - 2 && fs::canonical(candidates[i], error).string().find("/" + bundle + "/") == string::npos) continue;
        cli = candidates[i];
        break;
    }
    // No CLI found: open the file alone, as before.
    if (cli.empty()) return openInIde(ideType, filePath);
#endif
    const string project = fs::absolute(projectPath).make_preferred().string();
    const string file = fs::absolute(filePath).make_preferred().string();
    // "code <folder> <file>" opens the folder (or focuses the window that has it)
    // and the file in that window; -g adds the line.
    vector<string> argv = {cli, project};
    if (line > 0) {
        argv.push_back("-g");
        argv.push_back(file + ":" + to_string(line));
    } else argv.push_back(file);
    projectOps::ProcessOptions options;
    options.workingDirectory = project;
    options.inheritOutput = true;
#ifdef _WIN32
    options.hideConsole = true;
#endif
    const auto problem = launchEditor(argv, options);
    return problem.empty() ? string{} : "Failed to open the file in " + string(getIdeName(ideType)) + ": " + problem;
}

void IdeHelper::generateXcodeSchemes(const string& path) {
    string xcodePath = path + "/xcode";
    string projectName = sanitizeProjectName(fs::path(path).filename().string());

    // Find .xcodeproj
    string xcodeprojPath;
    if (!fs::exists(xcodePath)) return;

    for (const auto& entry : fs::directory_iterator(xcodePath)) {
        if (entry.path().extension() == ".xcodeproj") {
            xcodeprojPath = entry.path().string();
            break;
        }
    }
    if (xcodeprojPath.empty()) return;

    // Scheme directory
    string schemesDir = xcodeprojPath + "/xcshareddata/xcschemes";
    if (!fs::exists(schemesDir)) return;

    // Find original scheme file
    string originalScheme;
    for (const auto& entry : fs::directory_iterator(schemesDir)) {
        if (entry.path().extension() == ".xcscheme") {
            originalScheme = entry.path().string();
            break;
        }
    }
    if (originalScheme.empty()) return;

    // Read scheme contents
    ifstream schemeFile(originalScheme);
    if (!schemeFile.is_open()) return;
    stringstream buffer;
    buffer << schemeFile.rdbuf();
    string schemeContent = buffer.str();
    schemeFile.close();

    // Generate Debug scheme (keep default buildConfiguration = "Debug")
    string debugScheme = schemesDir + "/" + projectName + " Debug.xcscheme";
    writeGeneratedFile(debugScheme, schemeContent);

    // Generate Release scheme (change buildConfiguration to RelWithDebInfo)
    string releaseContent = schemeContent;
    string searchStr = "buildConfiguration=\"Debug\"";
    string replaceStr = "buildConfiguration=\"RelWithDebInfo\"";
    size_t pos = 0;
    while ((pos = releaseContent.find(searchStr, pos)) != string::npos) {
        releaseContent.replace(pos, searchStr.length(), replaceStr);
        pos += replaceStr.length();
    }
    string releaseScheme = schemesDir + "/" + projectName + " Release.xcscheme";
    writeGeneratedFile(releaseScheme, releaseContent);

    // Keep the original until both replacement schemes are safely written.
    if (originalScheme != debugScheme && originalScheme != releaseScheme) {
        fs::remove(originalScheme);
    }
}

const char* IdeHelper::getIdeName(IdeType type) {
    switch (type) {
        case IdeType::CMakeOnly: return "CMake only";
        case IdeType::VSCode: return "VSCode";
        case IdeType::Cursor: return "Cursor";
        case IdeType::Xcode: return "Xcode";
        case IdeType::VisualStudio: return "Visual Studio";
    }
    return "Unknown";
}

const char* IdeHelper::getIdeId(IdeType type) {
    switch (type) {
        case IdeType::CMakeOnly: return "cmake";
        case IdeType::VSCode: return "vscode";
        case IdeType::Cursor: return "cursor";
        case IdeType::Xcode: return "xcode";
        case IdeType::VisualStudio: return "vs";
    }
    return "vscode";
}

bool IdeHelper::parseIdeId(const string& id, IdeType& out) {
    if      (id == "vscode") out = IdeType::VSCode;
    else if (id == "cursor") out = IdeType::Cursor;
    else if (id == "xcode")  out = IdeType::Xcode;
    else if (id == "vs")     out = IdeType::VisualStudio;
    else if (id == "cmake")  out = IdeType::CMakeOnly;
    else return false;
    return true;
}
