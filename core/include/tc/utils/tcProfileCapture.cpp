#include <TrussC.h>
#include "internal/tcProfileCapture.h"
#include "tcStandardTools.h"
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>

namespace trussc::internal {
void (*profileCaptureTick)() = nullptr;
namespace {
#if TC_PROFILER
using CaptureClock = std::chrono::steady_clock;
struct Capture {
    CaptureClock::time_point since;
    double delay = 0, duration = 0;
    bool started = false;
};
Capture capture;

bool parseSeconds(const char* text, double& result, bool positive) {
    char* end = nullptr;
    errno = 0;
    result = std::strtod(text, &end);
    return end != text && *end == '\0' && errno != ERANGE && std::isfinite(result)
        && (positive ? result > 0 : result >= 0);
}

void saveCapture(const Profile& profile) {
    const auto now = std::time(nullptr);
    std::tm local{};
#if defined(_WIN32)
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char stamp[32];
    std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &local);
    const std::string base = std::string("profile-") + stamp;
    fs::create_directories(getUserDataPath());
    fs::path path;
    std::FILE* file = nullptr;
    for (uint64_t suffix = 1; !file; ++suffix) {
        path = getUserDataPath(base + (suffix == 1 ? "" : "-" + std::to_string(suffix)) + ".json");
        // Exclusive creation also protects captures from concurrent app processes.
#if defined(_WIN32)
        file = _wfopen(path.c_str(), L"wx");
#else
        file = std::fopen(path.c_str(), "wx");
#endif
        if (!file && errno != EEXIST) throw std::runtime_error("Cannot create " + path.string());
    }
    // Same fields, row limits and serializer as tc_get_profile(topN=1000).
    std::string text;
    try { text = profileToJson(profile, true, 1000).dump(2, ' ', false, Json::error_handler_t::replace); }
    catch (...) { std::fclose(file); fs::remove(path); throw; }
    const bool written = std::fwrite(text.data(), 1, text.size(), file) == text.size();
    const bool closed = std::fclose(file) == 0;
    if (!written || !closed) {
        fs::remove(path);
        throw std::runtime_error("Cannot write " + path.string());
    }
    logNotice("Profiler") << "Capture saved to " << path.string();
    for (size_t i = 0; i < std::min<size_t>(5, profile.functions.size()); ++i) {
        const auto& fn = profile.functions[i];
        const double percent = profile.samples ? 100.0 / static_cast<double>(profile.samples) : 0;
        logNotice("Profiler") << fn.shortName << " self " << fn.self * percent
            << "% total " << fn.total * percent << "%";
    }
}

void tickCapture() {
    const auto now = CaptureClock::now();
    if (std::chrono::duration<double>(now - capture.since).count() <
            (capture.started ? capture.duration : capture.delay)) return;
    if (!capture.started) {
        if (isProfiling()) {
            profileCaptureTick = nullptr;
            logWarning("Profiler") << "Environment capture skipped: the app is already profiling";
        } else if (startProfiling(1000, capture.duration)) {
            capture.started = true;
            capture.since = CaptureClock::now();
        } else {
            profileCaptureTick = nullptr;
            logWarning("Profiler") << "Environment capture skipped: profiler could not start";
        }
        return;
    }
    profileCaptureTick = nullptr;
    stopProfiling();
    try { saveCapture(getProfile()); }
    catch (const std::exception& e) { logWarning("Profiler") << "Environment capture failed: " << e.what(); }
}
#endif
} // namespace

void initializeProfileCapture() {
    static bool initialized = false;
    if (initialized) return;
    initialized = true;
    const char* duration = std::getenv("TRUSSC_PROFILE_CAPTURE_DURATION");
    const char* delay = std::getenv("TRUSSC_PROFILE_CAPTURE_DELAY");
    if (!duration && !delay) return;
    if (!isProfilingSupported()) {
#if TC_PROFILER
        logWarning("Profiler") << "TRUSSC_PROFILE_CAPTURE_DURATION/DELAY ignored: unsupported profiler platform";
#else
        logWarning("Profiler") << "TRUSSC_PROFILE_CAPTURE_DURATION/DELAY ignored: profiler is compiled out in Release/MinSizeRel; use RelWithDebInfo or Debug";
#endif
        return;
    }
#if TC_PROFILER
    if (!duration) {
        logWarning("Profiler") << "TRUSSC_PROFILE_CAPTURE_DELAY ignored: TRUSSC_PROFILE_CAPTURE_DURATION is not set";
        return;
    }
    if (!parseSeconds(duration, capture.duration, true)) {
        logWarning("Profiler") << "Invalid TRUSSC_PROFILE_CAPTURE_DURATION: expected finite seconds > 0";
        return;
    }
    if (delay && !parseSeconds(delay, capture.delay, false)) {
        logWarning("Profiler") << "Invalid TRUSSC_PROFILE_CAPTURE_DELAY: expected finite seconds >= 0";
        return;
    }
    capture.since = CaptureClock::now();
    profileCaptureTick = tickCapture;
    if (capture.delay == 0) tickCapture();
#endif
}
} // namespace trussc::internal
