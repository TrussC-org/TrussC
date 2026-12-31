#include "ProjectOps.h"
#include "RunMonitor.h"
#include "RunMcpInfo.h"
#include "GeneratedFile.h"
#include "ProjectName.h"
#include "ProjectGenerator.h"
#include "EmscriptenSdk.h"
#include "PresetRoot.h"
#include <deque>
#include <functional>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <sstream>
#include <stdexcept>
#include <algorithm>
#include <chrono>
#include <thread>
#include <regex>
#ifdef _WIN32
#include <winsock2.h>
#include <iphlpapi.h>
#include <ws2tcpip.h>
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ws2_32.lib")
#else
#include <ifaddrs.h>
#include <net/if.h>
#include <arpa/inet.h>
#endif
#ifdef __linux__
#include <cerrno>
#include <chrono>
#include <thread>
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

using namespace std;
namespace fs = std::filesystem;
namespace projectOps {
// Next to build.log in the native build folder. Volatile by design: overwritten
// per GUI run and gone when the build folder is recreated (Graphics switch,
// clean, regenerate). bin/ would ship it with `trusscli pack`.
fs::path runMonitorLogPath(const string& projectPath) {
    return fs::path(projectPath) / ProjectGenerator::buildDirForPreset(kNativePreset ? kNativePreset : "") / "run-monitor.log";
}

// Beside run-monitor.log, same lifetime: written when the CLI launches a dev build with
// --mcp, removed when the app exits. `trusscli profile` attaches through it.
fs::path runMcpInfoPath(const string& projectPath) {
    return fs::path(projectPath) / ProjectGenerator::buildDirForPreset(kNativePreset ? kNativePreset : "") / "run-mcp.json";
}

#ifdef __linux__
struct SessionTempDirectory {
    char path[sizeof("/tmp/trusscli-session-XXXXXX")] = "/tmp/trusscli-session-XXXXXX";
    SessionTempDirectory() {
        if (!mkdtemp(path)) throw runtime_error("failed to create session temporary directory");
    }
    ~SessionTempDirectory() {
        error_code error;
        fs::remove_all(path, error);
    }
};

static void stopXinit(pid_t pid) {
    kill(pid, SIGTERM);
    // Bound (xinit may ignore SIGTERM): wait 3 s, then SIGKILL and reap.
    const auto deadline = chrono::steady_clock::now() + chrono::seconds(3);
    while (chrono::steady_clock::now() < deadline) {
        const pid_t waited = waitpid(pid, nullptr, WNOHANG);
        if (waited == pid || (waited == -1 && errno != EINTR)) return;
        this_thread::sleep_for(chrono::milliseconds(50));
    }
    kill(pid, SIGKILL);
    while (waitpid(pid, nullptr, 0) == -1 && errno == EINTR) {}
}

// Keep the existing X11/labwc lifecycle together, including its CLI messages.
static ProcessResult launchDisplaySession(const string& session, const string& binPath,
    const function<ProcessResult(const vector<string>&)>& launch, const LogCallback& emit, CancelHandle* cancel) {
    if (session == "labwc") {
        emit("Launching via labwc Wayland session ...\n", MessageKind::Output);
        SessionTempDirectory temp;
        const string stem = string(temp.path) + "/app";
        const string scriptPath = stem + ".sh", rcPath = stem + ".rc";
        string quotedBinary = "'";
        for (const char ch : binPath) {
            if (ch == '\'') quotedBinary += "'\\''";
            else quotedBinary += ch;
        }
        quotedBinary += "'";
        {
            ofstream script(scriptPath, ios::binary);
            script << "#!/bin/sh\n" << quotedBinary
                   << "\nprintf '%s\\n' \"$?\" > '" << rcPath << "'\n";
            script.close();
            if (!script) throw runtime_error("failed to write labwc wrapper");
        }
        if (chmod(scriptPath.c_str(), 0700) != 0)
            throw runtime_error("failed to make labwc wrapper executable");
        auto child = launch({"labwc", "-S", scriptPath});
        // labwc can crash on shutdown after the app exits; prefer the app's status.
        ifstream statusFile(rcPath, ios::binary);
        // Bound (status file): read at most 16 bytes; longer content keeps labwc's result.
        char bytes[16];
        statusFile.read(bytes, sizeof(bytes));
        const auto size = statusFile.gcount();
        if (statusFile.bad() || statusFile.peek() != char_traits<char>::eof()) return child;
        istringstream status(string(bytes, static_cast<size_t>(size)));
        int appCode;
        if (status >> appCode && appCode >= 0 && appCode <= 255) {
            status >> ws;
            if (status.eof()) child.exitCode = appCode;
        }
        return child;
    }
    if (session == "x11") {
        if (access("/tmp/.X11-unix/X0", F_OK) == 0 || access("/tmp/.X0-lock", F_OK) == 0) {
            emit("Error: display :0 is already in use (is a desktop running?). "
                 "--session x11 is for a machine without a desktop session.\n", MessageKind::ErrorOutput);
            return {-1, false};
        }
        // On Pi 5 (modesetting + V3D), running the binary directly as
        // xinit's client races with driver init and the app renders
        // invisibly. A window manager must be running before our GL
        // client connects, but the default xinitrc also spawns xterm
        // and friends which flash on screen. Use a minimal custom
        // xinitrc that only runs twm, then run the binary as a
        // separate X client with DISPLAY=:0:
        //   1. Write a temp xinitrc: `exec twm`
        //   2. Spawn xinit on vt7 with that script as the client
        //   3. Wait for the X socket
        //   4. Authorize the local user via xhost
        //   5. Run the binary
        //   6. Tear xinit down when the app exits
        emit("Launching via xinit (X11 session) on vt7 ...\n", MessageKind::Output);

        // 1. Write minimal xinitrc. Single-window apps work fine with
        // no WM (verified on Pi 5), so we don't make a WM a hard dep.
        // If twm or openbox happens to be installed though, prefer it
        // — it helps with multi-window scenarios such as file dialogs,
        // popups, or apps that open additional windows. Otherwise just
        // keep the X session alive with sleep infinity.
        SessionTempDirectory temp;
        const string xinitrcPath = string(temp.path) + "/xinitrc.sh";
        {
            ostringstream f;
            f << "#!/bin/sh\n"
              << "if command -v twm >/dev/null 2>&1; then\n"
              << "    exec twm\n"
              << "elif command -v openbox >/dev/null 2>&1; then\n"
              << "    exec openbox\n"
              << "else\n"
              << "    exec sleep infinity\n"
              << "fi\n";
            writeGeneratedFile(xinitrcPath, f.str());
        }
        chmod(xinitrcPath.c_str(), 0755);

        vector<char*> xinitArgv = {
            (char*)"xinit",
            (char*)xinitrcPath.c_str(),
            (char*)"--", (char*)":0", (char*)"vt7", nullptr
        };
        cout.flush();
        cerr.flush();
        posix_spawnattr_t attributes;
        posix_spawnattr_init(&attributes);
        if (cancel) {
            posix_spawnattr_setpgroup(&attributes, 0);
            posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
        }
        pid_t xinitPid = 0;
        const int error = posix_spawnp(&xinitPid, "xinit", nullptr, &attributes,
                                      xinitArgv.data(), environ);
        posix_spawnattr_destroy(&attributes);
        if (error != 0) {
            emit("Error: failed to spawn xinit (is xserver-xorg installed?)\n", MessageKind::ErrorOutput);
            return {-1, false};
        }

        // 2. Poll for the X socket (<=6s).
        bool xReady = false;
        for (int i = 0; i < 30; ++i) {
            if (access("/tmp/.X11-unix/X0", F_OK) == 0) { xReady = true; break; }
            usleep(200000);
        }
        if (!xReady) {
            emit("Error: X server did not start within 6 seconds\n", MessageKind::ErrorOutput);
            stopXinit(xinitPid);
            return {-1, false};
        }
        sleep(1);  // let twm settle

        setenv("DISPLAY", ":0", 1);

        // 3. Authorize this user so DISPLAY=:0 connects without needing
        // the server's XAUTHORITY file (which xinit keeps private).
        const char* user = getenv("USER");
        if (user && *user) {
            launch({"xhost", string("+SI:localuser:") + user});
        }

        // 4. Run the app (blocks until it exits).
        const auto rc = launch({binPath});

        // 5. Tear down the X session.
        stopXinit(xinitPid);
        return rc;
    }
    return launch({binPath});
}
#endif

vector<string> parseAndroidDevices(const string& output) {
    vector<string> devices;
    istringstream lines(output);
    string line;
    while (getline(lines, line)) {
        istringstream fields(line);
        string serial;
        string state;
        if (fields >> serial >> state && state == "device") devices.push_back(serial);
    }
    return devices;
}

string androidPackageName(const string& projectName) {
    string name = projectName;
    for (char& ch : name) {
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '_')) ch = '_';
    }
    if (!name.empty() && name[0] >= '0' && name[0] <= '9') name = "app" + name;
    return "com.trussc." + name;
}

