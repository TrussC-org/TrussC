#pragma once

// =============================================================================
// TrussC - Thin, Modern, and Native Creative Coding Framework
// =============================================================================

// Windows: Hide console window (in Release builds)
// Define TRUSSC_SHOW_CONSOLE to always show console.
//
// This must fire ONLY in the app's own translation units, never in a library
// (core TrussC or an addon static lib). A library object that emits the
// /subsystem:windows directive forces the GUI subsystem onto the final image via
// its .drectve, which overrides the command-line /SUBSYSTEM — so a single
// GUI-header-including library (core, or e.g. a networking addon) would silently
// turn a console tool into a GUI app that detaches from its launcher. The build
// defines TRUSSC_LIBRARY_TU when compiling the TrussC lib and every addon; the
// app's own main TU has neither define, so GUI apps still pin /subsystem:windows.
#if defined(_WIN32) && !defined(_DEBUG) && !defined(TRUSSC_SHOW_CONSOLE) && !defined(TRUSSC_LIBRARY_TU)
#pragma comment(linker, "/subsystem:\"windows\" /entry:\"mainCRTStartup\"")
#endif

// sokol headers
#include "sokol/sokol_log.h"
#define SOKOL_NO_ENTRY  // We define our own main()
#include "tc/app/backend/tc_app.h"
#include "tc/app/internal/tcWindowFullscreen.h"
#include "sokol/sokol_gfx.h"
#include "sokol/sokol_glue.h"
#include "sokol/util/sokol_gl_tc.h"
#include "sokol/util/sokol_memtrack.h"
#include "tc/gpu/detail/tcTransientUpload.h"

// Standard libraries
#include <cstdlib>
#include <cstdint>
#include <cmath>
#include <string>
#include <vector>
#include <chrono>
#include <atomic>
#include <functional>
#include <memory>
#include <fstream>
#include <unordered_set>

// Reference-generator annotation macros (no-op except under Clang)
#include "tc/utils/tcAnnotations.h"

// Headless mode state (must be included early for graphics skip checks)
#include "tc/app/tcHeadlessState.h"
#include "tc/app/tcGpuFrame.h"
#include "tc/video/tcRecorderFrame.h"

// Platform-specific headers for memory usage
#if defined(__APPLE__)
#include <mach/mach.h>
#elif defined(_WIN32)
#include <windows.h>
#include <psapi.h>
#endif

// TrussC math library
#include "tcMath.h"

// TrussC direction/position specifiers
#include "tc/types/tcDirection.h"

// TrussC rectangle
#include "tc/types/tcRectangle.h"

// TrussC noise functions
#include "tc/math/tcNoise.h"

// TrussC ray (for hit testing)
#include "tc/math/tcRay.h"

// Clip-space Z convention helpers (single source of truth, #134)
#include "tc/graphics/tcClipSpace.h"

// Camera snapshot for draw-time stamping & picking
#include "tc/graphics/tcCameraContext.h"

// TrussC FFT (Fast Fourier Transform)
#include "tc/math/tcFFT.h"

// TrussC color library
#include "tcColor.h"

// TrussC bitmap font
#include "tcBitmapFont.h"

// TrussC platform-specific features
#include "tcPlatform.h"

// TrussC graphics backend detection (runtime query of sokol_gfx backend)
#include "tc/graphics/tcBackend.h"

// GPU destroy queue (deferred sg_destroy_* — see header for why)
#include "tc/gpu/tcGpuDestroyQueue.h"

// TrussC build info (populated by trussc_app() at CMake configure time)
#include "tcBuildInfo.h"

// TrussC event system
#include "tc/events/tcCoreEvents.h"
#include "tc/events/tcTouchMouse.h"  // internal::TouchMouseMapper (touch-as-mouse)

// TrussC utilities
#include "tc/utils/tcFileIO.h"   // fs::path boundary helpers (before all path consumers)
#include "tc/utils/tcUtils.h"
#include "tc/utils/tcMainThread.h"  // runOnMainThread / drainMainThreadQueue
#include "tc/utils/tcTime.h"
#include "tc/utils/tcLog.h"
#include "tc/utils/tcProfiler.h"
#include "tc/utils/tcObservedClasses.h"
#include "tc/utils/tcOnceGate.h"  // OnceGate (warn-once gates)
#include "tc/utils/tcCompress.h"

// TrussC file dialogs
#include "tc/utils/tcFileDialog.h"
#include "tc/utils/tcBrowser.h"

// TrussC JSON/XML
#include "tc/utils/tcJson.h"
#include "tc/utils/tcJsonReflect.h"
#include "tc/utils/tcXml.h"

// TrussC file utilities
#include "tc/utils/tcFile.h"

// TrussC console input (accept commands from stdin)
#include "tc/utils/tcConsole.h"

// TrussC version (git-tag derived, see tcVersion.h)
#include "tc/utils/tcVersion.h"

// TrussC MCP (Model Context Protocol) Server
#include "tc/utils/tcMCP.h"
#include "tc/app/tcExit.h"
#include <csignal>

// =============================================================================
// trussc namespace
// =============================================================================
namespace trussc {

// ---------------------------------------------------------------------------
// Blend mode
// ---------------------------------------------------------------------------
enum class BlendMode {
    Alpha,      // Normal alpha blending (default)
    Add,        // Additive blending
    Multiply,   // Multiply blending
    Screen,     // Screen blending
    Subtract,   // Subtractive blending
    Disabled,   // No blending (overwrite)
    Custom      // Literal equations from the custom BlendDesc slot
};
TC_ENUM_LABELS(BlendMode, "Alpha", "Add", "Multiply", "Screen", "Subtract", "Disabled", "Custom")

// Portable factors on the literal fragment output; no automatic premultiply.
enum class BlendFactor : uint8_t {
    Zero, One, SrcColor, OneMinusSrcColor, SrcAlpha, OneMinusSrcAlpha,
    DstColor, OneMinusDstColor, DstAlpha, OneMinusDstAlpha
};
TC_ENUM_LABELS(BlendFactor, "Zero", "One", "SrcColor", "OneMinusSrcColor", "SrcAlpha", "OneMinusSrcAlpha",
    "DstColor", "OneMinusDstColor", "DstAlpha", "OneMinusDstAlpha")
enum class BlendOp : uint8_t { Add, Subtract, ReverseSubtract, Minimum, Maximum };
TC_ENUM_LABELS(BlendOp, "Add", "Subtract", "ReverseSubtract", "Minimum", "Maximum")

struct BlendDesc {
    struct Component {
        BlendFactor src = BlendFactor::One;
        BlendFactor dst = BlendFactor::Zero;
        BlendOp op = BlendOp::Add;
        bool operator==(const Component&) const = default;
    };
    Component rgb = {BlendFactor::SrcAlpha, BlendFactor::OneMinusSrcAlpha};
    Component alpha = {BlendFactor::One, BlendFactor::OneMinusSrcAlpha};
    bool premultiplySource = false;
    bool operator==(const BlendDesc&) const = default;

    // ONE/ONE is intended for premultiplied sources such as Fbo textures.
    // Set premultiplySource for straight-alpha text, shapes and images.
    static constexpr BlendDesc premultipliedAdd() {
        return {{BlendFactor::One, BlendFactor::One}, {BlendFactor::One, BlendFactor::One}};
    }
    static constexpr BlendDesc addKeepAlpha() {
        return {{BlendFactor::SrcAlpha, BlendFactor::One}, {BlendFactor::Zero, BlendFactor::One}};
    }
    static constexpr BlendDesc screenKeepAlpha() {
        return {{BlendFactor::OneMinusDstColor, BlendFactor::One}, {BlendFactor::Zero, BlendFactor::One}};
    }
};

// Comparison of the masked reference value with the masked stored byte.
enum class StencilTest : uint8_t {
    Always, Never, Less, Equal, LessEqual, Greater, NotEqual, GreaterEqual
};
TC_ENUM_LABELS(StencilTest, "Always", "Never", "Less", "Equal", "LessEqual", "Greater", "NotEqual", "GreaterEqual")

struct StencilDesc {
    uint8_t value = 0;
    StencilTest test = StencilTest::Always;
    bool write = false;
    uint8_t mask = 0xFF; // Shared comparison and write mask; other bits survive.
    bool colorWrite = true;
    bool operator==(const StencilDesc&) const = default;

    static constexpr StencilDesc drawOnce() {
        return {1, StencilTest::NotEqual, true};
    }
    static constexpr StencilDesc shape(uint8_t value = 1, uint8_t mask = 0xFF) {
        return {value, StencilTest::Always, true, mask, false};
    }
    static constexpr StencilDesc inside(uint8_t value = 1, uint8_t mask = 0xFF) {
        return {value, StencilTest::Equal, false, mask};
    }
    static constexpr StencilDesc outside(uint8_t value = 1, uint8_t mask = 0xFF) {
        return {value, StencilTest::NotEqual, false, mask};
    }
};

// ---------------------------------------------------------------------------
// Texture filter
// ---------------------------------------------------------------------------
enum class TextureFilter {
    Nearest,    // Nearest neighbor (for pixel art)
    Linear      // Bilinear interpolation (default)
};

// ---------------------------------------------------------------------------
// Texture wrap mode
// ---------------------------------------------------------------------------
enum class TextureWrap {
    Repeat,         // Repeat
    ClampToEdge,    // Clamp to edge pixel (default)
    MirroredRepeat  // Mirrored repeat
};

// Forward declarations (for RenderContext)
//
// The state behind the accessors below is defined in tcGlobal.cpp, not inline
// here: host code (the frame loop, RenderContext) and app code both use it, and
// a Windows hot reload guest DLL would get its own copy of an inline variable
// (docs/architecture/README.md, "One instance per process").
namespace internal {
    // Shared frame-end tail for drawn and non-drawing ticks (#332).
    void endGpuFrame();

    // Bitmap font GPU state.
    struct BitmapFontAtlas {
        sg_image   texture = {};
        sg_view    view = {};
        sg_sampler sampler = {};
        // True once the bitmap-font sampler is created (cheap, done at startup).
        // Bitmap text draws through the active RenderTarget's Fill2D pipeline
        // now, so there is no dedicated font pipeline.
        bool initialized = false;
        // Atlas texture state — allocated lazily on first drawBitmapString call,
        // grown row-by-row as new codepoint ranges are encountered, and rebuilt
        // whenever the registry changes (via registerGlyph / updateGlyph).
        bool     atlasInitialized = false;
        int      rows = 0;                  // height of current atlas in cell rows
        uint64_t version = 0;               // last bitmapfont registryVersion() baked in
        TransientUploadState uploadState;
    };
    BitmapFontAtlas& bitmapFontAtlas();

    // WindowSettings::pixelPerfect (set by the launcher): coordinates are
    // framebuffer pixels instead of DPI-scaled points.
    bool& pixelPerfectMode();

    // Default screen FOV (45 = perspective ~28mm equivalent, 0 = ortho)
    float& defaultScreenFov();

    // Near/far clip overrides (0 = auto-calculate based on camera distance)
    float& nearClipOverride();
    float& farClipOverride();

    // Screen setup / view-projection tracking state (currentScreenFov,
    // currentViewW/H, currentCameraDist, currentView/ProjectionMatrix) and the
    // The current 2D blend mode lives on the active RenderTarget.

    // Forward declaration of setupScreenFov functions (defined later, after TAU is available)
    // `pickable` flows into the registered CameraContext (false for FBO scopes).
    inline void setupScreenFovWithSize(float fovRadians, float viewW, float viewH, float nearDist = 0.0f, float farDist = 0.0f, bool pickable = true);
    inline void setupScreenFov(float fovRadians, float nearDist = 0.0f, float farDist = 0.0f);
}

} // namespace trussc (temporarily closed)

// RenderTarget: per-drawable state and borrowed GPU resources (swapchain/Fbo).
#include "tc/graphics/tcRenderTarget.h"

// Fixed-step / frame-skip decisions shared by window ticks and runHeadlessApp.
#include "tc/app/tcFrameTiming.h"

// Per-window state container (input/hover/window state) + the active*()
// pipeline helpers and restoreCurrentPipeline() (used in tcRenderContext.h).
#include "tc/app/tcWindowContext.h"

// VertexWriter abstraction (for shader integration)
#include "tc/graphics/tcVertexWriter.h"

// RenderContext class (holds drawing state)
#include "tc/graphics/tcRenderContext.h"
#include "tc/app/internal/tcWindowRuntime.h"
#include "tc/app/internal/tcAppearance.h"

// Global mouse state + window-space getters (mouseX/Y, getGlobalMouseX, ...)
#include "tc/app/tcMouseGlobal.h"

// Transform / matrix / style stack free functions (delegate to RenderContext).
// Extracted so lower-level headers (e.g. tcNode.h) can depend on them directly.
#include "tc/graphics/tcTransform.h"

// Reopen namespace
namespace trussc {

// Version: git-tag derived — trussc::getVersion() in tc/utils/tcVersion.h

// Math constants defined in tcMath.h: TAU, HALF_TAU, QUARTER_TAU, PI

// ---------------------------------------------------------------------------
// Internal state (application/window related)
// Drawing state has been moved to RenderContext
// ---------------------------------------------------------------------------
class Window;
struct WindowSettings;
class App;
namespace internal {
    // ScissorRect / scissorStack / currentScissor moved to
    // WindowContext (tc/app/tcWindowContext.h).

    // Initial sokol_gl context capacities, shared by the host and app modules.
    // Each context grows its own buffers as needed (R2).
    struct SglBudget {
        int maxVertices = 65536;
        int maxCommands = 16384;
    };
    SglBudget& sglBudget();
    sgl_desc_t sglSetupDescriptor();

    // Separate report gates for screen and FBO contexts, shared across modules.
    OnceGate& sglStackErrorReportGate(bool inFbo);
    void reportSglStackErrors(sgl_error_t err, bool inFbo);

    // Per-frame uniform buffer reservation passed to sg_setup (Metal/WebGPU/Vulkan
    // ring buffer; GL/D3D11 ignore it). 0 = default: 1 MiB on Metal/WebGPU
    // (grows on overflow), 64 MiB on Vulkan (fixed capacity). Set this via
    // RuntimeSettings::reserveUniformBuffer to reserve capacity at startup.
    // Host-only, so a per-module copy is fine (.github/scripts/header_state_allowlist.txt):
    // the launcher sets it and setup() (tcGlobal.cpp) reads it.
    inline int gpuUniformBufferReserve = 0;

    // ---------------------------------------------------------------------------
    // Loop Architecture (Decoupled Update/Draw)
    // ---------------------------------------------------------------------------

    // The current window's host-owned scheduler (tcWindowContext.h).
    MainLoopState& mainLoop();

    // Mouse position/button state + keyboard state moved to WindowContext
    // (tc/app/tcWindowContext.h); window-space getters in tc/app/tcMouseGlobal.h.

    // Touch-as-mouse mapping
    // Default ON everywhere — the first finger down synthesizes mouse press/
    // drag/release (other fingers don't; tc/events/tcTouchMouse.h), so
    // mouse-based code (incl. the web build on iPad/phones) just works. Apps that
    // want raw touch separate from mouse call setTouchAsMouse(false) in setup().
    // Defined in tcGlobal.cpp: app code sets it, the host's event callback reads it.
    bool& touchAsMouse();

    // Delta time / frame-rate state lives in WindowContext (per window).

    // Elapsed time: one steady clock with its origin at program start, in
    // tcGlobal.cpp (see tcTime.h).

    // Render/pass state lives on RenderTarget. WindowContext routes the active
    // target and retains the drawable used for window capture.

