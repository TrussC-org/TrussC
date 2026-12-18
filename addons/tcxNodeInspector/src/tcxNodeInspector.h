#pragma once

// =============================================================================
// tcxNodeInspector - Unity-like runtime hierarchy + reflected property inspector
// for TrussC's Node tree.
//
// Drop it into any app that already uses tcxImGui:
//
//     Inspector inspector;          // a member of your App
//
//     void draw() override {
//         tcx::imgui::begin();
//         inspector.draw(*sceneRoot);   // tree + inspector + gizmo
//         tcx::imgui::end();
//     }
//
// It renders three things: a Hierarchy tree, an Inspector panel that edits the
// selected node's reflected members (TC_REFLECT), and an on-canvas gizmo at the
// selection. Selection IS the Node system's own selection
// (getSelectedNode/setSelectedNode), so clicking a node on the canvas and
// clicking it in the tree drive the same thing — and clicking the inspector
// itself never clears the selection (overlay input arbitration in core).
// =============================================================================

#include <TrussC.h>
#include <tcxImGui.h>
#include "imgui/imgui_stdlib.h"   // ImGui::InputText(label, std::string*)
#include <cstdio>
#include <memory>
#include <vector>

namespace tcx::nodeinspector {

class Inspector;

namespace internal {
// Tests only: record a hand edit of `member` (of `mod` when non-null) the way
// the Inspector panel does, without an ImGui frame (tcxNodeInspector/tests).
void recordTouchedForTests(Inspector& inspector, ::trussc::Node* node, ::trussc::Mod* mod,
                           const std::string& member);
}

// Renders each reflected member as the matching ImGui widget. Read-only
// values (getter-only TC_VALUE) render grayed out; enums render as a combo of
// their labels; image-like values (an Fbo, Image or VideoPlayer member) render
// as a thumbnail with their size and format, never editable. Public so an app can use it (or a subclass that overrides a
// visit()) in its own ImGui panel via node->reflectMembers(r). The Inspector
// always builds this base class itself, so a subclass does not change the
// Inspector's widgets or its touched record.
struct Reflector : ::trussc::Reflector {
    // Members changed through their widget in this pass, as member paths
    // ("radius", nested groups joined by '.': "outline.color"). The inspector
    // records its own reflector's list as touched; in a subclass used
    // elsewhere, an override that calls edit(name, ...) adds to this list.
    std::vector<std::string> edited;

    bool visit(const char* n, float& v) override       { return edit(n, [&] { return ImGui::DragFloat(n, &v, 0.5f); }); }
    bool visit(const char* n, int& v) override         { return edit(n, [&] { return ImGui::DragInt(n, &v); }); }
    bool visit(const char* n, bool& v) override        { return edit(n, [&] { return ImGui::Checkbox(n, &v); }); }
    bool visit(const char* n, ::trussc::Vec2& v) override  { return edit(n, [&] { return ImGui::DragFloat2(n, &v.x, 0.5f); }); }
    bool visit(const char* n, ::trussc::Vec3& v) override  { return edit(n, [&] { return ImGui::DragFloat3(n, &v.x, 0.5f); }); }
    bool visit(const char* n, ::trussc::Color& v) override { return edit(n, [&] { return ImGui::ColorEdit4(n, &v.r); }); }
    bool visit(const char* n, std::string& v) override { return edit(n, [&] { return ImGui::InputText(n, &v); }); }
    bool visit(const char* n, int& v, const ::trussc::EnumLabelSpan& labels) override {
        return edit(n, [&] {
            const char* preview = (v >= 0 && v < labels.count) ? labels.labels[v] : "(?)";
            bool changed = false;
            if (ImGui::BeginCombo(n, preview)) {
                for (int i = 0; i < labels.count; i++) {
                    if (ImGui::Selectable(labels.labels[i], i == v)) { v = i; changed = true; }
                }
                ImGui::EndCombo();
            }
            return changed;
        });
    }

    // An image-like member (Fbo, Image, VideoPlayer, ...): a thumbnail with the
    // aspect ratio kept, and "W×H FORMAT" (or "not allocated") beside it.
    // Read-only: nothing is edited or recorded as touched.
    bool visit(const char* n, ::trussc::HasTexture& v) override {
        if (suppressDepth_ == 0) showImage(n, v);
        return false;
    }

