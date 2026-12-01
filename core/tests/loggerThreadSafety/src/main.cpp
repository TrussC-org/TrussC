// =============================================================================
// core/tests/loggerThreadSafety — behavioral regression test for the Logger's
// thread safety and the sokol -> Logger bridge (#265).
//
// Headless, console, exit code = pass/fail (build_all.py runs it in CI).
//
// Guards the invariants:
//   - Several threads logging at once into a file set with setLogFile(),
//     while another thread switches the file and toggles the levels: every
//     line in the files is whole, and each one is there exactly once (none
//     lost, none duplicated). The console sink the same (std::cout captured).
//     The file listener used to write to one std::ofstream without a lock:
//     lines came out mixed, duplicated and missing.
//     getLogFilePath() read from another thread meanwhile is a whole path.
//   - setLogFile() / closeFile() toggled while threads log: no torn or
//     duplicated line, and nothing lands in the file once closeFile() has
//     returned.
//   - An onLog listener that logs again, on its own thread or through a
//     thread it waits for, does not deadlock (listeners run outside the
//     Logger's lock).
//   - The sokol bridge (internal::sokolLog) maps panic / error / warning /
//     info to Fatal / Error / Warning / Verbose (Verbose is hidden by
//     default), logs "[tag] message", or "[tag] id:<item> line:<line>" when
//     sokol passes no message.
//   - Each output has its own level (#311): console, file and system all
//     default to Notice; setLogLevel() overwrites the three, a later
//     per-output call wins; the file and the console filter by their own
//     level while onLog listeners get every line. (The system output itself,
//     os_log / OutputDebugStringW, is not written on Linux.)
//   - POSIX, in a forked child each: a panic is written to the log file and
//     then handed to slog_func, which aborts; a panic while another thread
//     holds the Logger's lock does not wait for it (the line goes to stderr);
//     Linux: with DISPLAY unset and TRUSSC_LOG_FILE set, runApp()'s
//     XOpenDisplay() failure lands in that file (the file is opened before
//     sapp_run(), and sokol_app_tc.h reports through sapp_desc.logger).
//
// A watchdog turns a deadlock into a FAIL instead of a stuck CI job.
// =============================================================================

#include <TrussC.h>
#include "../../common/tcCoreTest.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)
#define LOGGER_TEST_FORK 1
#include <csignal>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace std;
using namespace tc;