    // Per-window routing for the context-aware global window-control functions
    // (setWindowTitle / setWindowSize). Defined in tc/app/tcWindow.h once Window
    // is complete; forward-declared here because those globals appear earlier in
    // this header. Return true if an open window consumed the call.
    bool routeSetWindowTitleToWindow(const std::string& title);
    bool routeSetWindowSizeToWindow(int width, int height, WindowGeometryCall call = WindowGeometryCall::GlobalLogicalSize);
    bool routeSetWindowPixelSizeToWindow(int width, int height, WindowGeometryCall call = WindowGeometryCall::GlobalSize);
    WindowFullscreenPhase singleWindowFullscreenPhase();
    void setSingleWindowFullscreen(bool full);
    bool ignoreFullscreenGeometry(WindowFullscreenPhase phase, WindowGeometryCall call, const std::string* title = nullptr);
    bool routeSetFullscreenToWindow(bool full);
    bool routeToggleFullscreenToWindow();
    bool routeIsFullscreenFromWindow(bool& out);
    const char* launchWindowTitle(Window&);
    bool attachCandidate(Window&, std::shared_ptr<App>);

}

// ---------------------------------------------------------------------------
// Initialization and cleanup
// (Implementation in tc/app/tcGlobal.cpp)
// ---------------------------------------------------------------------------

// Initialize sokol_gfx + sokol_gl (call in setup callback)
void setup();

// Shutdown sokol_gfx + sokol_gl (call in cleanup callback)
void cleanup();


// ---------------------------------------------------------------------------
// Frame control
// ---------------------------------------------------------------------------

// Get DPI scale (e.g., 2.0 for Retina displays)
// Routed through the active window context (secondary windows keep their own).
inline float getDpiScale() {
    auto* context = internal::findWindowApiContext();
    if (!context) return 0;
    const auto& ctx = *context;
    return internal::usesNativeWindowDimensions(ctx) ? sapp_dpi_scale() : ctx.dpiScale;
}

// Get actual framebuffer size (in pixels)
inline int getFramebufferWidth() {
    auto* context = internal::findWindowApiContext();
    if (!context) return 0;
    const auto& ctx = *context;
    return internal::usesNativeWindowDimensions(ctx) ? sapp_width() : ctx.fbWidth;
}

inline int getFramebufferHeight() {
    auto* context = internal::findWindowApiContext();
    if (!context) return 0;
    const auto& ctx = *context;
    return internal::usesNativeWindowDimensions(ctx) ? sapp_height() : ctx.fbHeight;
}

// Active drawing extent in coordinate units; explicitly window-named getters
// continue to report the window even inside an Fbo.
inline int getViewportWidth() {
    auto* target = internal::drawingApiTarget();
    if (!target) return 0;
    if (target->explicitViewport) return int(target->viewportLogicalSize.x);
    const float scale = target->isFbo || internal::pixelPerfectMode() ? 1.0f : getDpiScale();
    return scale > 0 ? int(target->width / scale) : 0;
}
inline int getViewportHeight() {
    auto* target = internal::drawingApiTarget();
    if (!target) return 0;
    if (target->explicitViewport) return int(target->viewportLogicalSize.y);
    const float scale = target->isFbo || internal::pixelPerfectMode() ? 1.0f : getDpiScale();
    return scale > 0 ? int(target->height / scale) : 0;
}
inline Vec2 getViewportSize() { return Vec2(float(getViewportWidth()), float(getViewportHeight())); }
[[deprecated("Use getWindowWidth() for the window, or getViewportWidth() for the current drawing target (Fbo or viewport). Will be removed in v1.0.0")]]
inline int getWidth() { return getViewportWidth(); }
[[deprecated("Use getWindowHeight() for the window, or getViewportHeight() for the current drawing target (Fbo or viewport). Will be removed in v1.0.0")]]
inline int getHeight() { return getViewportHeight(); }
[[deprecated("Use getWindowSize() for the window, or getViewportSize() for the current drawing target (Fbo or viewport). Will be removed in v1.0.0")]]
inline Vec2 getSize() { return getViewportSize(); }
inline Mat4 getViewMatrix() { auto* target = internal::drawingApiTarget(); return target ? target->camera.currentViewMatrix : Mat4{}; }
inline Mat4 getProjectionMatrix() { auto* target = internal::drawingApiTarget(); return target ? target->camera.currentProjectionMatrix : Mat4{}; }
namespace internal {
    inline float targetPixelScale() {
        return currentTarget().isFbo || pixelPerfectMode() ? 1.0f : windowDimensions(currentWindowContext()).dpiScale;
    }
    // Snap a screen coordinate (logical units of the current target) to whole
    // physical pixels. Screen-fixed bitmap text uses it for its top-left: the
    // glyph atlas is sampled without filtering, so a block that starts half a
    // pixel off the grid puts every sample on a texel boundary and each glyph
    // (or pixel column / row) falls to either side on its own. Half a pixel
    // goes towards +x / +y (floor, not round), so text moved by whole pixels
    // keeps its spacing across zero.
    inline float snapToTargetPixel(float v) {
        const float scale = targetPixelScale();
        return scale > 0 ? std::floor(v * scale + 0.5f) / scale : v;
    }
    // Camera coordinates retain fractional logical extents at fractional DPI.
    inline Vec2 targetLogicalSize() {
        const auto& target = currentTarget();
        if (target.explicitViewport) return target.viewportLogicalSize;
        const float scale = targetPixelScale();
        // Implicit screen cameras follow the target extent, including a resize
        // before the GPU viewport has been reapplied.
        return Vec2(target.width / scale, target.height / scale);
    }
}

// Call at frame start (before clear)
// Sets up the default projection based on internal::defaultScreenFov()
inline void beginFrame() {
    // Skip in headless mode (no graphics context)
    if (headless::isActive()) return;

    internal::prepareWindowTarget();
    // Screen setup below reapplies the cleared scissor to this window's sgl context.
    internal::currentTarget().discardViewports(true);
    internal::currentTarget().explicitViewport = false;
    internal::currentWindowContext().resetScissorAtFrameStart();
    internal::currentWindowContext().framePending = true;

    // Setup screen with default FOV (60 = perspective, 0 = ortho)
    internal::setupScreenFov(internal::defaultScreenFov());
    auto& target = internal::currentTarget();
    target.automaticScreenProjection = true;
    target.automaticViewport = true;
    target.windowDrawingSizeStale = false;
    target.automaticScreenWidth = target.width;
    target.automaticScreenHeight = target.height;
}

// Clear screen (RGB float: 0.0 ~ 1.0)
// Works correctly in FBO or during swapchain pass (oF compatible)
// (Implementation in tc/app/tcGlobal.cpp)
void clear(float r, float g, float b, float a = 1.0f);

// Compatibility entry points retained for one release; new code uses StencilDesc.
// begin only reports attachment availability; end clears to 0 and resets the desc.
[[deprecated("Use setStencilDesc/clearStencil/resetStencilDesc instead; begin/end may not work correctly with Style because resetStyle/popStyle and the Node reset around each node's draw can drop the desc between them. Will be removed in v0.9")]]
TC_LUA_SKIP
bool beginStencil();
[[deprecated("Use setStencilDesc/clearStencil/resetStencilDesc instead; begin/end may not work correctly with Style because resetStyle/popStyle and the Node reset around each node's draw can drop the desc between them. Will be removed in v0.9")]]
TC_LUA_SKIP
void endStencil();
// Full-target, colorless byte clear, independent of StencilDesc and scissor.
void clearStencil(uint8_t value = 0);

// Clear screen (transparent black)
inline void clear() {
    clear(0.0f, 0.0f, 0.0f, 0.0f);
}

// Clear screen (grayscale)
inline void clear(float gray, float a = 1.0f) {
    clear(gray, gray, gray, a);
}

// Clear screen (Color)
inline void clear(const Color& c) {
    clear(c.r, c.g, c.b, c.a);
}

// Frame submission is host-owned; drawing helpers use internal::ensureCurrentPass().
void present();
bool isInSwapchainPass();

// ---------------------------------------------------------------------------
// Color settings (delegated to RenderContext)
// ---------------------------------------------------------------------------

// Set drawing color (float: 0.0 ~ 1.0)
inline void setColor(float r, float g, float b, float a = 1.0f) {
    ::trussc::internal::getDefaultContext().setColor(r, g, b, a);
}

// Grayscale (0.0-1.0)
inline void setColor(float gray, float a = 1.0f) {
    ::trussc::internal::getDefaultContext().setColor(gray, a);
}

// Set using Color struct
inline void setColor(const Color& c) {
    ::trussc::internal::getDefaultContext().setColor(c);
}

// Get current drawing color
inline Color getColor() {
    return ::trussc::internal::getDefaultContext().getColor();
}

// Set using HSB (H: 0-1, S: 0-1, B: 0-1)
inline void setColorHSB(float h, float s, float b, float a = 1.0f) {
    ::trussc::internal::getDefaultContext().setColorHSB(h, s, b, a);
}

// Set using OKLab (L: 0-1, a: ~-0.4-0.4, b: ~-0.4-0.4)
inline void setColorOKLab(float L, float a_lab, float b_lab, float alpha = 1.0f) {
    ::trussc::internal::getDefaultContext().setColorOKLab(L, a_lab, b_lab, alpha);
}

// Set using OKLCH (L: 0-1, C: 0-0.4, H: 0-1) - most perceptually natural
inline void setColorOKLCH(float L, float C, float H, float alpha = 1.0f) {
    ::trussc::internal::getDefaultContext().setColorOKLCH(L, C, H, alpha);
}

// Enable fill mode (solid shapes)
inline void fill() {
    ::trussc::internal::getDefaultContext().fill();
}

// Enable stroke mode (outlines only) - like oF's noFill()
inline void noFill() {
    ::trussc::internal::getDefaultContext().noFill();
}

// Stroke style
inline void setStrokeWeight(float weight) {
    ::trussc::internal::getDefaultContext().setStrokeWeight(weight);
}

inline float getStrokeWeight() {
    return ::trussc::internal::getDefaultContext().getStrokeWeight();
}

inline void setStrokeCap(StrokeCap cap) {
    ::trussc::internal::getDefaultContext().setStrokeCap(cap);
}

inline StrokeCap getStrokeCap() {
    return ::trussc::internal::getDefaultContext().getStrokeCap();
}

inline void setStrokeJoin(StrokeJoin join) {
    ::trussc::internal::getDefaultContext().setStrokeJoin(join);
}

inline StrokeJoin getStrokeJoin() {
    return ::trussc::internal::getDefaultContext().getStrokeJoin();
}

// Point drawing state (size in logical pixels, like strokeWeight). Drives the
// GPU splat path of a Mesh drawn in PrimitiveMode::Points.
inline void setPointSize(float px) {
    ::trussc::internal::getDefaultContext().setPointSize(px);
}

inline float getPointSize() {
    return ::trussc::internal::getDefaultContext().getPointSize();
}

inline void setPointStyle(PointStyle s) {
    ::trussc::internal::getDefaultContext().setPointStyle(s);
}

inline PointStyle getPointStyle() {
    return ::trussc::internal::getDefaultContext().getPointStyle();
}

// ---------------------------------------------------------------------------
// Scissor Clipping (drawing region restriction)
// ---------------------------------------------------------------------------

// Calculate intersection of two rectangles (internal helper)
inline void intersectRect(float x1, float y1, float w1, float h1,
                          float x2, float y2, float w2, float h2,
                          float& ox, float& oy, float& ow, float& oh) {
    float left = std::max(x1, x2);
    float top = std::max(y1, y2);
    float right = std::min(x1 + w1, x2 + w2);
    float bottom = std::min(y1 + h1, y2 + h2);
    ox = left;
    oy = top;
    ow = std::max(0.0f, right - left);
    oh = std::max(0.0f, bottom - top);
}

// Scissor rectangles are given in the current render target's logical
// coordinates, the same units as drawRect(): window targets use the window's
// pixel scale (1 in pixelPerfect mode), Fbo targets are attachment pixels
// already. The transform matrix and camera are not applied. The target keeps
// the rectangle in framebuffer pixels (currentScissor / scissorStack); the
// conversion happens once, where a rectangle enters.
namespace internal {
    inline void setScissorPixels(float x, float y, float w, float h) {
        currentWindowContext().currentTarget->currentScissor = {x, y, w, h, true};
        sgl_scissor_rectf(x, y, w, h, currentTarget().rectangleOriginTopLeft());
    }
}

// Set scissor rectangle (logical coordinates of the current render target)
inline void setScissor(float x, float y, float w, float h) {
    const float scale = internal::targetPixelScale();
    const auto& viewport = internal::currentTarget().viewport;
    internal::setScissorPixels(x * scale + (viewport.active ? viewport.x : 0),
                               y * scale + (viewport.active ? viewport.y : 0), w * scale, h * scale);
}

// Reset scissor to the active target attachment
inline void resetScissor() {
    internal::currentWindowContext().currentTarget->currentScissor.active = false;
    sgl_scissor_rect(0, 0, internal::currentTarget().width, internal::currentTarget().height, internal::currentTarget().rectangleOriginTopLeft());
}

// Save scissor to stack and set new range (intersection with current range).
// The rectangle is in logical coordinates, like setScissor().
inline void pushScissor(float x, float y, float w, float h) {
    auto& target = *internal::currentWindowContext().currentTarget;

    // Save current state to stack
    target.scissorStack.push_back(target.currentScissor);

    // The stack holds framebuffer pixels, so intersect in pixels.
    const float scale = internal::targetPixelScale();
    x = x * scale + (target.viewport.active ? target.viewport.x : 0);
    y = y * scale + (target.viewport.active ? target.viewport.y : 0);
    w *= scale; h *= scale;
    if (target.currentScissor.active) {
        float nx, ny, nw, nh;
        intersectRect(target.currentScissor.x, target.currentScissor.y,
                      target.currentScissor.w, target.currentScissor.h,
                      x, y, w, h,
                      nx, ny, nw, nh);
        internal::setScissorPixels(nx, ny, nw, nh);
    } else {
        internal::setScissorPixels(x, y, w, h);
    }
}

// Restore scissor from stack
inline void popScissor() {
    if (internal::currentWindowContext().currentTarget->scissorStack.empty()) {
        resetScissor();
        // A stray pop in draw() repeats every frame.
        static OnceGate emptyPop{1.0};
        if (emptyPop.isFirstTime())
            logWarning("Scissor") << "popScissor() called with an empty stack; clipping reset";
        return;
    }

    internal::currentWindowContext().currentTarget->currentScissor = internal::currentWindowContext().currentTarget->scissorStack.back();
    internal::currentWindowContext().currentTarget->scissorStack.pop_back();

    if (internal::currentWindowContext().currentTarget->currentScissor.active) {
        sgl_scissor_rectf(internal::currentWindowContext().currentTarget->currentScissor.x, internal::currentWindowContext().currentTarget->currentScissor.y,
                          internal::currentWindowContext().currentTarget->currentScissor.w, internal::currentWindowContext().currentTarget->currentScissor.h, internal::currentTarget().rectangleOriginTopLeft());
    } else {
        resetScissor();
    }
}

// Transform / matrix / style stack free functions are now in tc/graphics/
// tcTransform.h (included at file scope above, before namespace trussc opens).

// ---------------------------------------------------------------------------
// Blend mode
// ---------------------------------------------------------------------------

// Set blend mode
// Works on the swapchain AND inside an Fbo pass: active2D() resolves the
// pipeline against the current render target, so each target lazily gets a
// pipeline matching its own color format / sample count.
inline void setBlendMode(BlendMode mode) {
    auto& target = internal::currentTarget();
    target.currentBlendMode = mode;
    target.selectedPipeline = internal::fillSelection(mode, target.depthTestEnabled, target.customBlendId);
    if (!target.resources().context.id) return;
    internal::loadPipeline(internal::active2D(mode));
}

// Get current blend mode
inline BlendMode getBlendMode() {
    auto* target = internal::drawingApiTarget();
    return target ? target->currentBlendMode : BlendMode::Alpha;
}

// Store the custom slot; an active Custom selection changes immediately.
inline void setCustomBlendDesc(const BlendDesc& desc) {
    if (!internal::validBlendDesc(desc)) {
        logWarning("Blend") << "invalid custom blend descriptor; previous state retained";
        return;
    }
    auto& target = internal::currentTarget();
    target.customBlendDesc = desc;
    target.customBlendId = internal::blendDescId(desc);
    if (target.currentBlendMode == BlendMode::Custom) setBlendMode(BlendMode::Custom);
}

// The slot is queryable even when a standard blend mode is active.
inline BlendDesc getCustomBlendDesc() {
    auto* target = internal::drawingApiTarget();
    return target ? target->customBlendDesc : BlendDesc{};
}

// Reset to default blend mode (Alpha)
inline void resetBlendMode() {
    setBlendMode(BlendMode::Alpha);
}

// Stencil is ordinary Style state; reset changes state, never stored bytes.
inline void setStencilDesc(const StencilDesc& desc) {
    ::trussc::internal::getDefaultContext().setStencilDesc(desc);
}
inline StencilDesc getStencilDesc() {
    auto* target = internal::drawingApiTarget();
    return target ? internal::stencilDescFromKey(target->requestedStencilDescKey) : StencilDesc{};
}
inline void resetStencilDesc() {
    if (internal::currentTarget().requestedStencilDescKey != 0)
        setStencilDesc({});
}

// Restore current blend mode pipeline (use after temporary pipeline changes)
inline void restoreBlendPipeline() {
    internal::restoreCurrentPipeline();
}

// ---------------------------------------------------------------------------
// Depth test (for 2D blend pipelines)
// ---------------------------------------------------------------------------
// Blend pipelines default to depth write/test OFF. enableDepthTest() selects
// LESS_EQUAL + depth write for the current blend mode and subsequent blend,
// style, and textured draws. The target's flag persists across frames; Fbo
// entry/return inherits it. EasyCam::begin() saves this flag and enables it,
// keeping the current blend mode; end() restores the saved flag and pipeline.
// Explicit disableDepthTest() also takes effect inside a camera scope.
// Lit mesh draws (a Material selected, mesh with normals) use the PBR pipeline,
// which always tests and writes depth; these flags do not affect them.
// Screen setup still selects the always-depth-tested 3D pipeline separately.
// popStyle() / resetStyle() (and so the reset before each Node's draw()) keep
// that selection when they restore the blend mode it already has; an explicit
// setBlendMode(), enableDepthTest() or disableDepthTest() replaces it with a
// blend pipeline.

// Enable depth test/write on the current (and future) blend pipelines
inline void enableDepthTest() {
    auto& target = internal::currentTarget();
    target.depthTestEnabled = true;
    target.selectedPipeline = internal::fillSelection(target.currentBlendMode, true, target.customBlendId);
    if (!target.resources().context.id) return;
    internal::loadPipeline(internal::active2D(getBlendMode()));
}

// Disable depth test/write on the current (and future) blend pipelines (default)
inline void disableDepthTest() {
    auto& target = internal::currentTarget();
    target.depthTestEnabled = false;
    target.selectedPipeline = internal::fillSelection(target.currentBlendMode, false, target.customBlendId);
    if (!target.resources().context.id) return;
    internal::loadPipeline(internal::active2D(getBlendMode()));
}

// Whether the depth-tested blend pipeline variant is active (see enableDepthTest)
inline bool isDepthTestEnabled() {
    auto* target = internal::drawingApiTarget();
    return target && target->depthTestEnabled;
}

// ---------------------------------------------------------------------------
// 3D drawing mode
// ---------------------------------------------------------------------------

// Enable 3D drawing mode (depth test + back-face culling)
// Deprecated: 3D is now enabled by default with setupScreenFov
[[deprecated("3D is now enabled by default. Use setupScreenPerspective() to change FOV.")]]
inline void enable3D() {
    internal::loadPipeline(internal::active3D());   // format-correct 3D for the active target
}

// Enable 3D drawing mode (perspective)
// Deprecated: use setupScreenPerspective() or setupScreenFov() instead
[[deprecated("Use setupScreenPerspective(fovY) or setupScreenFov(fovY) instead (radians).")]]
inline void enable3DPerspective(float fovY = 0.785f, float nearZ = 0.1f, float farZ = 1000.0f) {
    internal::loadPipeline(internal::active3D());   // format-correct 3D for the active target
    auto& camera = internal::currentTarget().camera;
    const auto size = internal::targetLogicalSize();
    camera.currentViewW = size.x;
    camera.currentViewH = size.y;
    camera.currentViewMatrix = Mat4::identity();
    camera.currentProjectionMatrix = internal::toBackendClip(Mat4::perspective(fovY, camera.currentViewW / camera.currentViewH, nearZ, farZ));
    internal::registerCameraContext(camera.currentViewMatrix, camera.currentProjectionMatrix, camera.currentViewW, camera.currentViewH, true);
    internal::applyTargetDrawingState();
}

// Internal: Setup screen with FOV (0 = ortho, >0 = perspective)
// This is the core function that setupScreenPerspective and setupScreenOrtho call
namespace internal {
    // Minimum FOV for calculating camera distance and clip planes (even in ortho mode)
    constexpr float minFovForCalc = TAU / 36.0f;

