#include <TrussC.h>
#include "internal/tcProfileCapture.h"
#include "tcStandardTools.h"
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#if defined(_WIN32)
#include <windows.h>
#endif

namespace trussc::internal {
void (*profileCaptureTick)() = nullptr;
namespace {
#if TC_PROFILER
using CaptureClock = std::chrono::steady_clock;
struct Capture {
    CaptureClock::time_point since;
    double delay = 0, duration = 0;
    bool started = false;
    fs::path requested, path, reservation;
};
Capture capture;

bool parseSeconds(const char* text, double& result, bool positive) {
    char* end = nullptr;
    errno = 0;
    result = std::strtod(text, &end);
    return end != text && *end == '\0' && errno != ERANGE && std::isfinite(result)
        && (positive ? result > 0 : result >= 0);
}

void releaseReservation() {
    if (!capture.reservation.empty()) {
        fs::remove(capture.reservation);
        capture.reservation.clear();
    }
}

void chooseOutput(const fs::path& requested) {
    if (requested.extension() == ".json") {
        capture.path = requested;
        fs::create_directories(requested.parent_path());
        return;
    }
    fs::create_directories(requested);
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
    for (uint64_t suffix = 1; ; ++suffix) {
        const auto path = requested / (base + (suffix == 1 ? "" : "-" + std::to_string(suffix)) + ".json");
        const fs::path lock = path.string() + ".lock";
        // Reserve a name without exposing an empty JSON file. Other capture
        // processes use the same lock; stale locks simply consume one suffix.
        if (!fs::create_directory(lock)) continue;
        if (fs::exists(path)) { fs::remove(lock); continue; }
        capture.path = path;
        capture.reservation = lock;
        return;
    }
}

void saveCapture(const Profile& profile, bool complete) {
    auto value = profileToJson(profile, true, 1000);
    value["complete"] = complete;
    const auto text = value.dump(2, ' ', false, Json::error_handler_t::replace);
    fs::path temp;
    std::FILE* file = nullptr;
    for (uint64_t suffix = 1; !file; ++suffix) {
        temp = capture.path.string() + ".tmp-" + std::to_string(suffix);
#if defined(_WIN32)
        file = _wfopen(temp.c_str(), L"wbx");
#else
        file = std::fopen(temp.c_str(), "wbx");
#endif
        if (!file && errno != EEXIST) throw std::runtime_error("Cannot create " + temp.string());
    }
    const bool written = std::fwrite(text.data(), 1, text.size(), file) == text.size();
    const bool closed = std::fclose(file) == 0;
    try {
        if (!written || !closed) throw std::runtime_error("Cannot write " + temp.string());
#if defined(_WIN32)
        if (!MoveFileExW(temp.c_str(), capture.path.c_str(), MOVEFILE_REPLACE_EXISTING))
            throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "Cannot replace capture");
#else
        fs::rename(temp, capture.path);
#endif
    } catch (...) { fs::remove(temp); throw; }
    std::ostringstream summary;
    summary << (complete ? "Capture finished: " : "Capture cut short: ") << capture.path.string();
    const auto active = profile.samples - profile.waitSamples;
    const double percent = active ? 100.0 / static_cast<double>(active) : 0;
    size_t count = 0;
    for (const auto& fn : profile.functions) {
        if (fn.wait) continue;
        if (count++ == 5) break;
        summary << "\n" << fn.shortName << " self " << fn.self * percent
            << "% total " << fn.total * percent << "%";
    }
    logNotice("Profiler") << summary.str();
    std::vector<const ProfileFunction*> own;
    for (const auto& fn : profile.functions) if (fn.own) own.push_back(&fn);
    std::stable_sort(own.begin(), own.end(), [](const auto* a, const auto* b) { return a->own > b->own; });
    std::ostringstream owners;
    owners << "Own:";
    for (size_t i = 0; i < std::min<size_t>(3, own.size()); ++i)
        owners << " " << own[i]->shortName << " " << own[i]->own * percent << "%";
    logNotice("Profiler") << owners.str();
}

void finishCapture(bool complete) noexcept {
    profileCaptureTick = nullptr;
    if (!capture.started) return;
    capture.started = false;
    try {
        stopProfiling();
        saveCapture(getProfile(), complete);
    } catch (const std::exception& e) {
        logWarning("Profiler") << "Environment capture failed: " << e.what();
    }
    retainProfileCaptureStart(false);
    try { releaseReservation(); }
    catch (const std::exception& e) { logWarning("Profiler") << "Capture reservation cleanup failed: " << e.what(); }
}

void tickCapture();

void startCapture() {
    profileCaptureTick = nullptr;
    if (isProfiling()) {
        logWarning("Profiler") << "Environment capture skipped: the app is already profiling";
        return;
    }
    try {
        chooseOutput(capture.requested);
        if (!startProfiling(1000, capture.duration)) {
            releaseReservation();
            logWarning("Profiler") << "Environment capture skipped: profiler could not start";
            return;
        }
        retainProfileCaptureStart(true);
        capture.started = true;
        capture.since = CaptureClock::now();
        profileCaptureTick = tickCapture;
        logNotice("Profiler") << "Capture started: " << capture.duration << " seconds, " << capture.path.string();
    } catch (const std::exception& e) {
        releaseReservation();
        logWarning("Profiler") << "Environment capture failed: " << e.what();
    }
}

void tickCapture() {
    const double elapsed = std::chrono::duration<double>(CaptureClock::now() - capture.since).count();
    if (!capture.started) {
        if (elapsed >= capture.delay) startCapture();
    } else if (elapsed >= capture.duration) {
        finishCapture(true);
    }
}
#endif
} // namespace

void shutdownProfileCapture() noexcept {
#if TC_PROFILER
    // Even an overlong setup may exit before a frame boundary completes capture.
    finishCapture(false);
#endif
}

void initializeProfileCapture() {
    static bool initialized = false;
    if (initialized) return;
    initialized = true;
    const char* duration = std::getenv("TRUSSC_PROFILE_CAPTURE_DURATION");
    const char* delay = std::getenv("TRUSSC_PROFILE_CAPTURE_DELAY");
    const char* path = std::getenv("TRUSSC_PROFILE_CAPTURE_PATH");
    if (!duration && !delay) return; // PATH alone is not a trigger.
    if (!isProfilingSupported()) {
#if TC_PROFILER
        logWarning("Profiler") << "TRUSSC_PROFILE_CAPTURE_DURATION/DELAY/PATH ignored: unsupported profiler platform";
#else
        logWarning("Profiler") << "TRUSSC_PROFILE_CAPTURE_DURATION/DELAY/PATH ignored: profiler is compiled out in Release/MinSizeRel; use RelWithDebInfo or Debug";
#endif
        return;
    }
#if TC_PROFILER
    capture.since = CaptureClock::now();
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
    // Freeze relative paths before any App constructor or setup can change cwd.
    try { capture.requested = fs::absolute(path ? fs::path(path) : getUserDataPath()); }
    catch (const std::exception& e) {
        logWarning("Profiler") << "Environment capture failed: " << e.what();
        return;
    }
    // Positive DELAY is polled on main without holding up construction/setup.
    // Once started, since is reset so DURATION counts from the actual start.
    if (capture.delay == 0) startCapture();
    else profileCaptureTick = tickCapture;
#endif
}
} // namespace trussc::internal
