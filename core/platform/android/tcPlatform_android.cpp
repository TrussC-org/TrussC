// =============================================================================
// Android Platform-specific Functions
// =============================================================================

#include "TrussC.h"
#include "tc/app/internal/tcAppearance.h"
#include "../tcWindowCaptureAlpha.h"

#ifdef __ANDROID__

#include <android/log.h>
#include <android/asset_manager.h>
#include <fstream>
#include <sstream>
#include <android/native_activity.h>
#include <jni.h>
#include "tc/app/backend/tc_app.h"

// GLES3 for screen capture
#include <GLES3/gl3.h>

#include "../gl/tcGLReadbackState.h"

namespace trussc {

// Copy before framework/App setup so loaders keep using ordinary file paths.
void internal::copyAndroidDataAssets() {
    fs::path idPath;
    try {
        auto* activity = (ANativeActivity*)sapp_android_get_native_activity();
        if (!activity || !activity->assetManager) return;
        if (!activity->internalDataPath || !activity->internalDataPath[0] ||
            !fs::path(activity->internalDataPath).is_absolute()) {
            logError("AndroidData") << "Invalid internal storage path; skipping packaged data";
            return;
        }
        using Asset = std::unique_ptr<AAsset, decltype(&AAsset_close)>;
        Asset manifest(AAssetManager_open(activity->assetManager, "trussc-data.manifest",
                                         AASSET_MODE_STREAMING), AAsset_close);
        if (!manifest) return; // APKs without packaged data retain the old behavior.

        const fs::path root = fs::path(activity->internalDataPath) / "data";
        idPath = root / ".trussc-data-id";
        const fs::path temporary = fs::path(activity->internalDataPath) / ".trussc-data-copy";
        auto error = [](const auto& file) {
            logError("AndroidData") << "Cannot copy packaged data: " << file;
        };
        // Bound (64 KiB): fixed memory use while streaming even large media files.
        char chunk[64 * 1024];
        std::string contents;
        int count;
        while ((count = AAsset_read(manifest.get(), chunk, sizeof(chunk))) > 0) {
            contents.append(chunk, static_cast<size_t>(count));
        }
        if (count < 0) {
            error("trussc-data.manifest");
            std::error_code ignored;
            fs::remove(idPath, ignored);
            return;
        }
        std::istringstream lines(contents);
        std::string buildId;
        if (!std::getline(lines, buildId) || buildId.empty()) {
            error("trussc-data.manifest");
            std::error_code ignored;
            fs::remove(idPath, ignored);
            return;
        }
        std::string previousId;
        std::ifstream previous(idPath);
        std::getline(previous, previousId);
        previous.close();
        if (previousId == buildId) {
            logNotice("AndroidData") << "Packaged data unchanged; skipping copy";
            return;
        }
        std::error_code ec;
        fs::remove(idPath, ec); // Never retain a success marker after a failed update.
        if (ec) { error(idPath); return; }
        fs::remove_all(root, ec);
        if (ec) { error(root); return; }
        fs::create_directories(root, ec);
        if (ec) { error(root); return; }

        bool copied = true;
        std::string line;
        while (std::getline(lines, line)) {
            const auto separator = line.find('\t');
            if (separator == std::string::npos || separator == 0) {
                error(line);
                copied = false;
                continue;
            }
            const std::string assetName = line.substr(0, separator);
            const std::string relative = line.substr(separator + 1);
            const fs::path entry(relative);
            if (relative.empty() || entry.is_absolute() ||
                std::find(entry.begin(), entry.end(), fs::path("..")) != entry.end()) {
                error(relative);
                copied = false;
                continue;
            }
            const fs::path destination = root / entry;
            fs::create_directories(destination.parent_path(), ec);
            if (ec) { error(relative); copied = false; continue; }
            Asset asset(AAssetManager_open(activity->assetManager, ("data/" + assetName).c_str(),
                                          AASSET_MODE_STREAMING), AAsset_close);
            if (!asset) { error(relative); copied = false; continue; }
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            while (output && (count = AAsset_read(asset.get(), chunk, sizeof(chunk))) > 0) {
                output.write(chunk, count);
            }
            output.close();
            if (!output || count < 0) { error(relative); copied = false; continue; }
            fs::rename(temporary, destination, ec);
            if (ec) { error(relative); copied = false; continue; }
        }
        fs::remove(temporary, ec);
        if (!copied) return;
        std::ofstream id(idPath, std::ios::trunc);
        id << buildId << '\n';
        id.close();
        if (!id) {
            error(idPath);
            fs::remove(idPath, ec);
            return;
        }
        logNotice("AndroidData") << "Packaged data copied to " << root;
    } catch (...) {
        try {
            std::error_code ignored;
            if (!idPath.empty()) fs::remove(idPath, ignored);
            logError("AndroidData") << "Cannot copy packaged data";
        } catch (...) {
        }
    }
}

static bool immersiveMode_ = false;

float getDisplayScaleFactor() {
    return sapp_dpi_scale();
}

// ---------------------------------------------------------------------------
// Immersive mode (Sticky Immersive via JNI)
// ---------------------------------------------------------------------------
void setImmersiveMode(bool enabled) {
    immersiveMode_ = enabled;
    auto* activity = (ANativeActivity*)sapp_android_get_native_activity();
    if (!activity) return;

    // Status bar: FLAG_FULLSCREEN (0x0400). ANativeActivity_setWindowFlags
    // is thread-safe (the framework posts it to the UI thread internally).
    if (enabled) {
        ANativeActivity_setWindowFlags(activity, 0x00000400, 0);
    } else {
        ANativeActivity_setWindowFlags(activity, 0, 0x00000400);
    }

    // Navigation bar: WindowInsetsController (API 30+). The older
    // View.setSystemUiVisibility() flags are deprecated as of API 30 and
    // were observed to be effectively no-ops on API 36 (Android 16) — the
    // bar stayed visible even with IMMERSIVE_STICKY set. We target API 30+
    // here; earlier devices keep the status-bar-only behavior above.
    //
    // BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE = 2: hidden bars temporarily
    // re-appear when the user swipes from the edge and auto-hide again
    // after a moment, so a kiosk operator can't accidentally trigger Back
    // by brushing the bottom of the screen.
    //
    // Type bitmask values (WindowInsets.Type):
    //   statusBars()     = 0x1
    //   navigationBars() = 0x2
    //   captionBar()     = 0x4   (kept in mask for cleanliness)
    JNIEnv* env;
    bool attached = false;
    if (activity->vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK) {
        activity->vm->AttachCurrentThread(&env, nullptr);
        attached = true;
    }

    jclass actCls = env->GetObjectClass(activity->clazz);
    jmethodID getWindow = env->GetMethodID(actCls, "getWindow",
        "()Landroid/view/Window;");
    jobject window = env->CallObjectMethod(activity->clazz, getWindow);
    if (window) {
        jclass winCls = env->GetObjectClass(window);

        // Window.setDecorFitsSystemWindows(false) is the API 30+ pre-req
        // for letting the app draw under the system bars at all.
        jmethodID setDecorFits = env->GetMethodID(winCls,
            "setDecorFitsSystemWindows", "(Z)V");
        if (setDecorFits) {
            env->CallVoidMethod(window, setDecorFits, enabled ? JNI_FALSE : JNI_TRUE);
            if (env->ExceptionCheck()) env->ExceptionClear();
        }

        jmethodID getController = env->GetMethodID(winCls,
            "getInsetsController", "()Landroid/view/WindowInsetsController;");
        if (getController) {
            jobject ctrl = env->CallObjectMethod(window, getController);
            if (ctrl) {
                jclass ctrlCls = env->GetObjectClass(ctrl);
                jmethodID setBehavior = env->GetMethodID(ctrlCls,
                    "setSystemBarsBehavior", "(I)V");
                if (setBehavior) {
                    env->CallVoidMethod(ctrl, setBehavior, 2);
                    if (env->ExceptionCheck()) env->ExceptionClear();
                }

                jmethodID hide = env->GetMethodID(ctrlCls, "hide", "(I)V");
                jmethodID show = env->GetMethodID(ctrlCls, "show", "(I)V");
                jint types = 0x1 | 0x2 | 0x4;
                if (enabled && hide) {
                    env->CallVoidMethod(ctrl, hide, types);
                } else if (!enabled && show) {
                    env->CallVoidMethod(ctrl, show, types);
                }
                if (env->ExceptionCheck()) env->ExceptionClear();

                env->DeleteLocalRef(ctrlCls);
                env->DeleteLocalRef(ctrl);
            }
        }
        env->DeleteLocalRef(winCls);
        env->DeleteLocalRef(window);
    }
    env->DeleteLocalRef(actCls);

    if (attached) activity->vm->DetachCurrentThread();
}

bool getImmersiveMode() {
    return immersiveMode_;
}

// ---------------------------------------------------------------------------
// Keep screen on (FLAG_KEEP_SCREEN_ON = 0x80)
// ---------------------------------------------------------------------------
static bool keepScreenOn_ = false;

void setKeepScreenOn(bool enabled) {
    keepScreenOn_ = enabled;
    auto* activity = (ANativeActivity*)sapp_android_get_native_activity();
    if (!activity) return;

    if (enabled) {
        ANativeActivity_setWindowFlags(activity, 0x00000080 /*FLAG_KEEP_SCREEN_ON*/, 0);
    } else {
        ANativeActivity_setWindowFlags(activity, 0, 0x00000080);
    }
}

bool getKeepScreenOn() {
    return keepScreenOn_;
}

// ---------------------------------------------------------------------------
// Orientation: maps Orientation flags to ActivityInfo.SCREEN_ORIENTATION_* and
// calls Activity.setRequestedOrientation via JNI.
// ---------------------------------------------------------------------------
void setOrientation(Orientation mask) {
    auto* activity = (ANativeActivity*)sapp_android_get_native_activity();
    if (!activity) return;

    uint32_t m = (uint32_t)mask;
    bool portrait        = m & (uint32_t)Orientation::Portrait;
    bool portraitFlipped = m & (uint32_t)Orientation::PortraitUpsideDown;
    bool landscapeLeft   = m & (uint32_t)Orientation::LandscapeLeft;
    bool landscapeRight  = m & (uint32_t)Orientation::LandscapeRight;

    int orientation;
    if (portrait && portraitFlipped && landscapeLeft && landscapeRight) {
        orientation = 10; // SCREEN_ORIENTATION_FULL_SENSOR
    } else if (portrait && landscapeLeft && landscapeRight) {
        orientation = 13; // SCREEN_ORIENTATION_USER (no upside-down)
    } else if (portrait && portraitFlipped) {
        orientation = 7;  // SCREEN_ORIENTATION_SENSOR_PORTRAIT
    } else if (landscapeLeft && landscapeRight) {
        orientation = 6;  // SCREEN_ORIENTATION_SENSOR_LANDSCAPE
    } else if (portrait) {
        orientation = 1;  // SCREEN_ORIENTATION_PORTRAIT
    } else if (portraitFlipped) {
        orientation = 9;  // SCREEN_ORIENTATION_REVERSE_PORTRAIT
    } else if (landscapeLeft) {
        orientation = 0;  // SCREEN_ORIENTATION_LANDSCAPE
    } else if (landscapeRight) {
        orientation = 8;  // SCREEN_ORIENTATION_REVERSE_LANDSCAPE
    } else {
        orientation = -1; // SCREEN_ORIENTATION_UNSPECIFIED
    }

    JNIEnv* env;
    bool attached = false;
    if (activity->vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK) {
        activity->vm->AttachCurrentThread(&env, nullptr);
        attached = true;
    }

    jclass actCls = env->GetObjectClass(activity->clazz);
    jmethodID setReq = env->GetMethodID(actCls, "setRequestedOrientation", "(I)V");
    if (setReq) {
        env->CallVoidMethod(activity->clazz, setReq, orientation);
    }
    env->DeleteLocalRef(actCls);

    if (attached) activity->vm->DetachCurrentThread();
}

IVec2 internal::singleWindowPosition() {
    logWarning("Platform") << "getWindowPosition() is not supported on Android";
    return IVec2(-1, -1);
}

void internal::setSingleWindowPosition(int x, int y) {
    logWarning("Platform") << "setWindowPosition() is not supported on Android";
    (void)x; (void)y;
}

void setWindowDecorated(bool decorated) {
    // No window decorations to toggle on Android.
    (void)decorated;
}

void internal::setSingleWindowSizeLogical(int width, int height) {
    // Android apps are fullscreen — window size is determined by the device
    (void)width;
    (void)height;
    logNotice("Platform") << "setWindowSize() is not supported on Android; the window fills the screen";
}

fs::path getExecutablePath() {
    // Android doesn't have a traditional executable path.
    // Return empty — use getExecutableDir() for asset access.
    return {};
}

fs::path getExecutableDir() {
    // Packaged assets are copied to data/ inside internal storage at startup.
    auto* activity = (ANativeActivity*)sapp_android_get_native_activity();
    if (activity && activity->internalDataPath) {
        return fs::path(activity->internalDataPath);
    }
    return fs::path("/data/local/tmp");
}

// User data / temp folders. internalDataPath is the app's internal files
// folder (Context.getFilesDir()); the cache folder (Context.getCacheDir())
// is its sibling "cache" in the same app data folder.
fs::path internal::platformUserDataRoot() {
    auto* activity = (ANativeActivity*)sapp_android_get_native_activity();
    if (activity && activity->internalDataPath) {
        return fs::path(activity->internalDataPath);
    }
    return fs::path("/data/local/tmp/files");
}

fs::path internal::platformTempRoot() {
    fs::path files = platformUserDataRoot().lexically_normal();
    if (files.filename().empty()) files = files.parent_path();   // trailing '/'
    return files.parent_path() / "cache";
}

fs::path internal::platformAppBundlePath() {
    return {};
}

// ---------------------------------------------------------------------------
// Screenshot Functions (GLES3)
// ---------------------------------------------------------------------------

std::pair<size_t, size_t> internal::captureWindowSize(const internal::WindowContext& ctx) {
    const auto dimensions = windowDimensions(ctx);
    return {size_t(std::max(0, dimensions.fbWidth)), size_t(std::max(0, dimensions.fbHeight))};
}

bool captureWindow(Pixels& outPixels) {
    if (!sg_isvalid()) return false;
    if (internal::hasPublicFboActivation()) return false;
    internal::CapturePrefixScope capturePhase;
    const auto source = internal::windowCaptureSource();
    const int width = source.width, height = source.height;

    size_t rowBytes = 0, totalBytes = 0;
    if (!internal::captureLayout(width, height, 4, rowBytes, totalBytes)) {
        logError("Screenshot") << "Invalid window dimensions";
        return false;
    }

    const auto layout = internal::recorderPackedLayout(width, height, internal::RecorderPixelFormat::RGBA8);
    // Bound (abi): packed capture bytes must fit size_t. Overflow drops the recorder frame and is counted.
    if (!layout.byteSize) return false;
    mcp::internal::reconcileWindowCapture(size_t(width), size_t(height));
    internal::GLReadbackState nativeState;
    nativeState.bindSource(source.swapchain.gl.framebuffer);
    // Capture overwrites every byte; preserve a matching RGBA8 buffer.
    if (!outPixels.isAllocated() || outPixels.getWidth() != width ||
        outPixels.getHeight() != height || outPixels.getChannels() != 4 ||
        outPixels.getFormat() != PixelFormat::U8) {
        outPixels.allocate(width, height, 4);
    }
    // Bound (abi): the pixel allocation must hold every captured row. Overflow drops the recorder frame and is counted.
    if (!outPixels.getData() || outPixels.getTotalBytes() < layout.byteSize) return false;

    // GLReadbackState selects the source and normalizes/restores pack state.
    // Match Fbo readback: only this read's error determines success.
    while (glGetError() != GL_NO_ERROR) {}
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, outPixels.getData());
    const GLenum error = glGetError();
    if (error != GL_NO_ERROR) {
        logError("Screenshot") << "glReadPixels failed (GL error 0x" << std::hex << error << ")";
        return false;
    }

