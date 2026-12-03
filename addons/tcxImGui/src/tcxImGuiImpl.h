#pragma once

// Included only by the platform TU that compiles Dear ImGui.
#include "tcxImGui.h"
#include "tcImGuiToolsImpl.h"
#if defined(_WIN32)
#include <windows.h>
#include <imm.h>
#pragma comment(lib, "imm32")
#endif

namespace tcx::imgui {

#if defined(_WIN32)
namespace detail {
// The HWND of the window whose context is current: a secondary window's own
// handle, else the main window's.
inline HWND currentWindowHwnd() {
    auto& context = tc::internal::currentWindowContext();
    if (context.hostWindow) {
        const auto handle = tc::internal::WindowRequestAccess::binding(*context.hostWindow).handle;
        if (handle.id) {
            if (auto hwnd = (HWND)sapp_tc_window_win32_get_hwnd(handle)) return hwnd;
        }
    }
    return (HWND)sapp_win32_get_hwnd();
}

// Places the IME composition and candidate windows at the text cursor.
// ImGui's built-in Win32 handler uses logical units; IMM wants client pixels.
inline void setWin32ImeData(ImGuiContext* context, ImGuiViewport* viewport, ImGuiPlatformImeData* data) {
    HWND hwnd = (HWND)viewport->PlatformHandleRaw;
    if (!hwnd || !data->WantVisible) return;
    HIMC himc = ::ImmGetContext(hwnd);
    if (!himc) return;
    (void)context;
    const ImVec2 framebufferScale = ImGui::GetIO().DisplayFramebufferScale;
    const float scale = framebufferScale.x > 0.0f ? framebufferScale.x : 1.0f;
    const LONG x = (LONG)(data->InputPos.x * scale);
    const LONG y = (LONG)(data->InputPos.y * scale);
    const LONG lineHeight = (LONG)(data->InputLineHeight * scale);
    COMPOSITIONFORM composition = {};
    composition.dwStyle = CFS_FORCE_POSITION;
    composition.ptCurrentPos.x = x;
    composition.ptCurrentPos.y = y;
    ::ImmSetCompositionWindow(himc, &composition);
    // Keep the candidate list off the line being edited.
    CANDIDATEFORM candidate = {};
    candidate.dwIndex = 0;
    candidate.dwStyle = CFS_EXCLUDE;
    candidate.ptCurrentPos.x = x;
    candidate.ptCurrentPos.y = y;
    candidate.rcArea.left = x;
    candidate.rcArea.top = y;
    candidate.rcArea.right = x + 1;
    candidate.rcArea.bottom = y + lineHeight;
    ::ImmSetCandidateWindow(himc, &candidate);
    ::ImmReleaseContext(hwnd, himc);
}
} // namespace detail
#endif

#if defined(__APPLE__) && TARGET_OS_OSX
namespace detail {
inline sapp_tc_window currentTextInputWindow() {
    auto& context = tc::internal::currentWindowContext();
    if (context.hostWindow) {
        const auto handle = tc::internal::WindowRequestAccess::binding(*context.hostWindow).handle;
        if (handle.id) return handle;
    }
    return {};
}

inline void setMacosImeData(ImGuiContext* context, ImGuiViewport* viewport, ImGuiPlatformImeData* data) {
    (void)context;
    (void)viewport;
    const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
    const float sx = scale.x > 0.0f ? scale.x : 1.0f;
    const float sy = scale.y > 0.0f ? scale.y : 1.0f;
    sapp_tc_window_set_text_input(currentTextInputWindow(), data->WantVisible,
        data->InputPos.x * sx, data->InputPos.y * sy, data->InputLineHeight * sy);
}
} // namespace detail
#endif

void ImGuiManager::setup() { setup(0); }

void ImGuiManager::setup(int initialVertices) {
    if (initialized_) return;

    offscreenOwner_ = false;
    initializeContext_(initialVertices);

    // Listen to beforePresent for rendering. events() resolves against the
    // CURRENT window context, so these listeners land on this window's
    // event streams (main or secondary alike).
    renderListener_ = tc::events().onRender.listen([this]() {
        uiLive_ = renderPending_;
        if (renderPending_) {
            simgui_tc_set_context(simguiCtx_);
            detail::renderTargetFrame(simguiCtx_);
            renderPending_ = false;
        } else {
            // No imgui frame in this window frame: the values the MCP
            // tools queued for this context are settled now (swapFrames()
            // settles them when imgui runs).
            detail::settleWithoutImGuiFrame(imguiCtx_);
        }
    }, 1000);

    installDeadlineListeners_();

    // Listen to rawEvent for input handling
    eventListener_ = tc::events().rawEvent.listen([this](const sapp_event& ev) {
        simgui_tc_set_context(simguiCtx_);
        simgui_handle_event(&ev);
        if (tc::getFpsSettings().drawFps == tc::EVENT_DRIVEN && !imguiCtx_->InputEventsQueue.empty()) {
            tc::redraw();
        }
    }, tc::EventPriority::BeforeApp);

    // Overlay capture queries — tell the framework when imgui owns the
    // pointer / keyboard so node-tree hover is suppressed under panels and
    // user code can guard raw input (isOverlayHovered/isOverlayFocused).
    // Installed once, shared by all windows: the query resolves the
    // manager of the window whose context is current when it is asked.
    tc::internal::overlayHoveredQuery() = []() {
        ImGuiManager* m = ImGuiManager::findForCurrentWindow();
        if (!m || !m->isInitialized()) return false;
        return m->wantsMouse_();
    };
    tc::internal::overlayFocusedQuery() = []() {
        ImGuiManager* m = ImGuiManager::findForCurrentWindow();
        if (!m || !m->isInitialized()) return false;
        return m->wantsKeyboard_();
    };

    // Consume input before default listeners and the node tree. Pointer
    // capture follows the press: a gesture imgui claims on press stays
    // imgui's until release, so a drag begun on the canvas is never stolen
    // mid-way, and a press over a panel owns the whole gesture. Move/scroll
    // and keyboard input are stateless — consumed whenever imgui wants them.
    // Only while imgui is being drawn (see uiLive_): a panel the app stopped
    // drawing (closed, toggled off) must not keep swallowing input.
    mousePressConsume_ = tc::events().mousePressed.listen([this](tc::MouseEventArgs& e) {
        if (wantsMouse_()) { pointerCaptured_ = true; e.consumed = true; }
    }, -20);
    mouseReleaseConsume_ = tc::events().mouseReleased.listen([this](tc::MouseEventArgs& e) {
        if (pointerCaptured_) { e.consumed = true; pointerCaptured_ = false; }
    }, -20);
    mouseDragConsume_ = tc::events().mouseDragged.listen([this](tc::MouseDragEventArgs& e) {
        if (pointerCaptured_) e.consumed = true;
    }, -20);
    mouseMoveConsume_ = tc::events().mouseMoved.listen([this](tc::MouseMoveEventArgs& e) {
        if (wantsMouse_()) e.consumed = true;
    }, -20);
    mouseScrollConsume_ = tc::events().mouseScrolled.listen([this](tc::ScrollEventArgs& e) {
        if (wantsMouse_()) e.consumed = true;
    }, -20);
    charConsume_ = tc::events().charInput.listen([this](tc::CharEventArgs& e) {
        if (wantsKeyboard_()) e.consumed = true;
    }, -20);
    keyPressConsume_ = tc::events().keyPressed.listen([this](tc::KeyEventArgs& e) {
        if (wantsKeyboard_()) e.consumed = true;
    }, -20);
    keyReleaseConsume_ = tc::events().keyReleased.listen([this](tc::KeyEventArgs& e) {
        if (wantsKeyboard_()) e.consumed = true;
    }, -20);

    // Auto-teardown at the framework's exit event, while sokol_gfx and the
    // event system are still alive. Apps don't need to call imguiShutdown()
    // themselves (calling it stays harmless — shutdown() is idempotent).
    // Mandatory teardown survives clear() from App::exit().
    exitListener_ = tc::internal::FrameworkEventAccess::listen(tc::events().exit,
        [this]() { shutdown(); }, tc::EventPriority::AfterApp);

    appCancellation_ = tc::internal::ownAppCancellation([this, lifetime = std::weak_ptr<int>(retirementLifetime_)] {
        if (!lifetime.expired()) shutdown();
    });
    tc::logVerbose() << "ImGui initialized";
}

void ImGuiManager::shutdown() {
    if (!initialized_) return;
    appCancellation_.reset();
    exitListener_ = {};
    hotReloadUnloadListener_ = {};
    renderListener_ = {};
    overdueListener_ = {};
    eventListener_ = {};
    mousePressConsume_ = {};
    mouseReleaseConsume_ = {};
    mouseDragConsume_ = {};
    mouseMoveConsume_ = {};
    mouseScrollConsume_ = {};
    keyPressConsume_ = {};
    charConsume_ = {};
    keyReleaseConsume_ = {};
    // The overlay queries are shared across windows and resolve per window
    // through the manager registry — they stay installed (no-op for
    // windows without an initialized manager).
    pointerCaptured_ = false;
    // shutdown() runs only while the runtime registries are alive.
    // Keep this guard for an explicit imguiShutdown() after sokol_gfx is gone:
    // its GPU objects are no longer valid to destroy.
    if (sg_isvalid()) {
        forgetContext(imguiCtx_);   // drop its widget registry before the context goes
        detail::destroyTargetContext(simguiCtx_);
    }
    imguiCtx_ = nullptr;
    simguiCtx_ = {};
    initialized_ = false;
    renderPending_ = false;
    offscreenFrameCompleted_ = false;
    attempts_.clear();
    tc::logVerbose() << "ImGui shutdown";
}

void ImGuiManager::setupOffscreen() { setupOffscreen(0); }

void ImGuiManager::setupOffscreen(int initialVertices) {
    if (initialized_) return;
    offscreenOwner_ = true;
    const auto previous = simgui_tc_get_context();
    auto* previousImGui = ImGui::GetCurrentContext();
    initializeContext_(initialVertices);
    // Independent UI state must not share the window manager's ini file.
    ImGui::GetIO().IniFilename = nullptr;
    simgui_tc_set_context(previous);
    ImGui::SetCurrentContext(previousImGui);
    installDeadlineListeners_();
    // Cached Fbos may skip UI for any number of owning-window frames.
    renderListener_ = tc::events().onRender.listen([this]() {
        if (!offscreenFrameCompleted_) detail::settleWithoutImGuiFrame(imguiCtx_);
        offscreenFrameCompleted_ = false;
    }, 1000);
    exitListener_ = tc::internal::FrameworkEventAccess::listen(tc::events().exit,
        [this]() { shutdown(); }, tc::EventPriority::AfterApp);
}

// The io capture flags, honoured only while imgui is drawn (uiLive_)
bool ImGuiManager::wantsMouse_() const {
    if (!uiLive_) return false;
    simgui_tc_set_context(simguiCtx_);
    return ImGui::GetIO().WantCaptureMouse;
}

bool ImGuiManager::wantsKeyboard_() const {
    if (!uiLive_) return false;
    simgui_tc_set_context(simguiCtx_);
    return ImGui::GetIO().WantCaptureKeyboard;
}

bool ImGuiManager::begin() {
    if (!initialized_) { attempts_.push_back(false); return false; }
    // Expire queued input before NewFrame can consume it after a long idle.
    detail::settleOverdueValues(imguiCtx_);
    auto& target = tc::internal::currentTarget();
    if (offscreenOwner_ && !target.isFbo) {
        tc::logError("ImGui") << "offscreen UI requires an active Fbo";
        attempts_.push_back(false);
        return false;
    }
    simgui_frame_desc_t desc = {};
    desc.width = target.isFbo ? target.width : tc::getFramebufferWidth();
    desc.height = target.isFbo ? target.height : tc::getFramebufferHeight();
    desc.delta_time = static_cast<float>(tc::getDeltaTime());
    desc.dpi_scale = target.isFbo ? tc::internal::targetPixelScale() : tc::getDpiScale();
    const bool accepted = detail::beginTargetFrame(simguiCtx_, desc);
    attempts_.push_back(accepted);
    if (accepted) {
        synchronous_ = target.isFbo;
#if defined(_WIN32)
        // The IME handler runs at EndFrame and needs this window's HWND.
        if (!target.isFbo) ImGui::GetMainViewport()->PlatformHandleRaw = (void*)detail::currentWindowHwnd();
#endif
        beginFrame();
    }
    return accepted;
}

void ImGuiManager::end() {
    if (attempts_.empty()) return;
    const bool accepted = attempts_.back();
    attempts_.pop_back();
    if (!accepted) return;
    simgui_tc_set_context(simguiCtx_);
    if (!detail::validateTargetFrame(simguiCtx_)) return;
    swapFrames();
    // Public IO exposes processed characters and capture state, but no pending
    // mouse/key queue. Read it without changing ImGui's input trickling: each
    // remaining batch needs another frame, even when redraw requests coalesce.
    if (tc::getFpsSettings().drawFps == tc::EVENT_DRIVEN && !imguiCtx_->InputEventsQueue.empty()) {
        tc::redraw();
    }
    if (offscreenOwner_) offscreenFrameCompleted_ = true;
    if (synchronous_) detail::renderTargetFrame(simguiCtx_);
    else renderPending_ = true;
}

ImGuiManager::Scope ImGuiManager::scoped() { return Scope(*this); }

ImGuiManager& ImGuiManager::instance() {
    auto& slot = registry()[&tc::internal::currentWindowContext()];
    if (!slot) {
        slot.reset(new ImGuiManager());
        slot->registryOwned_ = true;
    }
    return *slot;
}

ImGuiManager* ImGuiManager::findForCurrentWindow() {
    auto& reg = registry();
    auto it = reg.find(&tc::internal::currentWindowContext());
    return (it != reg.end()) ? it->second.get() : nullptr;
}

ImGuiManager::~ImGuiManager() { if (!registryOwned_ && detail::hookRegistriesAlive) shutdown(); }

void ImGuiManager::installDeadlineListeners_() {
    // Settle no-draw widget deadlines before Runtime expires MCP replies.
    // This hook does not depend on any Window reaching afterFrame.
    overdueListener_ = tc::internal::runtimeMaintenanceEvent().listen([this]() {
        detail::settleOverdueValues(imguiCtx_);
    }, tc::EventPriority::BeforeApp);
    hotReloadUnloadListener_ = tc::events().hotReloadUnload.listen([this]() {
        shutdown();
    }, tc::EventPriority::App);
}

void ImGuiManager::initializeContext_(int initialVertices) {
    simgui_desc_t desc = {};
    // The backend info level normally maps to Verbose; growth is a Notice.
    desc.logger.func = [](const char* tag, uint32_t level, uint32_t item,
                          const char* message, uint32_t line, const char* file, void* data) {
        try {
            if (item == SIMGUI_LOGITEM_BUFFER_GROWN) {
                tc::logNotice("ImGui") << message;
            } else {
                tc::internal::sokolLog(tag, level, item, message, line, file, data);
            }
        } catch (...) {
            // Nothing may throw out of the backend's C logger callback.
        }
    };
    desc.max_vertices = initialVertices < 1 ? 65536 : initialVertices;
    desc.disable_set_mouse_cursor = offscreenOwner_;
    simguiCtx_ = simgui_tc_make_context(&desc);
    simgui_tc_set_context(simguiCtx_);
    imguiCtx_ = ImGui::GetCurrentContext();
#if defined(_WIN32)
    // An offscreen (Fbo) UI has no window of its own to place an IME at.
    if (!offscreenOwner_) ImGui::GetPlatformIO().Platform_SetImeDataFn = &detail::setWin32ImeData;
#endif
#if defined(__APPLE__) && TARGET_OS_OSX
    // EndFrame reports WantVisible=false when the active text field deactivates.
    // Offscreen contexts must never change their host window's text input state.
    if (!offscreenOwner_) ImGui::GetPlatformIO().Platform_SetImeDataFn = &detail::setMacosImeData;
#endif
    setContextOwner(imguiCtx_, &tc::internal::currentWindowContext());
    initialized_ = true;
}

std::unordered_map<tc::internal::WindowContext*,
                   std::unique_ptr<ImGuiManager>>& ImGuiManager::registry() {
    static std::unordered_map<tc::internal::WindowContext*,
                              std::unique_ptr<ImGuiManager>> reg;
    return reg;
}

ImGuiManager::Scope::Scope(ImGuiManager& manager) : manager_(manager),
        previous_(simgui_tc_get_context()), previousImGui_(ImGui::GetCurrentContext()),
        accepted_(manager.begin()) {}

ImGuiManager::Scope::~Scope() {
    manager_.end();
    simgui_tc_set_context(previous_);
    ImGui::SetCurrentContext(previousImGui_);
}

void imguiSetup() { imguiSetup(0); }

void imguiSetup(int initialVertices) {
    ImGuiManager::instance().setup(initialVertices);
    // Registration always happens; the host's tool level controls exposure.
    registerImGuiTools();
}

void imguiShutdown() {
    ImGuiManager::instance().shutdown();
}

bool imguiBegin() {
    return ImGuiManager::instance().begin();
}

void imguiEnd() {
    ImGuiManager::instance().end();
}

bool imguiWantsMouse() {
    return tc::isOverlayHovered();
}

bool imguiWantsKeyboard() {
    return tc::isOverlayFocused();
}

} // namespace tcx::imgui
