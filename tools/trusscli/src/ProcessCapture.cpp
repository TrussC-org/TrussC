#include "ProcessCapture.h"
#include "OperationLog.h"
#include "WindowsCommand.h"

#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <climits>

#ifdef _WIN32
#include "BuildSetup.h"   // quoteWindowsArgument
#include <windows.h>
#include <cwchar>
#include <filesystem>
#include <io.h>
#else
#include <fcntl.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <sys/resource.h>
#include <time.h>
#ifdef __linux__
#include <sys/syscall.h>
#elif defined(__APPLE__)
#include <sys/sysctl.h>
#endif
#include <unistd.h>
extern char** environ;
#endif

using namespace std;

static void spawnDiagnostic(const string& message) {
    if (projectOps::diagnosticCallback) {
        projectOps::diagnostic(message, projectOps::MessageKind::Diagnostic);
    } else cerr << message << "\n";
}

namespace projectOps {
string findExecutable(const string& program) {
    namespace fs = std::filesystem;
    auto usable = [](const fs::path& path) {
        error_code error;
        if (!fs::is_regular_file(path, error)) return false;
#ifdef _WIN32
        return true;
#else
        return access(path.c_str(), X_OK) == 0;
#endif
    };
    vector<string> extensions{""};
#ifdef _WIN32
    if (fs::path(program).extension().empty()) extensions = {".exe", ".cmd", ".bat", ".com"};
    constexpr char separator = ';';
#else
    constexpr char separator = ':';
#endif
    vector<fs::path> directories;
    if (fs::path(program).has_parent_path()) directories.push_back({});
    else if (const char* path = getenv("PATH")) {
        istringstream stream(path);
        string directory;
        while (getline(stream, directory, separator)) {
#ifdef _WIN32
            if (directory.size() >= 2 && directory.front() == '"' && directory.back() == '"')
                directory = directory.substr(1, directory.size() - 2);
#endif
            directories.emplace_back(directory.empty() ? "." : directory);
        }
    }
    for (const auto& directory : directories) {
        for (const auto& extension : extensions) {
            const fs::path candidate = directory / (program + extension);
            if (usable(candidate)) return fs::absolute(candidate).string();
        }
    }
    return {};
}

void ensureTargetEnvironment(CancelHandle* cancel) {
#ifndef _WIN32
    static mutex environmentMutex;
    static bool attempted = false;
    lock_guard<mutex> lock(environmentMutex);
    if (attempted || (cancel && cancel->stopRequested())) return;
    const vector<string> names = {"EMSDK", "ANDROID_HOME", "ANDROID_SDK_ROOT", "JAVA_HOME", "PATH"};
    bool missing = false;
    for (const auto& name : names) {
        const char* value = getenv(name.c_str());
        missing |= !value || !*value;
    }
    if (!missing) return;
    attempted = true;
    const char* shellValue = getenv("SHELL");
    string shell = shellValue ? shellValue : "";
    if (shell.empty()) {
        const auto* login = getpwuid(getuid());
        if (login && login->pw_shell) shell = login->pw_shell;
    }
    if (shell.empty()) return;
    ProcessOptions options;
    options.cancel = cancel;
    options.timeout = chrono::seconds(5);
    string output;
    // Fixed shell text only; no project paths or caller-provided commands.
    ScopedDiagnostics quiet({});
    const auto child = runProcess({shell, "-lc",
        R"(printf '\0'; printf '%s\0' "$EMSDK" "$ANDROID_HOME" "$ANDROID_SDK_ROOT" "$JAVA_HOME" "$PATH")"},
        [&](const char* data, size_t size) {
            if (output.size() + size <= 1024 * 1024) output.append(data, size);
        }, options);
    if (child.exitCode != 0 || child.stopped) return;
    vector<string> values;
    // Ignore login-shell banners before our leading NUL marker.
    const size_t marker = output.find('\0');
    if (marker == string::npos) return;
    size_t start = marker + 1;
    for (size_t end = output.find('\0', start); end != string::npos; end = output.find('\0', start)) {
        values.push_back(output.substr(start, end - start));
        start = end + 1;
    }
    if (values.size() != names.size()) return;
    for (size_t i = 0; i < names.size(); ++i) {
        const char* current = getenv(names[i].c_str());
        if (values[i].empty()) continue;
        if (names[i] == "PATH" && current && *current) {
            const string combined = values[i] + ":" + current;
            setenv("PATH", combined.c_str(), 1);
        } else if (!current || !*current) {
            setenv(names[i].c_str(), values[i].c_str(), 1);
        }
    }
#else
    (void)cancel;
#endif
}

struct ProcessRunner {
    static void state(CancelHandle* handle, ProcessState value) {
        if (handle) handle->state_ = value;
    }
};

#ifdef _WIN32
static string resolveWindowsProgram(const string& program) {
    if (program.find_first_of("/\\:") != string::npos) return program;
    // The CRT spawn search checks the current directory first, then each
    // PATH directory with all extensions before moving to the next directory.
    vector<string> directories{"."};
    if (const char* environment = getenv("PATH")) {
        const string path = environment;
        size_t start = 0;
        do {
            const size_t end = path.find(';', start);
            string directory = path.substr(start, end - start);
            if (directory.size() >= 2 && directory.front() == '"' && directory.back() == '"')
                directory = directory.substr(1, directory.size() - 2);
            if (!directory.empty()) directories.push_back(directory);
            if (end == string::npos) break;
            start = end + 1;
        } while (start < path.size());
    }
    const vector<string> extensions = program.find('.') == string::npos
        ? vector<string>{".com", ".exe", ".bat", ".cmd"} : vector<string>{""};
    for (const auto& directory : directories) {
        for (const auto& extension : extensions) {
            const string candidate = directory + "\\" + program + extension;
            const DWORD attributes = GetFileAttributesA(candidate.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
            const DWORD size = GetFullPathNameA(candidate.c_str(), 0, nullptr, nullptr);
            if (!size) continue;
            vector<char> path(size);
            const DWORD length = GetFullPathNameA(candidate.c_str(), size, path.data(), nullptr);
            if (length && length < size) return string(path.data(), length);
        }
    }
    return program;
}

static void requestChildCtrlBreak(DWORD processId) {
    // Only the internal helper attaches to the child's console. In particular,
    // never attach/detach the caller around an asynchronous console event.
    vector<wchar_t> executable(32768);
    const DWORD length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    if (!length || length >= executable.size()) return;
    wstring command = L"\"" + wstring(executable.data(), length) + L"\" --internal-ctrl-break " + to_wstring(processId);
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION helper = {};
    if (!CreateProcessW(executable.data(), command.data(), nullptr, nullptr, FALSE,
                        DETACHED_PROCESS, nullptr, nullptr, &startup, &helper)) return;
    WaitForSingleObject(helper.hProcess, 1000);
    CloseHandle(helper.hThread);
    CloseHandle(helper.hProcess);
}

struct ChildWindows {
    DWORD processId;
    bool found = false;
};
static BOOL CALLBACK closeChildWindow(HWND window, LPARAM context) {
    auto& child = *reinterpret_cast<ChildWindows*>(context);
    DWORD processId = 0;
    GetWindowThreadProcessId(window, &processId);
    if (processId != child.processId || !IsWindowVisible(window)) return TRUE;
    // The child's console window also reports the child's PID; closing it
    // would end every process attached to that console.
    wchar_t className[32] = {};
    GetClassNameW(window, className, 32);
    if (wcscmp(className, L"ConsoleWindowClass") == 0 || wcscmp(className, L"PseudoConsoleWindow") == 0)
        return TRUE;
    child.found = true;
    PostMessageW(window, WM_CLOSE, 0, 0);
    return TRUE;
}
#endif

#ifndef _WIN32
string launchDetached(const vector<string>& argv, const string& workingDirectory) {
    if (argv.empty()) return "Nothing to start";
    const string program = argv[0].find('/') != string::npos ? argv[0] : findExecutable(argv[0]);
    if (program.empty()) return argv[0] + " not found";
    // Everything the children use is prepared before fork: they only make
    // async-signal-safe calls.
    vector<char*> cargv;
    for (const auto& argument : argv) cargv.push_back(const_cast<char*>(argument.c_str()));
    cargv.push_back(nullptr);
    const char* directory = workingDirectory.empty() ? nullptr : workingDirectory.c_str();
    const long maxDescriptor = std::min(sysconf(_SC_OPEN_MAX) > 0 ? sysconf(_SC_OPEN_MAX) : 1024L, 65536L);
    // The grandchild reports a failed chdir/exec through this pipe; a successful
    // exec closes it (close-on-exec), so the parent reads end-of-file.
    int report[2];
    if (pipe(report) != 0) return string("pipe: ") + strerror(errno);
    fcntl(report[0], F_SETFD, FD_CLOEXEC);
    fcntl(report[1], F_SETFD, FD_CLOEXEC);
    const pid_t child = fork();
    if (child < 0) {
        const int error = errno;
        close(report[0]);
        close(report[1]);
        return string("fork: ") + strerror(error);
    }
    if (child == 0) {
        close(report[0]);
        setsid();
        const pid_t grandchild = fork();
        if (grandchild == 0) {
            // Keep only stdio and the report pipe: the launched app must not hold
            // the Hub's sockets or pipes open.
            for (long fd = 3; fd < maxDescriptor; ++fd) if (fd != report[1]) close(static_cast<int>(fd));
            int error = 0;
            if (directory && chdir(directory) != 0) error = errno;
            else {
                execve(program.c_str(), cargv.data(), environ);
                error = errno;
            }
            ssize_t ignored = write(report[1], &error, sizeof error);
            (void)ignored;
            _exit(127);
        }
        if (grandchild < 0) {
            const int error = errno;
            ssize_t ignored = write(report[1], &error, sizeof error);
            (void)ignored;
        }
        _exit(0);
    }
    close(report[1]);
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
    int error = 0;
    ssize_t got;
    while ((got = read(report[0], &error, sizeof error)) < 0 && errno == EINTR) {}
    close(report[0]);
    if (got == static_cast<ssize_t>(sizeof error)) return argv[0] + ": " + strerror(error);
    return {};
}
// The Hub owns only this short-lived helper. The editor is its child and is
// reparented when observation ends, so no Hub thread waits for an editor's life.
static ProcessResult observeEditor(const vector<string>& argv, const ProcessOptions& options) {
    ProcessResult result;
    const string program = findExecutable(argv[0]);
    if (program.empty()) return result;
    vector<char*> arguments;
    for (const auto& argument : argv) arguments.push_back(const_cast<char*>(argument.c_str()));
    arguments.push_back(nullptr);
    vector<string> environment;
    for (char** entry = environ; *entry; ++entry) {
        const string value = *entry;
        if (!options.environment.count(value.substr(0, value.find('=')))) environment.push_back(value);
    }
    for (const auto& [key, value] : options.environment) environment.push_back(key + "=" + value);
    vector<char*> environmentPointers;
    for (auto& value : environment) environmentPointers.push_back(value.data());
    environmentPointers.push_back(nullptr);
    const char* directory = options.workingDirectory.empty() ? nullptr : options.workingDirectory.c_str();
    const char* executable = program.c_str();
    char* const* childArguments = arguments.data();
    char* const* childEnvironment = environmentPointers.data();
    const auto observationMilliseconds = options.detachAfter.count();
    struct rlimit descriptorLimit;
    if (getrlimit(RLIMIT_NOFILE, &descriptorLimit) != 0) return result;
    rlim_t descriptorEnd = descriptorLimit.rlim_max;
#ifdef __APPLE__
    // Darwin commonly reports an infinite hard rlimit. Its kernel ceiling is
    // finite and covers descriptors above a subsequently lowered soft limit.
    int kernelDescriptorLimit = 0;
    size_t limitSize = sizeof kernelDescriptorLimit;
    if (sysctlbyname("kern.maxfilesperproc", &kernelDescriptorLimit, &limitSize, nullptr, 0) != 0 ||
        kernelDescriptorLimit <= 0) return result;
    descriptorEnd = descriptorEnd == RLIM_INFINITY ? static_cast<rlim_t>(kernelDescriptorLimit) :
        max(descriptorEnd, static_cast<rlim_t>(kernelDescriptorLimit));
#endif
    descriptorEnd = min(descriptorEnd, static_cast<rlim_t>(INT_MAX));
    int report[2];
    if (pipe(report) != 0) return result;
    fcntl(report[0], F_SETFD, FD_CLOEXEC);
    fcntl(report[1], F_SETFD, FD_CLOEXEC);
    const pid_t helper = fork();
    if (helper == 0) {
        // Only async-signal-safe operations after fork in this multithreaded app.
        close(report[0]);
        if (report[1] != 3) {
            if (dup2(report[1], 3) < 0) _exit(1);
            close(report[1]);
        }
        fcntl(3, F_SETFD, FD_CLOEXEC);
#if defined(__linux__) && defined(SYS_close_range)
        if (syscall(SYS_close_range, 4u, ~0u, 0u) != 0)
#endif
            for (rlim_t fd = 4; fd < descriptorEnd; ++fd) close(static_cast<int>(fd));
        setsid();
        int execReport[2];
        if (pipe(execReport) != 0) _exit(1);
        if (fcntl(execReport[1], F_SETFD, FD_CLOEXEC) < 0 ||
            fcntl(execReport[0], F_SETFL, O_NONBLOCK) < 0) _exit(1);
        const pid_t editor = fork();
        if (editor == 0) {
            close(3);
            close(execReport[0]);
            int error = 0;
            if (directory && chdir(directory) != 0) error = errno;
            else {
                execve(executable, childArguments, childEnvironment);
                error = errno;
            }
            const ssize_t ignored = write(execReport[1], &error, sizeof error);
            (void)ignored;
            _exit(127);
        }
        close(execReport[1]);
        const pid_t started = editor > 0 ? editor : -1;
        if (write(3, &started, sizeof started) != sizeof started) _exit(1);
        int exitCode = -1;
        if (editor > 0) {
            timespec began{};
            clock_gettime(CLOCK_MONOTONIC, &began);
            for (;;) {
                int status = 0;
                const pid_t waited = waitpid(editor, &status, WNOHANG);
                if (waited == editor) {
                    int error = 0;
                    ssize_t got;
                    do { got = read(execReport[0], &error, sizeof error); } while (got < 0 && errno == EINTR);
                    if (got == 0 && WIFEXITED(status)) exitCode = WEXITSTATUS(status);
                    break;
                }
                if (waited < 0 && errno != EINTR) break;
                timespec now{};
                clock_gettime(CLOCK_MONOTONIC, &now);
                const auto elapsed = (now.tv_sec - began.tv_sec) * 1000LL +
                                     (now.tv_nsec - began.tv_nsec) / 1000000;
                if (elapsed >= observationMilliseconds) { exitCode = 0; break; }
                const timespec pause{0, 10000000};
                nanosleep(&pause, nullptr);
            }
        }
        // No blocking exec handshake: even a child stuck in chdir/exec must
        // outlive the helper rather than hold it past the observation window.
        close(execReport[0]);
        const ssize_t ignored = write(3, &exitCode, sizeof exitCode);
        (void)ignored;
        _exit(0);
    }
    close(report[1]);
    if (helper < 0) { close(report[0]); return result; }
    // Reap even when a notification callback throws. This waits only for the
    // observation helper, never for the long-lived editor.
    struct HelperOwner {
        pid_t pid;
        int descriptor;
        ~HelperOwner() {
            close(descriptor);
            int status;
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
        }
    } owner{helper, report[0]};
    auto receive = [&](void* value, size_t size) {
        size_t received = 0;
        while (received < size) {
            const ssize_t count = read(report[0], static_cast<char*>(value) + received, size - received);
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) return false;
            received += static_cast<size_t>(count);
        }
        return true;
    };
    pid_t editor = -1;
    if (!receive(&editor, sizeof editor)) return result;
    if (editor > 0) {
        if (options.spawned) options.spawned(editor);
        if (options.started) options.started();
    }
    receive(&result.exitCode, sizeof result.exitCode);
    return result;
}
#endif

ProcessResult runProcess(const vector<string>& argv,
    const function<void(const char*, size_t)>& onData, const ProcessOptions& options) {
    ProcessResult result;
    CancelHandle timeoutHandle;
    const bool hasTimeout = options.timeout.count() > 0;
    const auto deadline = chrono::steady_clock::now() + options.timeout;
    auto* handle = options.cancel ? options.cancel : (hasTimeout ? &timeoutHandle : nullptr);
    const bool ownGroup = handle != nullptr || (!options.inheritOutput && !options.keepTerminalGroup);
    if (handle && handle->stopRequested()) { result.stopped = true; return result; }
    if (argv.empty()) return result;
    // Preserve the ordering of existing CLI output and inherited child output.
    cout.flush();
    cerr.flush();
#ifndef _WIN32
    if (options.detachAfter.count() > 0 && options.inheritOutput && !ownGroup)
        return observeEditor(argv, options);
    vector<char*> cargv;
    for (const auto& argument : argv) cargv.push_back(const_cast<char*>(argument.c_str()));
    cargv.push_back(nullptr);
    int fds[2] = {-1, -1};
    if (!options.inheritOutput) {
        if (pipe(fds) != 0) return result;
        fcntl(fds[0], F_SETFD, FD_CLOEXEC);
        fcntl(fds[1], F_SETFD, FD_CLOEXEC);
        fcntl(fds[0], F_SETFL, O_NONBLOCK);
    }
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    int error = 0;
    if (!options.workingDirectory.empty()) {
#ifdef __APPLE__
        // Keep the call available to deployment targets older than macOS 26.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif
        error = posix_spawn_file_actions_addchdir_np(&actions, options.workingDirectory.c_str());
#ifdef __APPLE__
#pragma clang diagnostic pop
#endif
    }
    if (!options.inheritOutput) {
        if (!error) error = posix_spawn_file_actions_adddup2(&actions, fds[1], 1);
        if (!error) error = posix_spawn_file_actions_adddup2(&actions,
            options.stderrFile ? fileno(options.stderrFile) : fds[1], 2);
    }
    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    if (ownGroup || options.detachAfter.count() > 0) {
        posix_spawnattr_setpgroup(&attributes, 0);
        posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETPGROUP);
    }
    vector<string> childEnvironment;
    for (char** entry = environ; *entry; ++entry) {
        const string value = *entry;
        if (!options.environment.count(value.substr(0, value.find('=')))) childEnvironment.push_back(value);
    }
    for (const auto& [key, value] : options.environment) childEnvironment.push_back(key + "=" + value);
    vector<char*> environmentPointers;
    for (auto& value : childEnvironment) environmentPointers.push_back(value.data());
    environmentPointers.push_back(nullptr);
    pid_t pid = 0;
    if (!error) error = posix_spawnp(&pid, cargv[0], &actions, &attributes, cargv.data(), environmentPointers.data());
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&actions);
    if (fds[1] >= 0) close(fds[1]);
    if (error) {
        if (fds[0] >= 0) close(fds[0]);
        spawnDiagnostic("Error: failed to spawn '" + argv[0] + "': " + strerror(error));
        return result;
    }
    // Captures own their process group unless they stream to the foreground
    // terminal. Cleanup also runs when an output/notification callback throws.
    struct CaptureOwner {
        pid_t pid;
        int descriptor;
        bool owned;
        bool reaped = false;
        ~CaptureOwner() {
            if (descriptor < 0) return; // Inherited terminal commands keep their lifecycle.
            if (owned) {
                kill(-pid, SIGKILL);
                if (!reaped) while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
            }
            close(descriptor);
        }
    } captureOwner{pid, fds[0], ownGroup};
    auto sendSignal = [&](int signalNumber) { kill(ownGroup ? -pid : pid, signalNumber); };