    // Recompute only the automatic camera. A mid-frame extent repair must
    // preserve the current SGL recording state (texture, layer, pipeline, etc.).
    inline void updateScreenCameraWithSize(float fovRadians, float viewW, float viewH,
                                          float nearDist = 0.0f, float farDist = 0.0f,
                                          bool pickable = true) {
        const float effectiveFov = fovRadians <= 0.0f ? minFovForCalc : fovRadians;
        const float dist = viewH / (2.0f * std::tan(effectiveFov * 0.5f));
        auto& camera = currentTarget().camera;
        camera.currentScreenFov = fovRadians;
        camera.currentViewW = viewW;
        camera.currentViewH = viewH;
        camera.currentCameraDist = dist;

        const float nearOverride = nearClipOverride();
        const float farOverride = farClipOverride();
        if (nearDist == 0.0f) nearDist = nearOverride > 0.0f ? nearOverride : dist / 10.0f;
        if (farDist == 0.0f) farDist = farOverride > 0.0f ? farOverride : dist * 10.0f;

        if (fovRadians <= 0.0f) {
            // Centered on the camera, with Y down. Store backend-native clip Z
            // so immediate, mesh and picking paths all use the same matrix.
            camera.currentProjectionMatrix = toBackendClip(Mat4::ortho(
                -viewW / 2.0f, viewW / 2.0f, viewH / 2.0f, -viewH / 2.0f, -farDist, farDist));
        } else {
            const float top = nearDist * tanf(fovRadians * 0.5f);
            const float right = top * (viewW / viewH);
            camera.currentProjectionMatrix = toBackendClip(Mat4::frustum(
                -right, right, top, -top, nearDist, farDist));
        }
        camera.currentViewMatrix = Mat4::lookAt(
            Vec3(viewW / 2.0f, viewH / 2.0f, dist),
            Vec3(viewW / 2.0f, viewH / 2.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f));
        registerCameraContext(camera.currentViewMatrix, camera.currentProjectionMatrix, viewW, viewH, pickable);
    }

    // Explicit screen setup retains its existing defaults/pipeline behavior.
    // Automatic extent repair calls only the camera calculation above.
    inline void setupScreenFovWithSize(float fovRadians, float viewW, float viewH, float nearDist, float farDist, bool pickable) {
        if (headless::isActive()) return;
        if (fovRadians <= 0.0f) {
            sgl_defaults();
            loadPipeline(activeFill2D());
        } else {
            loadPipeline(active3D());
        }
        updateScreenCameraWithSize(fovRadians, viewW, viewH, nearDist, farDist, pickable);
        applyTargetDrawingState();
    }