    // A composite member (nested type / TC_REFLECT_FREE) renders as a
    // collapsible, indented tree node. When a group is collapsed we suppress
    // its whole subtree so the reflected children draw nothing.
    void beginGroup(const char* name) override {
        depth_++;
        groupNames_.push_back(name);
        if (suppressDepth_ > 0) { groupState_.push_back(0); return; }
        bool open = ImGui::TreeNodeEx(
            name, ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth);
        if (open) {
            groupState_.push_back(1);   // open -> needs TreePop
        } else {
            groupState_.push_back(2);   // collapsed -> suppress contents, no TreePop
            suppressDepth_ = depth_;
        }
    }
    void endGroup() override {
        int state = groupState_.back();
        groupState_.pop_back();
        if (state == 1) ImGui::TreePop();
        if (suppressDepth_ == depth_) suppressDepth_ = 0;
        groupNames_.pop_back();
        depth_--;
    }

protected:
    // The image row of visit(HasTexture&); defined in tcxNodeInspector.cpp.
    void showImage(const char* name, ::trussc::HasTexture& image);

    // Run a widget; suppress inside a collapsed group, gray out when read-only.
    // A change is recorded in `edited` under the member's path. A value the
    // MCP tools wrote (tcx_imgui_input) also makes the widget return true, so
    // the change is applied, but it is not an edit by hand: not recorded.
    template <class F>
    bool edit(const char* name, F&& widget) {
        if (suppressDepth_ > 0) return false;
        if (!isReadOnly()) {
            const unsigned int injectedBefore = tcx::imgui::detail::injectedValueCount();
            bool changed = widget();
            const bool injected = tcx::imgui::detail::injectedValueCount() != injectedBefore;
            if (changed && name && !injected) {
                std::string path;
                for (auto& g : groupNames_) { path += g; path += '.'; }
                edited.push_back(path + name);
            }
            return changed;
        }
        ImGui::BeginDisabled(true);
        widget();
        ImGui::EndDisabled();
        return false;
    }
    // Unnamed form (kept for overrides written against it): nothing is recorded.
    template <class F>
    bool edit(F&& widget) { return edit(nullptr, std::forward<F>(widget)); }

private:
    int depth_ = 0;                  // current group nesting depth
    int suppressDepth_ = 0;          // >0: suppress until we exit this depth
    std::vector<int> groupState_;    // per open group: 0 suppressed, 1 open, 2 collapsed
    std::vector<std::string> groupNames_;   // enclosing group names (member paths)
};

// A single debug overlay per app — Inspector is a singleton, not something
// you instantiate. The init / autonomous API is static (attach / toggle keys);
// everything else (style, selection, manual draw) hangs off instance(). Drop it
// in with one line in setup() and no member:
//
//     Inspector::attach(KEY_F1);                 // autonomous, F1 toggles
//     Inspector::attach(KEY_F1).setAccent(...);  // static call chains into instance
//
class Inspector {
public:
    // The one inspector. Constructed on first use (Meyers singleton). Use this
    // to reach the instance-level API (style, selection, manual draw).
    static Inspector& instance() {
        static Inspector inst;
        return inst;
    }

    // Look & feel. Inspectors get cramped fast, so the defaults are compact and
    // the panel background is semi-transparent. The accent recolors the title
    // bars / selection so an inspector reads as visually distinct from an app's
    // own ImGui windows.
    struct Style {
        bool        compact     = true;                    // tight padding / spacing
        float       windowAlpha = 0.65f;                   // panel bg transparency (0..1)
        ::trussc::Color accent{0.16f, 0.55f, 0.62f, 1.0f};     // teal — title bars / selection

        // Gizmo (Unity-style handles at the selected node; hold SHIFT for the
        // rotation rings, plain for the move axes — the mode is locked while a
        // drag is in flight)
        bool  showGizmo      = true;    // draw the gizmo at the selected node
        bool  gizmoDraggable = true;    // grab a handle to move / rotate the node
        float gizmoLength    = 35.0f;   // handle length / ring radius on screen (px)
        float gizmoThickness = 2.0f;    // handle line width (px)
        float gizmoScale     = 1.0f;    // multiplier on all gizmo dimensions
    };