namespace {

static int g_fail = 0;
static void check(const char* name, bool ok) {
    printf("%-66s %s\n", name, ok ? "PASS" : "FAIL");
    fflush(stdout);   // flush per line so CI logs survive a later abort
    if (!ok) ++g_fail;
}

// Runs fn on its own thread. A deadlock (fn not done within ms) is a FAIL,
// and the process exits: a deadlocked thread cannot be joined.
static void runWithWatchdog(const char* name, const function<void()>& fn, int ms = 10000) {
    atomic<bool> done{false};
    thread t([&] { fn(); done = true; });
    const auto deadline = chrono::steady_clock::now() + chrono::milliseconds(ms);
    while (!done && chrono::steady_clock::now() < deadline) {
        this_thread::sleep_for(chrono::milliseconds(1));
    }
    if (!done) {
        check(name, false);
        printf("  (deadlock: still running after %d ms)\n", ms);
        fflush(stdout);
        _Exit(1);
    }
    t.join();
}

static fs::path tempFile(const string& name) {
    static const string stamp = to_string(chrono::steady_clock::now().time_since_epoch().count());
    fs::path p = fs::temp_directory_path() / ("tc_logger_test_" + stamp + "_" + name);
    error_code ec;
    fs::remove(p, ec);
    return p;
}

// The Logger writes its file in text mode, so on Windows every line ends in
// CRLF; read binary and drop the '\r' so the lines compare the same everywhere.
static vector<string> readLines(const fs::path& p) {
    vector<string> lines;
    ifstream in(p, ios::binary);
    string line;
    while (getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
    }
    return lines;
}

static vector<string> splitLines(const string& text) {
    vector<string> lines;
    istringstream in(text);
    string line;
    while (getline(in, line)) lines.push_back(line);
    return lines;
}

static bool contains(const vector<string>& lines, const string& needle) {
    for (const auto& l : lines) {
        if (l.find(needle) != string::npos) return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Worker lines: "[HH:MM:SS.mmm] [NOTICE] worker T line I"
// ---------------------------------------------------------------------------
constexpr int kThreads = 4;
constexpr int kLines = 2000;

static string workerMessage(int t, int i) {
    return "worker " + to_string(t) + " line " + to_string(i);
}

// A whole worker line -> (t, i). False for a torn / mixed line.
static bool parseWorkerLine(const string& line, int& t, int& i) {
    const char* stamp = "[00:00:00.000] ";
    const size_t stampLen = strlen(stamp);
    if (line.size() < stampLen) return false;
    for (size_t k = 0; k < stampLen; ++k) {
        if (stamp[k] == '0') {
            if (line[k] < '0' || line[k] > '9') return false;
        } else if (line[k] != stamp[k]) {
            return false;
        }
    }
    const string rest = line.substr(stampLen);
    const string head = "[NOTICE] worker ";
    if (rest.compare(0, head.size(), head) != 0) return false;
    if (sscanf(rest.c_str() + head.size(), "%d line %d", &t, &i) != 2) return false;
    if (t < 0 || t >= kThreads || i < 0 || i >= kLines) return false;
    return rest == "[NOTICE] " + workerMessage(t, i);
}

struct LineTally {
    int total = 0;
    int torn = 0;
    int duplicated = 0;
    int missing = 0;
    string firstTorn;
};

static LineTally tally(const vector<string>& lines) {
    LineTally r;
    vector<int> seen(kThreads * kLines, 0);
    for (const auto& l : lines) {
        ++r.total;
        int t, i;
        if (!parseWorkerLine(l, t, i)) {
            if (r.torn++ == 0) r.firstTorn = l;
            continue;
        }
        if (++seen[t * kLines + i] == 2) ++r.duplicated;
    }
    for (int n : seen) {
        if (n == 0) ++r.missing;
    }
    return r;
}

static void printTally(const LineTally& r) {
    printf("  (lines %d, torn %d, duplicated %d, missing %d)\n",
           r.total, r.torn, r.duplicated, r.missing);
    if (r.torn) printf("  first torn line: %s\n", r.firstTorn.c_str());
}

// Starts kThreads workers that log kLines lines each into lg, all released
// at once. `done` counts finished workers.
static vector<thread> startWorkers(Logger& lg, atomic<bool>& go, atomic<int>& done) {
    vector<thread> ts;
    for (int t = 0; t < kThreads; ++t) {
        ts.emplace_back([&lg, &go, &done, t] {
            while (!go) this_thread::yield();
            for (int i = 0; i < kLines; ++i) {
                lg.log(LogLevel::Notice, workerMessage(t, i));
            }
            ++done;
        });
    }
    return ts;
}

// ---------------------------------------------------------------------------
// 1. File: every line whole, exactly once, while the file is switched and
//    the levels are toggled.
// ---------------------------------------------------------------------------
static void testFileSwitching() {
    const fs::path a = tempFile("switch_a.log");
    const fs::path b = tempFile("switch_b.log");
    int switches = 0;
    int pathReads = 0;
    int badPaths = 0;
    runWithWatchdog("file: concurrent lines while switching files", [&] {
        Logger lg;
        lg.setConsoleLogLevel(LogLevel::Silent);
        lg.setLogFile(a);
        atomic<bool> go{false};
        atomic<int> done{0};
        auto ts = startWorkers(lg, go, done);
        // getLogFilePath() from another thread while the file switches: a
        // whole path every time (a copy taken under the lock).
        const string pathA = internal::pathToUtf8(a);
        const string pathB = internal::pathToUtf8(b);
        thread reader([&] {
            while (!go) this_thread::yield();
            while (done < kThreads) {
                const string p = lg.getLogFilePath();
                if (p != pathA && p != pathB && !p.empty()) ++badPaths;
                ++pathReads;
            }
        });
        go = true;
        // Every level set here still passes Notice to the file and keeps it
        // off the console; each setLogFile() closes one file and opens the
        // other.
        while (done < kThreads) {
            const bool odd = (switches % 2) != 0;
            lg.setFileLogLevel(odd ? LogLevel::Verbose : LogLevel::Notice);
            lg.setConsoleLogLevel(odd ? LogLevel::Error : LogLevel::Silent);
            lg.setLogFile(odd ? a : b);
            ++switches;
            this_thread::sleep_for(chrono::microseconds(100));
        }
        for (auto& t : ts) t.join();
        reader.join();
        lg.closeFile();
    });
    vector<string> lines = readLines(a);
    vector<string> linesB = readLines(b);
    lines.insert(lines.end(), linesB.begin(), linesB.end());
    const LineTally r = tally(lines);
    printf("  (%d file switches)\n", switches);
    check("file: every line whole (switching files, toggling levels)", r.torn == 0);
    check("file: exactly 8000 lines, none lost or duplicated", r.total == kThreads * kLines && r.duplicated == 0 && r.missing == 0);
    if (r.torn || r.duplicated || r.missing || r.total != kThreads * kLines) printTally(r);
    check("file: the switches overlapped the workers", switches > 1);
    printf("  (%d getLogFilePath() reads)\n", pathReads);
    check("file: getLogFilePath() from another thread is a whole path", pathReads > 0 && badPaths == 0);
    error_code ec;
    fs::remove(a, ec);
    fs::remove(b, ec);
}

// ---------------------------------------------------------------------------
// 2. Console: the console sink is under the same lock (std::cout captured
//    into a string buffer, which is not thread-safe by itself).
// ---------------------------------------------------------------------------
static void testConsole() {
    ostringstream captured;
    runWithWatchdog("console: concurrent lines", [&] {
        Logger lg;
        lg.setConsoleLogLevel(LogLevel::Notice);
        streambuf* old = cout.rdbuf(captured.rdbuf());
        atomic<bool> go{false};
        atomic<int> done{0};
        auto ts = startWorkers(lg, go, done);
        go = true;
        for (auto& t : ts) t.join();
        cout.rdbuf(old);
    });
    const LineTally r = tally(splitLines(captured.str()));
    check("console: every line whole", r.torn == 0);
    check("console: exactly 8000 lines, none lost or duplicated", r.total == kThreads * kLines && r.duplicated == 0 && r.missing == 0);
    if (r.torn || r.duplicated || r.missing || r.total != kThreads * kLines) printTally(r);
}

// ---------------------------------------------------------------------------
// 3. setLogFile() / closeFile() toggled while threads log.
// ---------------------------------------------------------------------------
static void testOpenCloseRace() {
    const fs::path c = tempFile("toggle.log");
    bool closedStayedClosed = true;
    bool stateAfterClose = true;
    int toggles = 0;
    runWithWatchdog("file: setLogFile/closeFile toggled while logging", [&] {
        Logger lg;
        lg.setConsoleLogLevel(LogLevel::Silent);
        atomic<bool> go{false};
        atomic<int> done{0};
        auto ts = startWorkers(lg, go, done);
        go = true;
        for (; toggles < 100 && done < kThreads; ++toggles) {
            lg.setLogFile(c);
            this_thread::sleep_for(chrono::microseconds(200));
            lg.closeFile();
            this_thread::sleep_for(chrono::microseconds(100));
        }
        // Closed for good while the workers may still run: nothing may land
        // in the file after closeFile() has returned.
        lg.setLogFile(c);
        lg.closeFile();
        stateAfterClose = !lg.isFileOpen() && lg.getLogFilePath().empty();
        error_code ec;
        const auto sizeAtClose = fs::file_size(c, ec);
        for (auto& t : ts) t.join();
        closedStayedClosed = fs::file_size(c, ec) == sizeAtClose;
    });
    const LineTally r = tally(readLines(c));
    printf("  (%d open/close toggles, %d lines kept)\n", toggles, r.total);
    check("toggle: every line whole", r.torn == 0);
    check("toggle: no line duplicated", r.duplicated == 0);
    check("toggle: nothing written after closeFile() returned", closedStayedClosed);
    check("toggle: closeFile() leaves no file open, no path", stateAfterClose);
    if (r.torn || r.duplicated) printTally(r);
    error_code ec;
    fs::remove(c, ec);
}

// ---------------------------------------------------------------------------
// 4. Re-entrant onLog listeners.
// ---------------------------------------------------------------------------
static void testReentrantListener() {
    const fs::path d = tempFile("reentrant.log");
    runWithWatchdog("re-entrant: listener logs on its own thread", [&] {
        Logger lg;
        lg.setConsoleLogLevel(LogLevel::Silent);
        lg.setLogFile(d);
        EventListener l = lg.onLog.listen([&lg](LogEventArgs& e) {
            if (e.message == "outer") lg.log(LogLevel::Notice, "inner");
        });
        lg.log(LogLevel::Notice, "outer");
        lg.closeFile();
    }, 5000);
    const vector<string> lines = readLines(d);
    check("re-entrant: listener logs on its own thread, no deadlock",
          lines.size() == 2 && contains(lines, "] outer") && contains(lines, "] inner"));

    // The listener waits for another thread that logs: that thread would
    // block forever if the listener ran while this thread held the lock
    // (the lock is recursive, so the case above cannot show it).
    const fs::path e2 = tempFile("reentrant2.log");
    runWithWatchdog("re-entrant: listener waits for a thread that logs", [&] {
        Logger lg;
        lg.setConsoleLogLevel(LogLevel::Silent);
        lg.setLogFile(e2);
        EventListener l = lg.onLog.listen([&lg](LogEventArgs& e) {
            if (e.message != "outer") return;
            thread other([&lg] { lg.log(LogLevel::Notice, "from another thread"); });
            other.join();
        });
        lg.log(LogLevel::Notice, "outer");
        lg.closeFile();
    }, 5000);
    const vector<string> lines2 = readLines(e2);
    check("re-entrant: listener waits for a thread that logs, no deadlock",
          lines2.size() == 2 && contains(lines2, "] from another thread"));

    // A failed setLogFile() logs its error to the listeners (outside the lock).
    runWithWatchdog("setLogFile failure", [&] {
        Logger lg;
        lg.setConsoleLogLevel(LogLevel::Silent);
        bool sawError = false;
        EventListener l = lg.onLog.listen([&](LogEventArgs& e) {
            if (e.level == LogLevel::Error && e.message.find("Failed to open log file") != string::npos) {
                sawError = !lg.isFileOpen();
            }
        });
        // A regular file where the folder should be: setLogFile() creates a
        // missing folder (#356), but cannot make one out of a file.
        const fs::path notDir = tempFile("not_a_dir_265");
        { ofstream out(notDir); out << "x"; }
        const bool opened = lg.setLogFile(notDir / "x.log").ok();
        check("setLogFile: a failed open returns false and logs an Error", !opened && sawError && !lg.isFileOpen());
        error_code ec;
        fs::remove(notDir, ec);
    }, 5000);
    error_code ec;
    fs::remove(d, ec);
    fs::remove(e2, ec);
}

// ---------------------------------------------------------------------------
// 5. The sokol bridge (called directly with a fake item / tag).
// ---------------------------------------------------------------------------
static void testSokolBridge() {
    check("bridge: panic -> Fatal",     internal::sokolLogLevel(0) == LogLevel::Fatal);
    check("bridge: error -> Error",     internal::sokolLogLevel(1) == LogLevel::Error);
    check("bridge: warning -> Warning", internal::sokolLogLevel(2) == LogLevel::Warning);
    check("bridge: info -> Verbose",    internal::sokolLogLevel(3) == LogLevel::Verbose);
    check("bridge: message -> \"[tag] message\"",
          internal::sokolLogMessage("sg", 12, "bad image", 345) == "[sg] bad image");
    check("bridge: no message -> \"[tag] id:<item> line:<line>\"",
          internal::sokolLogMessage("sapp", 12, nullptr, 345) == "[sapp] id:12 line:345");

    Logger& lg = getLogger();
    check("bridge: Verbose hidden by default (console Notice)", lg.getConsoleLogLevel() == LogLevel::Notice);
    const LogLevel oldConsole = lg.getConsoleLogLevel();
    lg.setConsoleLogLevel(LogLevel::Silent);
    const fs::path f = tempFile("bridge.log");
    lg.setLogFile(f);

    struct Seen { LogLevel level; string message; };
    vector<Seen> seen;
    {
        EventListener l = lg.onLog.listen([&](LogEventArgs& e) { seen.push_back({e.level, e.message}); });
        internal::sokolLog("sg", 1, 12, nullptr, 345, nullptr, nullptr);
        internal::sokolLog("sapp", 2, 7, "warned", 10, "sokol_app.h", nullptr);
        // Use an informational item: ID 3 is pipeline-pool exhaustion.
        internal::sokolLog("sgl", 3, SGL_LOGITEM_CONTEXT_POOL_GROWN, "info message", 11, nullptr, nullptr);
        internal::sokolLog("simgui", 1, 5, "imgui error", 12, nullptr, nullptr);
        internal::sokolLog("sapp", 3, SAPP_LOGITEM_LINUX_X11_DROP_TYPES_TRUNCATED, "1024 4", 13, nullptr, nullptr);
        internal::sokolLog("sapp", 3, SAPP_LOGITEM_OK, "ordinary info", 14, nullptr, nullptr);
    }
    lg.closeFile();
    lg.setConsoleLogLevel(oldConsole);

    check("bridge: every call reaches onLog", seen.size() == 6);
    if (seen.size() == 6) {
        check("bridge: sg error, no message",
              seen[0].level == LogLevel::Error && seen[0].message == "[sg] id:12 line:345");
        check("bridge: sapp warning",
              seen[1].level == LogLevel::Warning && seen[1].message == "[sapp] warned");
        check("bridge: sgl growth info -> Notice",
              seen[2].level == LogLevel::Notice && seen[2].message == "[sgl] info message");
        check("bridge: simgui error",
              seen[3].level == LogLevel::Error && seen[3].message == "[simgui] imgui error");
        check("bridge: drop type notice", seen[4].level == LogLevel::Notice && seen[4].message == "[sapp] 1024 4");
        check("bridge: sapp OK info stays Verbose", seen[5].level == LogLevel::Verbose && seen[5].message == "[sapp] ordinary info");
    }
    const vector<string> lines = readLines(f);
    check("bridge: the file gets errors, warnings and application notices",
          lines.size() == 5 &&
          contains(lines, "] [ERROR] [sg] id:12 line:345") &&
          contains(lines, "] [WARNING] [sapp] warned") &&
          contains(lines, "] [ERROR] [simgui] imgui error") &&
          contains(lines, "] [NOTICE] [sapp] 1024 4") &&
          contains(lines, "] [NOTICE] [sgl] info message") && !contains(lines, "ordinary info"));
    seen.clear();
    {
        EventListener l = lg.onLog.listen([&](LogEventArgs& e) { seen.push_back({e.level, e.message}); });
        const uint32_t growthItems[] = {SG_LOGITEM_METAL_UNIFORM_BUFFER_GROWN,
            SG_LOGITEM_WGPU_UNIFORM_BUFFER_GROWN, SGL_LOGITEM_CONTEXT_POOL_GROWN};
        const char* growthTags[] = {"sg", "sg", "sgl"};
        for (size_t i = 0; i < 3; ++i) {
            const auto item = growthItems[i];
            const auto tag = growthTags[i];
            internal::sokolLog(tag, 3, item, "grown", 1, nullptr, nullptr);
            internal::sokolLog(tag, 1, item, "failed", 1, nullptr, nullptr);
            internal::sokolLog(tag, 2, item, "capped", 1, nullptr, nullptr);
            internal::sokolLog("other", 3, item, "other tag", 1, nullptr, nullptr);
        }
    }
    bool growthLevels = seen.size() == 12;
    for (size_t i = 0; i + 3 < seen.size(); i += 4) {
        growthLevels &= seen[i].level == LogLevel::Notice && seen[i+1].level == LogLevel::Error &&
            seen[i+2].level == LogLevel::Warning && seen[i+3].level == LogLevel::Verbose;
    }
    check("bridge: growth notices preserve failures, caps and unrelated tags", growthLevels);
    seen.clear();
    {
        EventListener l = lg.onLog.listen([&](LogEventArgs& e) { seen.push_back({e.level, e.message}); });
        const uint32_t items[] = {SG_LOGITEM_D3D11_SHADER_COMPILATION_OUTPUT,
            SG_LOGITEM_METAL_SHADER_COMPILATION_OUTPUT, SG_LOGITEM_METAL_CREATE_CPS_OUTPUT,
            SG_LOGITEM_METAL_CREATE_RPS_OUTPUT, SG_LOGITEM_GL_SHADER_COMPILATION_FAILED,
            SG_LOGITEM_GL_SHADER_LINKING_FAILED};
        for (const auto item : items) internal::sokolLog("sg", 3, item, "compiler text", 1, nullptr, nullptr);
        internal::sokolLog("sapp", 3, SG_LOGITEM_D3D11_SHADER_COMPILATION_OUTPUT, "other tag", 1, nullptr, nullptr);
    }
    bool compilerWarnings = seen.size() == 7;
    for (size_t i = 0; i < 6 && i < seen.size(); ++i) {
        compilerWarnings &= seen[i].level == LogLevel::Warning && seen[i].message == "[sg] compiler text";
    }
    check("bridge: each compiler output is one Warning, with text", compilerWarnings);
    check("bridge: compiler item with another tag stays Verbose", seen.size() == 7 && seen[6].level == LogLevel::Verbose);
    error_code ec;
    fs::remove(f, ec);
}

// ---------------------------------------------------------------------------
// 6. Per-output levels and setLogLevel() (#311).
// ---------------------------------------------------------------------------
static void testLevels() {
    Logger lg;
    check("levels: console, file and system default to Notice",
          lg.getConsoleLogLevel() == LogLevel::Notice &&
          lg.getFileLogLevel() == LogLevel::Notice &&
          lg.getSystemLogLevel() == LogLevel::Notice);

    lg.setSystemLogLevel(LogLevel::Error);
    check("levels: setSystemLogLevel() sets only the system level",
          lg.getSystemLogLevel() == LogLevel::Error &&
          lg.getConsoleLogLevel() == LogLevel::Notice &&
          lg.getFileLogLevel() == LogLevel::Notice);

    lg.setLogLevel(LogLevel::Warning);
    check("levels: setLogLevel() overwrites console, file and system",
          lg.getConsoleLogLevel() == LogLevel::Warning &&
          lg.getFileLogLevel() == LogLevel::Warning &&
          lg.getSystemLogLevel() == LogLevel::Warning);

    lg.setFileLogLevel(LogLevel::Verbose);
    lg.setSystemLogLevel(LogLevel::Silent);
    check("levels: a later per-output call wins",
          lg.getConsoleLogLevel() == LogLevel::Warning &&
          lg.getFileLogLevel() == LogLevel::Verbose &&
          lg.getSystemLogLevel() == LogLevel::Silent);

    // The levels gate the outputs: the file takes Verbose, the console
    // (std::cout / std::cerr captured) only Warning and up, onLog everything.
    const fs::path f = tempFile("levels.log");
    lg.setLogFile(f);
    ostringstream out, err;
    vector<LogLevel> seen;
    {
        EventListener l = lg.onLog.listen([&](LogEventArgs& e) { seen.push_back(e.level); });
        streambuf* oldOut = cout.rdbuf(out.rdbuf());
        streambuf* oldErr = cerr.rdbuf(err.rdbuf());
        lg.log(LogLevel::Verbose, "levels verbose");
        lg.log(LogLevel::Notice, "levels notice");
        lg.log(LogLevel::Warning, "levels warning");
        cout.rdbuf(oldOut);
        cerr.rdbuf(oldErr);
    }
    lg.closeFile();
    const vector<string> lines = readLines(f);
    check("levels: the file (Verbose) gets all three lines",
          lines.size() == 3 &&
          contains(lines, "] [VERBOSE] levels verbose") &&
          contains(lines, "] [NOTICE] levels notice") &&
          contains(lines, "] [WARNING] levels warning"));
    const vector<string> console = splitLines(out.str() + err.str());
    check("levels: the console (Warning) gets only the warning",
          console.size() == 1 && contains(console, "] [WARNING] levels warning"));
    check("levels: onLog listeners get every line, whatever the levels", seen.size() == 3);
    error_code ec;
    fs::remove(f, ec);

    // The free functions act on getLogger(); restore its levels afterwards.
    Logger& g = getLogger();
    const LogLevel oldConsole = g.getConsoleLogLevel();
    const LogLevel oldFile = g.getFileLogLevel();
    const LogLevel oldSystem = g.getSystemLogLevel();
    setLogLevel(LogLevel::Error);
    const bool allSet = g.getConsoleLogLevel() == LogLevel::Error &&
                        g.getFileLogLevel() == LogLevel::Error &&
                        g.getSystemLogLevel() == LogLevel::Error;
    setSystemLogLevel(LogLevel::Verbose);
    const bool systemSet = g.getSystemLogLevel() == LogLevel::Verbose &&
                           g.getConsoleLogLevel() == LogLevel::Error;
    g.setConsoleLogLevel(oldConsole);
    g.setFileLogLevel(oldFile);
    g.setSystemLogLevel(oldSystem);
    check("levels: free setLogLevel / setSystemLogLevel use getLogger()", allSet && systemSet);
}

// Exit records keep NOTICE and bypass only the open file's threshold.
static void testProtocolLines() {
    Logger& lg = getLogger();
    const auto oldConsole = lg.getConsoleLogLevel();
    const auto oldFile = lg.getFileLogLevel();
    const auto oldSystem = lg.getSystemLogLevel();
    for (auto level : {LogLevel::Notice, LogLevel::Warning, LogLevel::Silent}) {
        const fs::path path = tempFile(string("protocol-") + logLevelToString(level) + ".log");
        lg.setLogLevel(level == LogLevel::Notice ? LogLevel::Notice : LogLevel::Warning);
        lg.setFileLogLevel(level);
        check("protocol: open log file", lg.setLogFile(path).ok());
        ostringstream out, err;
        vector<string> seen;
        bool notice = true;
        const string begin = "[System] " + internal::exitLogMessage(false);
        const string clean = "[System] " + internal::exitLogMessage(true);
        {
            EventListener listener = lg.onLog.listen([&](LogEventArgs& e) {
                if (e.message != begin && e.message != clean) return;
                seen.push_back(e.message);
                notice = notice && e.level == LogLevel::Notice;
                if (level != LogLevel::Notice) {
                    // Reentrant ordinary lines must not inherit the bypass;
                    // listeners must still run outside the sink mutex.
                    lg.log(LogLevel::Notice, "ordinary nested notice");
                    thread other([&] { lg.log(LogLevel::Notice, "ordinary threaded notice"); });
                    other.join();
                }
            });
            streambuf* oldOut = cout.rdbuf(out.rdbuf());
            streambuf* oldErr = cerr.rdbuf(err.rdbuf());
            runWithWatchdog("protocol: reentrant listeners", [&] {
                lg.log(LogLevel::Verbose, "ordinary filtered verbose");
                internal::writeProtocolLine(LogLevel::Notice, begin);
                internal::writeProtocolLine(LogLevel::Notice, clean);
            });
            cout.rdbuf(oldOut);
            cerr.rdbuf(oldErr);
        }
        lg.closeFile();
        const auto lines = readLines(path);
        check("protocol: open file gets exactly two NOTICE records at every level",
              lines.size() == 2 && contains(lines, "] [NOTICE] " + begin)
              && contains(lines, "] [NOTICE] " + clean));
        check("protocol: console retains its threshold",
              level == LogLevel::Notice ? splitLines(out.str()).size() == 2 && err.str().empty()
                                        : out.str().empty() && err.str().empty());
        check("protocol: listeners receive both NOTICE records once",
              notice && seen == vector<string>{begin, clean});
        error_code ec;
        fs::remove(path, ec);
    }
    lg.setConsoleLogLevel(oldConsole);
    lg.setFileLogLevel(oldFile);
    lg.setSystemLogLevel(oldSystem);
}

#ifdef LOGGER_TEST_FORK
// ---------------------------------------------------------------------------
// 7. POSIX: panics, each in a forked child (they abort).
// ---------------------------------------------------------------------------
static string readText(const fs::path& p) {
    ifstream in(p, ios::binary);
    stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// Forks, runs child() (which must end the child), and waits up to ms.
// Returns the wait status, or -1 when the child had to be killed.
static int runChild(const function<void()>& child, int ms = 10000) {
    fflush(stdout);
    fflush(stderr);
    const pid_t pid = fork();
    if (pid == 0) {
        child();
        _exit(0);
    }
    const auto deadline = chrono::steady_clock::now() + chrono::milliseconds(ms);
    int status = 0;
    while (true) {
        const pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid) return status;
        if (chrono::steady_clock::now() >= deadline) {
            kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            return -1;
        }
        this_thread::sleep_for(chrono::milliseconds(5));
    }
}

static bool abortedWithSigabrt(int status) {
    return status != -1 && WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT;
}

static void redirectStderr(const fs::path& p) {
    const int fd = open(p.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd >= 0) {
        dup2(fd, 2);
        close(fd);
    }
}

static void testPanicForwards() {
    const fs::path log = tempFile("panic.log");
    const fs::path err = tempFile("panic.err");
    const int status = runChild([&] {
        redirectStderr(err);
        // The forked child keeps off the system log, which is not safe to
        // use after fork.
        setSystemLogLevel(LogLevel::Silent);
        getLogger().setLogFile(log);
        internal::sokolLog("sg", 0, 77, nullptr, 123, nullptr, nullptr);
    });
    const string text = readText(log);
    check("panic: the child aborts (forwarded to slog_func)", abortedWithSigabrt(status));
    check("panic: the Fatal line reaches the log file first",
          text.find("] [FATAL] [sg] id:77 line:123") != string::npos);
    check("panic: slog_func still prints it",
          readText(err).find("ABORTING because of [panic]") != string::npos);
    error_code ec;
    fs::remove(log, ec);
    fs::remove(err, ec);

    // Both release (no text) and debug messages must select by item id.
    for (const char* message : {static_cast<const char*>(nullptr), "device selection failed"}) {
        const int vkStatus = runChild([&] {
            redirectStderr(err);
            setSystemLogLevel(LogLevel::Silent);
            getLogger().setLogFile(log);
            internal::sokolLog("sapp", 0, SAPP_LOGITEM_VULKAN_NO_SUITABLE_PHYSICAL_DEVICE_FOUND,
                               message, 123, nullptr, nullptr);
        });
        const vector<string> vkLines = readLines(log);
        const string expected = "[Vulkan] No GPU/driver meets the Vulkan backend requirements: Vulkan 1.3, "
            "VK_KHR_swapchain, VK_EXT_descriptor_buffer, and a graphics/compute/transfer queue "
            "with surface presentation support; run `trusscli update --graphics default`, then rebuild.";
        check("Vulkan panic: one actionable Error precedes the original Fatal",
              vkLines.size() == 2 && vkLines[0].find("] [ERROR] " + expected) != string::npos &&
              vkLines[1].find("] [FATAL] " + internal::sokolLogMessage("sapp",
                  SAPP_LOGITEM_VULKAN_NO_SUITABLE_PHYSICAL_DEVICE_FOUND, message, 123)) != string::npos);
        check("Vulkan panic: sokol still aborts", abortedWithSigabrt(vkStatus) &&
              readText(err).find("ABORTING because of [panic]") != string::npos);
        fs::remove(log, ec);
        fs::remove(err, ec);
    }
}

// Another thread holds the Logger's lock (its file sink blocks writing a
// line to a FIFO whose reader never reads): the panic must not wait.
static void testPanicDoesNotWaitForLock() {
    const fs::path fifo = tempFile("panic.fifo");
    const fs::path err = tempFile("panic_locked.err");
    if (mkfifo(fifo.c_str(), 0600) != 0) {
        check("panic with the lock held: mkfifo (skipped)", true);
        return;
    }
    const int status = runChild([&] {
        redirectStderr(err);
        // The forked child keeps off the system log, which is not safe to
        // use after fork.
        setSystemLogLevel(LogLevel::Silent);
        // A reader that never reads, so the FIFO opens for writing without
        // blocking (setLogFile() opens outside the lock since #356).
        const int reader = open(fifo.c_str(), O_RDONLY | O_NONBLOCK);
        if (reader < 0 || !getLogger().setLogFile(fifo)) _exit(3);
        getLogger().setConsoleLogLevel(LogLevel::Warning);   // keep the big line off stdout
        atomic<bool> holding{false};
        thread holder([&] {
            holding = true;
            // More than the pipe buffer: the file sink blocks in write(),
            // holding the lock
            logNotice() << string(1 << 20, 'x');
        });
        holder.detach();
        while (!holding) this_thread::yield();
        this_thread::sleep_for(chrono::milliseconds(200));
        internal::sokolLog("sg", 0, 78, nullptr, 124, nullptr, nullptr);
    }, 5000);
    const string text = readText(err);
    check("panic with the lock held: no wait, the child aborts", abortedWithSigabrt(status));
    check("panic with the lock held: the line goes to stderr",
          text.find("] [FATAL] [sg] id:78 line:124") != string::npos);
    error_code ec;
    fs::remove(fifo, ec);
    fs::remove(err, ec);
}

#if defined(__linux__) && !defined(__ANDROID__)
class NoDisplayApp : public App {};

// The manual check from #265, automated: no X display, TRUSSC_LOG_FILE set.
static void testXOpenDisplayFailureReachesLogFile() {
    const fs::path log = tempFile("nodisplay.log");
    const fs::path err = tempFile("nodisplay.err");
    const int status = runChild([&] {
        redirectStderr(err);
        unsetenv("DISPLAY");
        unsetenv("WAYLAND_DISPLAY");
        setenv("TRUSSC_LOG_FILE", log.c_str(), 1);
        WindowSettings settings;
        // runapp-verdict: expected-abort -- the parent checks this child's fatal XOpenDisplay failure.
        runApp<NoDisplayApp>(settings);
    });
    const string text = readText(log);
    check("no display: runApp() aborts", abortedWithSigabrt(status));
    bool fatalDisplayFailure = false;
    istringstream lines(text);
    for (string line; getline(lines, line);) {
        if (line.find("[FATAL] [sapp]") != string::npos &&
            (line.find("XOpenDisplay() failed") != string::npos ||
             line.find("LINUX_X11_OPEN_DISPLAY_FAILED") != string::npos)) {
            fatalDisplayFailure = true;
        }
    }
    check("no display: fatal X11 display failure in TRUSSC_LOG_FILE", fatalDisplayFailure);
    if (!fatalDisplayFailure) {
        printf("  log file: [%s]\n  stderr: [%s]\n", text.c_str(), readText(err).c_str());
    }
    error_code ec;
    fs::remove(log, ec);
    fs::remove(err, ec);
}
#endif
#endif // LOGGER_TEST_FORK

} // namespace

TC_CORE_TEST_MAIN() {
    printf("=== loggerThreadSafety (#265) ===\n");
    testFileSwitching();
    testConsole();
    testOpenCloseRace();
    testReentrantListener();
    testSokolBridge();
    testLevels();
    testProtocolLines();
#ifdef LOGGER_TEST_FORK
    testPanicForwards();
    testPanicDoesNotWaitForLock();
#if defined(__linux__) && !defined(__ANDROID__)
    testXOpenDisplayFailureReachesLogFile();
#endif
#else
    printf("  (panic cases skipped: they need fork())\n");
#endif
    printf("\n%s (%d failure(s))\n", g_fail ? "FAILED" : "ALL PASSED", g_fail);
    return g_fail ? 1 : 0;
}