    // Wrapper that uses main screen size
    inline void setupScreenFov(float fovRadians, float nearDist, float farDist) {
        auto& target = internal::currentTarget();
        const auto dimensions = windowDimensions(currentWindowContext());
        if (!target.isFbo && !target.explicitViewport) {
            target.automaticViewport = false;
            target.width = dimensions.fbWidth;
            target.height = dimensions.fbHeight;
            target.viewport = {0, 0, (float)target.width, (float)target.height, true};
        }
        // Per-window: framebuffer size and dpi come from the ACTIVE window
        // context (a secondary window on another display has its own scale).
        const auto size = targetLogicalSize();
        setupScreenFovWithSize(fovRadians, size.x, size.y, nearDist, farDist);
    }
} // namespace internal

namespace internal {
    inline Rect viewportBase() {
        const auto& target = currentTarget();
        const float scale = targetPixelScale();
        if (target.viewportStack.empty())
            return Rect(0, 0, target.width / scale, target.height / scale);
        const auto& saved = target.viewportStack.back();
        if (saved.explicitViewport)
            return Rect(saved.logicalOrigin.x, saved.logicalOrigin.y, saved.logicalSize.x, saved.logicalSize.y);
        return saved.viewport.active ? Rect(saved.viewport.x / scale, saved.viewport.y / scale,
            saved.viewport.w / scale, saved.viewport.h / scale) : Rect(0, 0, target.width / scale, target.height / scale);
    }
    inline bool validViewportRect(const Rect& rect, const Rect& base) {
        const float scale = targetPixelScale();
        if (std::isfinite(rect.x) && std::isfinite(rect.y) &&
            std::isfinite((base.x + rect.x) * scale) && std::isfinite((base.y + rect.y) * scale) &&
            std::isfinite(rect.width * scale) && std::isfinite(rect.height * scale) &&
            rect.width > 0 && rect.height > 0 && rect.width * scale > 0 && rect.height * scale > 0) return true;
        logWarning("Viewport") << "invalid viewport rectangle; state retained";
        return false;
    }
    inline uint64_t pushViewportImpl() {
        auto& target = currentTarget();
        const uint64_t token = target.nextViewportToken++;
        target.viewportStack.push_back({token, target.viewport, target.viewportLogicalOrigin, target.viewportLogicalSize,
            target.camera, target.cameraStack, target.currentScissor, target.scissorStack, target.selectedPipeline,
            target.automaticViewport, target.automaticScreenProjection, target.depthTestEnabled, target.explicitViewport});
        return token;
    }
    inline void installViewport(const Rect& rect, const Rect& base) {
        auto& target = currentTarget();
        const float scale = targetPixelScale();
        const Vec2 origin(base.x + rect.x, base.y + rect.y);
        // Flush recorded commands under their original viewport before changing it.
        target.flushLayers();
        target.viewport = {origin.x * scale, origin.y * scale, rect.width * scale, rect.height * scale, true};
        target.viewportLogicalOrigin = origin;
        target.viewportLogicalSize = Vec2(rect.width, rect.height);
        target.explicitViewport = true;
        target.cameraStack.clear();
        target.scissorStack.clear();
        target.automaticViewport = false;
        updateScreenCameraWithSize(defaultScreenFov(), rect.width, rect.height, 0, 0, !target.isFbo);
        if (sg_isvalid()) {
            loadPipeline(defaultScreenFov() <= 0 ? activeFill2D() : active3D());
            applyTargetDrawingState();
        }
    }
    inline uint64_t pushViewportImpl(const Rect& rect) {
        // A pushed rectangle is relative to the current viewport, including a prior set.
        const auto size = targetLogicalSize();
        const auto& target = currentTarget();
        const float scale = targetPixelScale();
        const Vec2 origin = target.explicitViewport ? target.viewportLogicalOrigin :
            (target.viewport.active ? Vec2(target.viewport.x / scale, target.viewport.y / scale) : Vec2{});
        const Rect base(origin.x, origin.y, size.x, size.y);
        if (!validViewportRect(rect, base)) return 0;
        const auto token = pushViewportImpl();
        installViewport(rect, base);
        return token;
    }
    inline Rect normalizedViewportRect(const Rect& rect, const Vec2& size) {
        return Rect(rect.x * size.x, rect.y * size.y, rect.width * size.x, rect.height * size.y);
    }
}

inline void setViewport(const Rect& rect) {
    const auto base = internal::viewportBase();
    if (internal::validViewportRect(rect, base)) internal::installViewport(rect, base);
}
inline void setViewportNormalized(const Rect& rect) {
    const auto base = internal::viewportBase();
    setViewport(internal::normalizedViewportRect(rect, Vec2(base.width, base.height)));
}
inline void resetViewport() {
    const auto base = internal::viewportBase();
    setViewport(Rect(0, 0, base.width, base.height));
}
inline void pushViewport() { internal::pushViewportImpl(); }
inline void pushViewport(const Rect& rect) { internal::pushViewportImpl(rect); }
inline void pushViewportNormalized(const Rect& rect) {
    internal::pushViewportImpl(internal::normalizedViewportRect(rect, internal::targetLogicalSize()));
}
inline void popViewport() {
    auto& target = internal::currentTarget();
    if (target.viewportStack.empty()) {
        logWarning("Viewport") << "popViewport() called with an empty stack; state retained";
        return;
    }
    target.flushLayers();
    target.restoreViewport();
    if (sg_isvalid() && target.automaticScreenProjection && &target == &internal::currentWindowContext().swapchainTarget)
        internal::refreshWindowDrawingSize();
    if (sg_isvalid()) internal::applyTargetDrawingState();
}

class ViewportScope;
TC_LUA_SKIP [[nodiscard]] inline ViewportScope scopedViewport(const Rect& rect);
TC_LUA_SKIP [[nodiscard]] inline ViewportScope scopedViewport();
TC_LUA_SKIP [[nodiscard]] inline ViewportScope scopedViewportNormalized(const Rect& rect);
class [[nodiscard]] TC_LUA_SKIP ViewportScope {
public:
    ~ViewportScope() {
        if (!token_ || internal::frameworkShutdown()) return;
        // A stale scope must never pop another activation, frame, or push.
        if (&internal::currentWindowContext() != window_ || window_->currentTarget != target_ ||
            target_->activation != activation_ || target_->ownerId != ownerId_) return;
        auto& stack = target_->viewportStack;
        auto found = std::find_if(stack.begin(), stack.end(), [this](const auto& entry) { return entry.token == token_; });
        if (found == stack.end()) return;
        if (stack.back().token != token_)
            logWarning("Viewport") << "scope discarded unmatched viewport pushes";
        while (stack.back().token != token_) popViewport();
        popViewport();
    }
    ViewportScope(const ViewportScope&) = delete;
    ViewportScope& operator=(const ViewportScope&) = delete;
    ViewportScope(ViewportScope&&) = delete;
    ViewportScope& operator=(ViewportScope&&) = delete;
private:
    ViewportScope()
        : window_(&internal::currentWindowContext()), target_(&internal::currentTarget()),
          activation_(target_->activation), ownerId_(target_->ownerId), token_(internal::pushViewportImpl()) {}
    explicit ViewportScope(const Rect& rect)
        : window_(&internal::currentWindowContext()), target_(&internal::currentTarget()),
          activation_(target_->activation), ownerId_(target_->ownerId), token_(internal::pushViewportImpl(rect)) {}
    internal::WindowContext* window_;
    internal::RenderTarget* target_;
    uint64_t activation_, ownerId_, token_;
    friend ViewportScope scopedViewport(const Rect& rect);
    friend ViewportScope scopedViewport();
    friend ViewportScope scopedViewportNormalized(const Rect& rect);
};
TC_LUA_SKIP [[nodiscard]] inline ViewportScope scopedViewport(const Rect& rect) { return ViewportScope(rect); }
TC_LUA_SKIP [[nodiscard]] inline ViewportScope scopedViewport() { return ViewportScope(); }
TC_LUA_SKIP [[nodiscard]] inline ViewportScope scopedViewportNormalized(const Rect& rect) {
    return ViewportScope(internal::normalizedViewportRect(rect, internal::targetLogicalSize()));
}

// Public FOV entry points accept fov == 0 (orthographic) or 0 < fov < TAU/2.
namespace internal {
    inline bool validScreenFov(float fovRadians) {
        if (fovRadians == 0.0f || (fovRadians > 0.0f && fovRadians < HALF_TAU)) return true;
        static OnceGate warned;
        if (warned.isFirstTime()) {
            logWarning("ScreenFov") << "FOV out of range: needs 0 (orthographic) or 0 < fov < TAU/2 radians "
                "(0 < fov < 180 for the Deg functions). Call ignored.";
        }
        return false;
    }
}

// Set up projection with explicit viewport dimensions. FOV is in radians; 0 is orthographic.
inline void setupScreenFovWithSize(float fovRadians, float viewW, float viewH,
                                   float nearDist = 0.0f, float farDist = 0.0f) {
    if (!internal::validScreenFov(fovRadians)) return;
    internal::setupScreenFovWithSize(fovRadians, viewW, viewH, nearDist, farDist);
}

inline void setupScreenFovWithSizeDeg(float fovDeg, float viewW, float viewH,
                                      float nearDist = 0.0f, float farDist = 0.0f) {
    setupScreenFovWithSize(deg2rad(fovDeg), viewW, viewH, nearDist, farDist);
}

// Set up screen projection: 0 is orthographic; perspective uses 0 < fov < TAU/2 radians.
inline void setupScreenFov(float fovRadians, float nearDist = 0.0f, float farDist = 0.0f) {
    if (!internal::validScreenFov(fovRadians)) return;
    internal::setupScreenFov(fovRadians, nearDist, farDist);
}

inline void setupScreenFovDeg(float fovDeg, float nearDist = 0.0f, float farDist = 0.0f) {
    setupScreenFov(deg2rad(fovDeg), nearDist, farDist);
}

// Camera above viewport center, looking at Z=0. Default TAU/8 = 45 degrees; 0 is orthographic.
inline void setupScreenPerspective(float fovRadians = (TAU / 8.0f), float nearDist = 0.0f, float farDist = 0.0f) {
    setupScreenFov(fovRadians, nearDist, farDist);
}

inline void setupScreenPerspectiveDeg(float fovDeg = 45.0f, float nearDist = 0.0f, float farDist = 0.0f) {
    setupScreenPerspective(deg2rad(fovDeg), nearDist, farDist);
}

// Setup orthographic projection (2D mode, origin at top-left); readable setupScreenFov(0).
inline void setupScreenOrtho() {
    internal::setupScreenFov(0.0f);
}

// Default swapchain FOV in radians (0 = orthographic), applied at frame start.
inline void setDefaultScreenFov(float fovRadians) {
    if (!internal::validScreenFov(fovRadians)) return;
    internal::defaultScreenFov() = fovRadians;
}

// Default orthographic projection; readable setDefaultScreenFov(0).
inline void setDefaultScreenOrtho() {
    setDefaultScreenFov(0.0f);
}

inline float getDefaultScreenFov() {
    return internal::defaultScreenFov();
}

inline void setDefaultScreenFovDeg(float fovDeg) {
    setDefaultScreenFov(deg2rad(fovDeg));
}

inline float getDefaultScreenFovDeg() {
    return rad2deg(getDefaultScreenFov());
}

// Set/get near/far clip planes (0 = auto-calculate based on camera distance)
inline void setNearClip(float nearDist) {
    internal::nearClipOverride() = nearDist;
}

inline void setFarClip(float farDist) {
    internal::farClipOverride() = farDist;
}

inline float getNearClip() {
    return internal::nearClipOverride();
}

inline float getFarClip() {
    return internal::farClipOverride();
}

// ---------------------------------------------------------------------------
// Coordinate conversion (world <-> screen)
// ---------------------------------------------------------------------------

/// Convert world coordinate to screen coordinate
/// Returns Vec3: x, y = screen position (pixels from top-left), z = normalized depth [0, 1]
inline Vec3 worldToScreen(const Vec3& worldPos) {
    auto* target = internal::drawingApiTarget();
    if (!target) return {};
    const float scale = target->isFbo || internal::pixelPerfectMode() ? 1.0f : getDpiScale();
    if (scale <= 0) return {};
    float viewW = !target->explicitViewport ? target->camera.currentViewW : target->viewportLogicalSize.x;
    float viewH = !target->explicitViewport ? target->camera.currentViewH : target->viewportLogicalSize.y;
    if (viewW == 0) viewW = target->width / scale;
    if (viewH == 0) viewH = target->height / scale;
    if (viewW <= 0 || viewH <= 0) return {};

    // Transform world -> clip space
    Mat4 mvp = target->camera.currentProjectionMatrix * target->camera.currentViewMatrix;
    Vec4 clip = mvp * Vec4(worldPos.x, worldPos.y, worldPos.z, 1.0f);

    // Perspective division
    if (std::abs(clip.w) < 0.0001f) {
        return Vec3(0, 0, 0);  // Behind camera or at camera
    }
    Vec3 ndc(clip.x / clip.w, clip.y / clip.w, clip.z / clip.w);

    // NDC to screen coordinates (x, y are [-1, 1] under every convention)
    // Note: NDC Y is up (+1=top), screen Y is down (+Y=bottom), so flip Y
    float screenX = (ndc.x + 1.0f) * 0.5f * viewW;
    float screenY = (1.0f - ndc.y) * 0.5f * viewH;  // Flip Y for screen coordinates
    float depth = internal::depthFromNdcZ(ndc.z);   // convention-aware [0, 1] depth

    return Vec3(screenX, screenY, depth);
}

/// Convert screen coordinate to world coordinate on a specific Z plane
/// screenPos: screen position in pixels (from top-left)
/// worldZ: target Z plane (default = 0)
inline Vec3 screenToWorld(const Vec2& screenPos, float worldZ = 0.0f) {
    auto* target = internal::drawingApiTarget();
    if (!target) return {};
    const float scale = target->isFbo || internal::pixelPerfectMode() ? 1.0f : getDpiScale();
    if (scale <= 0) return {};
    float viewW = !target->explicitViewport ? target->camera.currentViewW : target->viewportLogicalSize.x;
    float viewH = !target->explicitViewport ? target->camera.currentViewH : target->viewportLogicalSize.y;
    if (viewW == 0) viewW = target->width / scale;
    if (viewH == 0) viewH = target->height / scale;
    if (viewW <= 0 || viewH <= 0) return {};

    // Screen to NDC (flip Y: screen Y is down, NDC Y is up)
    float ndcX = (screenPos.x / viewW) * 2.0f - 1.0f;
    float ndcY = 1.0f - (screenPos.y / viewH) * 2.0f;  // Flip Y

    // Create inverse MVP matrix
    Mat4 mvp = target->camera.currentProjectionMatrix * target->camera.currentViewMatrix;
    Mat4 invMvp = mvp.inverted();

    // Unproject two points: near plane and a middle point (mid instead of far
    // to avoid precision issues with large far clip). NDC z values depend on
    // the backend's clip-space convention.
    Vec4 nearClip = invMvp * Vec4(ndcX, ndcY, internal::ndcNearZ(), 1.0f);
    Vec4 midClip = invMvp * Vec4(ndcX, ndcY, internal::ndcMidZ(), 1.0f);

    // Perspective division (use smaller threshold for numerical stability)
    if (std::abs(nearClip.w) < 1e-7f || std::abs(midClip.w) < 1e-7f) {
        return Vec3(screenPos.x, screenPos.y, worldZ);
    }

    Vec3 nearPoint(nearClip.x / nearClip.w, nearClip.y / nearClip.w, nearClip.z / nearClip.w);
    Vec3 midPoint(midClip.x / midClip.w, midClip.y / midClip.w, midClip.z / midClip.w);

    // Find intersection with Z=worldZ plane
    Vec3 rayDir = midPoint - nearPoint;
    if (std::abs(rayDir.z) < 0.0001f) {
        // Ray is parallel to Z plane
        return Vec3(nearPoint.x, nearPoint.y, worldZ);
    }

    float t = (worldZ - nearPoint.z) / rayDir.z;
    return Vec3(
        nearPoint.x + rayDir.x * t,
        nearPoint.y + rayDir.y * t,
        worldZ
    );
}

// Disable 3D drawing mode (return to 2D ortho)
// Deprecated: use setupScreenOrtho() instead
[[deprecated("Use setupScreenOrtho() instead")]]
inline void disable3D() {
    setupScreenOrtho();
}

// ---------------------------------------------------------------------------
// Basic shape drawing (delegated to RenderContext)
// ---------------------------------------------------------------------------

// Rectangle (top-left coordinate + size)
inline void drawRect(Vec3 pos, Vec2 size) {
    ::trussc::internal::getDefaultContext().drawRect(pos, size);
}

inline void drawRect(Vec3 pos, float w, float h) {
    ::trussc::internal::getDefaultContext().drawRect(pos, w, h);
}

inline void drawRect(float x, float y, float w, float h) {
    ::trussc::internal::getDefaultContext().drawRect(x, y, w, h);
}

// Rounded rectangle (circular arc corners)
inline void drawRectRounded(Vec3 pos, Vec2 size, float radius) {
    ::trussc::internal::getDefaultContext().drawRectRounded(pos, size, radius);
}

inline void drawRectRounded(float x, float y, float w, float h, float radius) {
    ::trussc::internal::getDefaultContext().drawRectRounded(x, y, w, h, radius);
}

// Squircle rectangle (curvature-continuous corners, iOS-style)
inline void drawRectSquircle(Vec3 pos, Vec2 size, float radius) {
    ::trussc::internal::getDefaultContext().drawRectSquircle(pos, size, radius);
}

inline void drawRectSquircle(float x, float y, float w, float h, float radius) {
    ::trussc::internal::getDefaultContext().drawRectSquircle(x, y, w, h, radius);
}

// Superellipse inscribed in the rect (pos, size) — drop-in alternative to
// drawRectRounded. n morphs the shape (2=ellipse, 4=squircle, higher->rect);
// default n=5 approximates the Apple app-icon silhouette.
inline void drawSuperellipse(Vec3 pos, Vec2 size, float n = 5.0f) {
    ::trussc::internal::getDefaultContext().drawSuperellipse(pos, size, n);
}

inline void drawSuperellipse(float x, float y, float w, float h, float n = 5.0f) {
    ::trussc::internal::getDefaultContext().drawSuperellipse(x, y, w, h, n);
}

// Circle
inline void drawCircle(Vec3 center, float radius) {
    ::trussc::internal::getDefaultContext().drawCircle(center, radius);
}

inline void drawCircle(float cx, float cy, float radius) {
    ::trussc::internal::getDefaultContext().drawCircle(cx, cy, radius);
}

// Ellipse
inline void drawEllipse(Vec3 center, Vec2 radii) {
    ::trussc::internal::getDefaultContext().drawEllipse(center, radii);
}

inline void drawEllipse(Vec3 center, float rx, float ry) {
    ::trussc::internal::getDefaultContext().drawEllipse(center, rx, ry);
}

inline void drawEllipse(float cx, float cy, float rx, float ry) {
    ::trussc::internal::getDefaultContext().drawEllipse(cx, cy, rx, ry);
}

// Arc — see RenderContext::drawArc for semantics. Angles in radians.
inline void drawArc(Vec3 center, float radius, float angleBegin, float angleEnd) {
    ::trussc::internal::getDefaultContext().drawArc(center, radius, angleBegin, angleEnd);
}
inline void drawArc(float x, float y, float radius, float angleBegin, float angleEnd) {
    ::trussc::internal::getDefaultContext().drawArc(x, y, radius, angleBegin, angleEnd);
}

// Bezier — stroke-only. Cubic / quadratic / N-th order via overloading.
inline void drawBezier(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3) {
    ::trussc::internal::getDefaultContext().drawBezier(p0, p1, p2, p3);
}
inline void drawBezier(Vec3 p0, Vec3 p1, Vec3 p2) {
    ::trussc::internal::getDefaultContext().drawBezier(p0, p1, p2);
}
inline void drawBezier(const std::vector<Vec3>& controlPoints) {
    ::trussc::internal::getDefaultContext().drawBezier(controlPoints);
}

// Catmull-Rom curve — stroke-only. p1->p2 is the drawn segment, with
// p0/p3 acting as tangent influences. Same semantics as oF's drawCurve.
inline void drawCurve(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3) {
    ::trussc::internal::getDefaultContext().drawCurve(p0, p1, p2, p3);
}
// Chained Catmull-Rom through N points (open). Requires N >= 4.
inline void drawCurve(const std::vector<Vec3>& points) {
    ::trussc::internal::getDefaultContext().drawCurve(points);
}
// Chained Catmull-Rom with closed=true for a smooth wraparound loop.
inline void drawCurve(const std::vector<Vec3>& points, bool closed) {
    ::trussc::internal::getDefaultContext().drawCurve(points, closed);
}

// Line
inline void drawLine(Vec3 p1, Vec3 p2) {
    ::trussc::internal::getDefaultContext().drawLine(p1, p2);
}

inline void drawLine(float x1, float y1, float x2, float y2) {
    ::trussc::internal::getDefaultContext().drawLine(x1, y1, x2, y2);
}

inline void drawLine(float x1, float y1, float z1, float x2, float y2, float z2) {
    ::trussc::internal::getDefaultContext().drawLine(x1, y1, z1, x2, y2, z2);
}

// Triangle
inline void drawTriangle(Vec3 p1, Vec3 p2, Vec3 p3) {
    ::trussc::internal::getDefaultContext().drawTriangle(p1, p2, p3);
}

inline void drawTriangle(float x1, float y1, float x2, float y2, float x3, float y3) {
    ::trussc::internal::getDefaultContext().drawTriangle(x1, y1, x2, y2, x3, y3);
}

// Point
inline void drawPoint(Vec3 pos) {
    ::trussc::internal::getDefaultContext().drawPoint(pos);
}

inline void drawPoint(float x, float y) {
    ::trussc::internal::getDefaultContext().drawPoint(x, y);
}

// -----------------------------------------------------------------------
// Curve quality — see tcRenderContext.h for the full doc comment.
// -----------------------------------------------------------------------

inline void setCurveTolerance(float pixels) {
    ::trussc::internal::getDefaultContext().setCurveTolerance(pixels);
}
inline void setCurveResolution(int n) {
    ::trussc::internal::getDefaultContext().setCurveResolution(n);
}
inline float getCurveTolerance() {
    return ::trussc::internal::getDefaultContext().getCurveTolerance();
}
inline int getCurveResolution() {
    return ::trussc::internal::getDefaultContext().getCurveResolution();
}
inline CurveStyle::Mode getCurveMode() {
    return ::trussc::internal::getDefaultContext().getCurveMode();
}

// Legacy alias. Forwards to setCurveResolution to avoid double-warning;
// the deprecation marker fires at the user's call site.
// Will be removed in v1.0.0
[[deprecated("Use setCurveResolution(int), or setCurveTolerance(float) for adaptive quality. Will be removed in v1.0.0")]]
inline void setCircleResolution(int res) {
    ::trussc::internal::getDefaultContext().setCurveResolution(res);
}

[[deprecated("Use getCurveResolution() instead. Will be removed in v1.0.0")]]
inline int getCircleResolution() {
    return getCurveResolution();
}

// Check fill/stroke state
inline bool isFillEnabled() {
    return ::trussc::internal::getDefaultContext().isFillEnabled();
}

inline bool isStrokeEnabled() {
    return ::trussc::internal::getDefaultContext().isStrokeEnabled();
}

// ---------------------------------------------------------------------------
// Bitmap string drawing (delegated to RenderContext)
// ---------------------------------------------------------------------------

// Calculate text bounding box (UTF-8 + fullwidth aware). Same measurement as
// getBitmapStringWidth / getBitmapStringHeight, so it follows setBitmapLineHeight.
[[deprecated("Use getBitmapStringBBox() instead. Will be removed in v1.0.0")]]
inline void getBitmapStringBounds(const std::string& text, float& width, float& height) {
    const auto& ctx = ::trussc::internal::getDefaultContext();
    width  = ctx.getBitmapStringWidth(text);
    height = ctx.getBitmapStringHeight(text);
}

// ---------------------------------------------------------------------------
// Lazy font atlas allocation
// ---------------------------------------------------------------------------
// Ensures the bitmap font atlas exists and is at least `rows` cell-rows tall.
//
// Two paths:
//   - Size grew (tier promotion) or first allocation:
//     create a fresh sg_image. The old one is destroyed deferred (see
//     tcGpuDestroyQueue.h) so sokol_gl commands recorded earlier in the
//     frame keep their handles valid until the end-of-frame flush.
//   - Same size, contents changed (registerGlyph / updateGlyph):
//     reuse the image via staging copies. No destroy → no dangling
//     references in sokol_gl's deferred command queue. This makes per-frame
//     glyph updates (e.g. animated walker) practical.
//
// The image is created with `usage.copy_dst = true` so staging copies
// are allowed.
uint64_t getFrameCount(); // forward declaration; public update counter
inline void ensureFontAtlas(int rows) {
    if (rows <= 0) return;
    auto& atlas = internal::bitmapFontAtlas();
    if (!atlas.initialized) return;  // pipeline/sampler not ready yet

    // The atlas texture is fixed-width with a hard row cap (512x512 =
    // CELLS_PER_COL rows). generateAtlasPixels() clamps its buffer to that
    // cap, so the row count used for the texture height / upload size below
    // MUST be clamped identically — otherwise staging copies would read
    // past the end of the CPU pixel buffer (SIGBUS, issue #188). Glyphs
    // registered beyond capacity degrade gracefully: their cells are skipped
    // by generateAtlasPixels and they render as blanks.
    if (rows > bitmapfont::CELLS_PER_COL) {
        static OnceGate warned;
        if (warned.isFirstTime()) {
            logWarning("BitmapFont") << "Glyph atlas is full ("
                << bitmapfont::CELLS_PER_COL << " rows, "
                << bitmapfont::TOTAL_CELLS << " cells); glyphs registered "
                << "beyond capacity will not render.";
        }
        rows = bitmapfont::CELLS_PER_COL;
    }
    const uint64_t curRegistry = bitmapfont::internal::registryVersion();
    const bool sizeOk = atlas.atlasInitialized
                     && atlas.rows >= rows;
    const bool versionOk = atlas.version == curRegistry;
    if (sizeOk && versionOk) return;
    if (!sg_isvalid()) return;

    // Regenerate pixel buffer. Use the LARGER of `rows` and the currently
    // allocated rows so a same-size in-place update stays the same size.
    int effRows = sizeOk ? atlas.rows : rows;
    int height  = effRows * bitmapfont::CELL_H;
    unsigned char* pixels = bitmapfont::generateAtlasPixels(effRows);
    int dataBytes = bitmapfont::ATLAS_WIDTH * height * 4;

    bool uploaded = false;
    if (sizeOk) {
        // Keep the current image and version until the staging copy succeeds.
        sg_range data = {pixels, static_cast<size_t>(dataBytes)};
        uploaded = internal::uploadImageData(atlas.texture, data, 0, &atlas.uploadState);
    } else {
        sg_image_desc img_desc = {};
        img_desc.width  = bitmapfont::ATLAS_WIDTH;
        img_desc.height = height;
        img_desc.pixel_format = SG_PIXELFORMAT_RGBA8;
        img_desc.usage.copy_dst = true;
        sg_image texture = sg_make_image(&img_desc);

        sg_range data = {pixels, static_cast<size_t>(dataBytes)};
        uploaded = internal::uploadImageData(texture, data, 0, &atlas.uploadState);
        if (uploaded) {
            // Publish only a populated image. Earlier queued draws retain
            // the old handles until the end-of-frame flush.
            if (atlas.atlasInitialized) {
                internal::deferGpuDestroy(atlas.view);
                internal::deferGpuDestroy(atlas.texture);
            }
            sg_view_desc view_desc = {};
            view_desc.texture.image = texture;
            atlas.view = sg_make_view(&view_desc);
            atlas.texture = texture;
            atlas.rows = effRows;
            atlas.atlasInitialized = true;
        } else {
            sg_destroy_image(texture);
        }
    }

    delete[] pixels;
    if (uploaded) atlas.version = curRegistry;
}

// Grow the atlas to fit every glyph used by `text`. No-op if already large
// enough. Called automatically by drawBitmapString implementations.
inline void ensureFontAtlasForText(const std::string& text) {
    int needed = bitmapfont::textRequiredRows(text.data(), text.data() + text.size());
    if (needed > 0) ensureFontAtlas(needed);
}

// Draw bitmap string
// For the (x, y) forms scale, alignment and screenFixed are independent:
// screenFixed = true (default): fixed to screen (cancel rotation/scale); the
//                               glyphs are `scale` times their normal pixel size
// screenFixed = false: follow current matrix transformation (rotation/scale applied)
inline void drawBitmapString(const std::string& text, Vec3 pos, bool screenFixed = true) {
    ::trussc::internal::getDefaultContext().drawBitmapString(text, pos, screenFixed);
}

inline void drawBitmapString(const std::string& text, float x, float y, bool screenFixed = true) {
    ::trussc::internal::getDefaultContext().drawBitmapString(text, x, y, screenFixed);
}

// Draw bitmap string (with scale)
// The Vec3 form is a billboard whose size follows perspective (see RenderContext)
inline void drawBitmapString(const std::string& text, Vec3 pos, float scale) {
    ::trussc::internal::getDefaultContext().drawBitmapString(text, pos, scale);
}

inline void drawBitmapString(const std::string& text, float x, float y, float scale, bool screenFixed = true) {
    ::trussc::internal::getDefaultContext().drawBitmapString(text, x, y, scale, screenFixed);
}

// Draw bitmap string (with alignment)
inline void drawBitmapString(const std::string& text, Vec3 pos,
                              Direction h, Direction v, bool screenFixed = true) {
    ::trussc::internal::getDefaultContext().drawBitmapString(text, pos, h, v, screenFixed);
}

inline void drawBitmapString(const std::string& text, float x, float y,
                              Direction h, Direction v, bool screenFixed = true) {
    ::trussc::internal::getDefaultContext().drawBitmapString(text, x, y, h, v, screenFixed);
}

// Draw bitmap string (with scale and alignment)
inline void drawBitmapString(const std::string& text, float x, float y, float scale,
                              Direction h, Direction v, bool screenFixed = true) {
    ::trussc::internal::getDefaultContext().drawBitmapString(text, x, y, scale, h, v, screenFixed);
}

// Set text alignment
inline void setTextAlign(Direction h, Direction v) {
    ::trussc::internal::getDefaultContext().setTextAlign(h, v);
}

// Get current text alignment
inline Direction getTextAlignH() {
    return ::trussc::internal::getDefaultContext().getTextAlignH();
}

inline Direction getTextAlignV() {
    return ::trussc::internal::getDefaultContext().getTextAlignV();
}

// Set bitmap font line height (spacing for \n in drawBitmapString)
inline void setBitmapLineHeight(float h) {
    ::trussc::internal::getDefaultContext().setBitmapLineHeight(h);
}

// Get bitmap font line height (spacing for \n in drawBitmapString)
inline float getBitmapLineHeight() {
    return ::trussc::internal::getDefaultContext().getBitmapLineHeight();
}

// Get bitmap font character height (CELL_H = 16)
inline float getBitmapFontHeight() {
    return ::trussc::internal::getDefaultContext().getBitmapFontHeight();
}

// Get bitmap string width
inline float getBitmapStringWidth(const std::string& text) {
    return ::trussc::internal::getDefaultContext().getBitmapStringWidth(text);
}

// Get bitmap string height
inline float getBitmapStringHeight(const std::string& text) {
    return ::trussc::internal::getDefaultContext().getBitmapStringHeight(text);
}

// Get bitmap string bounding box
inline Rect getBitmapStringBBox(const std::string& text) {
    return ::trussc::internal::getDefaultContext().getBitmapStringBBox(text);
}

// Draw bitmap string with background highlight
inline void drawBitmapStringHighlight(const std::string& text, float x, float y,
                                       const Color& background = Color(0, 0, 0),
                                       const Color& foreground = Color(1, 1, 1)) {
    if (text.empty()) return;
    ensureFontAtlasForText(text);
    const auto& atlas = internal::bitmapFontAtlas();
    if (!atlas.atlasInitialized) return;

    // Isolate style: the highlight always wants a solid background and its own
    // colors. Without this an external noFill() would leave only the rect
    // outline, and the setColor(background) below would leak to the caller.
    pushStyle();
    fill();

    // Calculate text size
    const Rect textBox = getBitmapStringBBox(text);
    const float textWidth = textBox.width;
    const float textHeight = textBox.height;

    const float lineHeight = getBitmapLineHeight();
    const float exactHeight = textHeight;

    // Horizontal padding only (no vertical padding to prevent overlap with adjacent lines)
    const float paddingH = 4.0f;

    // Same offset as drawBitmapString (shared helper), so the box and the text agree
    const Vec2 offset = internal::bitmapAlignOffset(textWidth, textHeight, getTextAlignH(), getTextAlignV());
    const float offsetX = offset.x, offsetY = offset.y;

    // Convert the anchor to world coordinates, then align on screen (same rule
    // as the screen-fixed drawBitmapString: the offset does not go through the
    // matrix) and snap to whole pixels. The box below is placed from the
    // snapped position, so it stays on its text.
    Mat4 currentMat = getMatrix();
    float worldX = internal::snapToTargetPixel(currentMat.m[0]*x + currentMat.m[1]*y + currentMat.m[3] + offsetX);
    float worldY = internal::snapToTargetPixel(currentMat.m[4]*x + currentMat.m[5]*y + currentMat.m[7] + offsetY);

    // Switch to ortho projection (same coordinate system as drawBitmapString)
    sgl_matrix_mode_projection();
    sgl_push_matrix();
    internal::sglLoadProjection(internal::screen2DProjection(
        internal::currentWindowContext().currentTarget->camera.currentViewW, internal::currentWindowContext().currentTarget->camera.currentViewH));
    sgl_matrix_mode_modelview();
    sgl_push_matrix();
    sgl_load_identity();

    // Draw background rect (before text, same ortho coordinate system)
    internal::loadTemporaryPipeline(internal::activeFill2D());
    setColor(background);
    drawRect(worldX - paddingH, worldY, textWidth + paddingH * 2, exactHeight);

    // Draw text in foreground color
    internal::loadTemporaryPipeline(internal::activeFill2D());
    sgl_enable_texture();
    sgl_texture(atlas.view, atlas.sampler);

    sgl_begin_quads();
    sgl_c4f(foreground.r, foreground.g, foreground.b, foreground.a);
    const float charH = bitmapfont::CELL_H;
    const float tabW  = bitmapfont::CELL_W * 8.0f;
    float cursorX = worldX;
    float cursorY = worldY;

    {
        const char* p  = text.data();
        const char* pe = p + text.size();
        while (p < pe) {
            unsigned char b0 = (unsigned char)*p;
            if (b0 == '\n') { ++p; cursorX = worldX; cursorY += lineHeight; continue; }
            if (b0 == '\t') { ++p; cursorX += tabW; continue; }
            if (b0 < 32)    { ++p; continue; }
            uint32_t cp = bitmapfont::utf8Decode(p, pe);
            if (cp == 0) break;

            float u, v, u2, v2;
            bitmapfont::getCodepointTexCoord(cp, atlas.rows, u, v, u2, v2);
            float gw = (float)bitmapfont::codepointPixelWidth(cp);

            sgl_v2f_t2f(cursorX, cursorY, u, v);
            sgl_v2f_t2f(cursorX + gw, cursorY, u2, v);
            sgl_v2f_t2f(cursorX + gw, cursorY + charH, u2, v2);
            sgl_v2f_t2f(cursorX, cursorY + charH, u, v2);

            cursorX += gw;
        }
    }
    sgl_end();
    sgl_disable_texture();

    // Restore current blend pipeline (not default, which has blend disabled).
    internal::restoreCurrentPipeline();

    // Restore matrices
    sgl_pop_matrix();
    sgl_matrix_mode_projection();
    sgl_pop_matrix();
    sgl_matrix_mode_modelview();

    // Restore caller's style (color, fill/stroke, etc.)
    popStyle();
}

// ---------------------------------------------------------------------------
// Window control
// ---------------------------------------------------------------------------

// Set the title of the App token's Window or the sole open Window.
inline void setWindowTitle(const std::string& title) {
    if (internal::routeSetWindowTitleToWindow(title)) return;

}

// Set native chrome on the App token's Window or the sole open Window.
TC_PLATFORMS("macos,windows,linux") void setWindowAppearance(Appearance appearance);

// App callbacks use their Window; other callers need exactly one open Window.
const std::string& getWindowTitle();
bool isWindowOccluded();

// Keep drawing hidden windows for Spout / Syphon / NDI or recording.
// Sets every existing window and the default for new windows (initially false).
// Screen output while hidden is up to the OS; no effect on iOS/Android.
void setDrawWhileHidden(bool allow);

// Continue updates while hidden: desktop default true, iOS/Android default false.
// Sets every existing window and the default for new windows, independently of draw.
// Android background updates must avoid GPU work; iOS background ticks are not supported.
void setUpdateWhileHidden(bool allow);

// Opt in to Android's mediaPlayback foreground service while the app is visible.
// Does not request notification permission or acquire a wake lock.
void setAndroidForegroundService(bool enabled);

// ---------------------------------------------------------------------------
// Cursor
// ---------------------------------------------------------------------------

enum class Cursor {
    Default     = SAPP_MOUSECURSOR_DEFAULT,
    Arrow       = SAPP_MOUSECURSOR_ARROW,
    IBeam       = SAPP_MOUSECURSOR_IBEAM,
    Crosshair   = SAPP_MOUSECURSOR_CROSSHAIR,
    Hand        = SAPP_MOUSECURSOR_POINTING_HAND,
    ResizeEW    = SAPP_MOUSECURSOR_RESIZE_EW,
    ResizeNS    = SAPP_MOUSECURSOR_RESIZE_NS,
    ResizeNWSE  = SAPP_MOUSECURSOR_RESIZE_NWSE,
    ResizeNESW  = SAPP_MOUSECURSOR_RESIZE_NESW,
    ResizeAll   = SAPP_MOUSECURSOR_RESIZE_ALL,
    NotAllowed  = SAPP_MOUSECURSOR_NOT_ALLOWED,
    // Custom cursor slots (must call bindCursorImage first)
    Custom0     = SAPP_MOUSECURSOR_CUSTOM_0,
    Custom1     = SAPP_MOUSECURSOR_CUSTOM_1,
    Custom2     = SAPP_MOUSECURSOR_CUSTOM_2,
    Custom3     = SAPP_MOUSECURSOR_CUSTOM_3,
    Custom4     = SAPP_MOUSECURSOR_CUSTOM_4,
    Custom5     = SAPP_MOUSECURSOR_CUSTOM_5,
    Custom6     = SAPP_MOUSECURSOR_CUSTOM_6,
    Custom7     = SAPP_MOUSECURSOR_CUSTOM_7,
    Custom8     = SAPP_MOUSECURSOR_CUSTOM_8,
    Custom9     = SAPP_MOUSECURSOR_CUSTOM_9,
    Custom10    = SAPP_MOUSECURSOR_CUSTOM_10,
    Custom11    = SAPP_MOUSECURSOR_CUSTOM_11,
    Custom12    = SAPP_MOUSECURSOR_CUSTOM_12,
    Custom13    = SAPP_MOUSECURSOR_CUSTOM_13,
    Custom14    = SAPP_MOUSECURSOR_CUSTOM_14,
    Custom15    = SAPP_MOUSECURSOR_CUSTOM_15,
};

// Cursor shape, visibility and custom images are app-wide native state.
inline void showCursor() {
    if (!sapp_isvalid()) return;
    sapp_show_mouse(true);
}
inline void hideCursor() {
    if (!sapp_isvalid()) return;
    sapp_show_mouse(false);
}
inline void setCursor(Cursor cursor) {
    if (!sapp_isvalid()) return;
    sapp_set_mouse_cursor((sapp_mouse_cursor)cursor);
}
inline Cursor getCursor() {
    return (Cursor)sapp_get_mouse_cursor();
}

// Bind a custom RGBA image to a cursor slot
// pixels: RGBA 8-bit data (width * height * 4 bytes)
inline void bindCursorImage(Cursor cursor, int width, int height,
                            const unsigned char* pixels,
                            int hotspotX = 0, int hotspotY = 0) {
    if (!sapp_isvalid()) return;
    sapp_image_desc desc = {};
    desc.width = width;
    desc.height = height;
    desc.pixels.ptr = pixels;
    desc.pixels.size = (size_t)(width * height * 4);
    desc.cursor_hotspot_x = hotspotX;
    desc.cursor_hotspot_y = hotspotY;
    sapp_bind_mouse_cursor_image((sapp_mouse_cursor)cursor, &desc);
}

// Image overload of bindCursorImage is defined after tcImage.h include (see below)

// Unbind a custom cursor image, restoring the default system cursor for that slot
inline void unbindCursorImage(Cursor cursor) {
    if (!sapp_isvalid()) return;
    sapp_unbind_mouse_cursor_image((sapp_mouse_cursor)cursor);
}

// ---------------------------------------------------------------------------
// Clipboard
// ---------------------------------------------------------------------------

// Copy string to clipboard
inline void setClipboardString(const std::string& text) {
    sapp_set_clipboard_string(text.c_str());
}

// Get string from clipboard
inline std::string getClipboardString() {
    const char* str = sapp_get_clipboard_string();
    return str ? str : "";
}

// Change window size (specify in size corresponding to coordinate system)
// pixelPerfect=true: specify in framebuffer size
// pixelPerfect=false: specify in logical size
// Desktop geometry requests are ignored with one Notice while fullscreen
// or during macOS fullscreen transitions.
inline void setWindowSize(int width, int height) {
    if (internal::pixelPerfectMode()) internal::routeSetWindowPixelSizeToWindow(width, height);
    else internal::routeSetWindowSizeToWindow(width, height, internal::WindowGeometryCall::GlobalSize);
}

// Fullscreen follows the App token or sole open Window. Native binding
// operations address that Window throughout entering/exiting animations.
// isFullscreen() reports native state; geometry also waits for transitions.

// Enter / leave fullscreen.
inline void setFullscreen(bool full) {
    if (internal::routeSetFullscreenToWindow(full)) return;
}

// Get fullscreen state (of the current window's context).
inline bool isFullscreen() {
    bool out = false;
    if (internal::routeIsFullscreenFromWindow(out)) return out;
    return false;
}

// Toggle fullscreen.
inline void toggleFullscreen() {
    if (internal::routeToggleFullscreenToWindow()) return;
}

// ---------------------------------------------------------------------------
// Orientation control (iOS only, no-op on other platforms)
// ---------------------------------------------------------------------------
enum class TC_PLATFORMS("android,ios") Orientation : uint32_t {
    Portrait            = (1 << 1),  // UIInterfaceOrientationMaskPortrait
    PortraitUpsideDown  = (1 << 2),  // UIInterfaceOrientationMaskPortraitUpsideDown
    LandscapeLeft       = (1 << 4),  // UIInterfaceOrientationMaskLandscapeLeft
    LandscapeRight      = (1 << 3),  // UIInterfaceOrientationMaskLandscapeRight
    Landscape           = LandscapeLeft | LandscapeRight,
    All                 = Portrait | PortraitUpsideDown | LandscapeLeft | LandscapeRight,
    AllButUpsideDown    = Portrait | LandscapeLeft | LandscapeRight,
};

inline Orientation operator|(Orientation a, Orientation b) {
    return static_cast<Orientation>(static_cast<uint32_t>(a) | static_cast<uint32_t>(b));
}

inline Orientation operator&(Orientation a, Orientation b) {
    return static_cast<Orientation>(static_cast<uint32_t>(a) & static_cast<uint32_t>(b));
}

// Set supported orientations.
// iOS:     UIInterfaceOrientationMask via sokol_app
// Android: Activity.setRequestedOrientation via JNI
// Desktop / Web: no-op
// (Implementation lives in core/platform/<plat>/tcPlatform_<plat>.{cpp,mm})
TC_PLATFORMS("android,ios") void setOrientation(Orientation mask);

// ---------------------------------------------------------------------------
// Window information (size corresponding to coordinate system)
// ---------------------------------------------------------------------------

// Get window width (size corresponding to coordinate system)
inline int getWindowWidth() {
    if (internal::pixelPerfectMode()) {
        return getFramebufferWidth();  // Framebuffer size
    }
    return internal::framebufferToLogical(getFramebufferWidth(), getDpiScale());  // Logical size
}

// Get window height (size corresponding to coordinate system)
inline int getWindowHeight() {
    if (internal::pixelPerfectMode()) {
        return getFramebufferHeight();  // Framebuffer size
    }
    return internal::framebufferToLogical(getFramebufferHeight(), getDpiScale());  // Logical size
}

// Get window size as Vec2
inline Vec2 getWindowSize() {
    return Vec2(static_cast<float>(getWindowWidth()), static_cast<float>(getWindowHeight()));
}

// Aspect ratio (of the CURRENT window's framebuffer, like getWindowWidth/Height)
inline float getAspectRatio() {
    auto* context = internal::findWindowApiContext();
    if (!context) return 0;
    const auto dimensions = internal::windowDimensions(*context);
    return dimensions.fbHeight > 0 ? float(dimensions.fbWidth) / dimensions.fbHeight : 0;
}

// ---------------------------------------------------------------------------
// Time
// ---------------------------------------------------------------------------

// Non-inline: Host/Guest share the same state on Windows hot-reload
double getElapsedTime();
double getFrameElapsedTime();
uint64_t getUpdateCount();
uint64_t getDrawCount();
uint64_t getFrameCount();
double getDeltaTime();
double getFrameRate();

// ---------------------------------------------------------------------------
// Sokol memory tracking
// ---------------------------------------------------------------------------

// Get total bytes allocated by sokol libraries
inline int getSokolMemoryBytes() { return smemtrack_info().num_bytes; }

// Get number of active allocations in sokol libraries
inline int getSokolMemoryAllocs() { return smemtrack_info().num_allocs; }

// Release sokol_gl vertex/command buffers to free memory.
// Buffers are automatically re-allocated on the next draw call.
// Call between frames when you know the next frame will use fewer vertices.
inline void releaseSglBuffers() {
    auto* resolved = internal::findWindowApiContext();
    if (!resolved) return;
    auto& window = *resolved;
    const auto& target = window.swapchainTarget;
    if (window.targetStack.size() > 1 || target.inPass || target.passStartedThisFrame || target.openShaderScopes ||
        !target.deferredShaderDraws.empty() || !target.deferredPbrDraws.empty() || !target.deferredPointDraws.empty() ||
        sgl_tc_context_has_pending_draws(target.resources().context)) {
        logWarning("RenderTarget") << "releaseSglBuffers deferred: target still owns recorded work";
        return;
    }
    sgl_tc_context_release_buffers(target.resources().context);
}

// ---------------------------------------------------------------------------
// Mouse state (global / window coordinates)
// ---------------------------------------------------------------------------
// getGlobalMouseX/Y, getGlobalPMouseX/Y live in tc/app/tcMouseGlobal.h.

// Is mouse button pressed
inline bool isMousePressed() {
    auto* ctx = internal::findWindowApiContext();
    return ctx && ctx->mousePressed;
}

// Last pressed mouse button; None when no button or context is active.
inline MouseButton getMouseButton() {
    auto* ctx = internal::findWindowApiContext();
    return ctx && ctx->mouseButton >= 0 ? static_cast<MouseButton>(ctx->mouseButton) : MouseButton::None;
}

// Is specific key currently pressed
inline bool isKeyPressed(int key) {
    auto* ctx = internal::findWindowApiContext();
    return ctx && ctx->keysPressed.count(key) > 0;
}

// "Either-side" modifier checks. Return true while either the left or
// right variant is held. Safe to call from setup / update / draw / any
// event handler — they just read the global key-state set.
// (Uses raw SAPP_KEYCODE_* here because the KEY_LEFT_SHIFT et al aliases
// are defined further down in this header.)
inline bool isShiftPressed()   { return isKeyPressed(SAPP_KEYCODE_LEFT_SHIFT)   || isKeyPressed(SAPP_KEYCODE_RIGHT_SHIFT); }
inline bool isControlPressed() { return isKeyPressed(SAPP_KEYCODE_LEFT_CONTROL) || isKeyPressed(SAPP_KEYCODE_RIGHT_CONTROL); }
inline bool isAltPressed()     { return isKeyPressed(SAPP_KEYCODE_LEFT_ALT)     || isKeyPressed(SAPP_KEYCODE_RIGHT_ALT); }
inline bool isSuperPressed()   { return isKeyPressed(SAPP_KEYCODE_LEFT_SUPER)   || isKeyPressed(SAPP_KEYCODE_RIGHT_SUPER); }

// getMouseX/Y, getMousePos, getGlobalMousePos live in tc/app/tcMouseGlobal.h.

// ---------------------------------------------------------------------------
// Touch-as-mouse mapping
// When enabled, the first touch point is also delivered as mouse events.
// Useful for running desktop apps (that use mousePressed) on mobile unchanged.
// Default: ON everywhere. Call setTouchAsMouse(false) in setup() to opt out.
// ---------------------------------------------------------------------------
inline void setTouchAsMouse(bool enabled) { internal::touchAsMouse() = enabled; }
inline bool getTouchAsMouse() { return internal::touchAsMouse(); }

// ---------------------------------------------------------------------------
// System Information
// ---------------------------------------------------------------------------

// Get graphics backend name
inline std::string getBackendName() {
    switch (sg_query_backend()) {
        case SG_BACKEND_GLCORE: return "OpenGL";
        case SG_BACKEND_GLES3: return "OpenGL ES 3";
        case SG_BACKEND_D3D11: return "D3D11";
        case SG_BACKEND_METAL_IOS: return "Metal (iOS)";
        case SG_BACKEND_METAL_MACOS: return "Metal (macOS)";
        case SG_BACKEND_METAL_SIMULATOR: return "Metal (Simulator)";
        case SG_BACKEND_WGPU: return "WebGPU";
        default: return "Unknown";
    }
}

// Get process resident memory in bytes (the getMemoryUsage() value before v0.9).
inline size_t getResidentMemoryUsage() {
#if defined(__APPLE__)
    mach_task_basic_info info;
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t)&info, &count) == KERN_SUCCESS) {
        return info.resident_size;
    }
    return 0;
