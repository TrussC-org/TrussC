#pragma once
#include "tc/utils/tcAnnotations.h"
#include "tc/app/tcScreenshot.h"

#include <string>
#include <vector>
#include <utility>
#include <filesystem>
#include <cstdint>
#include <limits>
#include "tcMath.h"

#if defined(__APPLE__)
    #include <TargetConditionals.h>
#endif

// =============================================================================
// Platform-specific features
// =============================================================================

namespace trussc {

// OS arguments, including the executable at index 0, as UTF-8. No main(argc,
// argv) plumbing is needed. Empty on iOS, Android and Web.
std::vector<std::string> getCommandLineArgs();

// Forward declaration
class Pixels;

// ---------------------------------------------------------------------------
// Compile-time platform detection
// ---------------------------------------------------------------------------
struct Platform {
    // OS family
    static constexpr bool isWeb() {
#if defined(__EMSCRIPTEN__)
        return true;
#else
        return false;
#endif
    }
    static constexpr bool isMacOS() {
#if defined(__APPLE__) && (TARGET_OS_OSX || (TARGET_OS_MAC && !TARGET_OS_IPHONE))
        return true;
#else
        return false;
#endif
    }
    static constexpr bool isIOS() {
#if defined(__APPLE__) && TARGET_OS_IOS
        return true;
#else
        return false;
#endif
    }
    static constexpr bool isWindows() {
#if defined(_WIN32)
        return true;
#else
        return false;
#endif
    }
    static constexpr bool isAndroid() {
#if defined(__ANDROID__)
        return true;
#else
        return false;
#endif
    }
    static constexpr bool isLinux() {
        // __linux__ is also defined on Android, so exclude Android explicitly
#if defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
        return true;
#else
        return false;
#endif
    }

    // Aggregates
    static constexpr bool isApple()   { return isMacOS() || isIOS(); }
    static constexpr bool isMobile()  { return isIOS() || isAndroid(); }
    static constexpr bool isDesktop() { return isMacOS() || isWindows() || isLinux(); }