#else
    string commandLine = options.windowsCommandLine;
    string application;
    if (commandLine.empty()) {
        application = resolveWindowsProgram(argv[0]);
        commandLine = quoteWindowsArgument(application);
        for (size_t i = 1; i < argv.size(); ++i) {
            if (!commandLine.empty()) commandLine += ' ';
            commandLine += quoteWindowsArgument(argv[i]);
        }
        string extension = application.substr(application.find_last_of('.') + 1);
        for (char& c : extension) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
        if (extension == "bat" || extension == "cmd") {
            application = resolveWindowsProgram("cmd.exe");
            commandLine = windowsShellCommandLine(commandLine, application);
        }
    }
    SECURITY_ATTRIBUTES security = {sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE readEnd = nullptr, writeEnd = nullptr;
    if (!options.inheritOutput) {
        if (!CreatePipe(&readEnd, &writeEnd, &security, 0)) return result;
        SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);
    }
    HANDLE job = ownGroup ? CreateJobObjectW(nullptr, nullptr) : nullptr;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    const bool jobReady = !ownGroup || (job && (options.inheritOutput ||
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))));
    STARTUPINFOEXW extendedStartup = {};
    auto& startup = extendedStartup.StartupInfo;
    startup.cb = static_cast<DWORD>(options.inheritOutput ? sizeof(STARTUPINFOW) : sizeof(extendedStartup));
    const bool isolatedLaunch = options.detachAfter.count() > 0 && options.inheritOutput && !ownGroup;
    startup.dwFlags = options.newConsole || isolatedLaunch ? 0 : STARTF_USESTDHANDLES;
    if (options.hideConsole && GetConsoleCP() == 0) {
        startup.dwFlags |= STARTF_USESHOWWINDOW;
        startup.wShowWindow = SW_HIDE;
    }
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = options.inheritOutput ? GetStdHandle(STD_OUTPUT_HANDLE) : writeEnd;
    startup.hStdError = options.inheritOutput ? GetStdHandle(STD_ERROR_HANDLE) : writeEnd;
    if (options.stderrFile) {
        startup.hStdError = reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(options.stderrFile)));
        if (options.inheritOutput) SetHandleInformation(startup.hStdError, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    }
    // A no-console caller needs a child console for CTRL_BREAK. Known console
    // tools request a hidden one; GUI apps retain their normal show state.
    DWORD flags = CREATE_SUSPENDED;
    // CLI children retain the console group so Ctrl-C reaches their own
    // handlers exactly as before; GUI/layer children get an isolated group.
    if (ownGroup || options.detachAfter.count() > 0) flags |= CREATE_NEW_PROCESS_GROUP;
    if (options.newConsole) flags |= CREATE_NEW_CONSOLE;
    else if (options.noConsole || (!options.waitForExit && options.hideConsole)) flags |= CREATE_NO_WINDOW;
    else if (GetConsoleCP() == 0) flags |= handle ? CREATE_NEW_CONSOLE : CREATE_NO_WINDOW;
    // STARTF_USESTDHANDLES alone does not restrict inheritance. In particular,
    // the caller's redirected stdout may be inheritable as an additional handle.
    HANDLE captureInput = nullptr, captureError = nullptr;
    vector<unsigned char> attributeStorage;
    vector<HANDLE> inheritedHandles;
    bool attributesReady = options.inheritOutput;
    bool attributesInitialized = false;
    if (!options.inheritOutput) {
        const HANDLE parentInput = GetStdHandle(STD_INPUT_HANDLE);
        if (!parentInput || parentInput == INVALID_HANDLE_VALUE ||
            !DuplicateHandle(GetCurrentProcess(), parentInput, GetCurrentProcess(),
                &captureInput, 0, TRUE, DUPLICATE_SAME_ACCESS))
            captureInput = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (options.stderrFile && !DuplicateHandle(GetCurrentProcess(), startup.hStdError,
            GetCurrentProcess(), &captureError, 0, TRUE, DUPLICATE_SAME_ACCESS)) captureError = nullptr;
        startup.hStdInput = captureInput;
        startup.hStdError = options.stderrFile ? captureError : writeEnd;
        inheritedHandles.push_back(writeEnd);
        if (captureInput && captureInput != INVALID_HANDLE_VALUE) inheritedHandles.push_back(captureInput);
        if (captureError) inheritedHandles.push_back(captureError);
        SIZE_T attributeSize = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeSize);
        attributeStorage.resize(attributeSize);
        extendedStartup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeStorage.data());
        attributesInitialized = InitializeProcThreadAttributeList(extendedStartup.lpAttributeList, 1, 0, &attributeSize) != FALSE;
        attributesReady = attributesInitialized && captureInput && captureInput != INVALID_HANDLE_VALUE &&
            (!options.stderrFile || captureError) && UpdateProcThreadAttribute(extendedStartup.lpAttributeList,
                0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inheritedHandles.data(), inheritedHandles.size() * sizeof(HANDLE), nullptr, nullptr);
        flags |= EXTENDED_STARTUPINFO_PRESENT;
    }
    vector<wchar_t> environmentBlock;
    if (!options.environment.empty()) {
        const auto environmentLess = [](const wstring& left, const wstring& right) {
            return _wcsicmp(left.c_str(), right.c_str()) < 0;
        };
        map<wstring, wstring, decltype(environmentLess)> entries(environmentLess);
        wchar_t* inherited = GetEnvironmentStringsW();
        if (inherited) {
            for (const wchar_t* entry = inherited; *entry; entry += wcslen(entry) + 1) {
                const wstring value = entry;
                const auto separator = value.find(L'=', value[0] == L'=' ? 1 : 0);
                entries[value.substr(0, separator)] = value.substr(separator + 1);
            }
            FreeEnvironmentStringsW(inherited);
        }
        for (const auto& [key, value] : options.environment)
            entries[wstring(key.begin(), key.end())] = wstring(value.begin(), value.end());
        for (const auto& [key, value] : entries) {
            const wstring entry = key + L"=" + value;
            environmentBlock.insert(environmentBlock.end(), entry.begin(), entry.end());
            environmentBlock.push_back(0);
        }
        environmentBlock.push_back(0);
        flags |= CREATE_UNICODE_ENVIRONMENT;
    }
    PROCESS_INFORMATION process = {};
    const auto wideApplication = filesystem::path(application).wstring();
    auto wideCommandLine = filesystem::path(commandLine).wstring();
    const auto wideDirectory = filesystem::path(options.workingDirectory).wstring();
    const BOOL started = jobReady && attributesReady && CreateProcessW(wideApplication.empty() ? nullptr : wideApplication.c_str(),
        wideCommandLine.data(), nullptr, nullptr, isolatedLaunch ? FALSE : TRUE, flags, environmentBlock.empty() ? nullptr : environmentBlock.data(),
        wideDirectory.empty() ? nullptr : wideDirectory.c_str(), &startup, &process);
    if (attributesInitialized) DeleteProcThreadAttributeList(extendedStartup.lpAttributeList);
    if (captureInput && captureInput != INVALID_HANDLE_VALUE) CloseHandle(captureInput);
    if (captureError) CloseHandle(captureError);
    if (writeEnd) CloseHandle(writeEnd);
    if (!started || (job && !AssignProcessToJobObject(job, process.hProcess))) {
        if (started) { TerminateProcess(process.hProcess, 1); CloseHandle(process.hProcess); CloseHandle(process.hThread); }
        if (readEnd) CloseHandle(readEnd);
        if (job) CloseHandle(job);
        if (!options.inheritOutput) spawnDiagnostic("Error: failed to spawn '" + argv[0] + "'");
        return result;
    }
    struct CaptureOwner {
        HANDLE job, process, pipe;
        ~CaptureOwner() {
            if (job) CloseHandle(job); // Kill-on-close ends captured descendants too.
            if (process) CloseHandle(process);
            if (pipe) CloseHandle(pipe);
        }
    } captureOwner{job, process.hProcess, readEnd};
    ResumeThread(process.hThread);
    CloseHandle(process.hThread);
    if (!options.waitForExit && !ownGroup) {
        result.exitCode = 0;
        return result;
    }