#elif defined(_WIN32)
    PROCESS_MEMORY_COUNTERS pmc;
    if (GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
        return pmc.WorkingSetSize;
    }
    return 0;
#elif defined(__linux__)
    // Read from /proc/self/status
    std::ifstream status("/proc/self/status");
    std::string line;
    while (std::getline(status, line)) {
        if (line.substr(0, 6) == "VmRSS:") {
            size_t kb = 0;
            std::sscanf(line.c_str(), "VmRSS: %zu", &kb);
            return kb * 1024;
        }
    }
    return 0;
#else
    return 0;
#endif
}

// Get private process memory in bytes; zero means unavailable.
inline size_t getMemoryUsage() {
#if defined(__APPLE__)
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &count) == KERN_SUCCESS) {
        return info.phys_footprint;
    }
#elif defined(_WIN32)
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(),
                             reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        return pmc.PrivateUsage;
    }
#elif (defined(__linux__) || defined(__ANDROID__)) && !defined(__EMSCRIPTEN__)
    std::ifstream status("/proc/self/status");
    std::string line;
    while (std::getline(status, line)) {
        if (line.compare(0, 8, "RssAnon:") != 0) continue;
        size_t kb = 0;
        if (std::sscanf(line.c_str(), "RssAnon: %zu", &kb) == 1) return kb * 1024;
        break;
    }