    // String form — "web" / "macos" / "ios" / "windows" / "android" / "linux" / "unknown"
    static constexpr const char* name() {
        if (isWeb())     return "web";
        if (isMacOS())   return "macos";
        if (isIOS())     return "ios";
        if (isWindows()) return "windows";
        if (isAndroid()) return "android";
        if (isLinux())   return "linux";
        return "unknown";
    }
};

// ---------------------------------------------------------------------------
// Thermal state (coarse-grained, available on all platforms)
// ---------------------------------------------------------------------------
enum class ThermalState {
    Nominal,   // Normal operation
    Fair,      // Slightly elevated, performance may be reduced
    Serious,   // High temperature, should reduce workload
    Critical   // Thermal throttling active, risk of shutdown
};

// ---------------------------------------------------------------------------
// Location data
// ---------------------------------------------------------------------------
struct Location {
    double latitude = 0;
    double longitude = 0;
    double altitude = 0;
    float accuracy = -1;   // meters, -1 = not available yet
};

// Bring the application window to front and give it focus
// Desktop: activates and raises the window
// Mobile/Web: no-op (always foreground)
void bringWindowToFront();

// Get DPI scale of main display (available before window creation)
// macOS: 1.0 (normal) or 2.0 (Retina)
// Other: 1.0
float getDisplayScaleFactor();

// Current window's decorated frame top-left, OS screen coordinates relative
// to the primary screen's top-left. Negative coordinates are allowed.
TC_PLATFORMS("macos,windows,linux") IVec2 getWindowPos();
TC_PLATFORMS("macos,windows,linux") [[deprecated("Use getWindowPos() instead. Will be removed in v1.0.0")]] inline IVec2 getWindowPosition() { return getWindowPos(); }
TC_PLATFORMS("macos,windows,linux") void setWindowPos(int x, int y);
TC_PLATFORMS("macos,windows,linux") [[deprecated("Use setWindowPos() instead. Will be removed in v1.0.0")]] inline void setWindowPosition(int x, int y) { setWindowPos(x, y); }
namespace internal {
// Screen/page layout owns size on these platforms. Public size calls must
// reach the no-op endpoint before validation so each call emits one Notice.
constexpr bool windowSizeIsScreenControlled() {
    return Platform::isWeb() || Platform::isIOS() || Platform::isAndroid();
}
IVec2 windowPositionNative(const void* handle);
void setWindowPositionNative(const void* handle, int x, int y);
IVec2 singleWindowPosition();
void setSingleWindowPosition(int x, int y);
void setSingleWindowSizeLogical(int width, int height);
#if defined(__APPLE__) && !TARGET_OS_IPHONE
void setSingleWindowSizeFractionalMac(double width, double height);
#endif
#if defined(__linux__) && !defined(__ANDROID__)
void setSingleWindowSizeFractionalX11(double width, double height);
#endif
}

// Set whether the window shows standard decorations (title bar, borders,
// buttons). false = borderless/chromeless, but the window stays key-focusable
// (keyboard works) and closable (exitApp() works). Usually driven once at
// startup by WindowSettings::setDecorated(), but can be toggled at runtime.
// Windows, macOS and X11 keep the client (drawable) size, including when a
// change requested in fullscreen takes effect after returning to windowed mode.
// Desktop only; no-op on mobile/web.
void setWindowDecorated(bool decorated);

// Change the current window content size in logical units (no pixelPerfect conversion).
void setWindowSizeLogical(int width, int height);

// Get absolute path of executable
fs::path getExecutablePath();

// Get directory containing executable (with trailing /)
fs::path getExecutableDir();

namespace internal {
// Win32 client pixels, rounded as in sokol's window creation path. Keep
// fractional logical sizes until here for pixel-perfect resize requests.
constexpr int windowClientExtentPixels(double logicalExtent, unsigned dpi) {
    const double rounded = logicalExtent * (dpi ? dpi : 96) / 96.0 + 0.5;
    // Zero signals an invalid extent; ordered comparisons also reject NaN.
    if (!(logicalExtent > 0.0 && rounded >= 1.0 &&
          rounded < double((std::numeric_limits<int>::max)()) + 1.0)) return 0;
    return static_cast<int>(rounded);
}
constexpr int windowOuterExtentPixels(int clientExtent, std::int64_t frameExtent) {
    if (clientExtent <= 0 || frameExtent < 1LL - clientExtent ||
        frameExtent > (std::numeric_limits<int>::max)() - clientExtent) return 0;
    return static_cast<int>(clientExtent + frameExtent);
}
// Windows only: resize at the native window's current DPI, independent of
// highDpi rendering. The handle has the type returned by sapp_*_win32_get_hwnd.
void setWindowSizeWin32(const void* handle, double logicalWidth, double logicalHeight);

// The OS folders behind getUserDataPath() / getTempPath() (the table in
// tcUtils.h), not created here. One definition per platform file.
fs::path platformUserDataRoot();
fs::path platformTempRoot();
// The running .app bundle on macOS / iOS; empty when the app does not run
// from a bundle and on the other platforms.
fs::path platformAppBundlePath();
}

// ---------------------------------------------------------------------------
// Immersive mode (hide system UI)
// Android: Sticky Immersive (hides status bar + navigation bar)
// iOS: hides status bar + home indicator (auto-hidden)
// Desktop: no-op
// ---------------------------------------------------------------------------
TC_PLATFORMS("android,ios") void setImmersiveMode(bool enabled);
TC_PLATFORMS("android,ios") bool getImmersiveMode();

// ---------------------------------------------------------------------------
// Keep screen on (request display-sleep inhibition; OS limits apply)
// Android: AWINDOW_FLAG_KEEP_SCREEN_ON
// iOS: UIApplication.idleTimerDisabled
// macOS: IOPMAssertion (kIOPMAssertionTypeNoDisplaySleep)
// Windows: SetThreadExecutionState(ES_DISPLAY_REQUIRED | ES_CONTINUOUS)
// Linux: the X server's own screen saver and blanking
// Web: Screen Wake Lock API while visible in a secure context
// ---------------------------------------------------------------------------
TC_PLATFORMS("macos,windows,linux,android,ios,web") void setKeepScreenOn(bool enabled);
TC_PLATFORMS("macos,windows,linux,android,ios,web") bool getKeepScreenOn();
#if defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__EMSCRIPTEN__)
namespace internal {
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
    void updateKeepScreenOn(bool headless = false) noexcept;
#endif
    void shutdownKeepScreenOn() noexcept;
}
#endif

// ---------------------------------------------------------------------------
// Screenshot functionality
// ---------------------------------------------------------------------------

// Capture current window and store in Pixels
// Returns true on success, false on failure
// Web: not implemented (no canvas readback); always returns false and warns
// once.
TC_PLATFORMS("macos,windows,linux,ios,android") bool captureWindow(Pixels& outPixels);

// Internal: synchronous capture + file write (the actual worker behind the
// public deferred saveScreenshot()). Must run at a safe readback point, i.e.
// AFTER present() (see the afterFrame drain in TrussC.h). Callers pass an
// already-resolved absolute path; the parent directory is assumed to exist.
// Returns true on success, false on failure.
// Formats: png/jpg/jpeg/bmp; macOS also tiff/tif/gif, Windows also tga.
// Unsupported or missing extensions append .png and warn.
// Web: starts asynchronous canvas.toBlob + browser download in this same task.
// Paths are download filenames; returns true when encoding starts, with later
// failures logged. Supports PNG/JPEG, with .png appended for other extensions.
namespace internal {
struct WindowContext;
// Reservation estimate, without acquiring a drawable; callable before enqueue
// and at drain. Native readback reconciles the selected source before allocation.
std::pair<size_t, size_t> captureWindowSize(const WindowContext& ctx);
// Resolve the data path and the platform-specific screenshot extension.
// Returns the actual destination, warning when .png is appended.
std::filesystem::path resolveScreenshotPath(const std::filesystem::path& path);
#ifdef __EMSCRIPTEN__
std::filesystem::path resolveScreenshotDownloadName(const std::filesystem::path& path);
#endif
bool captureWindowToFile(const std::filesystem::path& path);
// Encode an already captured RGBA8 image using the screenshot file formats.
bool saveScreenshotPixels(const Pixels& pixels, const std::filesystem::path& path);
SaveResult writeScreenshotPixels(const Pixels& pixels, const std::filesystem::path& path);
}

// ---------------------------------------------------------------------------
// System volume (0.0 - 1.0)
// ---------------------------------------------------------------------------
float getSystemVolume();
void setSystemVolume(float volume);  // iOS: logs warning (not supported by OS)

// ---------------------------------------------------------------------------
// Screen brightness (0.0 - 1.0)
// Note: the meaning of the value differs by platform.
//   iOS: linear, 0.0 = min, 1.0 = max (matches the UI slider position)
//   Android: gamma-corrected (perceptual). The OS applies a non-linear curve,
//            so the value may appear much lower than the slider position
//            (e.g. slider at max → value ~0.64). This is normal Android behavior.
//   Desktop: returns -1 (not supported)
// ---------------------------------------------------------------------------
TC_PLATFORMS("macos,android,ios") float getSystemBrightness();
TC_PLATFORMS("macos,android,ios") void setSystemBrightness(float brightness);

// ---------------------------------------------------------------------------
// Thermal monitoring
// ---------------------------------------------------------------------------
TC_PLATFORMS("macos,ios,android") ThermalState getThermalState();
TC_PLATFORMS("") float getThermalTemperature();  // stub on all platforms — always returns -1 (no OS exposes raw CPU temperature)

// ---------------------------------------------------------------------------
// Battery
// ---------------------------------------------------------------------------
TC_PLATFORMS("macos,android,ios") float getBatteryLevel();      // 0.0-1.0, -1 if unavailable (e.g. desktop without battery)
TC_PLATFORMS("macos,android,ios") bool isBatteryCharging();

// ---------------------------------------------------------------------------
// Motion sensors (iOS/Android; desktop returns zero)
// ---------------------------------------------------------------------------
TC_PLATFORMS("android,ios") Vec3 getAccelerometer();       // g-force (1.0 = Earth gravity)
TC_PLATFORMS("android,ios") Vec3 getGyroscope();           // angular velocity (rad/s)
TC_PLATFORMS("android,ios") Quaternion getDeviceOrientation();  // fused attitude (accel+gyro+mag)
TC_PLATFORMS("android,ios") float getCompassHeading();     // radians (0 = north, clockwise)

// ---------------------------------------------------------------------------
// Proximity sensor
// ---------------------------------------------------------------------------
TC_PLATFORMS("android,ios") bool isProximityClose();

// ---------------------------------------------------------------------------
// Location (GPS / WiFi)
// Starts location updates on first call. Returns most recent fix.
// ---------------------------------------------------------------------------
TC_PLATFORMS("macos,android,ios") Location getLocation();

// ---------------------------------------------------------------------------
// Internal — called by the framework, not user code
// ---------------------------------------------------------------------------
namespace internal {
    // Install the standard macOS application menu (About / Hide / Hide Others /
    // Show All / Quit). Called automatically from _setup_cb on macOS.
    // No-op on other platforms.
    void installAppMenu();
}

} // namespace trussc