static string androidTool(const string& name, bool buildTools = false) {
    for (const char* variable : {"ANDROID_HOME", "ANDROID_SDK_ROOT"}) {
        const char* value = getenv(variable);
        if (!value || !*value) continue;
        const fs::path sdk(value);
        if (!buildTools) {
            const auto tool = findExecutable((sdk / "platform-tools" / name).string());
            if (!tool.empty()) return tool;
        } else {
            vector<fs::path> versions;
            error_code error;
            for (const auto& entry : fs::directory_iterator(sdk / "build-tools", error))
                if (entry.is_directory()) versions.push_back(entry.path());
            sort(versions.rbegin(), versions.rend());
            for (const auto& version : versions) {
                const auto tool = findExecutable((version / name).string());
                if (!tool.empty()) return tool;
            }
        }
    }
    return findExecutable(name);
}

string findAndroidAdb() {
    return androidTool("adb");
}

static vector<string> webAddresses(const string& host) {
    if (host == "localhost" || host == "::1" || host.compare(0, 4, "127.") == 0) return {};
    if (host != "0.0.0.0" && host != "::") return {host};
    vector<string> addresses;
#ifdef _WIN32
    ULONG size = 16384;
    vector<unsigned char> storage(size);
    auto* adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.data());
    ULONG status = GetAdaptersAddresses(AF_UNSPEC, 0, nullptr, adapters, &size);
    if (status == ERROR_BUFFER_OVERFLOW) {
        storage.resize(size);
        adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(storage.data());
        status = GetAdaptersAddresses(AF_UNSPEC, 0, nullptr, adapters, &size);
    }
    if (status != NO_ERROR) return addresses;
    for (auto* adapter = adapters; adapter; adapter = adapter->Next) {
        if (adapter->OperStatus != IfOperStatusUp || adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        for (auto* item = adapter->FirstUnicastAddress; item; item = item->Next) {
            const auto* address = item->Address.lpSockaddr;
#else
    ifaddrs* interfaces = nullptr;
    if (getifaddrs(&interfaces) != 0) return addresses;
    for (auto* item = interfaces; item; item = item->ifa_next) {
        if (!(item->ifa_flags & IFF_UP) || (item->ifa_flags & IFF_LOOPBACK)) continue;
        const auto* address = item->ifa_addr;
#endif
        if (!address || address->sa_family != (host == "::" ? AF_INET6 : AF_INET)) continue;
        char text[INET6_ADDRSTRLEN] = {};
        const void* bytes = address->sa_family == AF_INET
            ? static_cast<const void*>(&reinterpret_cast<const sockaddr_in*>(address)->sin_addr)
            : static_cast<const void*>(&reinterpret_cast<const sockaddr_in6*>(address)->sin6_addr);
        if (!inet_ntop(address->sa_family, bytes, text, sizeof(text))) continue;
        const string value(text);
        if (value.compare(0, 8, "169.254.") == 0) continue;
        if (address->sa_family == AF_INET6) {
            const auto* octets = static_cast<const unsigned char*>(bytes);
            if (octets[0] == 0xfe && (octets[1] & 0xc0) == 0x80) continue;
        }
        addresses.push_back(value);
    }
#ifdef _WIN32
    }
#else
    freeifaddrs(interfaces);
#endif
    return addresses;
}

static void runWeb(const RunInput& input, const string& project, const string& name,
    Result& result, const LogCallback& emit, CancelHandle* cancel) {
    const auto html = (fs::path(project) / "bin" / (name + ".html")).string();
    if (!fs::exists(html)) throw runtime_error("built HTML not found at " + html);
    emit("Launching web server for " + html + " ...\n", MessageKind::Output);
    const auto detected = chooseToolchainFile(ProjectGenerator::detectEmscriptenToolchain(),
        readPresetState(project).webToolchainFile, "");
    const auto webEnvironment = emscriptenSdk::environment(detected);
    const auto runtime = webEnvironment.find("EMSDK_PYTHON");
    const string python = runtime == webEnvironment.end() ? "python3" : runtime->second;
    vector<string> server;
    if (!detected.empty()) {
        // 6.0.2 ships emrun.exe + emrun.py on Windows, and emrun + emrun.py
        // on Unix. Run the script explicitly so its env-python shebang cannot
        // bypass the SDK runtime. No emrun.bat is shipped.
        const auto directory = fs::path(detected).parent_path().parent_path().parent_path().parent_path();
        if (fs::is_regular_file(directory / "emrun.py"))
            server = {python, (directory / "emrun.py").string()};
        else {
            const auto executable = findExecutable((directory / "emrun").string());
            if (!executable.empty()) server = {executable};
        }
    }
    if (server.empty()) {
        const auto executable = findExecutable("emrun");
        if (!executable.empty()) {
            const auto script = fs::path(executable).parent_path() / "emrun.py";
            server = fs::is_regular_file(script) ? vector<string>{python, script.string()}
                                               : vector<string>{executable};
        }
    }
    const bool fallback = server.empty();
    const int port = fallback ? 8000 : 6931;
    string browserHost = input.host == "0.0.0.0" || input.host == "::" ? "localhost" : input.host;
    if (browserHost.find(':') != string::npos) browserHost = "[" + browserHost + "]";
    const string browserUrl = "http://" + browserHost + ":8000/" + name + ".html";
    if (fallback) {
        emit("emrun not found, using " + python + " http.server ...\n", MessageKind::Output);
        emit("Open " + browserUrl + " in your browser.\n", MessageKind::Output);
    }
    for (auto address : webAddresses(input.host)) {
        if (address.find(':') != string::npos) address = "[" + address + "]";
        emit("Network: http://" + address + ":" + to_string(port) + "/" + name + ".html\n", MessageKind::Output);
    }
    ProcessOptions options;
    options.cancel = cancel;
    options.environment = webEnvironment;
    options.hideConsole = true;
    options.started = [&] {
        if (input.build.phase) input.build.phase(OperationPhase::Running);
    };
    CancelHandle openerCancel;
    std::jthread opener;
    if (fallback) {
        // Give http.server time to bind before asking the desktop to open it.
        opener = std::jthread([&](std::stop_token stop) {
            for (int i = 0; i < 5 && !openerCancel.stopRequested() && !stop.stop_requested(); ++i)
                this_thread::sleep_for(chrono::milliseconds(100));
            if (stop.stop_requested() || openerCancel.stopRequested() || (cancel && cancel->stopRequested())) return;
            ProcessOptions openOptions;
            openOptions.cancel = &openerCancel;
            openOptions.timeout = chrono::seconds(5);
            openOptions.hideConsole = true;
            ScopedDiagnostics quiet({});
#ifdef __APPLE__
            runProcess({"open", browserUrl}, {}, openOptions);
#elif defined(_WIN32)
            runProcess({"rundll32.exe", "url.dll,FileProtocolHandler", browserUrl}, {}, openOptions);
#else
            runProcess({"xdg-open", browserUrl}, {}, openOptions);
#endif
        });
    }
    // A server must always terminate its whole group/job on Stop, even if it
    // ignores the first termination request. Native apps keep their confirmation policy.
    atomic<bool> finished{false};
    jthread stopper([&](stop_token stop) {
        while (!finished && !stop.stop_requested()) {
            if (cancel && cancel->stopRequested()) {
                cancel->forceStop();
                break;
            }
            this_thread::sleep_for(chrono::milliseconds(50));
        }
    });
    vector<string> command;
    if (fallback)
        command = {python, "-m", "http.server", "8000", "--bind", input.host, "-d", (fs::path(project) / "bin").string()};
    else {
        command = server;
        command.insert(command.end(), {"--hostname", input.host, html});
    }
    const auto child = runProcess(command, [&](const char* data, size_t size) {
        emit(string(data, size), MessageKind::Output);
    }, options);
    finished = true;
    stopper.join();
    openerCancel.forceStop();
    if (opener.joinable()) opener.join();
    result.stopped = child.stopped;
    result.exitCode = child.exitCode;
    result.success = child.exitCode == 0 && !child.stopped;
}

static void runAndroid(const RunInput& input, const string& project, const string& name,
    Result& result, const LogCallback& emit, CancelHandle* cancel) {
    const string apk = (fs::path(project) / "bin/android" / (name + ".apk")).string();
    result.artifact = apk;
    if (!fs::is_regular_file(apk)) throw runtime_error("built APK not found at " + apk);
    const string adb = findAndroidAdb();
    auto builtOnly = [&](const string& reason) {
        result.builtOnly = true;
        result.success = true;
        result.exitCode = 0;
        result.message = reason + " — built " + apk;
        emit(result.message + "\n", MessageKind::Output);
    };
    if (adb.empty()) {
        builtOnly("adb not found");
        return;
    }
    auto command = [&](const vector<string>& argv, string& output, bool logOutput = false,
                       CancelHandle* handle = nullptr) {
        ProcessOptions options;
        options.cancel = handle ? handle : cancel;
        options.timeout = chrono::seconds(30);
        options.hideConsole = true;
        return runProcess(argv, [&](const char* data, size_t size) {
            if (output.size() + size <= 2 * 1024 * 1024) output.append(data, size);
            if (logOutput) emit(string(data, size), MessageKind::Output);
        }, options);
    };
    string output;
    auto checked = [&](const vector<string>& argv) {
        output.clear();
        const auto child = command(argv, output, true);
        if (child.stopped || child.exitCode != 0)
            throw runtime_error(child.stopped ? "Run stopped" : "Android command failed (exit code " + to_string(child.exitCode) + ").");
    };
    checked({adb, "devices"});
    const auto devices = parseAndroidDevices(output);
    if (devices.empty()) {
        builtOnly("No Android device connected");
        return;
    }
    const char* serialEnv = getenv("ANDROID_SERIAL");
    string serial = serialEnv ? serialEnv : "";
    if (devices.size() > 1 && serial.empty()) {
        string serials;
        for (const auto& device : devices) serials += (serials.empty() ? "" : ", ") + device;
        throw runtime_error("Several Android devices connected; set ANDROID_SERIAL to one of: " + serials);
    }
    if (serial.empty()) serial = devices.front();
    vector<string> prefix{adb, "-s", serial};
    auto args = [&](initializer_list<string> tail) {
        auto argv = prefix;
        argv.insert(argv.end(), tail.begin(), tail.end());
        return argv;
    };
    checked(args({"install", "-r", apk}));
    string package;
    for (const char* toolName : {"aapt", "aapt2"}) {
        const auto tool = androidTool(toolName, true);
        if (tool.empty()) continue;
        output.clear();
        const auto child = command({tool, "dump", toolName == string("aapt") ? "badging" : "packagename", apk}, output);
        if (child.exitCode != 0 || child.stopped) continue;
        smatch match;
        if (regex_search(output, match, regex("package: name='([^']+)'"))) package = match[1];
        else if (toolName == string("aapt2")) {
            istringstream words(output);
            words >> package;
        }
        if (!package.empty()) break;
    }
    if (package.empty()) {
        const auto manifest = fs::path(project) / ProjectGenerator::buildDirForPreset("android") / "AndroidManifest.xml";
        ifstream file(manifest, ios::binary);
        string text(1024 * 1024, '\0');
        file.read(text.data(), static_cast<streamsize>(text.size()));
        text.resize(static_cast<size_t>(file.gcount()));
        smatch match;
        if (regex_search(text, match, regex("package\\s*=\\s*[\"']([^\"']+)[\"']"))) package = match[1];
    }
    if (package.empty()) package = androidPackageName(name);
    // monkey resolves the APK's launcher activity, including custom manifests;
    // guessing NativeActivity or assuming an activity class would break them.
    try {
        checked(args({"shell", "monkey", "-p", package, "-c", "android.intent.category.LAUNCHER", "1"}));
        string pid;
        for (int attempt = 0; attempt < 20; ++attempt) {
            output.clear();
            const auto child = command(args({"shell", "pidof", "-s", package}), output);
            istringstream words(output);
            words >> pid;
            if (child.exitCode == 0 && !pid.empty() && pid.find_first_not_of("0123456789") == string::npos) break;
            pid.clear();
            if (cancel && cancel->stopRequested()) throw runtime_error("Run stopped");
            this_thread::sleep_for(chrono::milliseconds(100));
        }
        if (pid.empty()) throw runtime_error("Android app did not start: " + package);
        if (input.build.phase) input.build.phase(OperationPhase::Running);
        CancelHandle logsCancel;
        atomic<bool> finished{false};
        atomic<bool> appExited{false};
        jthread monitor([&](stop_token stop) {
            while (!finished && !stop.stop_requested()) {
                if (cancel && cancel->stopRequested()) {
                    logsCancel.forceStop();
                    break;
                }
                string current;
                const auto child = command(args({"shell", "pidof", "-s", package}), current);
                istringstream words(current);
                string currentPid;
                words >> currentPid;
                if (!child.stopped && ((child.exitCode == 1 && currentPid.empty()) ||
                    (child.exitCode == 0 && currentPid != pid))) {
                    appExited = true;
                    logsCancel.forceStop();
                    break;
                }
                for (int i = 0; i < 5 && !finished; ++i)
                    this_thread::sleep_for(chrono::milliseconds(100));
            }
        });
        ProcessOptions options;
        options.cancel = &logsCancel;
        options.hideConsole = true;
        const auto child = runProcess(args({"logcat", "--pid=" + pid}), [&](const char* data, size_t size) {
            emit(string(data, size), MessageKind::Output);
        }, options);
        finished = true;
        monitor.join();
        result.stopped = cancel && cancel->stopRequested();
        result.exitCode = appExited ? 0 : child.exitCode;
        result.success = !result.stopped && (appExited || child.exitCode == 0);
    } catch (...) {
        // Cleanup commands must run even when the operation handle is cancelled.
        CancelHandle cleanup;
        output.clear();
        command(args({"shell", "am", "force-stop", package}), output, false, &cleanup);
        throw;
    }
    if (result.stopped) {
        CancelHandle cleanup;
        output.clear();
        command(args({"shell", "am", "force-stop", package}), output, false, &cleanup);
    }
}

static Result runTarget(const RunInput& input, const LogCallback& callback, CancelHandle* cancel) {
    Result result;
    CancelHandle localCancel;
    if (!cancel) cancel = input.build.cancel ? input.build.cancel : &localCancel;
    deque<string> retained;
    size_t bytes = 0;
    auto emit = [&](const string& text, MessageKind kind) {
        constexpr size_t budget = 2 * 1024 * 1024;
        retained.push_back(text.size() > budget ? text.substr(text.size() - budget) : text);
        bytes += retained.back().size();
        while (bytes > budget || retained.size() > 32768) {
            bytes -= retained.front().size();
            retained.pop_front();
        }
        if (kind == MessageKind::ErrorOutput) result.failureReason += text;
        if (callback) callback(text, kind);
    };
    ScopedDiagnostics diagnostics(emit);
    try {
        ensureTargetEnvironment(cancel);
        if (cancel->stopRequested()) throw runtime_error("Run stopped");
        auto buildInput = input.build;
        buildInput.targetPreset = input.target == RunTarget::Web ? "web" : "android";
        buildInput.cancel = cancel;
        const string project = buildInput.update.projectPath.empty() ? detectProjectRoot() : buildInput.update.projectPath;
        // Offline embedding callers retain the run preflight diagnostic. With
        // a consent hook, build owns acquisition at the Web child boundary.
        if (input.target == RunTarget::Web && !buildInput.confirmFetch && !buildInput.dryRun &&
            chooseToolchainFile(ProjectGenerator::detectEmscriptenToolchain(),
                project.empty() ? string() : readPresetState(project).webToolchainFile, "").empty())
            throw runtime_error("Emscripten not found (EMSDK is not set and emcc is not on PATH)");
        if (project.empty()) throw runtime_error("not inside a TrussC project.");
        buildInput.update.projectPath = fs::absolute(project).string();
        result = build(buildInput, emit);
        if (result.success) {
            result.success = false;
            result.exitCode = 1;
            emit("\n", MessageKind::Output);
            if (input.build.phase) input.build.phase(OperationPhase::Starting);
            const string name = sanitizeProjectName(fs::canonical(project).filename().string());
            if (input.target == RunTarget::Web) runWeb(input, buildInput.update.projectPath, name, result, emit, cancel);
            else runAndroid(input, buildInput.update.projectPath, name, result, emit, cancel);
        }
    } catch (const exception& error) {
        result.success = false;
        result.exitCode = 1;
        emit(string(error.what()) + "\n", MessageKind::ErrorOutput);
    }
    result.stopped |= cancel->stopRequested();
    if (result.stopped) result.success = false;
    if (!result.success && result.failureReason.empty())
        result.failureReason = result.stopped ? "Run stopped" : "Run failed (exit code " + to_string(result.exitCode) + ").";
    result.logLines.assign(retained.begin(), retained.end());
    return result;
}

Result run(const RunInput& input, const LogCallback& callback, CancelHandle* cancel) {
    if (input.target != RunTarget::Native) return runTarget(input, callback, cancel);
    Result result;
    // Bound (app-controlled output): retain at most 2 MiB and 32768 entries, including the truncation notice.
    constexpr size_t maxLogBytes = 2 * 1024 * 1024, maxLogEntries = 32768;
    const string truncationNotice = "[Earlier run output truncated]\n";
    deque<string> retained;
    size_t retainedBytes = 0;
    bool truncated = false;
    auto retain = [&](const string& text) {
        const size_t budget = maxLogBytes - truncationNotice.size();
        truncated |= text.size() > budget;
        retained.push_back(text.size() > budget ? text.substr(text.size() - budget) : text);
        retainedBytes += retained.back().size();
        while (retainedBytes > budget || retained.size() >= maxLogEntries) {
            retainedBytes -= retained.front().size();
            retained.pop_front();
            truncated = true;
        }
    };
    auto emit = [&](const string& text, MessageKind kind) {
        if (kind == MessageKind::Warning) result.warnings.push_back(text);
        else retain(text);
        if (kind == MessageKind::ErrorOutput) result.failureReason += text;
        if (callback) callback(text, kind);
    };
    ScopedDiagnostics diagnostics(emit);
    try {
        auto buildInput = input.build;
        string projectPath = buildInput.update.projectPath.empty() ? detectProjectRoot() : buildInput.update.projectPath;
        if (projectPath.empty()) {
            emit("Error: not inside a TrussC project.\n"
                 "Use 'trusscli run -p <path>' or run from inside a project.\n", MessageKind::ErrorOutput);
        } else {
            const string projectName = sanitizeProjectName(fs::canonical(projectPath).filename().string());
            buildInput.update.projectPath = projectPath;
            buildInput.cancel = cancel;
            result = build(buildInput, callback);
            for (const auto& text : result.logLines) retain(text);
            if (result.success) {
                result.success = false;
                result.exitCode = 1;
                emit("\n", MessageKind::Output);
                string binPath;
#ifdef __APPLE__
                const string appName = builtAppName(fs::path(projectPath) / "build-macos", projectName);
                const string appPath = projectPath + "/bin/" + appName + ".app";
                if (fs::exists(appPath)) binPath = appPath + "/Contents/MacOS/" + appName;
#elif defined(_WIN32)
                const string appName = builtAppName(fs::path(projectPath) / "build-windows", projectName);
                const string exePath = projectPath + "/bin/" + appName + ".exe";
                if (fs::exists(exePath)) binPath = exePath;
#elif defined(__linux__)
                const string appName = builtAppName(fs::path(projectPath) / "build-linux", projectName);
                const string executable = projectPath + "/bin/" + appName;
                if (fs::exists(executable)) binPath = executable;
#endif
                if (binPath.empty()) {
                    emit("Error: built binary not found in " + projectPath + "/bin/\n"
                         "Make sure the build succeeded.\n", MessageKind::ErrorOutput);
                } else {
                    // A run-monitor log only when the output is already captured (the GUI).
                    // The CLI keeps the app on its own terminal, so it writes none.
                    ofstream runLog;
                    if (!input.inheritOutput) runLog.open(runMonitorLogPath(projectPath), ios::binary | ios::trunc);
                    ProcessOptions options;
                    options.cancel = cancel;
                    options.started = [&] {
                        if (buildInput.phase) buildInput.phase(OperationPhase::Running);
                    };
                    options.inheritOutput = input.inheritOutput;
                    fs::path mcpInfo;
                    struct RemoveMcpInfo {
                        fs::path& path;
                        ~RemoveMcpInfo() { if (!path.empty()) { error_code error; fs::remove(path, error); } }
                    } removeMcpInfo{mcpInfo};
                    CancelHandle attachmentCancel;
                    bool attachmentFailed = false;
                    if (buildInput.mcp && input.session.empty()) {
                        const int port = RunMonitor::choosePort();
                        random_device random;
                        string token;
                        for (int i = 0; i < 16; ++i) {
                            const auto byte = random() & 0xff;
                            token += "0123456789abcdef"[byte >> 4];
                            token += "0123456789abcdef"[byte & 0xf];
                        }
                        if (input.monitor) {
                            options.spawned = [monitor = input.monitor, port, token](int64_t pid) { monitor->start(pid, port, token); };
                            options.gracefulStop = [monitor = input.monitor] { return monitor->quit(); };
                        } else if (port > 0) {
                            // A failed attachment write must still stop and reap the owned child.
                            if (!options.cancel) options.cancel = &attachmentCancel;
                            mcpInfo = runMcpInfoPath(projectPath);
                            options.spawned = [&, port, token](int64_t pid) {
                                try {
                                    string buildType;
                                    ifstream cache(mcpInfo.parent_path() / "CMakeCache.txt");
                                    for (string line; getline(cache, line);) {
                                        if (line.rfind("CMAKE_BUILD_TYPE:", 0) == 0 && line.find('=') != string::npos)
                                            buildType = line.substr(line.find('=') + 1);
                                    }
                                    auto executableName = fs::path(binPath).filename();
                                    if (executableName.extension() == ".exe") executableName = executableName.stem();
                                    writeRunMcpInfo(mcpInfo, nlohmann::json{{"pid", pid}, {"startTime", processStartTime(pid)},
                                        {"port", port}, {"token", token}, {"name", executableName.string()}, {"buildType", buildType}});
                                } catch (const exception& error) {
                                    attachmentFailed = true;
                                    emit("Error: " + string(error.what()) + "\n", MessageKind::ErrorOutput);
                                    options.cancel->requestStop();
                                }
                            };
                        }
                        if (port > 0) {
                            options.environment = {{"TRUSSC_MCP_PORT", to_string(port)},
                                {"TRUSSC_MCP_HOST", "127.0.0.1"}, {"TRUSSC_MCP_TOKEN", token}, {"TRUSSC_MCP", "1"}};
                        }
                    }
                    auto launch = [&](const vector<string>& argv) {
                        if (buildInput.phase) buildInput.phase(OperationPhase::Starting);
                        return runProcess(argv, [&](const char* data, size_t size) {
                            if (runLog.is_open() && (argv[0] == binPath || argv[0] == "labwc")) {
                                runLog.write(data, static_cast<streamsize>(size));
                                runLog.flush();
                            }
                            emit(string(data, size), MessageKind::Output);
                        }, options);
                    };
                    ProcessResult child;
#ifdef __linux__
                    if (!input.session.empty()) {
                        child = launchDisplaySession(input.session, binPath, launch, emit, cancel);
                    } else {
#else
                    if (!input.session.empty()) {
#ifdef __APPLE__
                        emit("--session is a Linux-only option (ignored on macOS).", MessageKind::Warning);
#elif defined(_WIN32)
                        emit("--session is a Linux-only option (ignored on Windows).", MessageKind::Warning);
#endif
                    }
                    {
#endif
                        // Name the binary actually started (TC_OUTPUT_NAME may differ from the project).
                        fs::path launched = fs::path(binPath).filename();
                        if (launched.extension() == ".exe") launched = launched.stem();
                        emit("Launching " + launched.string() + " ...\n", MessageKind::Output);
                        child = launch({binPath});
                    }
                    result.exitCode = child.exitCode;
                    result.stopped = child.stopped;
                    result.success = child.exitCode == 0 && !child.stopped && !attachmentFailed;
                    if (!result.success && result.failureReason.empty())
                        result.failureReason = child.stopped ? "Run stopped" : "App failed (exit code " + to_string(child.exitCode) + ").";
                }
            }
        }
    } catch (const exception& error) {
        result.success = false;
        result.exitCode = 1;
        emit("Error: " + string(error.what()) + "\n", MessageKind::ErrorOutput);
    }
    if (input.monitor) input.monitor->finish();
    result.logLines.clear();
    if (truncated) result.logLines.push_back(truncationNotice);
    result.logLines.insert(result.logLines.end(), retained.begin(), retained.end());
    return result;
}
} // namespace projectOps
