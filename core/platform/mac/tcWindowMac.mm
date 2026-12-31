// =============================================================================
// tcWindowMac.mm - TrussC adapter for secondary windows (macOS)
// =============================================================================
// The native windowing layer (NSWindow + CAMetalLayer + per-window
// CADisplayLink, occlusion-gated ticks, sapp_event conversion with the full
// sokol_app keycode table) lives in tc/app/backend/tc_app.h and knows nothing
// about TrussC. This file maps its C API onto TrussC:
//   tick_cb   -> WindowContext switch + per-window dt + update/draw the tree
//   event_cb  -> CoreEvents + App hooks + Node-tree dispatch (same keycode
//                semantics on every Window: key == SAPP_KEYCODE_*)
//   close_cb  -> Window::disposeNativeBacking() (close button, or a close() request)
// All rendering shares the one sokol_gfx context; each window gets its own
// sokol_gl context (same pattern as Fbo).

#include "TrussC.h"

#if defined(__APPLE__)
#import <Cocoa/Cocoa.h>      // NSWindow (per-window setSize)
#include "tc/app/backend/tc_app.h"   // declarations only (impl lives in sokol_impl.mm)

using namespace trussc;

namespace {

struct AdapterState {
    sapp_tc_window win{0};
};

bool bindAdapter(uint32_t id, void* user) noexcept {
    auto* window = static_cast<trussc::Window*>(user);
    if (!window || !window->native_) return false;
    static_cast<AdapterState*>(window->native_)->win = {id};
    return internal::bindNativeWindow(id, window);
}

} // namespace

// ---------------------------------------------------------------------------
// Window methods (macOS implementations)
// ---------------------------------------------------------------------------
namespace trussc {

// A request (see tcWindow.h): the backend calls close_cb -> teardown() at its
// next safe point, outside this window's tick and events.
void Window::disposeNativeBacking() noexcept {
    if (internal::frameworkShutdown()) return;
    auto* st = static_cast<AdapterState*>(native_);
    if (!st) return;
    internal::TeardownSteps steps;
    native_ = nullptr;
    steps.run("native window destruction", [&] { sapp_tc_destroy_window(st->win); });
    delete st;
}

namespace internal {
namespace {
sapp_tc_window handle(const Window& w) { return WindowRequestAccess::binding(w).handle; }
}
void nativeWindowSetTitle(Window& w, const char* title) { sapp_tc_window_set_title(handle(w), title); }
void nativeWindowSetFullscreen(Window& w, bool full) { sapp_tc_window_set_fullscreen(handle(w), full); }
uint32_t nativeWindowFullscreenPhase(const Window& w) { return sapp_tc_window_fullscreen_phase(handle(w)); }
void nativeWindowToggleFullscreen(Window& w) { sapp_tc_window_toggle_fullscreen(handle(w)); }
void nativeWindowSetSize(Window& w, double width, double height, bool) {
    NSWindow* native = (__bridge NSWindow*)(void*)sapp_tc_window_macos_get_window(handle(w));
    if (native) [native setContentSize:NSMakeSize((CGFloat)width, (CGFloat)height)];
}
void nativeWindowSetPosition(Window& w, int x, int y) { setWindowPositionNative(sapp_tc_window_macos_get_window(handle(w)), x, y); }
IVec2 nativeWindowPosition(const Window& w) { return windowPositionNative(sapp_tc_window_macos_get_window(handle(w))); }
void nativeWindowBringToFront(Window& w) {
    NSWindow* window = (__bridge NSWindow*)sapp_tc_window_macos_get_window(handle(w));
    if (window) {
        [NSApp activateIgnoringOtherApps:YES];
        if ([window isMiniaturized]) [window deminiaturize:nil];
        [window makeKeyAndOrderFront:nil];
    }
}
}

std::shared_ptr<Window> internal::createSecondaryWindow(const WindowSettings& settings) {
    if (headless::isActive()) {
        logError("Window") << "createWindow(): not available in headless mode";
        return nullptr;
    }
    auto win = std::make_shared<Window>();
    internal::WindowRequestAccess::setHostOwner(*win, win);
    win->title_ = mcp::internal::markedWindowTitle(settings.title);
    win->setQuitOnClose(settings.quitOnClose);
    internal::WindowRequestAccess::binding(*win).geometry = {double(settings.width), double(settings.height), pixelPerfectMode()};
    auto* st = new AdapterState();

    sapp_tc_window_desc d = internal::buildNativeWindowDescriptor(settings, pixelPerfectMode());
    d.title = win->title_.c_str();
    d.mtl_device = sglue_environment().metal.device;
    d.tick_cb = &internal::windowTick;
    d.event_cb = &internal::windowEvent;
    d.close_cb = &internal::windowClosed;
    d.close_request_cb = &internal::allowWindowClose;
    d.user_data = win.get();
    d.bind_cb = bindAdapter;
    d.parent = internal::resolveParentWindow(settings);
    win->native_ = st;
    {
        internal::WindowLifecycleScope construction(*win);
        st->win = sapp_tc_create_window(&d);
    }
    if (st->win.id == 0) {
        win->native_ = nullptr;
        internal::WindowRequestAccess::unbind(*win);
        delete st;
        logError("Window") << "createWindow(): native window creation failed";
        return nullptr;
    }

    internal::refreshWindowMetadata(*win);
    internal::retainRuntimeWindow(win);
    return win;
}

} // namespace trussc

#endif // __APPLE__
