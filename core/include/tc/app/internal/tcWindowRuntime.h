#pragma once
#include <optional>
#include "tcAtexitState.h"
#include "tcWindowGeometryState.h"
#include "tcAppConstruction.h"
#include "tcFilesOpened.h"

namespace trussc {
class Window;
struct WindowSettings;
namespace internal {
struct Runtime;
Runtime& runtime();
bool& defaultDrawWhileHidden();
bool& defaultUpdateWhileHidden();
// Main-thread CPU-only Android tick scope; framework GPU polling waits for resume.
bool& backgroundUpdateOnly();
#ifdef __ANDROID__
void androidBackgroundTick() noexcept;
#endif
void applyWindowDrawWhileHidden(Window&);
// Host/guest internal ABI: null type disables the creation-time Warning.
void setHotReloadSource(const char* type, const char* file);
void retainRuntimeWindow(const std::shared_ptr<Window>&);
void releaseRuntimeWindow(Window&) noexcept;
void cancelWindowAsyncDialogs(Window&);
void recordAppAttachment(const std::shared_ptr<App>&, Window&);
void recordHeadlessAttachment(const std::shared_ptr<App>&, WindowContext&);
#ifdef _WIN32
void* createSessionAuthority();
void destroySessionAuthority(void*) noexcept;
void pollSessionAuthority(void*) noexcept;
#endif
void prepareRuntimeExit();
void requestNormalQuit(const char* reason, std::optional<int> code = std::nullopt);
bool runtimeEnding() noexcept;
bool appEnding() noexcept;
bool dispatchExitRequested() noexcept;
void dispatchDeviceLost(uint32_t reason) noexcept;
void dispatchHotReloadUnload(const void* generation) noexcept;
Window* resolveWindow(bool report = false);
WindowContext& windowApiContext();
WindowContext* findWindowApiContext();
struct RenderTarget;
RenderTarget* drawingApiTarget();
CoreEvents& unavailableWindowEvents();
std::shared_ptr<Window> prepareLaunchWindow(const WindowSettings&);
bool attachCandidate(Window&, std::shared_ptr<App>);

class RuntimeActivityScope {
public:
    RuntimeActivityScope() noexcept;
    ~RuntimeActivityScope() noexcept;
    RuntimeActivityScope(const RuntimeActivityScope&) = delete;
};
// Per-window production operations are replaceable without creating a native
// window. No query may acquire a drawable, allocate GPU resources or call App code.
struct WindowNativeOperations {
    bool (*readMetadata)(sapp_tc_window, void*, sapp_tc_window_metadata&);
    sg_swapchain (*acquireSwapchain)(sapp_tc_window, void*);
    void (*activate)(sapp_tc_window, void*);
    void (*setTitle)(Window&, const char*) = nullptr;
    void (*setSize)(Window&, double, double, bool) = nullptr;
    void (*setPosition)(Window&, int, int) = nullptr;
    IVec2 (*position)(const Window&) = nullptr;
    void (*setFullscreen)(Window&, bool) = nullptr;
    uint32_t (*fullscreenPhase)(const Window&) = nullptr;
    void (*toggleFullscreen)(Window&) = nullptr;
    bool (*closeRecorded)(sapp_tc_window, void*) = nullptr;
    bool (*sendEvent)(sapp_tc_window, void*, sapp_event*) = nullptr;
    void (*bringToFront)(Window&) = nullptr;
    // Optional native client pixels for control replies only, independent of drawing metadata.
    bool (*readClientSize)(sapp_tc_window, void*, int&, int&) = nullptr;
};
struct WindowBinding {
    sapp_tc_window handle{};
    const WindowNativeOperations* operations = nullptr;
    void* user = nullptr;
    sapp_tc_window_metadata metadata{};
    bool bound = false;
    // Last attempted aggregate visibility, initially visible. Snapshot publication
    // never consumes its delivery.
    bool lastDeliveredHidden = false;
    bool explicitHideSuspended = false; // only explicit hiding recovers after OS trust opt-out
    bool visibilityReady = false;
    // Last focus state reported by the OS for this window (see Window::isFocused()).
    bool focused = false;
    uint64_t visibilityRevision = 0;
    uint64_t imeCompositionRevision = 0;
    WindowGeometryState geometry;
    bool geometryInitialized = false;
};
// Existing ending endpoints also exclude native ticks and process queue delivery.
// This only marks callback activity; App ending remains at its current endpoint.
class WindowLifecycleScope {
public:
    explicit WindowLifecycleScope(Window&) noexcept;
    ~WindowLifecycleScope() noexcept;
    WindowLifecycleScope(const WindowLifecycleScope&) = delete;
private:
    Window& window_;
};
// A receiver is retained until pending requests and caller restoration finish.
class WindowEntryScope {
public:
    explicit WindowEntryScope(Window& window, bool tick = false, bool bootstrap = false, bool pendingVisibility = true);
    ~WindowEntryScope() noexcept;
    explicit operator bool() const { return admitted_; }
    WindowEntryScope(const WindowEntryScope&) = delete;
private:
    Window& window_;
    std::shared_ptr<Window> keepAlive_;
    WindowContext* previous_;
    sgl_context previousSgl_{};
    sapp_tc_gl_state native_{};
    bool entered_ = false, admitted_ = false, dispatch_ = false, requestsReady_ = false;
    void leave() noexcept;
};
bool sendNativeWindowEvent(sapp_tc_window, sapp_event*);
bool injectWindowEvent(Window&, const sapp_event*, bool heldButtonSnapshot = false,
                       const std::string& tag = {}, const TouchEventArgs* touch = nullptr,
                       const DragDropEventArgs* drop = nullptr);
void windowEvent(const sapp_event*, sapp_tc_window, void*) noexcept;
void singleWindowEvent(const sapp_event*) noexcept;
// Frozen at native entry before any App or raw callback. Routing stays in the binding.
struct WindowEventContext {
    float dpiScale;
    bool pointerLocked;
    bool reliableButtonBits;
    bool injected = false;
    bool heldButtonSnapshot = false;
    std::string sourceTag;
    // Synchronous copied public payload: sapp_touchpoint has no pressure field.
    const TouchEventArgs* touch = nullptr;
    // Synchronous owned drop payload, already in destination App coordinates.
    const DragDropEventArgs* drop = nullptr;
};
void enterWindowEvent(const sapp_event*, sapp_tc_window, void*, const WindowEventContext* = nullptr) noexcept;
void convertWindowEvent(const sapp_event*, Window&, const WindowEventContext&);
const char* eventEntryName(const sapp_event*, bool);
void dispatchWindowEventForTests(const sapp_event*, Window&);
void dispatchWindowDisplayEventForTests(const sapp_event*, Window&);
bool enterWindowTick(Window&, sapp_tc_window, std::chrono::steady_clock::time_point, double,
                     const WindowTickPresentation* = nullptr);
void windowTick(sapp_tc_window, void*) noexcept;
bool allowWindowClose(sapp_tc_window, void*) noexcept;
void windowClosed(sapp_tc_window, void*) noexcept;
void singleWindowFrame() noexcept;
void bootstrapWindow(Window&, void (*bootstrap)());
// Reconcile launch visibility; single-window lifecycle observations also use this hook.
void deliverPendingWindowVisibilityAtReadyEntry(Window&);
bool currentWindowCloseRecorded();
// Hooks bracket an actual native loop turn, including turns with no due window.
class HostTurnScope {
public:
    HostTurnScope() noexcept;
    ~HostTurnScope() noexcept;
    HostTurnScope(const HostTurnScope&) = delete;
};
bool hostCallbacksActive() noexcept;
bool reloadSafePoint() noexcept;
bool codeCloseExitsRuntime(Window&);
void beforeHostTurn() noexcept;
void afterHostTurn() noexcept;
void setHostReloadPoll(void (*poll)()) noexcept;
Event<void>& runtimeMaintenanceEvent();
struct HostServiceOperations {
    void (*queues)();
    void (*maintenance)();
};
HostServiceOperations& hostServiceOperationsForTests();
// Capture readers need dimensions by value, without changing unbound contexts.
struct WindowDimensions {
    float dpiScale;
    int fbWidth, fbHeight;
};
inline bool usesNativeWindowDimensions(const WindowContext&) noexcept;
inline WindowDimensions windowDimensions(const WindowContext&) noexcept;
WindowContext& nonWindowContext();
WindowContext* nonWindowContextIfInitialized() noexcept;
void nativeWindowSetTitle(Window&, const char*);
void nativeWindowSetSize(Window&, double, double, bool);
void nativeWindowSetPosition(Window&, int, int);
IVec2 nativeWindowPosition(const Window&);
void nativeWindowSetFullscreen(Window&, bool);
uint32_t nativeWindowFullscreenPhase(const Window&);
void nativeWindowToggleFullscreen(Window&);
void nativeWindowBringToFront(Window&);
const WindowNativeOperations& productionWindowOperations();
bool bindWindow(Window& window, sapp_tc_window handle, const WindowNativeOperations& operations, void* user);
bool bindNativeWindow(uint32_t id, void* window) noexcept;
#if defined(__linux__) && !defined(__ANDROID__) && (defined(SOKOL_GLCORE) || defined(SOKOL_GLES3) || defined(SOKOL_VULKAN))
void nativeWindowSetClass(uint32_t id);
#endif
bool refreshWindowMetadata(Window& window);
bool refreshWindowEntryMetadata(Window& window);
void publishWindowMetadata(Window& window, const sapp_tc_window_metadata& metadata);
void syncWindowAppSize(Window& window, bool initial = false);
void refreshSelectedWindowMetadata();
// Single-window ports retain their native bootstrap and lifecycle boundary.
}
}
