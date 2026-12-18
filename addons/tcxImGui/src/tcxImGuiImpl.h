#pragma once

// Included only by the platform TU that compiles Dear ImGui.
#include "tcxImGui.h"
#include "tcImGuiToolsImpl.h"
namespace tcx::imgui {

namespace detail {
inline void setCoreImeData(ImGuiContext* context, ImGuiViewport* viewport, ImGuiPlatformImeData* data) {
    const auto found = contexts().find(context);
    if (found == contexts().end() || !found->second.owner) return;
    auto* owner = static_cast<const trussc::internal::WindowContext*>(found->second.owner);
    auto* window = owner->hostWindow;
    if (!window || !window->isOpen()) return;
    window->setImePresentation(trussc::ImePresentation::System);
    window->setImeEnabled(data->WantTextInput || data->WantVisible);
    if (!data->WantVisible) return;
    // ImGui positions are in its logical viewport coordinates. Core accepts
    // the owning App's content units, including pixelPerfect mode.
    const float scale = trussc::internal::pixelPerfectMode() ? owner->dpiScale : 1.0f;
    window->setImeCaretRect(trussc::Rect((data->InputPos.x - viewport->Pos.x) * scale,
        (data->InputPos.y - viewport->Pos.y) * scale, scale, data->InputLineHeight * scale));
}
} // namespace detail

void Manager::setup() { setup(0); }

void Manager::setup(int initialVertices) {
    if (initialized_) return;

    offscreenOwner_ = false;
    initializeContext_(initialVertices);

    // Listen to beforePresent for rendering. events() resolves against the
    // CURRENT window context, so these listeners land on this window's
    // event streams (main or secondary alike).
    renderListener_ = trussc::events().onRender.listen([this]() {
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
    eventListener_ = trussc::events().rawEvent.listen([this](const sapp_event& ev) {
        simgui_tc_set_context(simguiCtx_);
        simgui_handle_event(&ev);
        if (trussc::getFpsSettings().drawFps == trussc::EVENT_DRIVEN && !imguiCtx_->InputEventsQueue.empty()) {
            trussc::redraw();
        }
    }, trussc::EventPriority::BeforeApp);

    // Overlay capture queries — tell the framework when imgui owns the
    // pointer / keyboard so node-tree hover is suppressed under panels and
    // user code can guard raw input (isOverlayHovered/isOverlayFocused).
    // Installed once, shared by all windows: the query resolves the
    // manager of the window whose context is current when it is asked.
    trussc::internal::overlayHoveredQuery() = []() {
        Manager* m = Manager::findForCurrentWindow();
        if (!m || !m->isInitialized()) return false;
        return m->wantsMouse_();
    };
    trussc::internal::overlayFocusedQuery() = []() {
        Manager* m = Manager::findForCurrentWindow();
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
    mousePressConsume_ = trussc::events().mousePressed.listen([this](trussc::MouseEventArgs& e) {
        if (wantsMouse_()) { pointerCaptured_ = true; e.consumed = true; }
    }, -20);
    mouseReleaseConsume_ = trussc::events().mouseReleased.listen([this](trussc::MouseEventArgs& e) {
        if (pointerCaptured_) { e.consumed = true; pointerCaptured_ = false; }
    }, -20);
    mouseDragConsume_ = trussc::events().mouseDragged.listen([this](trussc::MouseDragEventArgs& e) {
        if (pointerCaptured_) e.consumed = true;
    }, -20);
    mouseMoveConsume_ = trussc::events().mouseMoved.listen([this](trussc::MouseMoveEventArgs& e) {
        if (wantsMouse_()) e.consumed = true;
    }, -20);
    mouseScrollConsume_ = trussc::events().mouseScrolled.listen([this](trussc::ScrollEventArgs& e) {
        if (wantsMouse_()) e.consumed = true;
    }, -20);
    charConsume_ = trussc::events().charInput.listen([this](trussc::CharEventArgs& e) {
        if (wantsKeyboard_()) e.consumed = true;
    }, -20);
    keyPressConsume_ = trussc::events().keyPressed.listen([this](trussc::KeyEventArgs& e) {
        if (wantsKeyboard_()) e.consumed = true;
    }, -20);
    keyReleaseConsume_ = trussc::events().keyReleased.listen([this](trussc::KeyEventArgs& e) {
        if (wantsKeyboard_()) e.consumed = true;
    }, -20);

    // Auto-teardown at the framework's exit event, while sokol_gfx and the
    // event system are still alive. Apps don't need to call shutdown()
    // themselves (calling it stays harmless — shutdown() is idempotent).
    // Mandatory teardown survives clear() from App::exit().
    exitListener_ = trussc::internal::FrameworkEventAccess::listen(trussc::events().exit,
        [this]() { shutdown(); }, trussc::EventPriority::AfterApp);

    appCancellation_ = trussc::internal::ownAppCancellation([this, lifetime = std::weak_ptr<int>(retirementLifetime_)] {
        if (!lifetime.expired()) shutdown();
    });
    trussc::logVerbose() << "ImGui initialized";
}

void Manager::shutdown() {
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
    // Keep this guard for an explicit shutdown() after sokol_gfx is gone:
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
    trussc::logVerbose() << "ImGui shutdown";
}

void Manager::setupOffscreen() { setupOffscreen(0); }

void Manager::setupOffscreen(int initialVertices) {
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
    renderListener_ = trussc::events().onRender.listen([this]() {
        if (!offscreenFrameCompleted_) detail::settleWithoutImGuiFrame(imguiCtx_);
        offscreenFrameCompleted_ = false;
    }, 1000);
    exitListener_ = trussc::internal::FrameworkEventAccess::listen(trussc::events().exit,
        [this]() { shutdown(); }, trussc::EventPriority::AfterApp);
}

// The io capture flags, honoured only while imgui is drawn (uiLive_)
bool Manager::wantsMouse_() const {
    if (!uiLive_) return false;
    simgui_tc_set_context(simguiCtx_);
    return ImGui::GetIO().WantCaptureMouse;
}

bool Manager::wantsKeyboard_() const {
    if (!uiLive_) return false;
    simgui_tc_set_context(simguiCtx_);
    return ImGui::GetIO().WantCaptureKeyboard;
}

bool Manager::begin() {
    if (!initialized_) { attempts_.push_back(false); return false; }
    // Expire queued input before NewFrame can consume it after a long idle.
    detail::settleOverdueValues(imguiCtx_);
    auto& target = trussc::internal::currentTarget();
    if (offscreenOwner_ && !target.isFbo) {
        trussc::logError("ImGui") << "offscreen UI requires an active Fbo";
        attempts_.push_back(false);
        return false;
    }
    simgui_frame_desc_t desc = {};
    desc.width = target.isFbo ? target.width : trussc::getFramebufferWidth();
    desc.height = target.isFbo ? target.height : trussc::getFramebufferHeight();
    desc.delta_time = static_cast<float>(trussc::getDeltaTime());
    desc.dpi_scale = target.isFbo ? trussc::internal::targetPixelScale() : trussc::getDpiScale();
    const bool accepted = detail::beginTargetFrame(simguiCtx_, desc);
    attempts_.push_back(accepted);
    if (accepted) {
        synchronous_ = target.isFbo;
        beginFrame();
    }
    return accepted;
}

void Manager::end() {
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
    if (trussc::getFpsSettings().drawFps == trussc::EVENT_DRIVEN && !imguiCtx_->InputEventsQueue.empty()) {
        trussc::redraw();
    }
    if (offscreenOwner_) offscreenFrameCompleted_ = true;
    if (synchronous_) detail::renderTargetFrame(simguiCtx_);
    else renderPending_ = true;
}

Manager::Scope Manager::scoped() { return Scope(*this); }

Manager& Manager::instance() {
    auto& slot = registry()[&trussc::internal::currentWindowContext()];
    if (!slot) {
        slot.reset(new Manager());
        slot->registryOwned_ = true;
    }
    return *slot;
}

Manager* Manager::findForCurrentWindow() {
    auto& reg = registry();
    auto it = reg.find(&trussc::internal::currentWindowContext());
    return (it != reg.end()) ? it->second.get() : nullptr;
}

Manager::~Manager() { if (!registryOwned_ && detail::hookRegistriesAlive) shutdown(); }

void Manager::installDeadlineListeners_() {
    // Settle no-draw widget deadlines before Runtime expires MCP replies.
    // This hook does not depend on any Window reaching afterFrame.
    overdueListener_ = trussc::internal::runtimeMaintenanceEvent().listen([this]() {
        detail::settleOverdueValues(imguiCtx_);
    }, trussc::EventPriority::BeforeApp);
    hotReloadUnloadListener_ = trussc::events().hotReloadUnload.listen([this]() {
        shutdown();
    }, trussc::EventPriority::App);
}

void Manager::initializeContext_(int initialVertices) {
    simgui_desc_t desc = {};
    // The backend info level normally maps to Verbose; growth is a Notice.
    desc.logger.func = [](const char* tag, uint32_t level, uint32_t item,
                          const char* message, uint32_t line, const char* file, void* data) {
        try {
            if (item == SIMGUI_LOGITEM_BUFFER_GROWN) {
                trussc::logNotice("ImGui") << message;
            } else {
                trussc::internal::sokolLog(tag, level, item, message, line, file, data);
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
    // An offscreen (Fbo) UI has no native caret destination.
    ImGui::GetPlatformIO().Platform_SetImeDataFn = offscreenOwner_ ? nullptr : &detail::setCoreImeData;
    setContextOwner(imguiCtx_, &trussc::internal::currentWindowContext());
    initialized_ = true;
}

std::unordered_map<trussc::internal::WindowContext*,
                   std::unique_ptr<Manager>>& Manager::registry() {
    static std::unordered_map<trussc::internal::WindowContext*,
                              std::unique_ptr<Manager>> reg;
    return reg;
}

Manager::Scope::Scope(Manager& manager) : manager_(manager),
        previous_(simgui_tc_get_context()), previousImGui_(ImGui::GetCurrentContext()),
        accepted_(manager.begin()) {}

Manager::Scope::~Scope() {
    manager_.end();
    simgui_tc_set_context(previous_);
    ImGui::SetCurrentContext(previousImGui_);
}

void setup() { setup(0); }

void setup(int initialVertices) {
    Manager::instance().setup(initialVertices);
    // Registration always happens; the host's tool level controls exposure.
    registerImGuiTools();
}

void shutdown() {
    Manager::instance().shutdown();
}

bool begin() {
    return Manager::instance().begin();
}

void end() {
    Manager::instance().end();
}

bool wantsMouse() {
    return trussc::isOverlayHovered();
}

bool wantsKeyboard() {
    return trussc::isOverlayFocused();
}

} // namespace tcx::imgui