#endif
    return 0;
}

// ---------------------------------------------------------------------------
// Resource Counters (for debugging)
// ---------------------------------------------------------------------------
// Defined in tcGlobal.cpp, one per process: the objects a Windows hot reload
// guest creates count in the same totals as the host's, and getNodeCount() in
// either reads them all. The constructors and destructors bump them.
namespace internal {
    std::atomic<size_t>& nodeCount();
    std::atomic<size_t>& textureCount();
    std::atomic<size_t>& fboCount();
}

inline size_t getNodeCount() { return internal::nodeCount().load(); }
inline size_t getTextureCount() { return internal::textureCount().load(); }
inline size_t getFboCount() { return internal::fboCount().load(); }

// ---------------------------------------------------------------------------
// Loop Architecture (Decoupled Update/Draw)
// ---------------------------------------------------------------------------

// Special FPS values (exposed to user)
constexpr float VSYNC = internal::VSYNC;              // Sync to monitor refresh rate
// Input events do not request a redraw; call redraw() from input handlers.
constexpr float EVENT_DRIVEN = internal::EVENT_DRIVEN; // Only on redraw() call

// FPS settings structure
struct FpsSettings {
    float updateFps;       // VSYNC(-1), EVENT_DRIVEN(0), or fixed fps
    float drawFps;         // VSYNC(-1), EVENT_DRIVEN(0), or fixed fps
    float actualVsyncFps;  // Actual monitor refresh rate (0 if unknown)
    bool synced;           // true = update/draw in sync (1:1)
};

// --- Current-window FPS API ---

namespace internal {
// Restart the current window's update and/or draw timing after a real mode change
// (#228), so the new mode does not replay the time spent in the previous one.
// The timestamps re-base at the next frame, and each accumulator is seeded
// with one interval: that frame runs one fixed update step / draws (the switch
// doesn't cost a frame), and the new phase starts there.
//
// The measured delta (VSYNC / setFps() modes) must not replay the previous
// mode either, but must keep the time that really belongs to the new one:
// - Switched between updates (a key handler, draw(), runOnMainThread work):
//   the baseline moves to the switch, so the first update of the new mode
//   reports the time since the switch (not an hour of EVENT_DRIVEN idle,
//   but the wait for the first redraw() after it). Once the loop runs, this
//   also sets the first baseline when there is none yet (setup() running in
//   the first draw() of an EVENT_DRIVEN update).
// - Switched inside an update: the baseline stays at that update's start,
//   so the next update counts all of it, including work done before the
//   call (setup() { callAfter(3.0); load 4 s; setFps(60); } still fires the
//   timer right after the load).
// - Before the loop runs there is no baseline; the first update uses
//   sokol's estimate.
// A switch to a measured mode inside a fixed-Hz step also ends that step's
// fixed-step mark, so a timer created later in the step counts from its
// creation. A changed update mode also ends the remaining old steps of a
// fixed-Hz frame when the switch comes from inside update()
// (runIndependentUpdates checks the timestamp flag).
inline void restartLoopTiming(WindowContext& wctx, bool update, bool draw) {
    auto& loop = wctx.loop;
    if (update) {
        loop.lastUpdateTimeInitialized = false;
        const bool fixedStep = !loop.updateSyncedToDraw && loop.updateTargetFps > 0.0f;
        if ((!wctx.inUpdate || wctx.inCallbackClock) &&
            (wctx.mainUpdateCallTimeInitialized || wctx.frameUptimeSampled)) {
            wctx.mainUpdateCallTime = windowClockNow();
            wctx.mainUpdateCallTimeInitialized = true;
        }
        if (!fixedStep) wctx.fixedStepUpdate = false;
        loop.updateAccumulator = fixedStep ? 1.0 / loop.updateTargetFps : 0.0;
    }
    if (draw) {
        loop.lastDrawTimeInitialized = false;
        loop.drawAccumulator = (loop.drawTargetFps > 0.0f) ? 1.0 / loop.drawTargetFps : 0.0;
    }
}
} // namespace internal

// Set FPS (update and draw synchronized, 1:1)
// Acts on the current window (inside a window's callbacks, that window).
// VSYNC: sync to monitor refresh rate
// EVENT_DRIVEN: only on redraw() call
// > 0: fixed fps
namespace internal {
inline void setFpsForContext(internal::WindowContext& context, float fps) {
    // Only a real change restarts the timing: re-applying the current rate
    // (setFps(guiValue) every frame) must not skip frames.
    auto& loop = context.loop;
    const bool updateChanged = !loop.updateSyncedToDraw || loop.updateTargetFps != fps;
    const bool drawChanged = loop.drawTargetFps != fps;
    if (!updateChanged && !drawChanged) return;
    loop.updateTargetFps = fps;
    loop.drawTargetFps = fps;
    loop.updateSyncedToDraw = true;
    internal::restartLoopTiming(context, updateChanged, drawChanged);
}
}
inline void setFps(float fps) {
    if (auto* context = internal::findWindowApiContext()) internal::setFpsForContext(*context, fps);
}

// Set independent FPS for update and draw (not synchronized)
// Each loop runs at its own rate, may cause timing variations.
// Acts on the current window (inside a window's callbacks, that window).
// Use Window::setIndependentFps to target a particular window from anywhere.
namespace internal {
inline void setIndependentFpsForContext(internal::WindowContext& context, float updateFps, float drawFps) {
    // Only a real change restarts the timing (per loop): re-applying the
    // current rates every frame must not starve update or skip draws, and
    // changing only the draw rate leaves the update's phase alone.
    auto& loop = context.loop;
    const bool updateChanged = loop.updateSyncedToDraw || loop.updateTargetFps != updateFps;
    const bool drawChanged = loop.drawTargetFps != drawFps;
    if (!updateChanged && !drawChanged) return;
    loop.updateTargetFps = updateFps;
    loop.drawTargetFps = drawFps;
    loop.updateSyncedToDraw = false;
    internal::restartLoopTiming(context, updateChanged, drawChanged);
}
}
inline void setIndependentFps(float updateFps, float drawFps) {
    if (auto* context = internal::findWindowApiContext()) internal::setIndependentFpsForContext(*context, updateFps, drawFps);
}

// Cap on the fixed-rate update steps run in one frame (setIndependentFps with
// an update rate) or in one runHeadlessApp loop pass. More are pending after
// a stall, when update() is slower than its own rate, or when the update rate
// is more than this many times the display rate; the time beyond the cap is
// dropped with one warning per stall instead of replayed. Default 10. 0 or less
// removes the cap: every step runs (e.g. a deterministic simulation), at the
// cost of a freeze while a long stall is replayed, and of frames (or
// headless passes) that grow longer and longer while update() is slower than
// its own rate.
// Non-inline (tcGlobal.cpp): the hot-reload Host and Guest share the setting.
void setMaxUpdateSteps(int steps);
int getMaxUpdateSteps();

// Get current FPS settings
inline FpsSettings getFpsSettings() {
    auto* resolved = internal::findWindowApiContext();
    if (!resolved) return {};
    const auto& loop = resolved->loop;
    FpsSettings settings;
    settings.updateFps = loop.updateTargetFps;
    settings.drawFps = loop.drawTargetFps;
    settings.synced = loop.updateSyncedToDraw;

    // Get actual VSync frequency (approximate from frame duration when VSYNC)
    if (loop.updateTargetFps == internal::VSYNC ||
        loop.drawTargetFps == internal::VSYNC) {
        double dt = resolved->tickDuration;

        settings.actualVsyncFps = (dt > 0.0) ? static_cast<float>(1.0 / dt) : 0.0f;
    } else {
        settings.actualVsyncFps = 0.0f;
    }

    return settings;
}

// Get current actual FPS (measured update rate over the last 10 frames; in
// fixed-Hz update mode the measured rate, not the configured one).
// Alias for getFrameRate() with clearer naming
inline float getFps() {
    return static_cast<float>(getFrameRate());
}

// Request redraw (used when auto-draw is stopped).
// In EVENT_DRIVEN mode, mouse/keyboard input does not request a redraw.
// Call this from input handlers when the visible content changes.
// count: number of draws (max value is used when called multiple times)
// Acts on the current window.
inline void redraw(int count = 1) {
    auto* resolved = internal::findWindowApiContext();
    if (!resolved) return;
    auto& loop = resolved->loop;
    if (count > loop.redrawCount) {
        loop.redrawCount = count;
    }
}

// Request process exit with an exit code. Every Runtime/App listener may veto
// it (events().exitRequested). The single exit entry point, windowed or headless.
inline void exitApp(int code = 0) {
    internal::requestNormalQuit("exit-app", code);
}

// Deprecated alias of exitApp().
[[deprecated("Use exitApp() instead. Will be removed in v1.0.0")]]
inline void requestExitApp() {
    exitApp();
}

// ---------------------------------------------------------------------------
// Screenshot
// ---------------------------------------------------------------------------

namespace internal {
#if defined(__APPLE__)
    // A completed GPU readback the consumer copies into ITS OWN destination,
    // with a single getBytes and no intermediate buffer. Lets the screen recorder
    // read straight into the encoder's CVPixelBuffer (BGRA, no swap) and
    // screenshots read into a Pixels buffer (RGBA). `staging` is the bridged
    // id<MTLTexture>, valid only for the duration of the completion callback.
    struct CaptureReadback {
        void* staging = nullptr;   // id<MTLTexture> (bridged, not retained here)
        int   width = 0;
        int   height = 0;
        bool  isRGB10A2 = false;
        // Copy the readback into dst (dstStride bytes per row). wantRGBA=false
        // keeps native BGRA8 order (matches the encoder's CVPixelBuffer);
        // wantRGBA=true yields RGBA8 (for Pixels / screenshots).
        RecorderFrameLayout getLayout() const;
        bool readInto(unsigned char* dst, size_t dstStride, size_t capacity, bool wantRGBA) const;
    };

    // macOS: asynchronous window capture. Issues the GPU readback blit and
    // returns immediately; `completion` runs later (on a Metal background thread)
    // with a CaptureReadback once the GPU finishes — no per-frame
    // waitUntilCompleted stall. Returns false if there is no frame to capture.
    // (Implemented in platform/mac/tcPlatform_mac.mm; captureWindow() is just
    // this plus an inline wait.)
    //
    // `pool` (optional) keeps the staging textures for reuse: a capture takes a
    // free one, and its completion returns it after the callback has read it,
    // so no texture is reused while a readback still uses it (#361). The pool
    // holds as many textures as captures in flight. Without a pool, each
    // capture allocates its own.
    struct CaptureStagingPool;
    std::shared_ptr<CaptureStagingPool> makeCaptureStagingPool();
    bool captureWindowAsync(
        const std::function<void(const CaptureReadback&)>& completion,
        const std::shared_ptr<CaptureStagingPool>& pool = nullptr,
        const std::function<void()>& finished = {});
#endif
}

// Read this window's screen into Pixels. What is captured depends on when called.
// - update(), setup(), and other phases outside a frame/afterFrame: false, with
//   one Warning per window pointing to events().afterFrame or saveScreenshot().
//   An open GPU pass/Fbo alone does not count as a frame (synced update runs
//   after beginFrame). The current window's innermost AppEntry guard defines
//   the phase: Draw spans app/tree drawing through present()/onRender; AfterFrame
//   spans the framework's afterFrame notification. Nested other entries override it.
// - draw(): submit/read the frame so far. ImGui, child nodes drawn later and
//   later overlays are not included. Slow; intended for debugging. On macOS,
//   the capture completion wait is limited to 10 s for a hung GPU.
// - events().afterFrame listener: read the full finished frame, including ImGui.
// Drawing to the screen inside afterFrame doesn't appear (it lands under the
// next frame's clear()); there, only read, or render into an Fbo.
// Use saveScreenshot() for files and Fbo::readPixels() for Fbo contents;
// grabScreen never reads an active Fbo.
// Keep an EventListener member alive, for example:
//   EventListener captureListener;
//   bool captureRequested = true;
//   void setup() override {
//       captureListener = events().afterFrame.listen([this] {
//           if (captureRequested) { Pixels pixels; grabScreen(pixels); captureRequested = false; }
//       });
//   }
// One call costs about 3–7 ms on desktop GPUs and about 15 ms on a Raspberry Pi
// at 720p, mostly waiting for the GPU, so reading less doesn't make it much
// cheaper; prefer calling on demand rather than every frame.
// Web: synchronous readback is not implemented; returns false and warns once.
TC_PLATFORMS("macos,windows,linux,ios,android") inline bool grabScreen(Pixels& outPixels) {
    if (!internal::getDefaultContext().admitScreenCapture()) return false;
    return captureWindow(outPixels);
}

namespace internal {
    // Capture every path queued by saveScreenshot() on the CURRENT window's
    // queue (WindowContext::pendingScreenshotPaths). Requests appended during
    // the drain remain queued for the next drain. The common host tick calls
    // this after the complete afterFrame notification, while that window's
    // context and lastSwapchainDrawable are current, for main and secondaries
    // on every rendering backend. Failures log via logError.
    // Each window also answers the MCP requests aimed at it here
    // (tc_get_screenshot / tc_save_screenshot with a window index): only
    // inside its own tick is its drawable the one a readback sees (#243).
    inline void drainPendingScreenshots() {
        auto& ctx = currentWindowContext();
        auto& queue = ctx.pendingScreenshotPaths;
        // Snapshot before any stage that can log: saves queued from a callback
        // during this drain wait for the next one.
        const size_t count = queue.size();
        #ifndef __EMSCRIPTEN__
        mcp::internal::drainDeferredResponses(ctx.deferredResponseTarget, true, windowClockNow(), false);
        #endif
        captureScreenshots(ctx.asyncScreenshots);
        if (count == 0) return;
        for (size_t i = 0; i < count && i < queue.size(); ++i) {
            // Logging callbacks may append without invalidating the local path.
            auto path = std::move(queue[i]);
            captureWindowToFile(path);
        }
        queue.erase(queue.begin(), queue.begin() + std::min(count, queue.size()));
    }
}

namespace internal {
// App-authored captures use their existing queue. External requests use MCP's
// admitted deferral path instead.
inline bool queueScreenshot(const std::filesystem::path& path) {
    auto* resolvedContext = findWindowApiContext();
    if (!resolvedContext) return false;
    std::filesystem::path resolved;
#ifdef __EMSCRIPTEN__
    auto name = internal::resolveScreenshotDownloadName(path);
    if (!internal::prepareOutputPath(name, resolved, "Screenshot", true)) return false;
#else
    if (path.empty()) {
        internal::reportSaveFailure(internal::saveFailure(getDataPath(path), "No file name in path"), "Screenshot");
        return false;
    }
    const auto destination = internal::resolveScreenshotPath(path);
    if (!internal::prepareOutputPath(destination, resolved, "Screenshot")) return false;
#endif

    resolvedContext->pendingScreenshotPaths.push_back(std::move(resolved));
    resolvedContext->loop.redrawCount = std::max(resolvedContext->loop.redrawCount, 1);
    return true;
}
} // namespace internal

