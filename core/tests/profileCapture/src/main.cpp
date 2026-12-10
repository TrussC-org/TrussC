#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include <fstream>
#include <ctime>

namespace {
using namespace tc;
using Clock = std::chrono::steady_clock;
int failures = 0, warnings = 0;
std::string mode;
Clock::time_point setupDone;
bool early = false, captured = false, keptRunning = false;
std::vector<fs::path> reserved;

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
struct CaptureApp : App {
    void setup() override {
        if (mode == "busy") startProfiling(500, 3);
        // Setup time must not consume the capture delay.
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (mode == "collision" && isProfilingSupported()) {
            const auto now = std::time(nullptr);
            for (int offset = 0; offset < 3; ++offset) {
                const auto time = now + offset;
                std::tm local{};
#if defined(_WIN32)
                localtime_s(&local, &time);
#else
                localtime_r(&time, &local);
#endif
                char stamp[32];
                std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &local);
                reserved.push_back(getUserDataPath(std::string("profile-") + stamp + ".json"));
                std::ofstream(reserved.back()) << "keep existing capture";
            }
        }
        setupDone = Clock::now();
    }
    void update() override {
        const double seconds = std::chrono::duration<double>(Clock::now() - setupDone).count();
        early |= seconds < 0.15 && isProfiling() && mode != "immediate" && mode != "busy";
        if (mode != "busy" && seconds > 0.3 && seconds < 0.55) captured |= isProfiling();
        if (seconds > 0.85) { keptRunning = true; exitApp(); }
    }
};
}

TC_CORE_TEST_MAIN(int argc, char** argv) {
    mode = argc > 1 ? argv[1] : "capture";
    environment("TRUSSC_PROFILE_CAPTURE_DURATION", "0.5");
    environment("TRUSSC_PROFILE_CAPTURE_DELAY", mode == "immediate" ? "0" : "0.2");
    if (mode == "invalid") environment("TRUSSC_PROFILE_CAPTURE_DURATION", "not-a-number");
    if (mode == "nan") environment("TRUSSC_PROFILE_CAPTURE_DURATION", "nan");
    if (mode == "zero") environment("TRUSSC_PROFILE_CAPTURE_DURATION", "0");
    if (mode == "negative-delay") environment("TRUSSC_PROFILE_CAPTURE_DELAY", "-1");
    if (mode == "delay-only" || mode == "none") environment("TRUSSC_PROFILE_CAPTURE_DURATION", nullptr);
    if (mode == "none") environment("TRUSSC_PROFILE_CAPTURE_DELAY", nullptr);
    if (mode == "immediate") environment("TRUSSC_PROFILE_CAPTURE_DELAY", nullptr);
    environment("TRUSSC_MCP", "0");
    const auto dir = fs::temp_directory_path() / ("trussc-profile-capture-" +
        std::to_string(Clock::now().time_since_epoch().count()));
    fs::create_directories(dir);
    setUserDataPathRoot(dir);
    auto listener = getLogger().onLog.listen([](LogEventArgs& event) {
        if (event.level == LogLevel::Warning && event.message.find("[Profiler]") != std::string::npos) ++warnings;
    });
    const bool supported = isProfilingSupported();
    runHeadlessApp<CaptureApp>(HeadlessSettings().setFps(100));
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(dir))
        if (entry.path().filename().string().starts_with("profile-") && entry.path().extension() == ".json")
            if (std::find(reserved.begin(), reserved.end(), entry.path()) == reserved.end())
                files.push_back(entry.path());
    const bool expected = supported && (mode == "capture" || mode == "immediate" || mode == "collision");
    check(files.size() == (expected ? 1u : 0u), "one capture file, or none for skipped requests");
    check(keptRunning, "app keeps running after capture");
    check(!early, "profiling does not start before the post-setup delay");
    if (expected && files.size() == 1) {
        std::ifstream input(files.front());
        const auto value = Json::parse(input);
        check(value.contains("functions") && value["functions"].is_array() && !value["functions"].empty(), "JSON contains sampled functions");
        check(value.contains("frames") && value["frames"].get<uint64_t>() >= 40 && value["frames"].get<uint64_t>() <= 60, "JSON contains about 50 frames");
        check(value["seconds"].get<double>() > 0.45 && value["seconds"].get<double>() < 0.55, "capture window has the requested duration");
        check(!value["running"].get<bool>() && value["status"] == "ok" && value["schemaVersion"] == 1, "capture uses the stopped MCP profile schema");
        check(value["functions"][0].contains("shortName"), "capture includes short function names");
        check(captured && !isProfiling(), "delayed capture starts and stops automatically");
    }
    for (const auto& path : reserved) {
        std::ifstream file(path); std::string text; std::getline(file, text);
        check(text == "keep existing capture", "existing profile file is never overwritten");
    }
    if (expected && mode == "collision" && files.size() == 1)
        check(files.front().stem().string().ends_with("-2"), "timestamp collision adds a numeric suffix");
    if (mode == "busy" && supported) check(isProfiling(), "existing app profiling session survives");
    check(warnings == (expected || mode == "none" ? 0 : 1), "ignored variables warn exactly once");
    stopProfiling();
    fs::remove_all(dir);
    return failures ? 1 : 0;
}