    // OpenGL reads from bottom-left, flip vertically
    unsigned char* data = outPixels.getData();
    std::vector<unsigned char> rowBuffer(layout.rowBytes);
    for (int y = 0; y < height / 2; y++) {
        size_t topRow = (size_t)y * layout.rowBytes;
        size_t bottomRow = (size_t)(height - 1 - y) * layout.rowBytes;
        memcpy(rowBuffer.data(), &data[topRow], layout.rowBytes);
        memcpy(&data[topRow], &data[bottomRow], layout.rowBytes);
        memcpy(&data[bottomRow], rowBuffer.data(), layout.rowBytes);
    }

    internal::normalizeWindowCaptureAlpha(outPixels.getData(),
        outPixels.getTotalBytes() / 4, false);
    return true;
}

bool internal::captureWindowToFile(const std::filesystem::path& requestedPath) {
    const auto path = internal::resolveScreenshotPath(requestedPath);
    Pixels pixels;
    if (!captureWindow(pixels)) return false;
    return internal::saveScreenshotPixels(pixels, path);
}

bool internal::saveScreenshotPixels(const Pixels& pixels, const std::filesystem::path& requestedPath) {
    return writeScreenshotPixels(pixels, requestedPath).ok();
}

SaveResult internal::writeScreenshotPixels(const Pixels& pixels, const std::filesystem::path& requestedPath) {
    const auto path = internal::resolveScreenshotPath(requestedPath);
    return internal::atomicWrite(path, [&](std::FILE* file) {
        return internal::writePixelsEncoded(file, pixels, toLower(getFileExtension(path)), path);
    }, "Screenshot", true);
}

