#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include <fstream>
#include <ctime>

namespace {
using namespace tc;
using Clock = std::chrono::steady_clock;
int failures = 0, warnings = 0, starts = 0, finishes = 0;
std::string mode, startLog, finishLog;
const auto launch = Clock::now();
Clock::time_point setupDone, captureStarted;
bool capturedInSetup = false, keptRunning = false;
std::vector<fs::path> reserved;
fs::path captureDir;
bool appTookOver = false;

void check(bool ok, const char* message) {
    if (!ok) ++failures;
    logNotice("profileCapture test") << (ok ? "PASS: " : "FAIL: ") << message;
}
void environment(const char* name, const char* value) {
#if defined(_WIN32)
    _putenv_s(name, value ? value : "");
#else
    if (value) setenv(name, value, 1);
    else unsetenv(name);
#endif
}
// Keep a named, non-inlined setup workload visible to the sampler.
#if defined(_MSC_VER)
__declspec(noinline)
#else
__attribute__((noinline))
#endif
void setupBusyWait() {
    const auto until = Clock::now() + std::chrono::milliseconds(mode == "overrun" ? 1200 : 500);
    while (Clock::now() < until) std::atomic_signal_fence(std::memory_order_seq_cst);
}
struct CaptureApp : App {
    void setup() override {
        capturedInSetup = isProfiling();
        check(std::chrono::duration<double>(Clock::now() - launch).count() < 0.2,
              "setup starts promptly without waiting for DELAY");
        setupBusyWait();
        setupDone = Clock::now();
        // Relative output paths must stay anchored to the launch cwd.
        if (mode == "relative") fs::current_path(fs::temp_directory_path());
        if (mode == "setup-exit") exitApp();
    }
    void update() override {
        const double seconds = std::chrono::duration<double>(Clock::now() - setupDone).count();
        // App code takes over the profiler mid-capture: a restart is the app's session, a stop ends the capture.
        if (mode == "restart" && seconds > 0.2 && !appTookOver) { appTookOver = true; startProfiling(50, 5); }
        if (mode == "stop" && seconds > 0.2 && !appTookOver) { appTookOver = true; stopProfiling(); }
        // std::exit while a DELAY capture runs: the exit hook saves it with the profiler state still alive.
        if (mode == "exit-delay" && starts == 1 &&
            std::chrono::duration<double>(Clock::now() - captureStarted).count() > 0.1) std::exit(0);
        if (seconds > ((mode == "early-exit" || mode == "long-duration") ? 0.01 : (mode == "capture" ? 1.2 : 0.7))) { keptRunning = true; exitApp(); }
    }
};
}