// Save a screenshot of the current frame to a file. Safe to call from anywhere
// (setup/update/draw/event handlers): the actual capture is deferred to just
// after present() and the complete events().afterFrame notification. A request
// queued by an afterFrame listener captures that same finished frame. It always
// grabs the fully-rendered frame — no black
// captures on Linux when called inside draw().
//
// Returns true if the destination was prepared and the capture was queued;
// false if the destination is inside the app bundle (with an Error naming
// getUserDataPath()) or the parent directory could not be created (e.g. no write
// permission). The rare failure of the deferred write itself (permission/disk
// after the directory check) is reported via logError("Screenshot").
// Relative paths resolve against the data path. The format comes from the
// extension (case-insensitive): png/jpg/jpeg/bmp; macOS also writes tiff/tif/gif,
// Windows also tga. Unsupported or missing extensions append .png and warn
// with the actual destination and supported formats.
//
// Web: queue a canvas download (PNG/JPEG). Only the filename is used; an empty
// name gets a timestamped default. Returns true when queued; encoded output is
// handed to the browser (disk completion is not observable). Later failures
// (including a tainted canvas) are logged. The browser may ask for permission
// to allow multiple downloads.
inline bool saveScreenshot(const std::filesystem::path& path) {
    return internal::queueScreenshot(path);
}

// ---------------------------------------------------------------------------
// Math utilities (provided by tcMath.h)
// ---------------------------------------------------------------------------
// Vec2, Vec3, Vec4, Mat3, Mat4, lerp, clamp, map, radians, degrees, etc.
// See tcMath.h for details

// ---------------------------------------------------------------------------
// Key code constants (wraps sokol_app key codes)
// ---------------------------------------------------------------------------

// keyPressed/keyReleased receive sokol key_code values, not typed characters.
// Letter keys use uppercase ASCII regardless of Shift: compare with 'S', not 's'.
// The KEY_* constants below cover special keys, arrows, modifiers and F1-F12;
// letters and digits use character literals.

// Special keys
constexpr int KEY_SPACE = SAPP_KEYCODE_SPACE;
constexpr int KEY_ESCAPE = SAPP_KEYCODE_ESCAPE;
constexpr int KEY_ENTER = SAPP_KEYCODE_ENTER;
constexpr int KEY_TAB = SAPP_KEYCODE_TAB;
constexpr int KEY_BACKSPACE = SAPP_KEYCODE_BACKSPACE;
constexpr int KEY_DELETE = SAPP_KEYCODE_DELETE;

// Arrow keys
constexpr int KEY_RIGHT = SAPP_KEYCODE_RIGHT;
constexpr int KEY_LEFT = SAPP_KEYCODE_LEFT;
constexpr int KEY_DOWN = SAPP_KEYCODE_DOWN;
constexpr int KEY_UP = SAPP_KEYCODE_UP;

// Modifier keys
constexpr int KEY_LEFT_SHIFT = SAPP_KEYCODE_LEFT_SHIFT;
constexpr int KEY_RIGHT_SHIFT = SAPP_KEYCODE_RIGHT_SHIFT;
constexpr int KEY_LEFT_CONTROL = SAPP_KEYCODE_LEFT_CONTROL;
constexpr int KEY_RIGHT_CONTROL = SAPP_KEYCODE_RIGHT_CONTROL;
constexpr int KEY_LEFT_ALT = SAPP_KEYCODE_LEFT_ALT;
constexpr int KEY_RIGHT_ALT = SAPP_KEYCODE_RIGHT_ALT;
constexpr int KEY_LEFT_SUPER = SAPP_KEYCODE_LEFT_SUPER;
constexpr int KEY_RIGHT_SUPER = SAPP_KEYCODE_RIGHT_SUPER;

// "Either-side" modifier checks live as free functions (see below);
// no KEY_SHIFT / KEY_CONTROL sentinel constants on purpose — those would
// silently no-op if passed to isKeyPressed(). Use isShiftPressed() etc.

// Function keys
constexpr int KEY_F1 = SAPP_KEYCODE_F1;
constexpr int KEY_F2 = SAPP_KEYCODE_F2;
constexpr int KEY_F3 = SAPP_KEYCODE_F3;
constexpr int KEY_F4 = SAPP_KEYCODE_F4;
constexpr int KEY_F5 = SAPP_KEYCODE_F5;
constexpr int KEY_F6 = SAPP_KEYCODE_F6;
constexpr int KEY_F7 = SAPP_KEYCODE_F7;
constexpr int KEY_F8 = SAPP_KEYCODE_F8;
constexpr int KEY_F9 = SAPP_KEYCODE_F9;
constexpr int KEY_F10 = SAPP_KEYCODE_F10;
constexpr int KEY_F11 = SAPP_KEYCODE_F11;
constexpr int KEY_F12 = SAPP_KEYCODE_F12;

// Deprecated typed mouse button aliases (removed in v1.0).
[[deprecated("Use MouseButton::Left. Will be removed in v1.0.")]]
inline constexpr MouseButton MOUSE_BUTTON_LEFT = MouseButton::Left;
[[deprecated("Use MouseButton::Right. Will be removed in v1.0.")]]
inline constexpr MouseButton MOUSE_BUTTON_RIGHT = MouseButton::Right;
[[deprecated("Use MouseButton::Middle. Will be removed in v1.0.")]]
inline constexpr MouseButton MOUSE_BUTTON_MIDDLE = MouseButton::Middle;

// ---------------------------------------------------------------------------
// Window settings
// ---------------------------------------------------------------------------

struct WindowSettings;
namespace internal {
    void configureGraphicsPools(const WindowSettings& settings);
}

struct WindowSettings {
    int width = 1280;
    int height = 720;
    std::string title = "TrussC App";
    bool highDpi = true;  // High DPI support (sharp rendering on Retina)
    bool pixelPerfect = false;  // true: coords = framebuffer size, false: coords = logical size
    // process-wide in v0.8.0: the launch window's setting applies to every window
    int sampleCount = 4;  // MSAA (default 4x, 8x not supported on some devices)
    bool quitOnClose = false;
    WindowSettings& setQuitOnClose(bool enabled) { quitOnClose = enabled; return *this; }
    bool fullscreen = false;
    bool visible = true;
    // Desktop windows start hidden without being shown for even one frame.
    WindowSettings& setVisible(bool enabled) { visible = enabled; return *this; }
    bool transparent = false;  // Creation-time page/desktop compositing (Web and macOS)
    bool decorated = true;  // false: borderless/chromeless window (no title bar)
    int swapInterval = 1;  // VSync: 1 = on (default); 0 is treated as 1 on desktop/iOS, ignored on Web/Android
    int maxFrameLatency = 2;  // Windows D3D11 only; other backends ignore this setting
    // bool headless = false;  // For future use

    WindowSettings& setSize(int w, int h) {
        width = w;
        height = h;
        return *this;
    }

    WindowSettings& setTitle(const std::string& t) {
        title = t;
        return *this;
    }

    WindowSettings& setHighDpi(bool enabled) {
        highDpi = enabled;
        return *this;
    }

    // Pixel perfect mode
    // true: coords match framebuffer size (2560x1440 coords on Retina)
    // false: coords are logical size (1280x720 coords even on Retina)
    WindowSettings& setPixelPerfect(bool enabled) {
        pixelPerfect = enabled;
        return *this;
    }

    WindowSettings& setSampleCount(int count) {
        sampleCount = count;
        return *this;
    }

    WindowSettings& setFullscreen(bool enabled) {
        fullscreen = enabled;
        return *this;
    }

    // false = borderless/chromeless window (no title bar, no buttons) that can
    // still take keyboard focus and be closed programmatically (exitApp()).
    WindowSettings& setDecorated(bool enabled) {
        decorated = enabled;
        return *this;
    }

    // Read at creation, independently for each window. Unsupported platforms
    // keep an opaque surface and warn for every requested transparent window.
    WindowSettings& setTransparent(bool enabled) {
        transparent = enabled;
        return *this;
    }

    // VSync / present interval. 1 = sync to display refresh (default).
    // 0 is treated as 1 on desktop/iOS; Web and Android ignore this setting.
    // N > 1 presents every Nth refresh: on a 120Hz display, 2 -> 60fps, 4 -> 30.
    // On Apple this also drives the display-link rate (true sub-refresh fps,
    // not just frame skipping). Only integer divisors of the refresh are
    // expressible this way; for arbitrary rates use setFps().
    WindowSettings& setSwapInterval(int interval) {
        swapInterval = interval;
        return *this;
    }

    // Windows D3D11, per swapchain. 1 minimizes input latency; higher values
    // overlap CPU/GPU work, adding up to N-1 frames of input latency.
    // Other backends ignore this creation-time setting.
    WindowSettings& setMaxFrameLatency(int latency) {
        if (latency < 1 || latency > 16) {
            logWarning("Window") << "setMaxFrameLatency(): expected 1–16; using default 2";
            latency = 2;
        }
        maxFrameLatency = latency;
        return *this;
    }

    // Keep the window opened with these settings above `parent` (z-order only:
    // the parent still takes input, and nothing is blocked). Read when the window
    // is created with createWindow(); the launch window ignores it. The settings
    // hold the parent weakly, so they never keep it alive. A parent that is
    // closed or gone at creation logs a warning and gives a normal window.
    // Passing an empty pointer clears it. macOS, Windows and Linux X11 only.
    WindowSettings& setParentWindow(const std::shared_ptr<Window>& parent) {
        parentWindow = parent;
        return *this;
    }
    // The same, for a Window you only have by reference (App::getWindow() returns
    // a pointer, e.g. `setParentWindow(*getWindow())`). Defined in tc/app/tcWindow.h.
    TC_LUA_SKIP WindowSettings& setParentWindow(Window& parent);

    // Fixed startup capacities; 0 selects defaults, negatives log a Notice.
    // Headless apps do not initialize graphics, so these settings do not apply.
    WindowSettings& setResourcePoolSize(int count) {
        resourcePoolSize = count;
        return *this;
    }
    WindowSettings& setShaderPoolSize(int count) {
        shaderPoolSize = count;
        return *this;
    }
    WindowSettings& setPipelinePoolSize(int count) {
        pipelinePoolSize = count;
        return *this;
    }

    // Vulkan only; read once before graphics startup. 0 selects 64 MiB.
    WindowSettings& setVulkanUploadSize(size_t bytes) {
        vulkanUploadSize = bytes;
        return *this;
    }

    // Keep settings aggregate-initializable, like the existing public fields.
    int resourcePoolSize = 0;
    int shaderPoolSize = 0;
    int pipelinePoolSize = 0;
    size_t vulkanUploadSize = 64 * 1024 * 1024;

    // Set through setParentWindow(); empty = no parent.
    TC_LUA_SKIP std::weak_ptr<Window> parentWindow = {};
};

// Process-wide startup settings, shared by all windows.
struct RuntimeSettings {
    int uniformBufferReserve = 0;  // 0 = backend default; GL/D3D11 ignore it.

    // Reserve the per-frame GPU uniform buffer, in bytes (0 = default: 1 MiB on
    // Metal/WebGPU, 64 MiB on Vulkan). Like std::vector::reserve: on Metal/WebGPU
    // the ring grows (with a notice log) when a frame overflows it,
    // so a sufficient reservation only skips the one-time grow hitch. Every
    // uniform block per draw takes a 256-byte-aligned slice of this ring buffer.
    // 64 MiB fits 262,144 single-block draws, or 131,072 two-block draws
    // when each block fits in 256 bytes. Vulkan does NOT auto-grow: overflow
    // drops draws and logs an edge-triggered warning, so reserve more for
    // high draw-call scenes. GL/D3D11 ignore it — they have no such cap.
    // Metal/WebGPU/Vulkan allocate it x2 (in-flight frames).
    RuntimeSettings& reserveUniformBuffer(int bytes) {
        uniformBufferReserve = bytes;
        return *this;
    }
};

// ---------------------------------------------------------------------------
// Application execution (internal implementation)
// ---------------------------------------------------------------------------

// Host-only state, so a per-module copy is fine (.github/scripts/header_state_allowlist.txt):
// the launcher (runApp / runHotReloadApp) and the sokol callbacks below are
// compiled into the host; a hot reload guest's copies are never used.
namespace internal {
    // App instance (held as void*)
    inline void* appInstance = nullptr;

    // Callback function pointers
    inline void (*appSetupFunc)() = nullptr;
    inline void (*appCleanupFunc)() = nullptr;
} // namespace internal

// Defined in tc/sound/tcSound.h (included later in this header); declared here
// so the cleanup callback below can stop the audio device on exit.
inline void shutdownAudio();
// tcAudio_impl.cpp: logs the dropped plays that were only counted (see tcSound.h).
namespace internal { void pumpAudioDiagnostics(); }
// Defined in tcBaseApp.h (included later in this header); declared here so
// the launcher's cleanup below can detach the App's audio hooks (#256).
class App;
namespace internal {
void detachAppAudio(App& app);
}

namespace internal {

    // Ops integration: a supervisor (e.g. `anchorbolt start`) injects a log
    // file path via the environment so the app needs zero code changes.
    // runApp() and the hot reload host open it BEFORE sapp_run(), so the
    // init-time failures sokol reports (e.g. no X display on Linux) and
    // setup-time log lines land in the file too.
    inline void openEnvLogFile() {
        #ifndef __EMSCRIPTEN__
        if (const char* envLog = std::getenv("TRUSSC_LOG_FILE")) {
            if (envLog[0] != '\0' && !setLogFile(envLog)) {
                logWarning("System") << "TRUSSC_LOG_FILE: cannot open '" << envLog << "'";
            }
        }
        #endif
    }

    // Host launcher state; survives cleanup so runApp can report a failed start.
    bool& appSetupCalled();   // defined in tcGlobal.cpp (one copy for host and hot-reload guest)

    #ifdef __ANDROID__
    void copyAndroidDataAssets();
    #endif

    inline void _setup_cb_impl() {
        installWindowExitSignals();
        // Record the main thread id while we are guaranteed to be on it.
        // isMainThread() / runOnMainThread() / the Node main-thread asserts all
        // key off this. (sokol's init_cb runs on the main thread.)
        getMainThreadId();
        startSystemAppearance();

        // TRUSSC_LOG_FILE was opened before sapp_run() (openEnvLogFile above).

        #ifdef __ANDROID__
        copyAndroidDataAssets();
        #endif
        refreshSelectedWindowMetadata();
        setup();
        appSetupCalled() = true;

        // App's pre-setup hook resolves the data path root right before its
        // setup() runs. getDataPath() also probes on an earlier call; probing
        // here is too early to see a valid executable path on iOS.

        // Install the standard application menu on macOS so Cmd+Q etc. work
        // out of the box. No-op on other platforms.
        internal::installAppMenu();

        // Bring window to front on startup
        if (!sapp_query_desc()._tc_start_hidden) bringWindowToFront();

        // App code (the App's constructor) runs here: an entry point (#349).
        if (appSetupFunc) {
            EntryStackGuard guard(AppEntry::Setup);
            appSetupFunc();
        }

        if (auto* window = resolveWindow()) syncWindowAppSize(*window, true);
    }

    inline void _setup_cb(void* target) noexcept {
        TeardownSteps steps;
        bool completed = false;
        steps.run("main native callback", [&] { bootstrapWindow(*static_cast<Window*>(target), _setup_cb_impl); completed = true; });
        if (!completed) { appExitCode() = 1; sapp_quit(); }
    }

    void beginMainUpdateCall(double fixedDelta = 0.0,
                             std::chrono::steady_clock::time_point stepTime = {});
    void runMainUpdate(double fixedDelta = 0.0,
                       std::chrono::steady_clock::time_point stepTime = {});
    void runIndependentUpdates(std::chrono::steady_clock::time_point now);
    bool mainLoopShouldDraw(std::chrono::steady_clock::time_point now);
    void runSyncedUpdate();

    inline void _cleanup_cb_impl() {
        if (!beginExitCleanup()) return;
        TeardownSteps steps;
        steps.run("exit begin log", [&] { writeProtocolLine(LogLevel::Notice, "[System] " + exitLogMessage(false)); });
        shutdownRuntime();
        steps.run("shutdown process context", [] { restoreWindowContext(nullptr); });
        steps.run("resource cancellation", [] { cancelResourceBackends(); });
#ifndef __EMSCRIPTEN__
        steps.run("MCP stop", [] { mcp::stopHttpServer(); });
#endif
        steps.run("console stop", [] { console::stop(); });
        steps.run("launcher cleanup", [] { if (appCleanupFunc) appCleanupFunc(); });
#if defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__)) || defined(__EMSCRIPTEN__)
        steps.run("keep screen on shutdown", [] { shutdownKeepScreenOn(); });
#endif
        steps.run("resource completion", [] { waitForResourceLoadsAtAppExit(); });
        steps.run("audio stop", [] { trussc::shutdownAudio(); });
        steps.run("device cleanup", [] { if (!headless::isActive()) cleanup(); });
        steps.run("exit end log", [] { writeProtocolLine(LogLevel::Notice, "[System] " + exitLogMessage(true)); });
        steps.run("restore signals", [] { restoreWindowExitSignals(); });
#if defined(__APPLE__) && TARGET_OS_OSX
        if (!sessionEndCommitted() && appExitCode() != 0) std::exit(appExitCode());
#endif
    }