#endif
    ProcessRunner::state(handle, ProcessState::Running);
    if (options.spawned) {
#ifndef _WIN32
        options.spawned(pid);
#else
        options.spawned(process.dwProcessId);
#endif
    }
    if (options.started) options.started();
    bool stopSent = false, forceSent = false, signalSent = false, mcpAccepted = false;
    chrono::steady_clock::time_point requestedAt;
    auto checkStop = [&]() {
        if (hasTimeout && chrono::steady_clock::now() >= deadline) {
            result.timedOut = true;
            handle->forceStop();
        }
        if (handle && handle->stopRequested() && !stopSent) {
            stopSent = true;
            result.stopped = true;
            ProcessRunner::state(handle, ProcessState::StopRequested);
            mcpAccepted = options.gracefulStop && options.gracefulStop();
            requestedAt = chrono::steady_clock::now();
        }
        if (stopSent && !signalSent && !(handle && handle->forceRequested()) && (!mcpAccepted ||
            chrono::steady_clock::now() - requestedAt >= stopGracePeriod)) {
            signalSent = true;
            requestedAt = chrono::steady_clock::now();
#ifndef _WIN32
            sendSignal(SIGTERM);
#else
            // Rule: visible non-console top-level windows get WM_CLOSE only;
            // otherwise the child's console group gets CTRL_BREAK.
            ChildWindows windows{process.dwProcessId};
            EnumWindows(closeChildWindow, reinterpret_cast<LPARAM>(&windows));
            if (!windows.found) requestChildCtrlBreak(process.dwProcessId);
#endif
        }
        const bool outputLimit = options.outputLimitExceeded && *options.outputLimitExceeded;
        if (((handle && handle->forceRequested()) || outputLimit) && !forceSent) {
            forceSent = true;
            result.stopped = true;
#ifndef _WIN32
            sendSignal(SIGKILL);
#else
            if (job) TerminateJobObject(job, 1);
            else TerminateProcess(process.hProcess, 1);
#endif
        }
        if (signalSent && chrono::steady_clock::now() - requestedAt >= stopGracePeriod)
            ProcessRunner::state(handle, ProcessState::StillRunning);
    };
    char buffer[4096];