    Style& style() { return style_; }
    Inspector& setAccent(const ::trussc::Color& c) { style_.accent = c; return *this; }
    Inspector& setWindowAlpha(float a)         { style_.windowAlpha = a; return *this; }
    Inspector& setCompact(bool b)              { style_.compact = b; return *this; }
    Inspector& setGizmoScale(float s)          { style_.gizmoScale = s; return *this; }

    // Master on/off (default on). While disabled, draw() and the individual
    // panel methods render nothing — no Hierarchy / Inspector windows and no
    // selection gizmo — so the whole tool disappears with one call. Selection
    // itself is untouched (it's the Node system's), so re-enabling picks up
    // where you left off. Typical use: toggle from a key handler.
    Inspector& setEnabled(bool e) { enabled_ = e; return *this; }
    bool isEnabled() const            { return enabled_; }
    Inspector& toggle()           { enabled_ = !enabled_; return *this; }

    // Everything: hierarchy tree + inspector + gizmo. Call between
    // tcx::imgui::begin() / tcx::imgui::end().
    void draw(::trussc::Node& root);

    // The individual panels, if you'd rather place them yourself.
    void drawHierarchy(::trussc::Node& root);
    void drawInspector();
    void drawGizmo();

    // Register the gizmo's mouse listeners (consume + capture: a press that
    // grabs a handle owns the whole gesture, the node tree never sees it).
    // Called automatically on the first draw(); idempotent. Public so headless
    // tests / manual setups can wire input without an ImGui frame.
    void enableGizmoInput();

    bool isGizmoDragging() const { return dragAxis_ >= 0; }

    // -------------------------------------------------------------------------
    // Autonomous mode (static — drives the singleton)
    // -------------------------------------------------------------------------
    // attach() makes the inspector draw itself every frame — call it once in
    // setup() and write nothing in your app's draw(). It ensures imgui is
    // initialized (tcx::imgui::setup) and then drives tcx::imgui::begin()/draw(root)/tcx::imgui::end()
    // from an onRender listener — after the scene is drawn, so the gizmo's camera
    // projection is current-frame, and before tcxImGui's render. Root defaults to
    // getRootNode() (the running App); pass one to inspect a subtree instead.
    // That root is held weakly (like every node the inspector keeps between
    // frames): once it is freed, the inspector shows the parent the root was
    // last seen under (updated every frame while the root lives, so adding
    // or reparenting it after attach() is followed), and once that is gone
    // too (or there was none), getRootNode().
    // Each returns the singleton, so a call chains into the instance API
    // (e.g. Inspector::attach(KEY_F1).setAccent(...)).
    //
    // attach() OWNS the imgui frame. If your app also drives imgui itself, don't
    // attach() — call instance().draw(root) inside your own tcx::imgui::begin()/tcx::imgui::end().
    static Inspector& attach();
    static Inspector& attach(::trussc::Node& root);
    static Inspector& attach(int toggleKey);                  // attach() + setToggleKey
    static Inspector& attach(::trussc::Node& root, int toggleKey);
    static void detach();                                         // stop drawing itself
    static bool isAttached() { return static_cast<bool>(instance().autoDraw_); }

    // Toggle key(s): pressing any registered key flips the inspector on/off
    // (toggle()). The key listener is installed on the first set/add and stays
    // for the app's lifetime; these just edit the key set, so a cleared set
    // simply never matches. Works with or without attach().
    static Inspector& setToggleKey(int key);     // replace the set with one key
    static Inspector& addToggleKey(int key);     // add one key
    static Inspector& clearToggleKeys();         // forget all keys (listener stays)

    // -------------------------------------------------------------------------
    // Multi-selection
    // -------------------------------------------------------------------------
    // Lives in the inspector, NOT in core: core's selection stays the single
    // "last picked node" (the PRIMARY — what the Inspector panel shows), and
    // this list extends it. Cmd/Ctrl+click toggles membership (canvas and
    // tree); a plain click anywhere collapses back to a single node (observed
    // each frame — no core hooks). Entries are weak, so destroyed nodes drop
    // out by themselves.
    //
    // With 2+ nodes selected the gizmo moves to the selection centroid; its
    // axes use the nodes' shared frame when all global orientations match,
    // otherwise the world axes. Dragging translates every selected node.
    // Rotation rings stay single-node.
    std::vector<::trussc::Node*> getSelection();          // pruned, insertion order
    bool isSelected(const ::trussc::Node* n);
    void select(::trussc::Node* n);                       // replace ( = plain click)
    void toggleInSelection(::trussc::Node* n);            // = Cmd/Ctrl+click
    void clearSelection();