TC_CORE_TEST_MAIN(int argc, char** argv) {
    mode = argc > 1 ? argv[1] : "capture";
    environment("TRUSSC_PROFILE_CAPTURE_DURATION", mode == "early-exit" || mode == "setup-exit" ? "30" : "1.0");
    if (mode == "long-duration") environment("TRUSSC_PROFILE_CAPTURE_DURATION", "100000");
    environment("TRUSSC_PROFILE_CAPTURE_DELAY", mode == "capture" ? "0.3" : "0");
    if (mode == "exit-delay") {
        environment("TRUSSC_PROFILE_CAPTURE_DURATION", "10");
        environment("TRUSSC_PROFILE_CAPTURE_DELAY", "0.01");
    }
    if (mode == "pending") environment("TRUSSC_PROFILE_CAPTURE_DELAY", "10");
    environment("TRUSSC_PROFILE_CAPTURE_PATH", nullptr);
    if (mode == "invalid") environment("TRUSSC_PROFILE_CAPTURE_DURATION", "not-a-number");
    if (mode == "nan") environment("TRUSSC_PROFILE_CAPTURE_DURATION", "nan");
    if (mode == "zero") environment("TRUSSC_PROFILE_CAPTURE_DURATION", "0");
    if (mode == "negative-delay") environment("TRUSSC_PROFILE_CAPTURE_DELAY", "-1");
    if (mode == "delay-only" || mode == "none" || mode == "path-only") environment("TRUSSC_PROFILE_CAPTURE_DURATION", nullptr);
    if (mode == "none" || mode == "path-only" || mode == "immediate") environment("TRUSSC_PROFILE_CAPTURE_DELAY", nullptr);
    environment("TRUSSC_MCP", "0");
    const auto dir = fs::temp_directory_path() / ("trussc-profile-capture-" +
        std::to_string(Clock::now().time_since_epoch().count()));
    const auto originalCwd = fs::current_path();
    fs::create_directories(dir);
    setUserDataPathRoot(dir);
    captureDir = dir;
    if (mode == "exit-delay") {
        // Registered before the runtime's exit hook, so it runs after the capture was saved.
        std::atexit([] {
            size_t files = 0;
            bool incomplete = false;
            for (const auto& entry : fs::recursive_directory_iterator(captureDir)) {
                if (entry.path().extension() != ".json") continue;
                ++files;
                std::ifstream input(entry.path());
                incomplete = Json::parse(input)["complete"] == false;
            }
            // The logger is already gone here, so report with printf.
            const bool ok = files == 1 && incomplete && finishes == 1;
            std::printf("%s: std::exit during a DELAY capture saves it as incomplete\n", ok ? "PASS" : "FAIL");
            std::fflush(stdout);
            fs::remove_all(captureDir);
            if (!ok) std::_Exit(1);
        });
    }
    fs::path target;
    if (mode == "file") {
        target = dir / "exact.json";
        std::ofstream(target) << "replace this";
    } else if (mode == "folder") target = dir / "new-folder";
    else if (mode == "relative") {
        fs::current_path(dir);
        target = "relative/output.json";
    } else if (mode == "path-only") target = dir / "unused";
    if (!target.empty()) environment("TRUSSC_PROFILE_CAPTURE_PATH", target.string().c_str());
    const bool supported = isProfilingSupported();
    if (mode == "collision" && supported) {
        const auto now = std::time(nullptr);
        for (int offset = 0; offset < 5; ++offset) {
            const auto time = now + offset;
            std::tm local{};
#if defined(_WIN32)
            localtime_s(&local, &time);
#else
            localtime_r(&time, &local);
#endif
            char stamp[32];
            std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &local);
            reserved.push_back(dir / (std::string("profile-") + stamp + ".json"));
            std::ofstream(reserved.back()) << "keep existing capture";
        }
    }
    auto listener = getLogger().onLog.listen([](LogEventArgs& event) {
        if (event.message.find("[Profiler]") == std::string::npos) return;
        if (event.level == LogLevel::Warning) ++warnings;
        if (event.message.find("Capture started:") != std::string::npos) { ++starts; startLog = event.message; captureStarted = Clock::now(); }
        if (event.message.find("Capture finished:") != std::string::npos ||
            event.message.find("Capture cut short:") != std::string::npos) { ++finishes; finishLog = event.message; }
    });
    if (mode == "busy" && supported) startProfiling(500, 3);
    runHeadlessApp<CaptureApp>(HeadlessSettings().setFps(100));
    fs::current_path(originalCwd);
    std::vector<fs::path> files;
    bool leftovers = false;
    for (const auto& entry : fs::recursive_directory_iterator(dir)) {
        leftovers |= entry.path().extension() == ".lock" || entry.path().string().find(".tmp-") != std::string::npos;
        if (entry.path().extension() == ".json" &&
            std::find(reserved.begin(), reserved.end(), entry.path()) == reserved.end()) files.push_back(entry.path());
    }
    const bool requested = mode == "capture" || mode == "immediate" || mode == "collision" || mode == "stop" ||
        mode == "early-exit" || mode == "long-duration" || mode == "setup-exit" || mode == "file" || mode == "folder" || mode == "relative" || mode == "overrun";
    const bool expected = supported && requested;
    check(files.size() == (expected || mode == "file" ? 1u : 0u), "one capture file, or none for skipped requests");
    check(!leftovers, "temporary files and reservations cleaned up");
    check(mode == "setup-exit" || keptRunning, "app keeps running after capture until its own exit");
    if (mode == "restart") {
        check(!supported || (starts == 1 && finishes == 0), "a restarted session drops the capture without saving");
        check(!supported || (isProfiling() && getProfile().sampleHz == 50), "the app's restarted session keeps running");
    } else check(starts == (expected ? 1 : 0) && finishes == starts, "exactly two capture notice logs");
    if (expected && files.size() == 1) {
        std::ifstream input(files.front());
        const auto value = Json::parse(input);
        const bool complete = mode != "early-exit" && mode != "long-duration" && mode != "setup-exit" && mode != "stop";
        check(value["complete"] == complete, "complete flag matches finished or early exit");
        check(capturedInSetup == (mode != "capture"), "only zero DELAY captures setup");
        if (mode == "capture")
            check(captureStarted >= setupDone &&
                  std::chrono::duration<double>(captureStarted - setupDone).count() < 0.2,
                  "elapsed DELAY starts capture immediately after setup returns");
        check(value.contains("functions") && !value["functions"].empty(), "JSON contains sampled functions");
        bool setupFound = false;
        for (const auto& fn : value["functions"])
            setupFound |= fn["name"].get<std::string>().find("setupBusyWait") != std::string::npos;
        check(setupFound == (mode != "capture"), "setup busy-wait appears only with zero DELAY");
        check(mode == "setup-exit" || mode == "overrun" || value["frames"].get<uint64_t>() > 0, "JSON contains frame starts");
        const double seconds = value["seconds"].get<double>();
        check(complete ? seconds >= 0.99 && seconds < 1.4 : seconds >= 0.49 && seconds < 1,
              "capture retains DURATION from its actual start");
        if (mode == "overrun") check(seconds >= 1.19, "overlong setup retains the capture start beyond DURATION");
        check(!value["running"].get<bool>() && value["status"] == "ok" && value["schemaVersion"] == 1, "capture uses the stopped MCP profile schema");
        check(value.contains("waitSamples") && value["functions"][0].contains("wait") && value["functions"][0].contains("own") && value["functions"][0].contains("shortName"), "capture includes short function names");
        check(!isProfiling(), "capture stops automatically");
        check(startLog.find(" seconds, ") != std::string::npos &&
            startLog.find(files.front().string()) != std::string::npos &&
            finishLog.find(files.front().string()) != std::string::npos &&
            finishLog.find("self ") != std::string::npos && finishLog.find("% total ") != std::string::npos,
            "start and end logs include path and function percentages");
        if (mode == "file") check(files.front() == target, "exact JSON path overwrites existing file");
        if (mode == "folder") check(files.front().parent_path() == target, "missing output folder created");
        if (mode == "relative") check(files.front() == dir / "relative/output.json", "relative path anchored at launch cwd");
    }
    for (const auto& path : reserved) {
        std::ifstream file(path); std::string text; std::getline(file, text);
        check(text == "keep existing capture", "existing profile file is never overwritten");
    }
    if (expected && mode == "collision" && files.size() == 1)
        check(files.front().stem().string().ends_with("-2"), "timestamp collision adds a numeric suffix");
    if (mode == "busy" && supported) check(isProfiling(), "existing app profiling session survives");
    const bool quiet = expected || (supported && mode == "pending") || mode == "none" || mode == "path-only";
    check(warnings == (quiet ? 0 : 1), "ignored variables warn exactly once");
    stopProfiling();
    fs::remove_all(dir);
    return failures ? 1 : 0;
}