#ifdef _WIN32
    const auto detachDeadline = chrono::steady_clock::now() + options.detachAfter;
    const bool observeLaunch = options.detachAfter.count() > 0 && options.inheritOutput && !ownGroup;
#endif
    bool exited = false, pipeClosed = options.inheritOutput;
#ifndef _WIN32
    int status = 0;
    while (true) {
        checkStop();
        pollfd descriptor = {pipeClosed ? -1 : fds[0], POLLIN, 0};
        // After a hard timeout, SIGKILL has already been sent to the group.
        // Orphan zombies can keep kill(group, 0) successful until init reaps
        // them; they must not turn a bounded query into an unbounded wait.
        const bool treeRunning = stopSent && !result.timedOut && ownGroup && kill(-pid, 0) == 0;
        const int ready = poll(&descriptor, 1, exited && !treeRunning ? 0 : 50);
        if (ready < 0 && errno == EINTR) continue;
        if (ready > 0) {
            const ssize_t count = read(fds[0], buffer, sizeof(buffer));
            if (count > 0) {
                if (onData) onData(buffer, static_cast<size_t>(count));
            } else if (count == 0) pipeClosed = true;
        }
        if (exited && !treeRunning && (ready <= 0 || pipeClosed)) break;
        if (!exited) {
            const pid_t waited = waitpid(pid, &status, WNOHANG);
            if (waited == pid) {
                exited = true;
                captureOwner.reaped = true;
                // A successful wrapper must not leave captured descendants alive.
                if (!options.inheritOutput && ownGroup && !stopSent) sendSignal(SIGKILL);
            } else if (waited < 0 && errno != EINTR) break;
        }
    }
    result.exitCode = exited && WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#else
    while (true) {
        checkStop();
        if (observeLaunch && !exited && chrono::steady_clock::now() >= detachDeadline) {
            result.exitCode = 0;
            return result;
        }
        DWORD available = 0;
        if (!pipeClosed && !PeekNamedPipe(readEnd, nullptr, 0, nullptr, &available, nullptr)) pipeClosed = true;
        if (available) {
            DWORD count = 0;
            const DWORD wanted = available < sizeof(buffer) ? available : static_cast<DWORD>(sizeof(buffer));
            if (ReadFile(readEnd, buffer, wanted, &count, nullptr) && count && onData) onData(buffer, count);
        }
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting = {};
        const bool treeRunning = stopSent && job &&
            QueryInformationJobObject(job, JobObjectBasicAccountingInformation,
                &accounting, sizeof(accounting), nullptr) && accounting.ActiveProcesses > 0;
        if (exited && !treeRunning && (!available || pipeClosed)) break;
        if (!exited) {
            exited = WaitForSingleObject(process.hProcess, 0) == WAIT_OBJECT_0;
            if (exited && !options.inheritOutput && ownGroup && !stopSent) TerminateJobObject(job, 1);
        }
        if (!available && (!exited || treeRunning)) Sleep(2);
    }
    DWORD exitCode = 0;
    if (GetExitCodeProcess(process.hProcess, &exitCode)) result.exitCode = static_cast<int>(exitCode);