// ---------------------------------------------------------------------------
// Sensor manager (NDK ASensorManager)
// ---------------------------------------------------------------------------
#include <android/sensor.h>
#include <math.h>

namespace {

struct SensorState {
    ASensorManager* manager = nullptr;
    ASensorEventQueue* queue = nullptr;
    ALooper* looper = nullptr;

    // Latest values
    float accel[3] = {0, 0, 0};
    float gyro[3] = {0, 0, 0};
    float mag[3] = {0, 0, 0};
    float rotVec[4] = {1, 0, 0, 0};  // w, x, y, z
    float proximity = -1.0f;
    bool initialized = false;

    void init() {
        if (initialized) return;
        manager = ASensorManager_getInstanceForPackage(nullptr);
        if (!manager) return;

        looper = ALooper_forThread();
        if (!looper) looper = ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);

        queue = ASensorManager_createEventQueue(manager, looper, 0, nullptr, nullptr);
        if (!queue) return;

        // Enable sensors
        auto enable = [&](int type, int intervalUs) {
            const ASensor* s = ASensorManager_getDefaultSensor(manager, type);
            if (s) {
                ASensorEventQueue_enableSensor(queue, s);
                ASensorEventQueue_setEventRate(queue, s, intervalUs);
            }
        };

        enable(ASENSOR_TYPE_ACCELEROMETER, 16666);       // ~60Hz
        enable(ASENSOR_TYPE_GYROSCOPE, 16666);
        enable(ASENSOR_TYPE_MAGNETIC_FIELD, 50000);       // ~20Hz
        enable(ASENSOR_TYPE_ROTATION_VECTOR, 16666);
        enable(ASENSOR_TYPE_PROXIMITY, 100000);           // ~10Hz

