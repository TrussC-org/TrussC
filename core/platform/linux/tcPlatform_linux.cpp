// =============================================================================
// Linux Platform-specific Functions
// =============================================================================

#include "TrussC.h"
#include "../tcWindowCaptureAlpha.h"
#include "tc/app/internal/tcCommandLine.h"

#if defined(__linux__)

#include <unistd.h>
#include <pwd.h>
#include <cstdlib>
#include <linux/limits.h>
#include <X11/Xlib.h>
#include <X11/extensions/Xrandr.h>
#include "tcWindowGeometryX11.h"
#include "tc/app/backend/tc_app.h"

#if defined(SOKOL_GLCORE) || defined(SOKOL_GLES3)
// OpenGL for screen capture. GL_GLEXT_PROTOTYPES makes glext.h declare the
// GL 3.0 function prototypes (glBindFramebuffer); without it only the enum
// tokens are visible. Mesa's libGL exports the symbols, so linking is fine.
#define GL_GLEXT_PROTOTYPES
#include <GL/gl.h>
#include <GL/glext.h>   // glBindFramebuffer / GL_READ_FRAMEBUFFER (per-window capture)

#include "../gl/tcGLReadbackState.h"
#endif

#if defined(SOKOL_VULKAN)
#include "../vulkan/tcReadback.h"
#endif

