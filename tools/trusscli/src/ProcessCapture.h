#pragma once

// Run a command and receive its stdout and stderr as ONE ordered byte stream
// (#1240). Both streams of the child are the same pipe, so a compiler
// diagnostic (stderr) arrives in the right place between the build tool's
// progress lines (stdout). Windows batch files run through cmd.exe; other
// programs receive argv directly.

#include <cstdio>
#include <cstdint>
#include <map>
#include <atomic>
#include <chrono>
#include <functional>
#include <string>
#include <vector>

namespace projectOps {
inline constexpr auto stopGracePeriod = std::chrono::seconds(3);
enum class ProcessState { Idle, Running, StopRequested, StillRunning, Exited };

// One handle per operation. Calls may come from the UI thread while the
// operation runs on its worker. Neither request escalates automatically.
class CancelHandle {
public:
    void requestStop() { stopRequested_ = true; }
    void forceStop() { stopRequested_ = true; forceRequested_ = true; }
    bool stopRequested() const { return stopRequested_; }
    bool forceRequested() const { return forceRequested_; }
    ProcessState state() const { return state_; }
private:
    std::atomic<bool> stopRequested_{false};
    std::atomic<bool> forceRequested_{false};
    std::atomic<ProcessState> state_{ProcessState::Idle};
    friend struct ProcessRunner;
};

struct ProcessOptions {
    std::chrono::milliseconds timeout{0}; // Zero disables the hard wall-clock limit.
    CancelHandle* cancel = nullptr; // Timeout/cancel always isolates the child group/job.
    std::string workingDirectory;
    std::function<void()> started; // Called after a successful spawn, on the worker.
    std::map<std::string, std::string> environment; // ASCII child-only overrides (MCP endpoint); preserve the inherited environment.
    std::function<void(int64_t)> spawned;
    std::function<bool()> gracefulStop; // Worker; true gives MCP a grace period before signals.
    // Editor launchers: observe early failure, then leave the app running. Only
    // used with inheritOutput and without cancellation/timeout; never kills it.
    std::chrono::milliseconds detachAfter{0};
    bool inheritOutput = false;
    // Internal streamed CLI builds/configure retain foreground terminal input.
    bool keepTerminalGroup = false;
    bool hideConsole = false; // Known console tools only: SW_HIDE also hides an app's first window, so Stop would send CTRL_BREAK instead of WM_CLOSE.
#ifdef _WIN32
    bool noConsole = false; // Generator configure keeps the default console code page.
    bool waitForExit = true; // IDE open commands return after launch.
    bool newConsole = false; // Interactive terminal launch.
    std::string windowsCommandLine; // Existing generator shell commands, already quoted for cmd.exe.
#endif
    FILE* stderrFile = nullptr;
    const bool* outputLimitExceeded = nullptr; // Legacy bounded archive reader.
};
// Resolve executable files without a shell. Empty means unavailable.
std::string findExecutable(const std::string& program);
// Recover missing cross-target variables once from the login shell, without logging values.
void ensureTargetEnvironment(CancelHandle* cancel = nullptr);

struct ProcessResult {
    int exitCode = -1;
    bool stopped = false;
    bool timedOut = false;
};
ProcessResult runProcess(const std::vector<std::string>& argv,
    const std::function<void(const char*, size_t)>& onData = {},
    const ProcessOptions& options = {});
#ifndef _WIN32
// Editor, terminal and file-manager launchers: start argv in its own session and
// return without waiting for it, since some wrappers (gnome-terminal --wait, editor
// CLIs on first start) only exit when their window closes. Empty on success;
// otherwise why the program could not be started. Its exit code is never seen.
std::string launchDetached(const std::vector<std::string>& argv, const std::string& workingDirectory = {});
#endif
}

// CLI passthrough uses the same launcher, retaining its foreground group and
// inherited streams (including interactive terminal input).
int runInherited(const std::vector<std::string>& argv);

// Calls onData with each piece of output as it arrives. Returns the child's
// exit code (-1 when it cannot be started or ended by a signal).
//
// Bounded wait: once the direct child has exited, only the output already in
// the pipe is read, so a background process that kept the pipe open cannot
// hold trusscli. Captured descendants are terminated before returning.
// When stderrFile is supplied, stderr goes there instead of the output pipe.
// Setting cancel explicitly requests immediate termination for the legacy
// bounded archive reader. Interactive Stop uses CancelHandle::requestStop().
int runCaptured(const std::vector<std::string>& argv,
                const std::function<void(const char*, size_t)>& onData,
                FILE* stderrFile = nullptr, const bool* cancel = nullptr);