        initialized = true;
    }

    void poll() {
        if (!queue) return;
        ASensorEvent event;
        while (ASensorEventQueue_getEvents(queue, &event, 1) > 0) {
            switch (event.type) {
                case ASENSOR_TYPE_ACCELEROMETER:
                    accel[0] = event.acceleration.x;
                    accel[1] = event.acceleration.y;
                    accel[2] = event.acceleration.z;
                    break;
                case ASENSOR_TYPE_GYROSCOPE:
                    gyro[0] = event.gyro.x;
                    gyro[1] = event.gyro.y;
                    gyro[2] = event.gyro.z;
                    break;
                case ASENSOR_TYPE_MAGNETIC_FIELD:
                    mag[0] = event.magnetic.x;
                    mag[1] = event.magnetic.y;
                    mag[2] = event.magnetic.z;
                    break;
                case ASENSOR_TYPE_ROTATION_VECTOR:
                    // rotation_vector: x, y, z, cos(theta/2)
                    rotVec[1] = event.data[0];  // x
                    rotVec[2] = event.data[1];  // y
                    rotVec[3] = event.data[2];  // z
                    // w = cos(theta/2), derived from xyz if not provided
                    if (event.data[3] != 0) {
                        rotVec[0] = event.data[3];
                    } else {
                        float d = 1.0f - event.data[0]*event.data[0]
                                       - event.data[1]*event.data[1]
                                       - event.data[2]*event.data[2];
                        rotVec[0] = (d > 0) ? sqrtf(d) : 0.0f;
                    }
                    break;
                case ASENSOR_TYPE_PROXIMITY:
                    proximity = event.distance;
                    break;
            }
        }
    }
};