namespace trussc {

std::vector<std::string> getCommandLineArgs() {
    std::ifstream input("/proc/self/cmdline", std::ios::binary);
    return internal::parseProcCommandLine(input);
}

void bringWindowToFront() {
    if (auto* target = internal::resolveWindow(true)) target->bringToFront();
}

float getDisplayScaleFactor() {
    // TODO: Implement proper DPI detection using X11/XRandR
    // For now, return 1.0 (no scaling)
    Display* display = XOpenDisplay(nullptr);
    if (!display) {
        return 1.0f;
    }

    // Get screen DPI from X resources (if set)
    // This is a common way to detect DPI on Linux
    char* resourceString = XResourceManagerString(display);
    float dpi = 96.0f; // default

    if (resourceString) {
        // Look for Xft.dpi setting
        char* dpiStr = strstr(resourceString, "Xft.dpi:");
        if (dpiStr) {
            dpiStr += 8; // skip "Xft.dpi:"
            while (*dpiStr == ' ' || *dpiStr == '\t') dpiStr++;
            dpi = atof(dpiStr);
        }
    }

    XCloseDisplay(display);

    // Scale factor relative to standard 96 DPI
    return dpi / 96.0f;
}

// Immersive mode (no-op on desktop)
void setImmersiveMode(bool enabled) { (void)enabled; }
bool getImmersiveMode() { return false; }

// Orientation (no-op on desktop)
void setOrientation(Orientation mask) { (void)mask; }

IVec2 internal::windowPositionNative(const void* handle) {
    auto* dpy = (Display*)sapp_x11_get_display();
    if (!dpy || !handle) {
        logWarning("Platform") << "getWindowPos() requires X11 (unsupported on headless KMS)";
        return {-1, -1};
    }
    return x11FramePosition(dpy, (::Window)(uintptr_t)handle);
}
namespace {
internal::X11GeometryState& mainGeometryState() {
    auto& binding = internal::WindowRequestAccess::binding(*internal::resolveWindow());
    if (!binding.geometryInitialized) {
        const auto desc = sapp_query_desc();
        const float dpi = internal::windowApiContext().dpiScale;
        binding.geometry.requestedWidth = _sapp_tc_window_points(desc.width, desc._tc_pixel_width, dpi);
        binding.geometry.requestedHeight = _sapp_tc_window_points(desc.height, desc._tc_pixel_height, dpi);
        binding.geometry.pixelSize = desc._tc_pixel_width > 0 || desc._tc_pixel_height > 0;
        binding.geometryInitialized = true;
    }
    return binding.geometry;
}
}
IVec2 internal::singleWindowPosition() {
    const auto& geometry = WindowRequestAccess::binding(*resolveWindow()).geometry;
    if (geometry.hiddenPosition) return {geometry.hiddenX, geometry.hiddenY};
    return windowPositionNative(sapp_x11_get_window());
}
void internal::setSingleWindowPosition(int x, int y) {
    x11Geometry((Display*)sapp_x11_get_display(), (::Window)(uintptr_t)sapp_x11_get_window(),
        mainGeometryState(), true, x, y, 0, 0, internal::windowApiContext().dpiScale, sapp_is_fullscreen());
}

void setWindowDecorated(bool decorated) {
    auto* target = internal::resolveWindow(true);
    if (!target) return;
    sapp_tc_window_set_decorated(internal::WindowRequestAccess::binding(*target).handle, decorated);
}

void internal::setSingleWindowSizeFractionalX11(double width, double height) {
    x11Geometry((Display*)sapp_x11_get_display(), (::Window)(uintptr_t)sapp_x11_get_window(),
        mainGeometryState(), false, 0, 0, width, height, internal::windowApiContext().dpiScale, sapp_is_fullscreen(), true);
}

void internal::setSingleWindowSizeLogical(int width, int height) {
    internal::x11Geometry((Display*)sapp_x11_get_display(), (::Window)(uintptr_t)sapp_x11_get_window(),
        mainGeometryState(), false, 0, 0, width, height, internal::windowApiContext().dpiScale, sapp_is_fullscreen());
}

fs::path getExecutablePath() {
    // Bound (platform): the OS executable path uses PATH_MAX storage. Overflow returns the truncated path from readlink.
    char path[PATH_MAX];
    ssize_t len = readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (len != -1) {
        path[len] = '\0';
        return fs::path(path);
    }
    return {};
}

fs::path getExecutableDir() {
    fs::path exePath = getExecutablePath();
    if (!exePath.empty()) return exePath.parent_path();
    return fs::path(".");
}

// ---------------------------------------------------------------------------
// User data / temp folders (getUserDataPath / getTempPath)
// ---------------------------------------------------------------------------
namespace {
// The executable name names the app's folder.
fs::path appFolderName() {
    fs::path name = getExecutablePath().filename();
    return name.empty() ? fs::path("TrussC") : name;
}

// An environment variable as a path, when set to an absolute path (the XDG
// spec ignores relative values).
fs::path absoluteEnvPath(const char* name) {
    const char* value = std::getenv(name);
    if (!value || !*value) return {};
    fs::path p(value);
    return p.is_absolute() ? p : fs::path();
}
} // namespace

fs::path internal::platformUserDataRoot() {
    fs::path base = absoluteEnvPath("XDG_DATA_HOME");
    if (base.empty()) {
        fs::path home = absoluteEnvPath("HOME");
        if (home.empty()) {
            if (const passwd* pw = getpwuid(getuid())) {
                if (pw->pw_dir) home = pw->pw_dir;
            }
        }
        if (home.empty()) return platformTempRoot();   // no home folder at all
        base = home / ".local" / "share";
    }
    return base / appFolderName();
}

fs::path internal::platformTempRoot() {
    fs::path base = absoluteEnvPath("TMPDIR");
    if (base.empty()) base = "/tmp";
    return base / appFolderName();
}

fs::path internal::platformAppBundlePath() {
    return {};
}

// ---------------------------------------------------------------------------
// Screenshot Functions (OpenGL)
// ---------------------------------------------------------------------------

std::pair<size_t, size_t> internal::captureWindowSize(const internal::WindowContext& ctx) {
    const auto dimensions = windowDimensions(ctx);
    return {size_t(std::max(0, dimensions.fbWidth)), size_t(std::max(0, dimensions.fbHeight))};
}

#if defined(SOKOL_GLCORE) || defined(SOKOL_GLES3)
namespace internal {
namespace {
class GLWindowCapture final : public WindowCaptureBackend {
    struct CropTarget {
        GLuint fbo = 0, color = 0, pbo = 0;
        int width = 0, height = 0;
        std::shared_ptr<WindowCaptureBuffer> image;
    };
    std::vector<CropTarget> crops_;
    GLuint target_ = 0, color_ = 0, pbo_ = 0;
    GLuint resolve_ = 0, resolveColor_ = 0;
    GLsync fence_ = nullptr;
    int width_ = 0, height_ = 0, sourceWidth_ = 0, sourceHeight_ = 0;
    std::shared_ptr<WindowCaptureBuffer> image_;
    std::shared_ptr<void> lease_;
    void releaseCrops() {
        for (auto& crop : crops_) {
            glDeleteBuffers(1, &crop.pbo);
            glDeleteFramebuffers(1, &crop.fbo);
            glDeleteRenderbuffers(1, &crop.color);
        }
        crops_.clear();
    }
    void release() {
        releaseCrops();
        if (fence_) glDeleteSync(fence_);
        fence_ = nullptr;
        glDeleteBuffers(1, &pbo_);
        glDeleteFramebuffers(1, &target_);
        glDeleteTextures(1, &color_);
        glDeleteFramebuffers(1, &resolve_);
        glDeleteRenderbuffers(1, &resolveColor_);
        pbo_ = target_ = color_ = resolve_ = resolveColor_ = 0;
    }
    bool target(GLuint& fbo, GLuint& color, int width, int height) {
        glGenFramebuffers(1, &fbo);
        glGenRenderbuffers(1, &color);
        glBindRenderbuffer(GL_RENDERBUFFER, color);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo);
        glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color);
        return glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
public:
    ~GLWindowCapture() override { release(); }
    bool start(int requested, const std::shared_ptr<WindowCaptureBuffer>& image,
               const std::vector<WindowCaptureCrop>& crops,
               const std::shared_ptr<void>& lease) override {
        if (!sg_isvalid() || hasPublicFboActivation()) return false;
        CapturePrefixScope phase;
        const auto source = windowCaptureSource();
        if (source.width <= 0 || source.height <= 0) return false;
        for (const auto& crop : crops) {
            const auto& r = crop.region;
            if (r.x < 0 || r.y < 0 || r.width <= 0 || r.height <= 0 ||
                r.x > source.width || r.width > source.width-r.x ||
                r.y > source.height || r.height > source.height-r.y) return false;
        }
        const unsigned mip = windowCaptureMip(source.width, requested);
        const int width = source.width >> mip;
        const int height = (std::max)(1, source.height >> mip);
        mcp::internal::reconcileWindowCapture(size_t(source.width), size_t(source.height));
        GLReadbackState state;
        GLint renderbuffer = 0, texture = 0, unpackBuffer = 0;
        glGetIntegerv(GL_RENDERBUFFER_BINDING, &renderbuffer);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
        glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpackBuffer);
        const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
        // Texture and unpack bindings change only on the mip path; mip-zero
        // captures leave them alone.
        struct Restore {
            GLint renderbuffer, texture, unpackBuffer; GLboolean scissor;
            bool textureBound = false, unpackUnbound = false;
            ~Restore() {
                glBindRenderbuffer(GL_RENDERBUFFER, renderbuffer);
                if (textureBound) glBindTexture(GL_TEXTURE_2D, texture);
                if (unpackUnbound) glBindBuffer(GL_PIXEL_UNPACK_BUFFER, unpackBuffer);
                if (scissor) glEnable(GL_SCISSOR_TEST);
            }
        } restore{renderbuffer, texture, unpackBuffer, scissor};
        glDisable(GL_SCISSOR_TEST);
        while (glGetError() != GL_NO_ERROR) {}
        if (width != width_ || height != height_ || source.width != sourceWidth_ || source.height != sourceHeight_) {
            release();
            width_ = width; height_ = height; sourceWidth_ = source.width; sourceHeight_ = source.height;
            if (mip) {
                glGenTextures(1, &color_);
                restore.textureBound = true;
                glBindTexture(GL_TEXTURE_2D, color_);
                // Null data allocates storage, even if the caller has an unpack PBO.
                restore.unpackUnbound = true;
                glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
                int mipWidth = source.width, mipHeight = source.height;
                for (int level = 0;; ++level) {
                    glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA8, mipWidth, mipHeight, 0,
                                 GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
                    if (mipWidth == 1 && mipHeight == 1) break;
                    mipWidth = (std::max)(1, mipWidth/2);
                    mipHeight = (std::max)(1, mipHeight/2);
                }
                glGenFramebuffers(1, &resolve_);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resolve_);
                glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color_, 0);
                if (glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
                glGenFramebuffers(1, &target_);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target_);
                glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color_, mip);
                if (glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
            }
            glGenBuffers(1, &pbo_);
            glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo_);
            glBufferData(GL_PIXEL_PACK_BUFFER, size_t(width)*height*4, nullptr, GL_STREAM_READ);
        }
        allocateWindowCapture(*image, width, height);
        state.bindSource(source.swapchain.gl.framebuffer);
        // Copy/resolve at full resolution before generating the mip chain.
        // Mip zero reads the source directly; pixelsToImageJson box-filters the
        // remaining reduction on the CPU, just as on D3D11 and Metal.
        if (mip || (source.swapchain.sample_count > 1 && !crops.empty())) {
            if (!resolve_ && !target(resolve_, resolveColor_, source.width, source.height)) return false;
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resolve_);
            glBlitFramebuffer(0, 0, source.width, source.height, 0, 0, source.width, source.height,
                              GL_COLOR_BUFFER_BIT, GL_NEAREST);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, resolve_);
        }
        if (mip) {
            restore.textureBound = true;
            glBindTexture(GL_TEXTURE_2D, color_);
            glGenerateMipmap(GL_TEXTURE_2D);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, target_);
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo_);
        glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        bool reuseCrops = crops_.size() == crops.size();
        for (size_t i = 0; reuseCrops && i < crops.size(); ++i)
            reuseCrops = crops_[i].width == crops[i].region.width && crops_[i].height == crops[i].region.height;
        if (!reuseCrops) {
            releaseCrops();
            crops_.resize(crops.size());
            for (size_t i = 0; i < crops.size(); ++i) {
                auto& output = crops_[i];
                output.width = crops[i].region.width; output.height = crops[i].region.height;
                if (!target(output.fbo, output.color, output.width, output.height)) return false;
                glGenBuffers(1, &output.pbo);
                glBindBuffer(GL_PIXEL_PACK_BUFFER, output.pbo);
                glBufferData(GL_PIXEL_PACK_BUFFER, size_t(output.width)*output.height*4, nullptr, GL_STREAM_READ);
            }
        }
        for (size_t i = 0; i < crops.size(); ++i) {
            auto& output = crops_[i];
            const auto& crop = crops[i];
            const auto& r = crop.region;
            allocateWindowCapture(*crop.image, r.width, r.height);
            output.image = crop.image;
            crop.image->bottomUp = true;
            glBindFramebuffer(GL_READ_FRAMEBUFFER, source.swapchain.sample_count > 1 ? resolve_ : source.swapchain.gl.framebuffer);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, output.fbo);
            glBlitFramebuffer(r.x, source.height-r.y-r.height, r.x+r.width, source.height-r.y,
                              0, 0, r.width, r.height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, output.fbo);
            glBindBuffer(GL_PIXEL_PACK_BUFFER, output.pbo);
            glReadPixels(0, 0, r.width, r.height, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        }
        if (glGetError() != GL_NO_ERROR) return false;
        fence_ = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        if (!fence_) return false;
        glFlush();
        image->bottomUp = true;
        image_ = image; lease_ = lease;
        return true;
    }
    PollState poll() override {
        if (!fence_) return PollState::Failed;
        const GLenum status = glClientWaitSync(fence_, 0, 0);
        if (status == GL_TIMEOUT_EXPIRED) return PollState::Pending;
        glDeleteSync(fence_); fence_ = nullptr;
        if (status == GL_WAIT_FAILED) { image_.reset(); lease_.reset(); return PollState::Failed; }
        GLReadbackState state;
        auto read = [](GLuint pbo, WindowCaptureBuffer& image) {
            glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo);
            const size_t bytes = image.pixels->getTotalBytes();
            const void* mapped = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, bytes, GL_MAP_READ_BIT);
            if (!mapped) return false;
            std::memcpy(image.pixels->getData(), mapped, bytes);
            return glUnmapBuffer(GL_PIXEL_PACK_BUFFER) == GL_TRUE;
        };
        bool ok = read(pbo_, *image_);
        for (auto& crop : crops_) {
            if (!read(crop.pbo, *crop.image)) ok = false;
            crop.image.reset();
        }
        image_.reset(); lease_.reset();
        return ok ? PollState::Complete : PollState::Failed;
    }
};
}
std::shared_ptr<WindowCaptureBackend> makeWindowCaptureBackend() { return std::make_shared<GLWindowCapture>(); }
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

    mcp::internal::reconcileWindowCapture(size_t(width), size_t(height));

    internal::GLReadbackState nativeState;
    nativeState.bindSource(source.swapchain.gl.framebuffer);
    // Allocate pixel buffer
    const auto layout = internal::recorderPackedLayout(width, height, internal::RecorderPixelFormat::RGBA8);
    // Bound (abi): packed capture bytes must fit size_t. Overflow drops the recorder frame and is counted.
    if (!layout.byteSize) return false;
    // Capture overwrites every byte; preserve a matching RGBA8 buffer.
    if (!outPixels.isAllocated() || outPixels.getWidth() != width ||
        outPixels.getHeight() != height || outPixels.getChannels() != 4 ||
        outPixels.getFormat() != PixelFormat::U8) {
        outPixels.allocate(width, height, 4);
    }
    // Bound (abi): the pixel allocation must hold every captured row. Overflow drops the recorder frame and is counted.
    if (!outPixels.getData() || outPixels.getTotalBytes() < layout.byteSize) return false;

    // Read pixels from OpenGL framebuffer
    // GLReadbackState selects the source and normalizes/restores pack state.
    // Match Fbo readback: only this read's error determines success.
    while (glGetError() != GL_NO_ERROR) {}
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, outPixels.getData());
    const GLenum error = glGetError();
    if (error != GL_NO_ERROR) {
        logError("Screenshot") << "glReadPixels failed (GL error 0x" << std::hex << error << ")";
        return false;
    }

    // OpenGL reads from bottom-left, so we need to flip vertically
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