    // -------------------------------------------------------------------------
    // Touched: what the user changed by hand, per node
    // -------------------------------------------------------------------------
    // Every member edited in the Inspector panel (the name field included) and
    // every node moved / rotated with the gizmo is recorded under its node,
    // mod and member path until resetTouched(). Changes made from code or by
    // the MCP tool tc_set_node_members are not recorded. The MCP tool
    // tcx_imgui_get_touched reports them (key "inspector") with each member's
    // current value, in the tc_get_node_tree encoding; tcx_imgui_reset_touched
    // clears them along with the ImGui widgets' record.
    ::trussc::Json getTouched();
    void resetTouched() { touched_.clear(); }

private:
    friend void internal::recordTouchedForTests(Inspector&, ::trussc::Node*, ::trussc::Mod*,
                                                const std::string&);

    std::shared_ptr<int> retirementLifetime_ = std::make_shared<int>(0);
    std::shared_ptr<trussc::internal::AppCancellation> appCancellation_;
    Style    style_;
    bool     enabled_      = true;
    std::string nameBuf_;
    uint64_t nameBufFor_   = 0;

    // Singleton: no user-constructed instances (use instance() / the static API).
    Inspector();
    Inspector(const Inspector&) = delete;
    Inspector& operator=(const Inspector&) = delete;

    void drawTreeNode(const ::trussc::Node::Ptr& node);
    void syncNameBuf(::trussc::Node* node);

    // --- autonomous mode -----------------------------------------------------
    void doAttach();                          // tcx::imgui::setup + onRender listener
    void doDetach();                          // drop the frame driver
    void ensureToggleKeyListener();
    void ensureExitGuard();                   // drop listeners at exit / hot reload unload
    void releaseListeners();                  // the cleanup both run
    ::trussc::EventListener autoDraw_;             // onRender frame driver (attach)
    std::weak_ptr<::trussc::Node> attachRoot_;     // empty or gone => attachParent_
    std::weak_ptr<::trussc::Node> attachParent_;   // attachRoot_'s last seen parent; gone => getRootNode()
    std::vector<int>    toggleKeys_;
    ::trussc::EventListener toggleKeyListener_;    // installed once, then lives on
    ::trussc::EventListener exitListener_;         // clears the above while events() is alive
    ::trussc::EventListener hotReloadUnloadListener_;   // same, before a hot reload unloads this generation

    // --- gizmo ---------------------------------------------------------------
    enum class GizmoMode { Translate, Rotate };

    // Screen-space geometry of the gizmo for one node, projected through the
    // node's own camera context. Translate mode fills the axis handles; rotate
    // mode fills the rings (sampled world-space circles around each local axis).
    struct AxisGeom {
        bool      valid = false;
        ::trussc::Vec3 dir;       // world-space unit direction of the local axis
        ::trussc::Vec2 p0, p1;    // screen-space handle segment (translate mode)
        std::vector<::trussc::Vec2> ring;   // closed polyline (rotate mode)
    };
    struct GizmoGeom {
        bool       valid = false;
        ::trussc::Vec3 origin;        // node origin, world space
        ::trussc::Vec2 screenOrigin;
        AxisGeom   axis[3];       // local X / Y / Z
    };