#endif
    ProcessRunner::state(handle, ProcessState::Exited);
    return result;
}
} // namespace projectOps

#ifdef _WIN32
static BOOL WINAPI ignoreHelperSignal(DWORD) { return TRUE; }

// Private trusscli dispatch only; deliberately absent from the public header.
int trusscliInternalCtrlBreak(const char* argument) {
    DWORD processId = 0;
    if (!*argument) return 1;
    for (const char* digit = argument; *digit; ++digit) {
        if (*digit < '0' || *digit > '9') return 1;
        const DWORD value = static_cast<DWORD>(*digit - '0');
        if (processId > (MAXDWORD - value) / 10) return 1;
        processId = processId * 10 + value;
    }
    if (!processId || processId == ATTACH_PARENT_PROCESS || !AttachConsole(processId)) return 1;
    if (!SetConsoleCtrlHandler(ignoreHelperSignal, TRUE)) return 1;
    // Stay attached until process exit, so a delayed event cannot reach the
    // caller. The group ID is always the launched child's PID, never zero.
    return GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, processId) ? 0 : 1;
}
#endif

int runCaptured(const vector<string>& argv, const function<void(const char*, size_t)>& onData,
                FILE* stderrFile, const bool* cancel) {
    projectOps::ProcessOptions options;
    options.stderrFile = stderrFile;
    options.outputLimitExceeded = cancel;
    return projectOps::runProcess(argv, onData, options).exitCode;
}

int runInherited(const vector<string>& argv) {
    projectOps::ProcessOptions options;
    options.inheritOutput = true;
    return projectOps::runProcess(argv, {}, options).exitCode;
}