SensorState& sensors() {
    static SensorState instance;
    if (!instance.initialized) instance.init();
    instance.poll();
    return instance;
}

} // anonymous namespace

// ---------------------------------------------------------------------------
// NDK sensor getters
// ---------------------------------------------------------------------------
Vec3 getAccelerometer() {
    auto& s = sensors();
    return Vec3(s.accel[0], s.accel[1], s.accel[2]);
}

Vec3 getGyroscope() {
    auto& s = sensors();
    return Vec3(s.gyro[0], s.gyro[1], s.gyro[2]);
}

Quaternion getDeviceOrientation() {
    auto& s = sensors();
    return Quaternion(s.rotVec[0], s.rotVec[1], s.rotVec[2], s.rotVec[3]);
}

float getCompassHeading() {
    auto& s = sensors();
    float ax = s.accel[0], ay = s.accel[1], az = s.accel[2];
    float ex = s.mag[0],   ey = s.mag[1],   ez = s.mag[2];

    // Normalize gravity
    float aN = sqrtf(ax*ax + ay*ay + az*az);
    if (aN < 0.001f) return 0.0f;
    ax /= aN; ay /= aN; az /= aN;

    // H = geomagnetic × gravity (= East direction)
    float Hx = ey*az - ez*ay;
    float Hy = ez*ax - ex*az;
    float Hz = ex*ay - ey*ax;
    float hN = sqrtf(Hx*Hx + Hy*Hy + Hz*Hz);
    if (hN < 0.001f) return 0.0f;
    Hx /= hN; Hy /= hN; Hz /= hN;

    // M = gravity × H (= North direction)
    float Mx = ay*Hz - az*Hy;
    float My = az*Hx - ax*Hz;

    // Azimuth: 0=North, positive=East (clockwise), in radians
    float heading = atan2f(Hy, My);
    if (heading < 0) heading += TAU;
    return heading;
}

bool isProximityClose() {
    auto& s = sensors();
    // Proximity sensor: 0 = close, max_range = far
    return s.proximity >= 0 && s.proximity < 1.0f;
}

// ---------------------------------------------------------------------------
// JNI helpers
// ---------------------------------------------------------------------------
namespace {

// Get a JNI env attached to current thread. Call detach() when done.
struct JniScope {
    JNIEnv* env = nullptr;
    JavaVM* vm = nullptr;
    bool attached = false;