    GizmoGeom computeGizmoGeom(::trussc::Node* node, GizmoMode mode) const;
    GizmoGeom computeGizmoGeomFrame(const ::trussc::Vec3& origin, const ::trussc::Vec3 axes[3],
                                    const std::shared_ptr<const ::trussc::CameraContext>& ctx,
                                    GizmoMode mode) const;
    GizmoGeom computeGizmoGeomMulti(const std::vector<::trussc::Node*>& sel, GizmoMode mode) const;
    int  pickAxis(const GizmoGeom& g, const ::trussc::Vec2& mouse) const;
    int  pickRing(const GizmoGeom& g, const ::trussc::Vec2& mouse) const;
    bool axisParamForMouse(const std::shared_ptr<const ::trussc::CameraContext>& ctx,
                           const ::trussc::Vec2& mouse, float& outS) const;
    bool ringAngleForMouse(const std::shared_ptr<const ::trussc::CameraContext>& ctx,
                           const ::trussc::Vec2& mouse, ::trussc::Vec3& outDirFromOrigin) const;
    bool gizmoPressHandler(const ::trussc::MouseEventArgs& e);
    void gizmoDragHandler(::trussc::MouseDragEventArgs& e);
    void gizmoReleaseHandler(::trussc::MouseEventArgs& e);

    bool gizmoInputEnabled_ = false;
    ::trussc::EventListener gizmoPress_, gizmoDrag_, gizmoRelease_;
    int        hoverAxis_ = -1;       // visual feedback (computed in drawGizmo)
    int        dragAxis_  = -1;       // claimed at press; -1 = not dragging
    GizmoMode  dragMode_  = GizmoMode::Translate;   // locked for the whole gesture
    std::weak_ptr<::trussc::Node> dragNode_;   // primary at press (cancel if selection dies)
    ::trussc::Vec3 dragWorldStart_;       // gizmo origin at press (node / centroid)
    ::trussc::Vec3 dragAxisDir_;          // world unit axis (move dir / rotation normal)
    float      dragS0_ = 0.0f;        // translate: axis parameter of the grab point
    ::trussc::Vec3 dragV0_;               // rotate: unit origin->grab dir in the ring plane
    ::trussc::Vec3 dragVPrev_;            // rotate: previous event's dir (for accumulation)
    float      dragAngleAccum_ = 0.0f;   // rotate: unwrapped angle since press
    ::trussc::Vec3 dragEulerStart_;       // rotate: node euler at press (the channel base)

    // translate: every selected node's world position at press (weak: a node
    // destroyed mid-drag silently drops out)
    std::vector<std::pair<std::weak_ptr<::trussc::Node>, ::trussc::Vec3>> dragStarts_;

    // --- multi-selection -------------------------------------------------------
    std::vector<std::weak_ptr<::trussc::Node>> selection_;
    std::weak_ptr<::trussc::Node> lastPrimary_;   // last core selectedNode we synced with
    void reconcileSelection();            // prune dead + collapse on external change

    // --- touched ---------------------------------------------------------------
    // Keyed by node + mod type (short name, as getModByTypeName()) + member
    // path. The Inspector's widgets are reused for whichever node is selected
    // (one ImGuiID for "radius" of every node), so the ImGui-level record
    // can't say whose value it was — hence this one, and the Hierarchy /
    // Inspector panels are kept out of the ImGui record.
    struct TouchedMember {
        std::weak_ptr<::trussc::Node> node;
        uint64_t          nodeId = 0;
        std::string       nodeType, nodeName;
        std::string       modType;         // short type name; empty = the node's own member
        std::string       member;          // "pos", "outline.color", "name"
        ::trussc::Json        value;           // as of the last edit / read (reported once gone)
    };
    std::vector<TouchedMember> touched_;
    void recordTouched(::trussc::Node* node, ::trussc::Mod* mod, const std::string& member);
};

} // namespace tcx::nodeinspector

// Compatibility names are removed in v1.0.0.
namespace tcx { using ImGuiReflector [[deprecated("Use tcx::nodeinspector::Reflector. Will be removed in v1.0.0")]] = tcx::nodeinspector::Reflector; }
namespace tcx { using NodeInspector [[deprecated("Use tcx::nodeinspector::Inspector. Will be removed in v1.0.0")]] = tcx::nodeinspector::Inspector; }

namespace tcx::nodeinspector {
using NodeInspector [[deprecated("Use tcx::nodeinspector::Inspector. Will be removed in v1.0.0")]] = Inspector;
}

namespace tcx::nodeinspector {
using ImGuiReflector [[deprecated("Use tcx::nodeinspector::Reflector. Will be removed in v1.0.0")]] = Reflector;
}