    inline void _cleanup_cb() noexcept {
        TeardownSteps steps;
        steps.run("main native callback", [&] { _cleanup_cb_impl(); });
        endFrameworkLifetime();
    }




}

// ---------------------------------------------------------------------------
// Application execution
// ---------------------------------------------------------------------------

namespace internal {
// Descriptor data shared by startup, desktop secondaries and sole-surface
// hosts. Backend defaults/attributes remain their existing policy (D3).
inline sapp_tc_window_desc buildNativeWindowDescriptor(const WindowSettings& settings, bool pixels) {
    sapp_tc_window_desc d = {};
    d.x = d.y = -1;
    d.width = settings.width; d.height = settings.height;
    if (pixels) {
        d._tc_pixel_width = settings.width > 0 ? settings.width : 0;
        d._tc_pixel_height = settings.height > 0 ? settings.height : 0;
    }
    d.title = settings.title.c_str();
    d.borderless = !settings.decorated;
    if constexpr (Platform::isMacOS() || Platform::isWeb()) {
        d.transparent = settings.transparent;
    } else if (settings.transparent) {
        logWarning("Window") << "WindowSettings::setTransparent(): not supported on this platform; window stays opaque";
    }
    d.no_high_dpi = !settings.highDpi;
    d.fullscreen = settings.fullscreen;
    d.hidden = !settings.visible;
    d.swap_interval = settings.swapInterval;
    d.max_frame_latency = settings.maxFrameLatency;
    d.sample_count = settings.sampleCount;
    return d;
}
// Shared by normal startup and the hot-reload host; callbacks may be overridden.
inline sapp_desc buildWindowDescriptor(const WindowSettings& settings, Window* target) {
    sapp_desc desc = {};
    const auto window = buildNativeWindowDescriptor(settings, settings.pixelPerfect);
    if constexpr (Platform::isDesktop()) {
        // Native creation knows the target window's DPI; preserve pixels until then.
        desc.width = window.width;
        desc.height = window.height;
        // Preserve the launcher's old per-dimension native validation/default inputs.
        if (settings.pixelPerfect && (settings.width <= 0 || settings.height <= 0)) {
            const float displayScale = getDisplayScaleFactor();
            if (settings.width <= 0) desc.width = static_cast<int>(settings.width / displayScale);
            if (settings.height <= 0) desc.height = static_cast<int>(settings.height / displayScale);
        }
        if (settings.pixelPerfect) {
            desc._tc_pixel_width = window._tc_pixel_width;
            desc._tc_pixel_height = window._tc_pixel_height;
        }
    } else if (settings.pixelPerfect) {
        // For pixel perfect, treat specified size as framebuffer size
        // and convert to logical window size
        float displayScale = getDisplayScaleFactor();
        desc.width = static_cast<int>(settings.width / displayScale);
        desc.height = static_cast<int>(settings.height / displayScale);
    } else {
        desc.width = window.width;
        desc.height = window.height;
    }
    const auto windowTitle = mcp::internal::markedWindowTitle(settings.title);
    desc.window_title = launchWindowTitle(*target);
    desc.high_dpi = !window.no_high_dpi;
    desc.sample_count = window.sample_count;
    desc.fullscreen = window.fullscreen;
    desc._tc_borderless = window.borderless;
    desc.alpha = window.transparent;
#ifdef __EMSCRIPTEN__
    desc.html5.premultiplied_alpha = window.transparent;
#endif
    if constexpr (Platform::isDesktop()) desc._tc_start_hidden = window.hidden;
    else if (window.hidden) logNotice("Window") << "WindowSettings::setVisible(): unsupported on this platform";
    desc.swap_interval = window.swap_interval;
    desc.max_frame_latency = window.max_frame_latency;
    // Admit setup and the first draw even when covered before the first tick.
    desc._tc_draw_while_hidden = 1;
    desc._tc_bind_cb = bindNativeWindow;
    desc._tc_bind_user = target;
    desc.init_userdata_cb = internal::_setup_cb;
    desc.user_data = target;
    desc.frame_cb = internal::singleWindowFrame;
    desc._tc_tick_cb = internal::windowTick;
    desc._tc_event_cb = internal::windowEvent;
    desc._tc_close_cb = internal::windowClosed;
    desc._tc_close_request_cb = internal::allowWindowClose;
    desc._tc_before_turn = internal::beforeHostTurn;
    desc._tc_after_turn = internal::afterHostTurn;
    desc._tc_callbacks_active = internal::hostCallbacksActive;
    desc.cleanup_cb = internal::_cleanup_cb;
    desc.event_cb = internal::singleWindowEvent;
    desc.logger.func = internal::sokolLog;

    // Enable drag and drop
    desc.enable_dragndrop = true;

    // Enable clipboard
    desc.enable_clipboard = true;

#ifdef __EMSCRIPTEN__
    // An Asyncify sleep inside a frame prevents the RAF loop from being re-armed.
    // Emscripten's main loop pauses and resumes with Asyncify (FPS 0 uses RAF).
    desc.html5.use_emsc_set_main_loop = true;
#endif

    // Windows: keep console input and output UTF-8 while the app runs.
    // Takes effect whenever the process has a console (Debug builds,
    // TRUSSC_SHOW_CONSOLE); a GUI-subsystem Release build has none.
    // sokol restores both code pages when sapp_run() returns. The host's
    // ConsoleCPCtrlGuard covers Ctrl+C, Ctrl+Break, console close and
    // std::exit(), and restores during exception unwinding.
    // abort(), TerminateProcess and external kills cannot restore them.
    // Ignored on other platforms.
    desc.win32.console_utf8 = true;

    return desc;
}

} // namespace internal

// Build sapp_desc without starting the event loop.
// Used by runApp() on desktop and by sokol_main() on Android.
template<typename AppClass>
sapp_desc buildAppDescriptor(const WindowSettings& settings = WindowSettings(),
                             const RuntimeSettings& runtime = RuntimeSettings()) {
    internal::beginRuntimeRun();
    internal::appExitCode() = 0;

    // Set pixel perfect mode
    internal::pixelPerfectMode() = settings.pixelPerfect;

    // Per-frame uniform reservation for sg_setup (consumed in internal::setup()).
    internal::gpuUniformBufferReserve = runtime.uniformBufferReserve;
    internal::configureGraphicsPools(settings);

    auto window = internal::prepareLaunchWindow(settings);
    internal::appSetupFunc = []() {
        auto app = internal::makeConstructedAppAt<AppClass>(&internal::currentWindowContext());
        if (!internal::attachCandidate(*internal::currentWindowCtx()->hostWindow, std::move(app))) {
            internal::appExitCode() = 1;
            sapp_quit();
        }
    };
    internal::appCleanupFunc = nullptr;

    return internal::buildWindowDescriptor(settings, window.get());
}

#ifdef _WIN32
namespace internal {
// sokol restores both code pages when sapp_run() returns normally. The guard
// also restores on destruction, including when an exception escapes sapp_run().
// Console control events use ExitProcess instead, and std::exit() skips stack
// destructors. Restore before default control handling, or from the exit hook.
// Host-only state (.github/scripts/header_state_allowlist.txt): the guard around
// sapp_run() in runApp() / the hot reload host and its handlers live in the
// host; a guest's copy is never used. Zero means there is no console.
struct ConsoleCodePages {
    std::atomic<UINT> output{0};
    std::atomic<UINT> input{0};
};
inline ConsoleCodePages consoleCPBeforeRun;

inline void restoreConsoleCP() {
    const UINT output = consoleCPBeforeRun.output.load();
    const UINT input = consoleCPBeforeRun.input.load();
    if (output != 0) SetConsoleOutputCP(output);
    if (input != 0) SetConsoleCP(input);
}

inline BOOL WINAPI restoreConsoleCPOnCtrl(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
        restoreConsoleCP();
    }
    return FALSE;
}

// Capture before sokol switches code pages; keep one exit hook per host.
struct ConsoleCPCtrlGuard {
    ConsoleCPCtrlGuard() {
        const UINT output = GetConsoleOutputCP();
        const UINT input = GetConsoleCP();
        consoleCPBeforeRun.output = output;
        consoleCPBeforeRun.input = input;
        static const int exitHook = std::atexit(restoreConsoleCP);
        (void)exitHook;
        installed = (output != 0 || input != 0) &&
                    SetConsoleCtrlHandler(restoreConsoleCPOnCtrl, TRUE) != 0;
    }
    ~ConsoleCPCtrlGuard() {
        // Repeat sokol's normal restore, or perform it during exception unwinding.
        restoreConsoleCP();
        if (installed) SetConsoleCtrlHandler(restoreConsoleCPOnCtrl, FALSE);
        // Disarm only after restoring; do not overwrite later changes at exit.
        consoleCPBeforeRun.output = 0;
        consoleCPBeforeRun.input = 0;
    }
    ConsoleCPCtrlGuard(const ConsoleCPCtrlGuard&) = delete;
    ConsoleCPCtrlGuard& operator=(const ConsoleCPCtrlGuard&) = delete;

    bool installed = false;
};
} // namespace internal
#endif

// Desktop: build descriptor and run the event loop.
// Android: sokol handles the event loop via ANativeActivity_onCreate → sokol_main().
//          runApp() just stores the descriptor for sokol_main() to retrieve.
#ifdef __ANDROID__
namespace internal {
    extern sapp_desc g_androidDesc;  // Defined by the Android entry point bridge
}

template<typename AppClass>
int runApp(const WindowSettings& settings, const RuntimeSettings& runtime) {
    internal::openEnvLogFile();   // before sokol starts the app
    internal::g_androidDesc = buildAppDescriptor<AppClass>(settings, runtime);
    // On Android, sokol_main() will return g_androidDesc.
    // runApp() is called from sokol_main() context, so just return.
    return 0;
}
#else
template<typename AppClass>
int runApp(const WindowSettings& settings, const RuntimeSettings& runtime) {
    internal::openEnvLogFile();   // before sapp_run(): init-time failures too
    sapp_desc desc = buildAppDescriptor<AppClass>(settings, runtime);
#ifdef _WIN32
    internal::ConsoleCPCtrlGuard consoleCtrl;   // restore both console code pages on exit
#endif
    internal::appSetupCalled() = false;
    sapp_run(&desc);
#ifdef __EMSCRIPTEN__
    // The browser owns the asynchronous loop; returning is not app shutdown.
    return 0;
#else
    internal::shutdownRuntime();
    internal::endFrameworkLifetime();
    return internal::appSetupCalled() ? internal::appExitCode() : 1;
#endif
}
#endif

template<typename AppClass>
int runApp(const WindowSettings& settings = WindowSettings()) {
    return runApp<AppClass>(settings, RuntimeSettings());
}

} // namespace trussc

// TrussC shape drawing
#include "tc/graphics/tcShape.h"

// TrussC polyline
#include "tc/graphics/tcPath.h"

// TrussC lighting (must be included before tcMesh.h)
#include "tc/3d/tcLightingState.h"
#include "tc/3d/tcMaterial.h"
#include "tc/3d/tcIesProfile.h"
#include "tc/3d/tcLight.h"

// TrussC pixel buffer
#include "tc/graphics/tcPixels.h"

// TrussC texture (needed before tcMesh.h)
#include "tc/gpu/tcTexture.h"

// TrussC HasTexture interface
#include "tc/gpu/tcHasTexture.h"

// TrussC image (needed before tcMesh.h)
#include "tc/graphics/tcImage.h"

// Bind an Image to a cursor slot (convenience overload, after tcImage.h)
namespace trussc {
inline void bindCursorImage(Cursor cursor, const Image& image,
                            int hotspotX = 0, int hotspotY = 0) {
    bindCursorImage(cursor, image.getWidth(), image.getHeight(),
                    image.getPixelsData(), hotspotX, hotspotY);
}
} // namespace trussc

// TrussC mesh
#include "tc/graphics/tcMesh.h"

// TrussC image-based lighting environment (must come before the pipeline
// so PbrPipeline::drawMesh() can call Environment methods by value)
#include "tc/3d/tcEnvironment.h"

// TrussC GPU point-splat pipeline (defines Mesh::drawGpuPoints() out-of-class).
// Must come before the PBR pipeline: RenderTarget::flushLayers() replays the deferred
// point draws within the shared FBO layer walk.
#include "tc/3d/tcMeshPointPipeline.h"

// TrussC PBR mesh pipeline (defines Mesh::drawGpuPbr() out-of-class)
#include "tc/3d/tcMeshPbrPipeline.h"

// TrussC stroke mesh (thick line drawing)
#include "tc/graphics/tcStrokeMesh.h"
#include "tc/graphics/tcFont.h"

// TrussC FBO (offscreen rendering)
#include "tc/gpu/tcFbo.h"

// TrussC custom shader
#include "tc/gpu/tcStorageBuffer.h"
#include "tc/gpu/tcShader.h"
#include "tc/graphics/tcGlyphBatch.h"
#include "tc/gpu/tcComputeShader.h"

// TrussC 3D LUT (color grading)
// Note: tcLut.h is NOT included by default to avoid shader symbol collisions.
// Include <tc/gpu/tcLut.h> explicitly when you need LUT functionality.

// TrussC video input (webcam)
#include "tc/video/tcVideoGrabber.h"

// TrussC video playback
#include "tc/video/tcVideoPlayer.h"

// TrussC video recording (native encoder, no ffmpeg)
#include "tc/video/tcVideoRecorder.h"

// TrussC 3D primitives
#include <map>
#include "tc/3d/tcPrimitives.h"

namespace trussc {

// 3D Primitives (respects fill/noFill state)
inline void drawBox(float w, float h, float d) {
    auto mesh = createBox(w, h, d);
    if (::trussc::internal::getDefaultContext().isFillEnabled()) {
        mesh.draw();
    } else {
        mesh.drawWireframe();
    }
}

inline void drawBox(float size) {
    drawBox(size, size, size);
}

inline void drawBox(Vec3 pos, float w, float h, float d) {
    pushMatrix();
    translate(pos);
    drawBox(w, h, d);
    popMatrix();
}

inline void drawBox(float x, float y, float z, float w, float h, float d) {
    drawBox(Vec3(x, y, z), w, h, d);
}

inline void drawBox(Vec3 pos, float size) {
    drawBox(pos, size, size, size);
}

inline void drawBox(float x, float y, float z, float size) {
    drawBox(Vec3(x, y, z), size, size, size);
}

inline void drawSphere(float radius, int resolution = 16) {
    auto mesh = createSphere(radius, resolution);
    if (::trussc::internal::getDefaultContext().isFillEnabled()) {
        mesh.draw();
    } else {
        mesh.drawWireframe();
    }
}

inline void drawSphere(Vec3 pos, float radius, int resolution = 16) {
    pushMatrix();
    translate(pos);
    drawSphere(radius, resolution);
    popMatrix();
}

inline void drawSphere(float x, float y, float z, float radius, int resolution = 16) {
    drawSphere(Vec3(x, y, z), radius, resolution);
}

inline void drawCone(float radius, float height, int resolution = 16) {
    auto mesh = createCone(radius, height, resolution);
    if (::trussc::internal::getDefaultContext().isFillEnabled()) {
        mesh.draw();
    } else {
        mesh.drawWireframe();
    }
}

inline void drawCone(Vec3 pos, float radius, float height, int resolution = 16) {
    pushMatrix();
    translate(pos);
    drawCone(radius, height, resolution);
    popMatrix();
}

inline void drawCone(float x, float y, float z, float radius, float height, int resolution = 16) {
    drawCone(Vec3(x, y, z), radius, height, resolution);
}

} // namespace trussc

// TrussC lighting API
#include "tc/3d/tc3DGraphics.h"

// TrussC EasyCam (3D camera)
#include "tc/3d/tcEasyCam.h"

// TrussC network
#include "tc/network/tcUdpSocket.h"
#include "tc/network/tcTcpClient.h"
#include "tc/network/tcTcpServer.h"
#include "tc/network/tcNetworkInterface.h"

// TrussC serial communication
#include "tc/comm/tcSerial.h"

// TrussC sound
#include "tc/sound/tcSound.h"
#include "tc/sound/tcChipSound.h"
#include "tc/sound/tcAudioRecorder.h"

// TrussC threading
#include "tc/utils/tcThread.h"
#include "tc/utils/tcThreadChannel.h"
#include "tc/utils/tcProcess.h"

// TrussC animation
#include "tc/animation/tcEasing.h"
#include "tc/animation/tcTween.h"

// TrussC application base class
#include "tcBaseApp.h"

// TrussC headless mode (no window)
#include "tc/app/tcHeadlessApp.h"

// Hot reload support (must be after tcBaseApp.h — needs App class definition)
#include "tc/app/tcHotReload.h"

// =============================================================================
// Standard library includes (convenience)
// =============================================================================

// Containers
#include <vector>
#include <map>
#include <unordered_map>
#include <set>
#include <array>
#include <deque>
#include <queue>
#include <stack>

// Strings & streams
#include <string>
#include <sstream>
#include <iostream>
#include <fstream>

// Memory & smart pointers
#include <memory>

// Functional
#include <functional>

// Algorithms & utilities
#include <algorithm>
#include <utility>
#include <optional>
#include <variant>
#include <tuple>

// Numerics
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <random>

// Threading
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>

// =============================================================================
// Namespace alias
// =============================================================================
namespace tc = trussc;

// Users should add these in their code:
//   using namespace std;
//   using namespace tc;

// Secondary windows (multi-window; needs Node/CoreEvents/WindowSettings above)
#include "tc/app/tcWindow.h"
#ifdef TC_HOT_RELOAD_BUILD
#include "tc/app/tcHotReloadHost.h"
#endif

// TrussC standard MCP tools (included last to resolve dependencies)
#include "tc/utils/tcStandardTools.h"