    JniScope() {
        auto* activity = (ANativeActivity*)sapp_android_get_native_activity();
        if (!activity) return;
        vm = activity->vm;
        jint res = vm->GetEnv((void**)&env, JNI_VERSION_1_6);
        if (res == JNI_EDETACHED) {
            vm->AttachCurrentThread(&env, nullptr);
            attached = true;
        }
    }
    ~JniScope() {
        if (attached && vm) vm->DetachCurrentThread();
    }
    operator bool() const { return env != nullptr; }

    // Get the Activity object
    jobject activity() const {
        return ((ANativeActivity*)sapp_android_get_native_activity())->clazz;
    }

    // Get a system service by name
    jobject getSystemService(const char* name) {
        jclass ctxClass = env->FindClass("android/content/Context");
        jmethodID getService = env->GetMethodID(ctxClass, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;");
        jstring serviceName = env->NewStringUTF(name);
        jobject service = env->CallObjectMethod(activity(), getService, serviceName);
        env->DeleteLocalRef(serviceName);
        env->DeleteLocalRef(ctxClass);
        return service;
    }
};

} // anonymous namespace

namespace internal {
// Mobile samples Configuration.uiMode on demand and has no change event.
Appearance startNativeAppearanceWatcher(AppearanceToken) {
    JniScope jni;
    if (!jni) return Appearance::Light;
    auto* env = jni.env;
    if (env->PushLocalFrame(16) < 0) {
        env->ExceptionClear();
        return Appearance::Light;
    }
    const auto appearance = [&]() -> Appearance {
        auto activityClass = env->GetObjectClass(jni.activity());
        if (!activityClass) return Appearance::Light;
        auto getResources = env->GetMethodID(activityClass, "getResources", "()Landroid/content/res/Resources;");
        if (!getResources) return Appearance::Light;
        auto resources = env->CallObjectMethod(jni.activity(), getResources);
        if (env->ExceptionCheck() || !resources) return Appearance::Light;
        auto resourcesClass = env->GetObjectClass(resources);
        if (!resourcesClass) return Appearance::Light;
        auto getConfiguration = env->GetMethodID(resourcesClass, "getConfiguration", "()Landroid/content/res/Configuration;");
        if (!getConfiguration) return Appearance::Light;
        auto configuration = env->CallObjectMethod(resources, getConfiguration);
        if (env->ExceptionCheck() || !configuration) return Appearance::Light;
        auto configurationClass = env->GetObjectClass(configuration);
        if (!configurationClass) return Appearance::Light;
        auto uiMode = env->GetFieldID(configurationClass, "uiMode", "I");
        if (!uiMode) return Appearance::Light;
        const jint mode = env->GetIntField(configuration, uiMode);
        constexpr jint UI_MODE_NIGHT_MASK = 0x30;
        constexpr jint UI_MODE_NIGHT_YES = 0x20;
        return (mode & UI_MODE_NIGHT_MASK) == UI_MODE_NIGHT_YES ? Appearance::Dark : Appearance::Light;
    }();
    const bool failed = env->ExceptionCheck();
    if (failed) env->ExceptionClear();
    env->PopLocalFrame(nullptr);
    return failed ? Appearance::Light : appearance;
}
void stopNativeAppearanceWatcher() noexcept {}
void applyNativeWindowAppearance(Window&) {}
} // namespace internal

// Start from setup()/a visible callback: Android 12+ rejects background starts.
void setAndroidForegroundService(bool enabled) {
    JniScope jni;
    if (!jni) {
        logWarning("Android") << "Foreground service requires a running Activity";
        return;
    }
    auto* env = jni.env;
    // Use an explicit class-name Intent: FindClass on this native app thread
    // cannot resolve app classes through Android's bootstrap class loader.
    if (env->PushLocalFrame(12) < 0) {
        env->ExceptionClear();
        logWarning("Android") << "Unable to allocate foreground service JNI references";
        return;
    }
    auto activity = jni.activity();
    auto contextClass = env->GetObjectClass(activity);
    auto intentClass = env->FindClass("android/content/Intent");
    auto constructor = env->GetMethodID(intentClass, "<init>", "()V");
    auto intent = env->NewObject(intentClass, constructor);
    auto setClassName = env->GetMethodID(intentClass, "setClassName",
        "(Landroid/content/Context;Ljava/lang/String;)Landroid/content/Intent;");
    auto serviceName = env->NewStringUTF("org.trussc.core.ForegroundService");
    env->CallObjectMethod(intent, setClassName, activity, serviceName);
    auto method = env->GetMethodID(contextClass, enabled ? "startForegroundService" : "stopService",
        enabled ? "(Landroid/content/Intent;)Landroid/content/ComponentName;" : "(Landroid/content/Intent;)Z");
    if (!env->ExceptionCheck()) {
        if (enabled) env->CallObjectMethod(activity, method, intent);
        else env->CallBooleanMethod(activity, method, intent);
    }
    if (!env->ExceptionCheck() && enabled && !isWindowOccluded()) {
        // Load app Java through the Activity, rather than the bootstrap loader.
        auto getLoader = env->GetMethodID(contextClass, "getClassLoader", "()Ljava/lang/ClassLoader;");
        auto loader = env->CallObjectMethod(activity, getLoader);
        auto loaderClass = env->FindClass("java/lang/ClassLoader");
        auto loadClass = env->GetMethodID(loaderClass, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;");
        auto helperName = env->NewStringUTF("org.trussc.core.NotificationPermission");
        auto helper = (jclass)env->CallObjectMethod(loader, loadClass, helperName);
        if (!env->ExceptionCheck()) {
            auto request = env->GetStaticMethodID(helper, "request", "(Landroid/app/Activity;)V");
            if (!env->ExceptionCheck()) env->CallStaticVoidMethod(helper, request, activity);
        }
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        logWarning("Android") << "Foreground service or notification permission request failed; start while visible and check the manifest";
    }
    env->PopLocalFrame(nullptr);
}

// ---------------------------------------------------------------------------
// Battery (via BatteryManager system service)
// ---------------------------------------------------------------------------
float getBatteryLevel() {
    JniScope jni;
    if (!jni) return -1.0f;

    jobject bm = jni.getSystemService("batterymanager");
    if (!bm) return -1.0f;

    jclass bmClass = jni.env->GetObjectClass(bm);
    // BatteryManager.getIntProperty(BATTERY_PROPERTY_CAPACITY) returns 0-100
    jmethodID getIntProp = jni.env->GetMethodID(bmClass, "getIntProperty", "(I)I");
    // BATTERY_PROPERTY_CAPACITY = 4
    jint capacity = jni.env->CallIntMethod(bm, getIntProp, 4);

    jni.env->DeleteLocalRef(bmClass);
    jni.env->DeleteLocalRef(bm);

    return (float)capacity / 100.0f;
}

bool isBatteryCharging() {
    // BatteryManager.isCharging() is unreliable: it can return false while
    // plugged in (USB-data mode, full battery, etc). The robust pattern is
    // to read the sticky ACTION_BATTERY_CHANGED intent and look at
    // EXTRA_PLUGGED — non-zero means a charger is attached.
    JniScope jni;
    if (!jni) return false;

    jclass intentFilterCls = jni.env->FindClass("android/content/IntentFilter");
    jmethodID ifCtor = jni.env->GetMethodID(intentFilterCls, "<init>",
        "(Ljava/lang/String;)V");
    jstring batteryChangedAction = jni.env->NewStringUTF(
        "android.intent.action.BATTERY_CHANGED");
    jobject filter = jni.env->NewObject(intentFilterCls, ifCtor,
        batteryChangedAction);

    jclass ctxCls = jni.env->FindClass("android/content/Context");
    jmethodID registerReceiver = jni.env->GetMethodID(ctxCls, "registerReceiver",
        "(Landroid/content/BroadcastReceiver;Landroid/content/IntentFilter;)"
        "Landroid/content/Intent;");
    jobject intent = jni.env->CallObjectMethod(jni.activity(),
        registerReceiver, nullptr, filter);

    bool charging = false;
    if (intent) {
        jclass intentCls = jni.env->GetObjectClass(intent);
        jmethodID getIntExtra = jni.env->GetMethodID(intentCls, "getIntExtra",
            "(Ljava/lang/String;I)I");
        jstring pluggedKey = jni.env->NewStringUTF("plugged");
        jint plugged = jni.env->CallIntMethod(intent, getIntExtra, pluggedKey, 0);
        charging = (plugged != 0);
        jni.env->DeleteLocalRef(pluggedKey);
        jni.env->DeleteLocalRef(intentCls);
        jni.env->DeleteLocalRef(intent);
    }

    jni.env->DeleteLocalRef(ctxCls);
    jni.env->DeleteLocalRef(filter);
    jni.env->DeleteLocalRef(batteryChangedAction);
    jni.env->DeleteLocalRef(intentFilterCls);

    return charging;
}

// ---------------------------------------------------------------------------
// App menu (macOS only) — stub
// ---------------------------------------------------------------------------
namespace internal {
void installAppMenu() {}
} // namespace internal

// ---------------------------------------------------------------------------
// Volume (via AudioManager)
// ---------------------------------------------------------------------------
float getSystemVolume() {
    JniScope jni;
    if (!jni) return -1.0f;

    jobject am = jni.getSystemService("audio");
    if (!am) return -1.0f;

    jclass amClass = jni.env->GetObjectClass(am);
    jmethodID getVol = jni.env->GetMethodID(amClass, "getStreamVolume", "(I)I");
    jmethodID getMax = jni.env->GetMethodID(amClass, "getStreamMaxVolume", "(I)I");
    // AudioManager.STREAM_MUSIC = 3
    jint vol = jni.env->CallIntMethod(am, getVol, 3);
    jint max = jni.env->CallIntMethod(am, getMax, 3);

    jni.env->DeleteLocalRef(amClass);
    jni.env->DeleteLocalRef(am);

    return (max > 0) ? (float)vol / (float)max : 0.0f;
}

void setSystemVolume(float volume) {
    JniScope jni;
    if (!jni) return;

    jobject am = jni.getSystemService("audio");
    if (!am) return;

    jclass amClass = jni.env->GetObjectClass(am);
    jmethodID getMax = jni.env->GetMethodID(amClass, "getStreamMaxVolume", "(I)I");
    jmethodID setVol = jni.env->GetMethodID(amClass, "setStreamVolume", "(III)V");
    // STREAM_MUSIC=3, FLAG_SHOW_UI=1
    jint max = jni.env->CallIntMethod(am, getMax, 3);
    jint target = (jint)(volume * max);
    if (target < 0) target = 0;
    if (target > max) target = max;
    jni.env->CallVoidMethod(am, setVol, 3, target, 0);

    jni.env->DeleteLocalRef(amClass);
    jni.env->DeleteLocalRef(am);
}

// ---------------------------------------------------------------------------
// Brightness (via Settings.System)
// ---------------------------------------------------------------------------
float getSystemBrightness() {
    JniScope jni;
    if (!jni) return -1.0f;

    // Get content resolver
    jclass ctxClass = jni.env->FindClass("android/content/Context");
    jmethodID getResolver = jni.env->GetMethodID(ctxClass, "getContentResolver",
        "()Landroid/content/ContentResolver;");
    jobject resolver = jni.env->CallObjectMethod(jni.activity(), getResolver);

    jclass settingsClass = jni.env->FindClass("android/provider/Settings$System");

    // Try float API first (Android 10+, returns 0.0-1.0)
    jmethodID getFloat = jni.env->GetStaticMethodID(settingsClass, "getFloat",
        "(Landroid/content/ContentResolver;Ljava/lang/String;F)F");
    jstring floatKey = jni.env->NewStringUTF("screen_brightness_float");
    jfloat brightness = jni.env->CallStaticFloatMethod(settingsClass, getFloat, resolver, floatKey, -1.0f);
    jni.env->DeleteLocalRef(floatKey);

    if (brightness < 0) {
        // Fallback: legacy integer API (0-255)
        jmethodID getInt = jni.env->GetStaticMethodID(settingsClass, "getInt",
            "(Landroid/content/ContentResolver;Ljava/lang/String;I)I");
        jstring intKey = jni.env->NewStringUTF("screen_brightness");
        jint intBrightness = jni.env->CallStaticIntMethod(settingsClass, getInt, resolver, intKey, -1);
        jni.env->DeleteLocalRef(intKey);
        brightness = (intBrightness >= 0) ? (float)intBrightness / 255.0f : -1.0f;
    }

    jni.env->DeleteLocalRef(resolver);
    jni.env->DeleteLocalRef(ctxClass);
    jni.env->DeleteLocalRef(settingsClass);

    return brightness;
}

void setSystemBrightness(float brightness) {
    // Requires WRITE_SETTINGS permission — just adjust window brightness instead
    (void)brightness;
    // TODO: use WindowManager.LayoutParams.screenBrightness via JNI on UI thread
}

// ---------------------------------------------------------------------------
// Location (requires runtime permission — stub)
// ---------------------------------------------------------------------------
Location getLocation() { return Location(); }

// ---------------------------------------------------------------------------
// Thermal (NDK API 30+)
// ---------------------------------------------------------------------------
#if __ANDROID_API__ >= 30
#include <android/thermal.h>
ThermalState getThermalState() {
    AThermalManager* mgr = AThermal_acquireManager();
    if (!mgr) return ThermalState::Nominal;
    AThermalStatus status = AThermal_getCurrentThermalStatus(mgr);
    AThermal_releaseManager(mgr);
    switch (status) {
        case ATHERMAL_STATUS_LIGHT:
        case ATHERMAL_STATUS_MODERATE: return ThermalState::Fair;
        case ATHERMAL_STATUS_SEVERE:   return ThermalState::Serious;
        case ATHERMAL_STATUS_CRITICAL:
        case ATHERMAL_STATUS_EMERGENCY:
        case ATHERMAL_STATUS_SHUTDOWN: return ThermalState::Critical;
        default: return ThermalState::Nominal;
    }
}
#else
ThermalState getThermalState() { return ThermalState::Nominal; }
#endif
float getThermalTemperature() { return -1.0f; }  // No NDK API for temperature value

void bringWindowToFront() {
    // no-op: Android apps are always foreground when running
}

} // namespace trussc

#endif // __ANDROID__
