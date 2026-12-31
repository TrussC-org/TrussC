#pragma once

// =============================================================================
// tcxImGui.h - Dear ImGui addon for TrussC
// Definitions live in tcxImGuiImpl.h, compiled only by the platform TU.
// =============================================================================

#include <TrussC.h>
#include "imgui/imgui.h"
#include "sokol_imgui.h"
#include "tcImGuiHooks.h"
#include "tcImGuiTools.h"
#include "tcImGuiTarget.h"
#include <cstdlib>
#include <string>
#include <memory>
#include <unordered_map>

namespace tcx::imgui {

// ---------------------------------------------------------------------------
// ImGui manager
// ---------------------------------------------------------------------------
class Manager {
public:
    // Initialize (call in setup — from the App that drives the target window;
    // the manager binds to whichever window's context is current, so an
    // setup() inside a secondary window's App wires imgui to THAT window)
    void setup();
    // Initial capacity only; grows automatically. Values below 1 use 65536.
    void setup(int initialVertices);

    // Shutdown
    void shutdown();

    // Independent offscreen contexts install settlement/lifetime listeners only.
    // Initialize while the owning window is current, before opening a UI scope.
    Manager() = default;
    Manager(const Manager&) = delete;
    Manager& operator=(const Manager&) = delete;
    void setupOffscreen();
    // Same capacity policy as setup(int).
    void setupOffscreen(int initialVertices);

    // Returns false on a refused attempt. Pair every begin with end, and only
    // submit widgets when begin succeeds. Prefer scoped() for offscreen UI.
    bool begin();

    void end();

    class Scope {
    public:
        explicit Scope(Manager& manager);
        ~Scope();
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
        explicit operator bool() const { return accepted_; }
    private:
        Manager& manager_;
        simgui_tc_context previous_;
        ImGuiContext* previousImGui_;
        bool accepted_;
    };
    Scope scoped();

    bool isInitialized() const { return initialized_; }

    // Per-window access, keyed by the current WindowContext: the main App and
    // each secondary window's App get their own manager (own ImGui context).
    static Manager& instance();

    // Lookup without creating (overlay queries, wants-helpers). May be null.
    static Manager* findForCurrentWindow();

public:
    // Explicitly owned managers have RAII teardown. Registry managers use the
    // exit/unload hooks; other process statics may already be gone at destruction.
    ~Manager();
private:
    std::shared_ptr<int> retirementLifetime_ = std::make_shared<int>(0);
    std::shared_ptr<trussc::internal::AppCancellation> appCancellation_;
    void installDeadlineListeners_();

    void initializeContext_(int initialVertices);

    static std::unordered_map<trussc::internal::WindowContext*,
                              std::unique_ptr<Manager>>& registry();

    simgui_tc_context simguiCtx_ {};
    ImGuiContext* imguiCtx_ = nullptr;   // the ImGui context inside simguiCtx_

    bool initialized_ = false;
    bool renderPending_ = false;
    bool offscreenOwner_ = false;
    bool registryOwned_ = false;
    bool synchronous_ = false;
    bool offscreenFrameCompleted_ = false;
    std::vector<bool> attempts_;
    trussc::EventListener exitListener_;
    trussc::EventListener hotReloadUnloadListener_;   // on Runtime hotReloadUnload
    trussc::EventListener renderListener_;
    trussc::EventListener overdueListener_;   // on Runtime maintenance before MCP expiry
    trussc::EventListener eventListener_;

    // Input arbitration: consume listeners (-20) + pointer-gesture capture.
    bool pointerCaptured_ = false;  // imgui owns the current press→release gesture
    // An imgui frame was rendered in the last window frame. The io capture
    // flags (WantCaptureMouse / WantCaptureKeyboard) are only recomputed by
    // NewFrame, so when the app stops drawing imgui they freeze at their last
    // value; input arbitration and the overlay queries ignore them then.
    bool uiLive_ = false;
    bool wantsMouse_() const;
    bool wantsKeyboard_() const;
    trussc::EventListener mousePressConsume_;
    trussc::EventListener mouseReleaseConsume_;
    trussc::EventListener mouseDragConsume_;
    trussc::EventListener mouseMoveConsume_;
    trussc::EventListener mouseScrollConsume_;
    trussc::EventListener keyPressConsume_;
    trussc::EventListener charConsume_;
    trussc::EventListener keyReleaseConsume_;
};

// ---------------------------------------------------------------------------
// Convenience functions
// ---------------------------------------------------------------------------

void setup();
void setup(int initialVertices);

void shutdown();

// tcxImGui forwards input but does not request redraws; in EVENT_DRIVEN mode,
// one redraw() per event can leave trickled input pending. Render continuously
// while the UI is in use (e.g. trussc::setFps(60)); see README.md, "EVENT_DRIVEN input".
bool begin();

void end();

bool wantsMouse();

bool wantsKeyboard();

} // namespace tcx::imgui

// Compatibility names are removed in v1.0.0.
namespace tcx { using ImGuiManager [[deprecated("Use tcx::imgui::Manager. Will be removed in v1.0.0")]] = tcx::imgui::Manager; }

namespace tcx::imgui { [[deprecated("Use tcx::imgui::setup. Will be removed in v1.0.0")]]
inline void imguiSetup() { return tcx::imgui::setup(); } }

namespace tcx::imgui { [[deprecated("Use tcx::imgui::setup. Will be removed in v1.0.0")]]
inline void imguiSetup(int initialVertices) { return tcx::imgui::setup(initialVertices); } }

namespace tcx::imgui { [[deprecated("Use tcx::imgui::shutdown. Will be removed in v1.0.0")]]
inline void imguiShutdown() { return tcx::imgui::shutdown(); } }

namespace tcx::imgui { [[deprecated("Use tcx::imgui::begin. Will be removed in v1.0.0")]]
inline bool imguiBegin() { return tcx::imgui::begin(); } }

namespace tcx::imgui { [[deprecated("Use tcx::imgui::end. Will be removed in v1.0.0")]]
inline void imguiEnd() { return tcx::imgui::end(); } }

namespace tcx::imgui { [[deprecated("Use tcx::imgui::wantsMouse. Will be removed in v1.0.0")]]
inline bool imguiWantsMouse() { return tcx::imgui::wantsMouse(); } }

namespace tcx::imgui { [[deprecated("Use tcx::imgui::wantsKeyboard. Will be removed in v1.0.0")]]
inline bool imguiWantsKeyboard() { return tcx::imgui::wantsKeyboard(); } }

namespace tcx::imgui {
using ImGuiManager [[deprecated("Use tcx::imgui::Manager. Will be removed in v1.0.0")]] = Manager;
}

// Import the attributed forwarders themselves so importing both scopes is unambiguous.
namespace tcx {
using imgui::imguiSetup;
using imgui::imguiShutdown;
using imgui::imguiBegin;
using imgui::imguiEnd;
using imgui::imguiWantsMouse;
using imgui::imguiWantsKeyboard;
}