#else
std::shared_ptr<internal::WindowCaptureBackend> internal::makeWindowCaptureBackend() { return std::make_shared<internal::VulkanWindowCapture>(); }
bool captureWindow(Pixels& pixels) {
    return internal::vulkanCaptureWindow(pixels);
}
#endif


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
// App menu (macOS only) — stub
// ---------------------------------------------------------------------------
namespace internal {
void installAppMenu() {}
} // namespace internal

// ---------------------------------------------------------------------------
// System sensors (stubs)
// ---------------------------------------------------------------------------
float getSystemVolume() { return -1.0f; }
void setSystemVolume(float volume) { (void)volume; }
float getSystemBrightness() { return -1.0f; }
void setSystemBrightness(float brightness) { (void)brightness; }
ThermalState getThermalState() { return ThermalState::Nominal; }
float getThermalTemperature() { return -1.0f; }
float getBatteryLevel() { return -1.0f; }
bool isBatteryCharging() { return false; }
Vec3 getAccelerometer() { return Vec3(0, 0, 0); }
Vec3 getGyroscope() { return Vec3(0, 0, 0); }
Quaternion getDeviceOrientation() { return Quaternion(1, 0, 0, 0); }
float getCompassHeading() { return 0.0f; }
bool isProximityClose() { return false; }
Location getLocation() { return Location(); }

} // namespace trussc

#endif // __linux__
