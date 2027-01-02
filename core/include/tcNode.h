#pragma once
#include "tc/utils/tcAnnotations.h"

// tcNode.h declares its direct dependencies, included in dependency order
// (foundation types first, then the headers that build on them) instead of
// self-including the TrussC.h umbrella. Apps should still `#include <TrussC.h>`.
// NOTE: this is not yet a fully standalone header — some of these dependency
// headers (e.g. tcMesh.h) are themselves not self-contained and still rely on
// the umbrella's include order. Making the whole tree self-contained is a
// separate, ongoing effort; these explicit includes are a step toward it.
#include "tcMath.h"                          // Vec2 / Vec3 / Mat4 / Quaternion
#include "tcColor.h"                          // Color
#include "tc/events/tcEvent.h"                // Event
#include "tc/events/tcEventListener.h"        // EventListener
#include "tc/events/tcCoreEvents.h"           // events()
#include "tc/graphics/tcMesh.h"               // Mesh
#include "tc/3d/tcMaterial.h"                 // Material
#include "tc/graphics/tcCameraContext.h"      // CameraContext
#include "tc/graphics/tcTransform.h"          // pushMatrix / translate / rotate / scale
#include "tc/app/tcMouseGlobal.h"             // getGlobalMouseX/Y, ...
#include "tc/utils/tcOnceGate.h"
#include "tc/utils/tcTime.h"                  // getElapsedTime*
#include "tc/types/tcMod.h"                   // Mod, EventArgs, Ray, reflection
#include "tc/utils/tcAsyncScheduler.h"
#include "tc/utils/tcTypeName.h"
#include "tc/utils/internal/tcProfilerInternal.h"
#include "tc/utils/tcReflect.h"
#include "tc/utils/tcMainThread.h"           // isMainThread / runOnMainThread
#include <memory>
#include <cassert>
#include <string>
#include <atomic>
#include <vector>
#include <functional>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <typeindex>
#include <unordered_map>
#include <optional>

// ---------------------------------------------------------------------------
// Main-thread guard (debug only)
// ---------------------------------------------------------------------------
// The Node tree is owned by the main thread; mutating its structure from another
// thread is a data race on children_ (it crashes — see runOnMainThread() and the
// threading section of docs/architecture/SECURITY_NOTES.md). In debug builds the structural mutators
// assert they run on the main thread, so the bug is caught at its source. In
// release (NDEBUG) this compiles to nothing — zero cost. destroy() is exempt: it
// only flips an atomic flag and is deliberately safe from any thread.
#if defined(NDEBUG)
    #define TC_ASSERT_MAIN_THREAD(op) ((void)0)
#else
    #define TC_ASSERT_MAIN_THREAD(op)                                          \
        assert(::trussc::isMainThread() &&                                     \
            "TrussC: " op " must run on the main thread. From a network "      \
            "onReceive / async timer / audio / trussc::Thread callback, wrap the "  \
            "tree edit in runOnMainThread([...]{ ... }).")
#endif

// =============================================================================
// trussc namespace
// =============================================================================
namespace trussc {

// Forward declaration
class Node;
class Mod;
using NodePtr = std::shared_ptr<Node>;
using NodeWeakPtr = std::weak_ptr<Node>;

// Frame timing the Node timers count down with (defined in tcGlobal.cpp,
// declared in TrussC.h).
double getDeltaTime();
uint64_t getUpdateCount();
namespace internal {
    // The current window's update time (the wall time of the update call; a
    // fixed-Hz step's nominal time), whether one of its updates is running,
    // and whether that update is a fixed-Hz step (WindowContext::updateTime /
    // inUpdate / fixedStepUpdate, tcGlobal.cpp).
    std::chrono::steady_clock::time_point getUpdateTime();
    std::chrono::steady_clock::time_point windowClockNow();
    bool isInUpdate();
    bool isFixedStepUpdate();
}

// Hover state cache (updated once per frame): hoveredNode / prevHoveredNode /
// grabbedNode / grabbedButton / selectedNode / rootNode moved to WindowContext
// (tc/app/tcWindowContext.h) — each window's node tree has its own.
namespace internal {
    // Overlay (e.g. tcxImGui) capture queries. An overlay registers these so the
    // framework knows when the pointer is over it / it owns keyboard focus. Null
    // when no overlay is present, so plain apps are unaffected. Defined in
    // tcGlobal.cpp: the overlay (app code) installs them and the node tree's
    // hover update, driven by the host, asks them, so both must reach one
    // instance, also from a Windows hot reload guest DLL.
    std::function<bool()>& overlayHoveredQuery();
    std::function<bool()>& overlayFocusedQuery();

    // Source of Node::getInstanceId(). Defined in tcGlobal.cpp so ids stay
    // unique per process, not per module: a Windows hot reload guest DLL would
    // otherwise count from 0 again in every generation.
    uint64_t nextNodeInstanceId();

    // Source of the ids callAfter() / callEvery() / callEveryCatchUp()
    // return, starting at 1. Also one per process (tcGlobal.cpp): with a
    // counter per module, host and guest code, or two guest generations, could
    // give one node two timers with the same id, and cancelTimer(id) removes
    // every timer with that id.
    uint64_t nextNodeTimerId();

    // Makes the node a live tree root (a window's root: the App, or a test's
    // plain Node) and, the first time, sets up its whole tree (Node::
    // setupTree()) as the setup() entry point (#349): the stacks go back to
    // their depth before it. Called by runHeadlessApp(), and by App / Window
    // before each tree walk. Defined below the Node class.
    inline void setupNodeOnce(Node& node);

    // Called where a window's root tree draw starts (#925). An Fbo that was
    // begun earlier (typically in update()) and is still the active target
    // takes the framework's draw matrix instead of the window. Reporting
    // only: once per Fbo, since an app with this pattern hits it every frame.
    // Defined below the Node class.
    inline void warnFboOpenAtDraw();
}

// True when an overlay currently has the pointer over it (e.g. cursor is over a
// tcxImGui panel) / owns keyboard focus (e.g. an InputText is active). The node
// tree's hover honors isOverlayHovered() automatically; guard raw input in user
// code with these (e.g. `if (isOverlayFocused()) return;` in a key handler).
inline bool isOverlayHovered() {
    auto& query = internal::overlayHoveredQuery();
    return query && query();
}
inline bool isOverlayFocused() {
    auto& query = internal::overlayFocusedQuery();
    return query && query();
}

// =============================================================================
// Node - Scene graph base class
// All nodes inherit from this class
// =============================================================================

class Node : public std::enable_shared_from_this<Node> {
    friend void internal::deliverAppExit(App&);
    friend class App;     // Allow App to call dispatch methods
    friend class Window;
    friend void internal::endAppAttachment(const std::shared_ptr<App>&, internal::WindowContext&) noexcept;  // Secondary windows drive their own tree (tcWindow.h)
    friend class Mod;  // Allow Mod to access owner_
    friend void internal::setupNodeOnce(Node& node);

public:
    using Ptr = std::shared_ptr<Node>;
    using WeakPtr = std::weak_ptr<Node>;

    Node();
    virtual ~Node();

    // -------------------------------------------------------------------------
    // Lifecycle (overridable)
    // -------------------------------------------------------------------------

    virtual void setup() {}
    virtual void update() {}
    virtual void draw() {}
    virtual void cleanup() {}

    // -------------------------------------------------------------------------
    // Tree operations
    // -------------------------------------------------------------------------

    // Add child node
    // keepGlobalPosition: if true, preserves child's global position
    void addChild(Ptr child, bool keepGlobalPosition = false) {
        TC_ASSERT_MAIN_THREAD("addChild()");
        if (!child || child.get() == this) return;

        // Catch accidental addChild() in constructor where weak_from_this() is empty
        assert(!weak_from_this().expired() &&
            "addChild() called before shared_ptr is ready — move to setup()");

        // If preserving global position, record position before move
        Vec3 gpos;
        if (keepGlobalPosition) {
            gpos = child->localToGlobal(Vec3(0, 0, 0));
        }

        // Remove from existing parent
        if (auto oldParent = child->parent_.lock()) {
            oldParent->removeChild(child);
        }

        child->parent_ = weak_from_this();
        child->markGlobalMatrixDirty();   // global matrix now depends on this node
        children_.push_back(child);

        // If preserving global position, recalculate local coordinates relative to new parent
        if (keepGlobalPosition) {
            Vec3 lpos = globalToLocal(gpos);
            child->setPos(lpos);
        }

        // Notify callback
        onChildAdded(child);

        // Joining a live tree sets the child's subtree up now (#949).
        setupJoined(*child);
    }

    // Insert child node at specific index
    void insertChild(size_t index, Ptr child, bool keepGlobalPosition = false) {
        TC_ASSERT_MAIN_THREAD("insertChild()");
        if (!child || child.get() == this) return;

        // Catch accidental insertChild() in constructor where weak_from_this() is empty
        assert(!weak_from_this().expired() &&
            "insertChild() called before shared_ptr is ready — move to setup()");

        // If preserving global position, record position before move
        Vec3 gpos;
        if (keepGlobalPosition) {
            gpos = child->localToGlobal(Vec3(0, 0, 0));
        }

        // Remove from existing parent
        if (auto oldParent = child->parent_.lock()) {
            oldParent->removeChild(child);
        }

        child->parent_ = weak_from_this();
        child->markGlobalMatrixDirty();   // global matrix now depends on this node

        // Clamp index and insert
        if (index >= children_.size()) {
            children_.push_back(child);
        } else {
            children_.insert(children_.begin() + index, child);
        }

        // If preserving global position, recalculate local coordinates
        if (keepGlobalPosition) {
            Vec3 lpos = globalToLocal(gpos);
            child->setPos(lpos);
        }

        onChildAdded(child);

        // Joining a live tree sets the child's subtree up now (#949).
        setupJoined(*child);
    }

    // Remove child node
    void removeChild(Ptr child) {
        TC_ASSERT_MAIN_THREAD("removeChild()");
        if (!child) return;

        auto it = std::find(children_.begin(), children_.end(), child);
        if (it != children_.end()) {
            // Mutate first, then notify. onChildRemoved overrides may call
            // addChild / removeChild on this node; firing the callback after
            // the erase keeps children_ consistent and avoids invalidating
            // the local iterator before we use it.
            children_.erase(it);
            child->parent_.reset();
            child->markGlobalMatrixDirty();   // no parent: global == local
            onChildRemoved(child);
        }
    }

    // Remove all child nodes
    void removeAllChildren() {
        TC_ASSERT_MAIN_THREAD("removeAllChildren()");
        // Mutate first (single vector move), then notify. onChildRemoved
        // overrides may call addChild on this node; firing the callbacks
        // after the move lets them see an empty children_.
        auto cleared = std::move(children_);
        children_.clear();   // moved-from vector is "valid but unspecified"
        for (auto& child : cleared) {
            child->parent_.reset();
            child->markGlobalMatrixDirty();   // no parent: global == local
            onChildRemoved(child);
        }
    }

    // Callback when child is added (overridable)
    virtual void onChildAdded(Ptr child) { (void)child; }

    // Callback when child is removed (overridable)
    virtual void onChildRemoved(Ptr child) { (void)child; }

    // Get parent node
    Ptr getParent() const {
        return parent_.lock();
    }

    // Get list of child nodes (returns a copy — safe to iterate while modifying the tree)
    std::vector<Ptr> getChildren() const {
        return children_;
    }

    // Get number of child nodes
    size_t getChildCount() const {
        return children_.size();
    }

    // Index of the given child among this node's children (-1 if not a child)
    int indexOfChild(const Node* child) const {
        for (size_t i = 0; i < children_.size(); ++i) {
            if (children_[i].get() == child) return static_cast<int>(i);
        }
        return -1;
    }

    // This node's index among its parent's children (-1 if it has no parent).
    // A sibling-order counterpart to getParent().
    int getChildIndex() const {
        auto p = getParent();
        return p ? p->indexOfChild(this) : -1;
    }

    // Reorder this node within its parent's child list.
    //
    // Children are drawn in vector order: the first child is drawn first
    // (visually behind), the last child is drawn last (visually in front).
    // moveToFront() puts this node at the end so it draws on top of its
    // siblings; moveToBack() puts it at the beginning so it draws underneath.
    //
    // Both use std::rotate, so they don't change the vector's size and don't
    // trigger reallocation. No-op if the node has no parent or is already at
    // the requested position.
    void moveToFront() {
        TC_ASSERT_MAIN_THREAD("moveToFront()");
        auto p = getParent();
        if (!p) return;
        auto self = shared_from_this();
        auto& sib = p->children_;
        auto it = std::find(sib.begin(), sib.end(), self);
        if (it == sib.end() || it + 1 == sib.end()) return;
        std::rotate(it, it + 1, sib.end());
    }

    void moveToBack() {
        TC_ASSERT_MAIN_THREAD("moveToBack()");
        auto p = getParent();
        if (!p) return;
        auto self = shared_from_this();
        auto& sib = p->children_;
        auto it = std::find(sib.begin(), sib.end(), self);
        if (it == sib.end() || it == sib.begin()) return;
        std::rotate(sib.begin(), it, it + 1);
    }

    // -------------------------------------------------------------------------
    // State
    // -------------------------------------------------------------------------

    // Active state (false: update/draw and hit testing skip the subtree)
    bool isActive() const { return isActive_; }
    void setActive(bool active) {
        if (isActive_ != active) {
            isActive_ = active;
            if (!active) {
                // Drop this subtree's grab before notifying user code. Use
                // its live window even when another window is current.
                Node* root = liveRoot();
                auto& ctx = root && root->liveContext_ ? *root->liveContext_
                                                       : internal::currentWindowContext();
                for (Ptr node = ctx.grabbedNode.lock(); node; node = node->getParent()) {
                    if (node.get() == this) {
                        ctx.grabbedNode.reset();
                        ctx.grabbedButton = -1;
                        break;
                    }
                }
            }
            onActiveChanged(active);
        }
    }

    // Applies only to automatic shadow replay, including all descendants.
    void setCastShadow(bool castShadow) { castShadow_ = castShadow; }
    bool isCastShadow() const { return castShadow_; }

    // Visible state (false: this node AND its descendants are not drawn and
    // cannot be hit by the mouse; update() and timers keep running — that is
    // the difference from setActive(false), which stops the whole subtree)
    bool isVisible() const { return isVisible_; }
    void setVisible(bool visible) {
        if (isVisible_ != visible) {
            isVisible_ = visible;
            onVisibleChanged(visible);
        }
    }

    // Deprecated aliases — will be removed in v1.0.0
    [[deprecated("Use isActive() instead. Will be removed in v1.0.0")]]
    bool getActive() const { return isActive_; }
    [[deprecated("Use isVisible() instead. Will be removed in v1.0.0")]]
    bool getVisible() const { return isVisible_; }
    [[deprecated("Use setActive() instead. Will be removed in v1.0.0")]]
    void setIsActive(bool active) { setActive(active); }
    [[deprecated("Use setVisible() instead. Will be removed in v1.0.0")]]
    void setIsVisible(bool visible) { setVisible(visible); }

    // Destroy node (marks as dead, removed from tree on next update cycle)
    // Safe to call during update() — actual removal is deferred to the main
    // thread's sweepDeadChildren(). dead_ is atomic, so unlike the structural
    // mutators, destroy() is safe to call from ANY thread (network / async /
    // audio callbacks): it only requests removal, it never touches children_.
    void destroy() {
        dead_.store(true, std::memory_order_relaxed);
    }
    bool isDead() const { return dead_.load(std::memory_order_relaxed); }

    // Event enabling (only nodes that called enableEvents() are hit test targets)
    void enableEvents() { eventsEnabled_ = true; }
    void disableEvents() { eventsEnabled_ = false; }
    bool isEventsEnabled() const { return eventsEnabled_; }

    // Whether mouse is over this node (auto-updated each frame, O(1)). The
    // hovered node is held weakly, so a freed node that was hovered never
    // matches a new node that happens to reuse its address.
    bool isMouseOver() const { return internal::currentWindowContext().hoveredNode.lock().get() == this; }

    // -------------------------------------------------------------------------
    // Identity / Name
    // -------------------------------------------------------------------------
    //
    // Distinct notions:
    //   - getName()       : optional instance name, set by the user (may be empty)
    //   - getTypeName()   : the C++ class name from RTTI (always available, free)
    //   - getDisplayName(): short type name, with the instance name in parens
    //                       if set ("RectNode" or "RectNode (play)") — uses the
    //                       unqualified class name (no "trussc::") for readable
    //                       trees; getTypeName() keeps the full qualified name.
    //   - getInstanceId() : per-process unique id, fixed at construction.

    // Optional instance name. Empty unless setName() was called.
    Node& setName(const std::string& name) { name_ = name; return *this; }
    const std::string& getName() const { return name_; }
    bool hasName() const { return !name_.empty(); }

    // C++ class name (dynamic / most-derived type) via RTTI. Cached per type,
    // so this is cheap to call even for many nodes. E.g. "trussc::RectNode".
    const std::string& getTypeName() const { return typeName(typeid(*this)); }

    // Type-anchored label for trees / inspectors / logs. Always non-empty.
    // Uses the short (unqualified) type name: "RectNode" when unnamed,
    // "RectNode (play)" when named. For the full "trussc::RectNode", use
    // getTypeName().
    std::string getDisplayName() const {
        const std::string& type = shortTypeName(typeid(*this));
        return hasName() ? type + " (" + name_ + ")" : type;
    }

    // Per-process unique id, assigned once at construction and never changed
    // (stable across reparenting). Read-only — there is no setter.
    uint64_t getInstanceId() const { return instanceId_; }

    // Find a node in this subtree (self included) by instance id. Depth-first;
    // returns nullptr if the id is not in this subtree.
    Node* findByInstanceId(uint64_t id) {
        if (instanceId_ == id) return this;
        for (auto& c : children_) {
            if (Node* n = c->findByInstanceId(id)) return n;
        }
        return nullptr;
    }

    // -------------------------------------------------------------------------
    // Reflection (TC_REFLECT)
    // -------------------------------------------------------------------------
    // Exposes a curated set of editable values (not the raw private fields).
    // Transform values go through their setters so the matrix cache / change
    // events stay correct. Subclasses extend with their own block, listing
    // their direct base: TC_REFLECT(Sprite, Node) { TC_VALUE(...) }
    // globalPos is derived from pos: editable (inspector, MCP), not saved to
    // JSON. It is listed before pos so that a write carrying both applies pos
    // last, and pos wins.
    TC_REFLECT_ROOT(Node) {
        TC_DERIVED(globalPos, getGlobalPos, setGlobalPos)
        TC_VALUE(pos,       getPos,       setPos)
        TC_DERIVED(rotationDeg, getEulerDeg, setEulerDeg) // degrees; not saved
        TC_VALUE(rotation, getEuler, setEuler)           // canonical Euler X/Y/Z, radians
        TC_VALUE(scale,     getScale,     setScale)
        TC_VALUE(visible,   isVisible,    setVisible)
        TC_VALUE(active,    isActive,     setActive)
    }

    // -------------------------------------------------------------------------
    // Transform - Position
    // -------------------------------------------------------------------------

    const Vec3& getPos() const { return position_; }
    float getX() const { return position_.x; }
    float getY() const { return position_.y; }
    float getZ() const { return position_.z; }

    void setPos(const Vec3& pos) {
        if (position_ != pos) {
            position_ = pos;
            notifyLocalMatrixChanged();
        }
    }
    void setPos(float x, float y, float z = 0.0f) {
        setPos(Vec3(x, y, z));
    }
    void setX(float x) { setPos(x, position_.y, position_.z); }
    void setY(float y) { setPos(position_.x, y, position_.z); }
    void setZ(float z) { setPos(position_.x, position_.y, z); }

    // -------------------------------------------------------------------------
    // Transform - Rotation (Quaternion internally, various interfaces)
    // -------------------------------------------------------------------------

    const Quaternion& getQuaternion() const { return rotation_; }
    void setQuaternion(const Quaternion& q) {
        if (rotation_ != q) {
            rotation_ = q;
            notifyLocalMatrixChanged();
        }
    }

    // Euler angles (pitch=X, yaw=Y, roll=Z)
    Vec3 getEuler() const { return rotation_.toEuler(); }
    void setEuler(const Vec3& euler) { setQuaternion(Quaternion::fromEuler(euler)); }
    void setEuler(float pitch, float yaw, float roll) { setEuler(Vec3(pitch, yaw, roll)); }
    Vec3 getEulerDeg() const { Vec3 e = getEuler(); return Vec3(rad2deg(e.x), rad2deg(e.y), rad2deg(e.z)); }
    void setEulerDeg(const Vec3& deg) { setEuler(Vec3(deg2rad(deg.x), deg2rad(deg.y), deg2rad(deg.z))); }

    // 2D convenience: Z-axis rotation only (radians)
    float getRot() const {
        return rotation_.toEuler().z;
    }
    void setRot(float radians) {
        setQuaternion(Quaternion::fromAxisAngle(Vec3(0, 0, 1), radians));
    }
    float getRotDeg() const { return rad2deg(getRot()); }
    void setRotDeg(float degrees) { setRot(deg2rad(degrees)); }

    // -------------------------------------------------------------------------
    // Transform - Scale
    // -------------------------------------------------------------------------

    const Vec3& getScale() const { return scale_; }
    float getScaleX() const { return scale_.x; }
    float getScaleY() const { return scale_.y; }
    float getScaleZ() const { return scale_.z; }

    void setScale(const Vec3& s) {
        if (scale_ != s) {
            scale_ = s;
            notifyLocalMatrixChanged();
        }
    }
    void setScale(float uniform) { setScale(Vec3(uniform, uniform, uniform)); }
    void setScale(float sx, float sy, float sz = 1.0f) { setScale(Vec3(sx, sy, sz)); }
    void setScaleX(float sx) { setScale(sx, scale_.y, scale_.z); }
    void setScaleY(float sy) { setScale(scale_.x, sy, scale_.z); }
    void setScaleZ(float sz) { setScale(scale_.x, scale_.y, sz); }

    // -------------------------------------------------------------------------
    // Transform change notification
    // -------------------------------------------------------------------------

    Event<void> localMatrixChanged;

    // -------------------------------------------------------------------------
    // Coordinate transformation (Matrix cached)
    // -------------------------------------------------------------------------

    // Get local transform matrix for this node (cached)
    const Mat4& getLocalMatrix() const {
        if (localMatrixDirty_) {
            updateLocalMatrix();
        }
        return localMatrix_;
    }

    // Get global transform matrix for this node (includes parent transforms, cached)
    const Mat4& getGlobalMatrix() const {
        if (globalMatrixDirty_) {
            updateGlobalMatrix();
        }
        return globalMatrix_;
    }

    // Get inverse of global transform matrix
    Mat4 getGlobalMatrixInverse() const {
        return getGlobalMatrix().inverted();
    }

    // Convert global coordinates to this node's local coordinates
    Vec3 globalToLocal(const Vec3& global) const {
        return getGlobalMatrixInverse() * global;
    }

    [[deprecated("Use globalToLocal(Vec3) instead. Will be removed in v1.0.0")]]
    void globalToLocal(float globalX, float globalY, float& localX, float& localY) const {
        Vec3 local = globalToLocal(Vec3(globalX, globalY, 0.0f));
        localX = local.x;
        localY = local.y;
    }

    // Get global position (origin of this node in global space)
    Vec3 getGlobalPos() const {
        return localToGlobal(Vec3(0, 0, 0));
    }

    // Set global position: converts into the parent's coordinate space and
    // writes the local position (the counterpart of getGlobalPos).
    void setGlobalPos(const Vec3& global) {
        if (auto p = parent_.lock()) {
            setPos(p->globalToLocal(global));
        } else {
            setPos(global);
        }
    }
    void setGlobalPos(float x, float y, float z = 0.0f) { setGlobalPos(Vec3(x, y, z)); }

    // Convert local coordinates to global coordinates
    Vec3 localToGlobal(const Vec3& local) const {
        return getGlobalMatrix() * local;
    }

    [[deprecated("Use localToGlobal(Vec3) instead. Will be removed in v1.0.0")]]
    void localToGlobal(float localX, float localY, float& globalX, float& globalY) const {
        Vec3 global = localToGlobal(Vec3(localX, localY, 0.0f));
        globalX = global.x;
        globalY = global.y;
    }

    // -------------------------------------------------------------------------
    // Mouse coordinates (in local coordinate system)
    // -------------------------------------------------------------------------

    // Mouse position in this node's local coordinate system
    Vec2 getMousePos() const {
        const Vec3 point = mousePointFromScreen(trussc::getGlobalMouseX(), trussc::getGlobalMouseY());
        return Vec2(point.x, point.y);
    }

    // Previous frame mouse position, using the current node transform
    Vec2 getPMousePos() const {
        const Vec3 point = mousePointFromScreen(trussc::getGlobalPMouseX(), trussc::getGlobalPMouseY());
        return Vec2(point.x, point.y);
    }

    // Mouse X/Y in this node's local coordinate system
    float getMouseX() const { return getMousePos().x; }
    float getMouseY() const { return getMousePos().y; }

    // Previous frame mouse X/Y (in local coordinate system)
    float getPMouseX() const { return getPMousePos().x; }
    float getPMouseY() const { return getPMousePos().y; }

    // -------------------------------------------------------------------------
    // Ray-based Hit Test (for event dispatch)
    // -------------------------------------------------------------------------

    // Hit test result
    struct HitResult {
        Ptr node;           // Hit node
        float distance;     // Distance from ray origin
        Vec3 localPoint;    // Hit position in local coordinates

        bool hit() const { return node != nullptr; }
    };

    // Hit test entire tree with global ray, return frontmost node
    // Traversed in reverse draw order (later drawn = higher priority)
    HitResult findHitNode(const Ray& globalRay) {
        internal::PickRaySource pick;
        pick.hasFixedRay = true;
        pick.fixedRay = globalRay;
        const CameraContext* ctx = cameraContext_ ? cameraContext_.get() : nullptr;
        return findHitNodeRecursive(pick, ctx, globalRay, getGlobalMatrixInverse());
    }

    // Hit test entire tree from a screen point. Each node is tested with a ray
    // unprojected through ITS OWN camera context (stamped at draw time), so a
    // node drawn under the default perspective screen, an EasyCam, or any
    // other camera is picked exactly where it is rendered. Nodes never drawn
    // (no stamp) inherit their parent's context; with no context anywhere this
    // falls back to the plain vertical screen ray.
    HitResult findHitNodeFromScreen(float screenX, float screenY) {
        internal::PickRaySource pick;
        pick.screenX = screenX;
        pick.screenY = screenY;
        const CameraContext* ctx = cameraContext_ ? cameraContext_.get() : nullptr;
        return findHitNodeRecursive(pick, ctx, pick.rayFor(ctx), getGlobalMatrixInverse());
    }

    // The camera context this node was last drawn under (null if never drawn
    // or drawn before the first camera registration). Set automatically by
    // drawTree(); setCameraContext() exists for manually-managed nodes.
    std::shared_ptr<const CameraContext> getCameraContext() const { return cameraContext_; }
    void setCameraContext(std::shared_ptr<const CameraContext> ctx) { cameraContext_ = std::move(ctx); }

    // -------------------------------------------------------------------------
    // Mod system - attach behaviors to nodes
    // -------------------------------------------------------------------------

    // Get a mod by type (returns nullptr if not found)
    template<typename T>
    T* getMod() {
        auto it = mods_.find(std::type_index(typeid(T)));
        if (it != mods_.end()) {
            return static_cast<T*>(it->second.get());
        }
        return nullptr;
    }

    // Whether a mod of type T is attached
    template<typename T>
    bool hasMod() const {
        return mods_.count(std::type_index(typeid(T))) > 0;
    }

    // Add a mod to this node (returns nullptr if attachment is rejected).
    // An exclusive instance cannot be replaced; non-exclusive types keep
    // the existing one-slot-per-exact-type replacement behavior.
    template<typename T, typename... Args>
    T* addMod(Args&&... args) {
        TC_ASSERT_MAIN_THREAD("addMod()");
        auto mod = std::make_unique<T>(std::forward<Args>(args)...);
        // Call through Mod so protected overrides remain accessible to Node.
        Mod& candidate = *mod;
        if (!candidate.canAttachTo(this)) {
            logWarning("Node") << "addMod<" << shortTypeName(typeid(T))
                               << "> rejected by canAttachTo()";
            return nullptr;
        }
        auto existing = mods_.find(std::type_index(typeid(T)));
        if (existing != mods_.end()
            && (existing->second->isExclusive() || candidate.isExclusive())) {
            logWarning("Node") << "addMod<" << shortTypeName(typeid(T))
                               << "> rejected: an exclusive Mod of this type is already attached";
            return nullptr;
        }
        T* ptr = mod.get();
        mod->owner_ = this;
        mods_[std::type_index(typeid(T))] = std::move(mod);
        // On a node that is set up in a live tree, the mod's setup() runs now
        // (#949); otherwise when the node joins one, right after the node's
        // own setup(). Either way owner_ is set and the mod is in mods_, so
        // setup() can call getMod / addChild / etc. on its owner.
        if (setupCalled_) {
            if (Node* root = liveRoot()) {
                withRootContext(*root, [&] { setupMod(*ptr); });
            }
        }
        return ptr;
    }

    // Remove a mod by type. onDestroy() is called, then the mod is freed. If a
    // mod removes itself (or another) during a dispatch/update, destruction is
    // deferred until iteration finishes so the in-flight call can't dangle.
    // (A mod can remove itself without naming its type via Mod::removeSelf().)
    template<typename T>
    void removeMod() {
        removeModByType(std::type_index(typeid(T)));
    }

    // Short (unqualified) type names of the attached mods, for trees / dumps.
    std::vector<std::string> getModTypeNames() const {
        std::vector<std::string> names;
        names.reserve(mods_.size());
        for (auto& [t, m] : mods_) {
            const Mod& mod = *m;
            names.push_back(shortTypeName(typeid(mod)));
        }
        return names;
    }

    // All attached mods (for tools that iterate without knowing the types —
    // inspectors, serializers). Pointers stay owned by this node.
    std::vector<Mod*> getMods() const {
        std::vector<Mod*> out;
        out.reserve(mods_.size());
        for (auto& [t, m] : mods_) out.push_back(m.get());
        return out;
    }

    // Find an attached mod by its short (unqualified) type name, e.g.
    // "LayoutMod". The string counterpart of getMod<T>() for tools that only
    // have a name (MCP, scripts). Returns nullptr if not attached.
    Mod* getModByTypeName(const std::string& name) const {
        for (auto& [t, m] : mods_) {
            const Mod& mod = *m;
            if (shortTypeName(typeid(mod)) == name) return m.get();
        }
        return nullptr;
    }

private:
    // typeid on a smart-pointer dereference is a call inside typeid, which clang
    // flags (-Wpotentially-evaluated-expression); take the Node by reference.
    static const std::type_info* profileTypeOf_(const Node& node) { return &typeid(node); }

    bool shortNodeMouseBaseCalled_ = false; // Set only by the deprecated base short forms.

    // -------------------------------------------------------------------------
    // Mod dispatch helpers
    // -------------------------------------------------------------------------

    // Remove a mod by runtime type (shared by removeMod<T>() and
    // Mod::removeSelf()). Deferred-safe during iteration; calls onDestroy().
    void removeModByType(std::type_index key) {
        auto it = mods_.find(key);
        if (it == mods_.end()) return;
        if (modDispatchDepth_ > 0) {
            modsPendingDestroy_.push_back(std::move(it->second));
            mods_.erase(it);  // gone from lookups now; destroyed after iteration
        } else {
            it->second->onDestroy();
            mods_.erase(it);
        }
    }

    // Visit each attached mod. Iterates a snapshot of type indices (so a
    // handler may add mods — picked up next round — or remove other mods).
    // A mod that removes itself stays alive until this returns: removeMod()
    // defers destruction while modDispatchDepth_ > 0, and we sweep the
    // pending list (calling onDestroy) once the outermost visit finishes.
    template<typename F>
    void forEachMod(F&& f) {
        ++modDispatchDepth_;
        std::vector<std::type_index> types;
        types.reserve(mods_.size());
        for (auto& [t, m] : mods_) types.push_back(t);
        for (auto& t : types) {
            auto it = mods_.find(t);
            if (it != mods_.end()) f(it->second.get());
        }
        if (--modDispatchDepth_ == 0 && !modsPendingDestroy_.empty()) {
            auto pending = std::move(modsPendingDestroy_);
            modsPendingDestroy_.clear();
            for (auto& m : pending) m->onDestroy();
            // pending mods are freed here, after all in-flight calls returned
        }
    }

    // Fire an input event to this node's own handler AND its mods; consumed if
    // either consumes. Mouse events go to the hit/grabbed node, keys broadcast.
    bool fireMousePress(const MouseEventArgs& e) {
        internal::MouseDispatchScope dispatch(internal::currentWindowContext(), static_cast<int>(e.button));
        if (!dispatch.current(static_cast<int>(e.button))) return false;
        bool consumed = onMousePress(e);
        forEachMod([&](Mod* m) { if (dispatch.current(static_cast<int>(e.button)) && m->onMousePress(e)) consumed = true; });
        return consumed;
    }
    bool fireMouseRelease(const MouseEventArgs& e) {
        internal::MouseDispatchScope dispatch(internal::currentWindowContext());
        if (!dispatch.current(static_cast<int>(e.button))) return false;
        bool consumed = onMouseRelease(e);
        forEachMod([&](Mod* m) { if (dispatch.current(static_cast<int>(e.button)) && m->onMouseRelease(e)) consumed = true; });
        return consumed;
    }
    bool fireMouseMove(const MouseMoveEventArgs& e) {
        internal::MouseDispatchScope dispatch(internal::currentWindowContext());
        if (!dispatch.current()) return false;
        bool consumed = onMouseMove(e);
        forEachMod([&](Mod* m) { if (dispatch.current() && m->onMouseMove(e)) consumed = true; });
        return consumed;
    }
    bool fireMouseDrag(const MouseDragEventArgs& e) {
        internal::MouseDispatchScope dispatch(internal::currentWindowContext());
        if (!dispatch.current()) return false;
        bool consumed = onMouseDrag(e);
        forEachMod([&](Mod* m) { if (dispatch.current() && m->onMouseDrag(e)) consumed = true; });
        return consumed;
    }
    bool fireMouseScroll(const ScrollEventArgs& e) {
        bool consumed = onMouseScroll(e);
        forEachMod([&](Mod* m) { if (m->onMouseScroll(e)) consumed = true; });
        return consumed;
    }
    bool fireKeyPress(const KeyEventArgs& e) {
        bool consumed = onKeyPress(e);
        forEachMod([&](Mod* m) { if (m->onKeyPress(e)) consumed = true; });
        return consumed;
    }
    bool fireKeyRelease(const KeyEventArgs& e) {
        bool consumed = onKeyRelease(e);
        forEachMod([&](Mod* m) { if (m->onKeyRelease(e)) consumed = true; });
        return consumed;
    }
    void fireMouseEnter() { onMouseEnter(); forEachMod([](Mod* m) { m->onMouseEnter(); }); }
    void fireMouseLeave() { onMouseLeave(); forEachMod([](Mod* m) { m->onMouseLeave(); }); }

    // -------------------------------------------------------------------------
    // Recursive update/draw (called by App via friend access)
    // -------------------------------------------------------------------------

    // Runs setup() once, between the framework's two setup hooks.
    void setupOnce() {
        if (setupCalled_) return;
        setupCalled_ = true;
        onSetupStart();
        setup();
        onSetupDone();
    }

    // A mod's setup(), once. Called through the base pointer: Node is a
    // friend of Mod, but friendship isn't inherited, so a subclass's
    // protected setup() isn't reachable through T*.
    static void setupMod(Mod& m) {
        if (m.setupCalled_) return;
        m.setupCalled_ = true;
        m.setup();
    }

    // Sets up this node, then its mods, then its children in order, each
    // with its own subtree (pre-order: parents before children). Nodes and
    // mods already set up are skipped, so a subtree is never set up twice.
    void setupTree() {
#if TC_PROFILER
        internal::ProfileScope profileScope(instanceId_, &typeid(*this), ProfilePhase::Setup);
#endif
        setupOnce();
        forEachMod([](Mod* m) { setupMod(*m); });
        auto childrenSnapshot = children_;
        for (auto& child : childrenSnapshot) {
            if (child->isChildOf(this)) child->setupTree();
        }
    }

    // The live root above this node (a window's root that has started), or
    // null when the node is not in a live tree.
    Node* liveRoot() {
        Node* n = this;
        std::shared_ptr<Node> p;
        while ((p = n->parent_.lock())) n = p.get();
        return (n->liveRoot_ && !n->isDead()) ? n : nullptr;
    }

    // Runs f with the root's window context current (the window whose tree
    // it is), as the setup() entry point (#349).
    template<typename F>
    static void withRootContext(Node& root, F&& f) {
        std::optional<internal::WindowContextScope> windowScope;
        if (root.liveContext_ && root.liveContext_ != &internal::currentWindowContext()) {
            windowScope.emplace(root.liveContext_);
        }
        internal::EntryStackGuard guard(internal::AppEntry::Setup);
        f();
    }

    // A child that joins a set-up node in a live tree is set up now, with
    // its subtree (#949).
    void setupJoined(Node& child) {
        if (!setupCalled_) return;   // set up later with this node
        if (Node* root = liveRoot()) {
            withRootContext(*root, [&] { child.setupTree(); });
        }
    }

    // Whether this node is still a child of `parent` (a traversal snapshot
    // may hold a child that has since been removed or moved).
    bool isChildOf(const Node* parent) const {
        return !isDead() && parent_.lock().get() == parent;
    }

    // Framework hook, not an app callback: runs once, right before the
    // node's first setup(). App resolves the data path root here, so file
    // loads started from setup() (including on worker threads) see it.
    virtual void onSetupStart() {}

    // Framework hook, not an app callback (apps override setup()): runs once,
    // right after the node's first setup() has returned. App attaches its
    // audioOut() / audioIn() here (#426), so the audio thread never runs them
    // before or during setup().
    virtual void onSetupDone() {}

    // Framework hook, not an app callback (apps override cleanup()): runs
    // right before cleanupTree() runs this node's cleanup(). App detaches
    // its audioOut() / audioIn() here and waits for callbacks in flight.
    virtual void onCleanupStart() { cancelAllAsyncTimers(); }

    // Recursively update self and child nodes
    void updateTree() {
        if (!isActive_) return;
#if TC_PROFILER
        internal::ProfileScope profileScope(instanceId_, &typeid(*this), ProfilePhase::Update);
#endif

        // Remove dead children before processing
        sweepDeadChildren();

        // Mod early update (before Node::update). forEachMod snapshots types
        // and defers self-removal, so a mod may add/remove mods safely here.
        forEachMod([](Mod* m) { m->earlyUpdate(); });

        processTimers();
        update();  // User code

        // Mod update (after Node::update).
        forEachMod([](Mod* m) { m->update(); });

        // Iterate over a snapshot — a child's update() may add, remove, or
        // reorder siblings (via addChild / removeChild / moveToFront / etc.),
        // and we want those edits to take effect on the *next* frame rather
        // than corrupt the in-flight iteration. The snapshot is a shallow
        // shared_ptr copy so it's cheap and keeps the targets alive. A child
        // removed or moved away since the copy is skipped here.
        auto childrenSnapshot = children_;
        for (auto& child : childrenSnapshot) {
            if (child->isChildOf(this)) child->updateTree();
        }
    }

    // Remove dead children and call cleanup on their subtrees.
    //
    // Two-phase: collect dead children, mutate children_, THEN fire user
    // callbacks (cleanupTree / onChildRemoved). User code inside those
    // callbacks may call addChild / removeChild on this node — running them
    // after the erase guarantees a consistent children_ during dispatch.
    void sweepDeadChildren() {
        std::vector<Ptr> dead;
        for (auto& c : children_) {
            if (c->isDead()) dead.push_back(c);
        }
        if (dead.empty()) return;

        children_.erase(
            std::remove_if(children_.begin(), children_.end(),
                [](const Ptr& c) { return c->isDead(); }),
            children_.end());

        for (auto& c : dead) {
            c->cleanupTree();
            onChildRemoved(c);
            c->parent_.reset();
            c->markGlobalMatrixDirty();   // no parent: global == local
        }
    }

    // Recursively call cleanup() on this node and all descendants
    void cleanupTree() {
#if TC_PROFILER
        internal::ProfileScope profileScope(instanceId_, &typeid(*this), ProfilePhase::Cleanup);
#endif
        // Cleanup children first (depth-first, like destructors). Snapshot
        // because a child's cleanup() may reach back and mutate this node's
        // children_ (uncommon but legal — e.g. a child that unregisters
        // siblings from its parent on destruction).
        internal::TeardownSteps steps;
        std::vector<Ptr> snapshot;
        steps.run("cleanup child snapshot", [&] { snapshot = children_; });
        // If a snapshot cannot be copied, retain children by moving the vector.
        // Ending must still visit every child and the root's cleanup hook.
        if (snapshot.empty() && !children_.empty()) snapshot.swap(children_);
        for (auto& child : snapshot) {
            steps.run("child cleanup", [&] { child->cleanupTree(); });
        }

        // A destroyed node leaves hover, grab and selection at once, even
        // while the app still holds it: it gets no mouseLeave, drag or
        // release, and is no longer selected. (The references are weak, so
        // this is behavior, not memory safety.)
        auto& ctx = internal::currentWindowContext();
        auto isThis = [this](const WeakPtr& ref) { return ref.lock().get() == this; };
        if (isThis(ctx.hoveredNode)) ctx.hoveredNode.reset();
        if (isThis(ctx.prevHoveredNode)) ctx.prevHoveredNode.reset();
        if (isThis(ctx.grabbedNode)) {
            ctx.grabbedNode.reset();
            ctx.grabbedButton = -1;
        }
        if (isThis(ctx.selectedNode)) ctx.selectedNode.reset();

        dead_ = true;
        steps.run("node cleanup hook", [&] { onCleanupStart(); });
        steps.run("node cleanup", [&] { cleanup(); });
#if TC_PROFILER
        internal::retireProfileNode(instanceId_);
        profileRetired_ = true;
#endif
    }

    // Recursively draw self and child nodes
    void drawTree() {
        if (!isActive_) return;
#if TC_PROFILER
        internal::ProfileScope profileScope(instanceId_, &typeid(*this), ProfilePhase::Draw);
#endif

        // Stamp the camera scope this node is being drawn under (pointer
        // compare first — steady state is one assignment skip per frame).
        if (internal::currentWindowContext().currentTarget->camera.currentCameraContext && cameraContext_ != internal::currentWindowContext().currentTarget->camera.currentCameraContext) {
            cameraContext_ = internal::currentWindowContext().currentTarget->camera.currentCameraContext;
        }

        pushMatrix();

        // Apply the node's local transform with the SAME cached matrix the
        // picking / coordinate-conversion path uses (translate * rotation *
        // scale), so the rendered pose and hit-testing / gizmos can never
        // disagree. The old path decomposed the quaternion into euler angles
        // and re-applied them as rotateX/Y/Z in call order — a different
        // composition order than the euler convention, which garbled every
        // compound rotation (single-axis rotations happened to survive).
        multMatrix(getLocalMatrix());

        // Begin draw hook (for clipping, etc.)
        beginDraw();

        // User drawing, then mod draw (mods draw in the node's local space,
        // after the node's own draw()). An invisible node hides its whole
        // subtree (#233): neither its own drawing nor its children.
        if (isVisible_) {
            auto& rc = internal::getDefaultContext();
            const size_t matrixDepth = rc.getMatrixStackDepth();
            const size_t styleDepth = rc.getStyleStackDepth();
            // Stack floor (#348): a stray pop in draw() is refused (and names
            // this node) instead of popping this node's own entry. Saved and
            // restored, since a draw() can run another node's drawTree().
            const auto prevFloor = rc.setStackFloor(matrixDepth, styleDepth, &typeid(*this));
            resetStyle();
            draw();
            forEachMod([](Mod* m) { m->draw(); });
            rc.setStackFloor(prevFloor);
            // A missing pop in draw() is named and contained here (#232): the
            // pop below must undo THIS node's push, not the user's.
            if (rc.getMatrixStackDepth() != matrixDepth || rc.getStyleStackDepth() != styleDepth) {
                rc.restoreStackDepth(matrixDepth, styleDepth, getTypeName().c_str());
            }

            // Draw child nodes (overridable for clipping, etc.)
            drawChildren();
        }

        // End draw hook
        resetStyle();
        endDraw();

        popMatrix();
    }

    // -------------------------------------------------------------------------
    // Event dispatch (called by App only via friend access)
    // -------------------------------------------------------------------------

    // Walk the same camera inheritance as picking. Once a composed canvas is
    // entered, descendant stamps belong to intermediate render passes.
    virtual std::pair<const CameraContext*, bool> mouseCameraContext(float screenX, float screenY) const {
        auto parent = parent_.lock();
        auto state = parent ? parent->mouseCameraContext(screenX, screenY)
                            : std::pair<const CameraContext*, bool>{nullptr, false};
        if (!state.second && cameraContext_) state.first = cameraContext_.get();
        state.second = state.second || resetsChildModelMatrix();
        return state;
    }

    Vec3 mousePointFromScreen(float screenX, float screenY) const {
        const auto* ctx = mouseCameraContext(screenX, screenY).first;
        const Ray ray = ctx ? ctx->screenPointToRay(screenX, screenY)
                            : Ray::fromScreenPoint2D(screenX, screenY);
        Mat4 inverse;
        if (getGlobalMatrix().tryInvert(inverse)) {
            const auto hit = ray.transformed(inverse).intersectZPlane();
            if (hit.hit) return hit.point;
        }
        // Parallel rays (or no forward intersection) retain the legacy value.
        return globalToLocal(Vec3(screenX, screenY, 0));
    }

    // Press/release: lean args carry no movement, so only pos is localized.
    MouseEventArgs localizeMouse(const MouseEventArgs& s) {
        MouseEventArgs a = s;
        Vec3 lp = mousePointFromScreen(s.globalPos.x, s.globalPos.y);
        a.pos = Vec2(lp.x, lp.y);
        a.syncLegacy();
        return a;
    }

    // Move/drag carrier: localize pos AND the movement delta into this node's
    // local space. globalPos / globalDelta / button / modifiers are preserved.
    internal::MouseEventRaw localizeMouse(const internal::MouseEventRaw& s) {
        internal::MouseEventRaw a = s;
        Vec3 lp = mousePointFromScreen(s.globalPos.x, s.globalPos.y);
        Vec3 lpPrev = mousePointFromScreen(s.globalPos.x - s.globalDelta.x,
                                          s.globalPos.y - s.globalDelta.y);
        a.pos = Vec2(lp.x, lp.y);
        a.delta = Vec2(lp.x - lpPrev.x, lp.y - lpPrev.y);
        return a;
    }

    ScrollEventArgs localizeScroll(const ScrollEventArgs& s) {
        ScrollEventArgs a = s;
        Vec3 lp = mousePointFromScreen(s.globalPos.x, s.globalPos.y);
        a.pos = Vec2(lp.x, lp.y);
        a.syncLegacy();
        return a;
    }

    // Dispatch mouse event to tree (for 2D mode). `e` is in screen space
    // (pos == globalPos); each node receives a copy localized to its space.
    // return: node that handled event (nullptr if not handled)
    //
    // Propagation (v0.7): press/release/move BUBBLE like scroll always has —
    // starting at the front-most hit node, the event walks the parent chain
    // (localized per level, firing node + mod hooks) until a handler consumes
    // it by returning true. The first consumer of a press becomes the
    // grabbedNode: it owns the drag (fireMouseDrag) and the matching release.
    // RectNode's default onMousePress still returns true (consume), so
    // bubbling activates only where a handler explicitly returns false — a
    // press that previously died silently now reaches the ancestors instead.
    // Hover (enter/leave) is unaffected: it stays front-most-only, recomputed
    // per frame by updateHoverState().
    //
    // Lifetime (#255): a handler may remove its own node or an ancestor from
    // the tree (the usual close button). Dispatch therefore walks the chain
    // with Ptr, and uses the grabbed node through a Ptr locked from the
    // window context, so a node removed inside its handler stays alive until
    // the dispatch function returns, and is freed then if nothing else holds
    // it (the same idea as destroy()).
    Ptr dispatchMousePress(const MouseEventArgs& e) {
#if TC_PROFILER
        internal::ProfileScope profileScope(instanceId_, &typeid(*this), ProfilePhase::Event);
#endif
        auto& ctx = internal::currentWindowContext();
        internal::MouseDispatchScope dispatch(ctx, static_cast<int>(e.button));
        if (!dispatch.current(static_cast<int>(e.button))) return nullptr;
        HitResult result = findHitNodeFromScreen(e.globalPos.x, e.globalPos.y);
        if (!dispatch.current(static_cast<int>(e.button))) return nullptr;

        // Selection: clicking a node selects it; clicking empty space clears it.
        // (Selection follows the front-most hit, not the consumer — it is a
        // debugger/inspector concept, independent of event consumption.)
        ctx.selectedNode = result.node;

        // Bubble up from the hit node until consumed
        for (Ptr current = result.node; current; current = current->getParent()) {
#if TC_PROFILER
            internal::ProfileScope profileNode(current->instanceId_, profileTypeOf_(*current), ProfilePhase::Event);
#endif
            MouseEventArgs local = current->localizeMouse(e);
            const bool handled = current->fireMousePress(local);
            if (!dispatch.current(static_cast<int>(e.button))) return nullptr;
            if (handled) {
                // A handler can deactivate itself or an ancestor before
                // consuming the press. Do not acquire a grab in that subtree.
                bool active = true;
                for (Ptr node = current; node; node = node->getParent()) {
                    if (!node->isActive()) { active = false; break; }
                }
                if (active) {
                    ctx.grabbedNode = current;
                    ctx.grabbedButton = static_cast<int>(e.button);
                }
                return current;
            }
        }

        return nullptr;
    }

    Ptr dispatchMouseRelease(const MouseEventArgs& e) {
#if TC_PROFILER
        internal::ProfileScope profileScope(instanceId_, &typeid(*this), ProfilePhase::Event);
#endif
        auto& ctx = internal::currentWindowContext();
        internal::MouseDispatchScope dispatch(ctx);
        if (!dispatch.current(static_cast<int>(e.button))) return nullptr;

        // Send release to the grabbed node. A grab whose node is gone (freed
        // after it was removed) is dropped, and the release falls back to the
        // hit node below, as after destroy().
        if (ctx.grabbedButton == static_cast<int>(e.button)) {
            Ptr grabbed = ctx.grabbedNode.lock();
            if (grabbed) {
#if TC_PROFILER
                internal::ProfileScope profileNode(grabbed->instanceId_, profileTypeOf_(*grabbed), ProfilePhase::Event);
#endif
                MouseEventArgs local = grabbed->localizeMouse(e);
                const bool handled = grabbed->fireMouseRelease(local);
                if (!dispatch.current(static_cast<int>(e.button))) return nullptr;
                ctx.grabbedNode.reset();
                ctx.grabbedButton = -1;
                return handled ? grabbed : nullptr;
            }

            // Clear grabbed state
            ctx.grabbedNode.reset();
            ctx.grabbedButton = -1;
        }

        // Fallback (no grab): bubble from the hit node like press
        HitResult result = findHitNodeFromScreen(e.globalPos.x, e.globalPos.y);
        if (!dispatch.current(static_cast<int>(e.button))) return nullptr;

        for (Ptr current = result.node; current; current = current->getParent()) {
#if TC_PROFILER
            internal::ProfileScope profileNode(current->instanceId_, profileTypeOf_(*current), ProfilePhase::Event);
#endif
            MouseEventArgs local = current->localizeMouse(e);
            const bool handled = current->fireMouseRelease(local);
            if (!dispatch.current(static_cast<int>(e.button))) return nullptr;
            if (handled) return current;
        }

        return nullptr;
    }

    Ptr dispatchMouseMove(const internal::MouseEventRaw& e) {
#if TC_PROFILER
        internal::ProfileScope profileScope(instanceId_, &typeid(*this), ProfilePhase::Event);
#endif
        auto& ctx = internal::currentWindowContext();
        internal::MouseDispatchScope dispatch(ctx);
        if (!dispatch.current()) return nullptr;
        // App/BeforeApp reentry can replace the grab with another button.
        dispatch.trackMotionButtons();

        Ptr dragConsumer;
        // Send drag event to grabbed node
        Ptr grabbed = ctx.grabbedNode.lock();
        if (grabbed) {
#if TC_PROFILER
            internal::ProfileScope profileNode(grabbed->instanceId_, profileTypeOf_(*grabbed), ProfilePhase::Event);
#endif
            internal::MouseEventRaw local = grabbed->localizeMouse(e);
            local.button = ctx.grabbedButton;
            if (grabbed->fireMouseDrag(internal::toDragArgs(local))) dragConsumer = grabbed;
        }

        if (!dispatch.current()) return nullptr;

        // Also send move event, bubbling from the hit node (hover itself is
        // handled separately by updateHoverState and stays front-most-only)
        HitResult result = findHitNodeFromScreen(e.globalPos.x, e.globalPos.y);

        if (!dispatch.current()) return nullptr;
        for (Ptr current = result.node; current; current = current->getParent()) {
#if TC_PROFILER
            internal::ProfileScope profileNode(current->instanceId_, profileTypeOf_(*current), ProfilePhase::Event);
#endif
            internal::MouseEventRaw local = current->localizeMouse(e);
            const bool handled = current->fireMouseMove(internal::toMoveArgs(local));
            if (!dispatch.current()) return nullptr;
            if (handled) {
                return current;
            }
        }

        return dragConsumer;
    }

    Ptr dispatchMouseScroll(const ScrollEventArgs& e) {
#if TC_PROFILER
        internal::ProfileScope profileScope(instanceId_, &typeid(*this), ProfilePhase::Event);
#endif
        HitResult result = findHitNodeFromScreen(e.globalPos.x, e.globalPos.y);

        // Bubble up from hit node to ancestors until consumed
        for (Ptr current = result.node; current; current = current->getParent()) {
#if TC_PROFILER
            internal::ProfileScope profileNode(current->instanceId_, profileTypeOf_(*current), ProfilePhase::Event);
#endif
            ScrollEventArgs local = current->localizeScroll(e);
            if (current->fireMouseScroll(local)) {
                return current;   // Event consumed
            }
        }

        return nullptr;
    }

    // Dispatch key press to all nodes
    bool dispatchKeyPress(const KeyEventArgs& e) {
        return dispatchKeyPressRecursive(e);
    }

    // Dispatch key release to all nodes
    bool dispatchKeyRelease(const KeyEventArgs& e) {
        return dispatchKeyReleaseRecursive(e);
    }

    // Update hover state (call once per frame)
    void updateHoverState(float screenX, float screenY) {
        auto& ctx = internal::currentWindowContext();

        // Save previous frame's hovered node. Locked: a node freed since then
        // gets no Leave, and a live one stays alive through its Leave handler
        // even if that handler removes it.
        Ptr prev = ctx.hoveredNode.lock();
        ctx.prevHoveredNode = prev;

        // Search for new hovered node. When an overlay (e.g. a tcxImGui panel)
        // has the pointer, the tree hovers nothing — so a node under the panel
        // is not highlighted, and a previously-hovered node still gets its
        // Leave below (this is a per-frame recompute, so no stale hover).
        Ptr hit;
        if (!isOverlayHovered()) {
            hit = findHitNodeFromScreen(screenX, screenY).node;
        }
        ctx.hoveredNode = hit;

        // Fire Enter/Leave events
        if (prev != hit) {
            if (prev) {
#if TC_PROFILER
                internal::ProfileScope profileNode(prev->instanceId_, profileTypeOf_(*prev), ProfilePhase::Event);
#endif
                prev->fireMouseLeave();
            }
            if (hit) {
#if TC_PROFILER
                internal::ProfileScope profileNode(hit->instanceId_, profileTypeOf_(*hit), ProfilePhase::Event);
#endif
                hit->fireMouseEnter();
            }
        }
    }

    // Recursive dispatch of key events
    // Key dispatch mirrors findHitNodeRecursive: deepest / front-most node gets
    // the key first (children in reverse draw order), then self last. The first
    // node to consume (fireKeyXxx returns true) short-circuits the rest.
    bool dispatchKeyPressRecursive(const KeyEventArgs& e) {
#if TC_PROFILER
        internal::ProfileScope profileScope(instanceId_, &typeid(*this), ProfilePhase::Event);
#endif
        if (!isActive_) return false;

        // Children first, reverse draw order (snapshot — handlers may mutate the tree)
        auto childrenSnapshot = children_;
        for (auto it = childrenSnapshot.rbegin(); it != childrenSnapshot.rend(); ++it) {
            if ((*it)->isDead()) continue;
            if ((*it)->dispatchKeyPressRecursive(e)) {
                return true;
            }
        }

        // Self last
        return fireKeyPress(e);
    }

    bool dispatchKeyReleaseRecursive(const KeyEventArgs& e) {
#if TC_PROFILER
        internal::ProfileScope profileScope(instanceId_, &typeid(*this), ProfilePhase::Event);
#endif
        if (!isActive_) return false;

        auto childrenSnapshot = children_;
        for (auto it = childrenSnapshot.rbegin(); it != childrenSnapshot.rend(); ++it) {
            if ((*it)->isDead()) continue;
            if ((*it)->dispatchKeyReleaseRecursive(e)) {
                return true;
            }
        }

        return fireKeyRelease(e);
    }

    friend class RectNode;
    friend class ViewportNode;
    friend class Scene3D;
    friend class LightNode;

    // Kind tag for light collection and shadow boundaries, without RTTI.
    enum class SceneKind : uint8_t { Plain, Scene, Light, Composited };
    virtual SceneKind sceneKind() const { return SceneKind::Plain; }

    // Depth replay deliberately bypasses color hooks, Mods, camera stamps,
    // and specialized drawChildren() implementations. Capacity is reused.
    void drawShadowTree() {
        if (!isActive_ || !isVisible_ || !castShadow_) return;
        const auto kind = sceneKind();
        if (kind == SceneKind::Scene || kind == SceneKind::Composited || resetsChildModelMatrix()) return;
        ++internal::currentWindowContext().shadow.automaticNodes;
        auto matrix = scopedMatrix();
        auto style = scopedStyle();
        multMatrix(getLocalMatrix());
        auto& rc = internal::getDefaultContext();
        const size_t matrixDepth = rc.getMatrixStackDepth();
        const size_t styleDepth = rc.getStyleStackDepth();
        struct Restore {
            internal::RenderContext& rc;
            internal::RenderContext::StackFloor previous;
            size_t matrixDepth, styleDepth;
            ~Restore() {
                rc.setStackFloor(previous);
                rc.restoreStackDepth(matrixDepth, styleDepth, "shadow replay");
            }
        } restore{rc, rc.setStackFloor(matrixDepth, styleDepth, &typeid(*this)), matrixDepth, styleDepth};
        resetStyle();
        draw();
        drawShadowChildren();
    }
    void drawShadowChildren() {
        if (shadowChildren_.capacity() < children_.size())
            ++internal::currentWindowContext().shadow.automaticScratchAllocations;
        shadowChildren_ = children_;
        struct Release {
            std::vector<Ptr>& children;
            ~Release() { children.clear(); }
        } release{shadowChildren_};
        for (const auto& child : shadowChildren_) {
            if (child->isChildOf(this)) child->drawShadowTree();
        }
    }

    // Coordinate frame inherited by children after a render subtree boundary.
    virtual Mat4 getChildGlobalMatrix() const { return getGlobalMatrix(); }
    virtual bool resetsChildModelMatrix() const { return false; }

    // Viewports discard the model transform within the current render pass,
    // while a containing layer still transforms its composed image.
    Mat4 viewportChildGlobalMatrix() const {
        Mat4 model = getLocalMatrix();
        auto ancestor = parent_.lock();
        while (ancestor && !ancestor->resetsChildModelMatrix()) {
            model = ancestor->getLocalMatrix() * model;
            ancestor = ancestor->parent_.lock();
        }
        const auto origin = model * Vec3(0, 0, 0);
        const auto base = ancestor ? ancestor->getChildGlobalMatrix() : Mat4::identity();
        return base * Mat4::translate(origin.x, origin.y, 0);
    }

protected:
    // Resolve this node's effective camera context and the global ray to test
    // it with. A node stamped with its own context gets a ray unprojected
    // through THAT camera; otherwise it inherits the parent's (`inheritedCtx`,
    // whose ray is `globalRay` already). Ray is returned by value — 24 bytes —
    // because PickRaySource's cache can reallocate as the traversal discovers
    // more contexts.
    std::pair<const CameraContext*, Ray> resolvePickRay(
            internal::PickRaySource& pick, const CameraContext* inheritedCtx,
            const Ray& globalRay) const {
        const CameraContext* ctx = !pick.compositedSubtree && !pick.sceneView && cameraContext_ ? cameraContext_.get() : inheritedCtx;
        if (ctx == inheritedCtx) return {ctx, globalRay};
        return {ctx, pick.rayFor(ctx)};
    }

    // Recursive hit test (traversed in reverse draw order)
    // Protected so that RectNode can override for clipping-aware hit test
    virtual HitResult findHitNodeRecursive(internal::PickRaySource& pick,
                                           const CameraContext* inheritedCtx,
                                           Ray globalRay,
                                           const Mat4& parentInverseMatrix) {
#if TC_PROFILER
        internal::ProfileScope profileScope(instanceId_, &typeid(*this));
#endif
        if (!isActive_ || !isVisible_) return HitResult{};

        // Effective camera context for this subtree (own stamp or inherited)
        auto [ctx, ray] = resolvePickRay(pick, inheritedCtx, globalRay);

        // Calculate inverse matrix for this node. A degenerate local matrix
        // (an axis scaled to 0) has no area, so neither this node nor its
        // subtree can be hit.
        Mat4 localInverse;
        if (!getLocalMatrix().tryInvert(localInverse)) return HitResult{};
        Mat4 globalInverse = pick.compositedSubtree ? getGlobalMatrixInverse() : localInverse * parentInverseMatrix;

        // Convert global ray to local ray
        Ray localRay = ray.transformed(globalInverse);

        HitResult bestResult{};

        // Traverse child nodes from back (reverse draw order). Snapshot in
        // case a hitTest() override mutates the tree — hitTest is contractually
        // a pure geometric predicate, but the snapshot is cheap insurance.
        auto snapshot = children_;
        for (auto it = snapshot.rbegin(); it != snapshot.rend(); ++it) {
            if ((*it)->isDead()) continue;
            HitResult childResult = (*it)->findHitNodeRecursive(pick, ctx, ray, globalInverse);
            if (childResult.hit()) {
                // Use child's result (later in draw order = front)
                bestResult = childResult;
                break;  // Prioritize first hit (last in draw order)
            }
        }

        // If no child hit, check self: the node's own hitTest OR any mod's
        // hitTest (mouse picking). First true wins (mods short-circuit once
        // hit). Both require this node to enable events. Skipped when its
        // context is unpickable (drawn into an FBO — a main-screen click must
        // not pick offscreen geometry).
        if (!bestResult.hit() && isEventsEnabled() && (!ctx || (ctx->pickable && (pick.hasFixedRay || ctx->containsScreenPoint(pick.screenX, pick.screenY))))) {
            float distance;
            bool hit = hitTest(localRay, distance);
            if (!hit) {
                forEachMod([&](Mod* m) { if (!hit && m->hitTest(localRay, distance)) hit = true; });
            }
            if (hit) {
                bestResult.node = std::dynamic_pointer_cast<Node>(shared_from_this());
                bestResult.distance = distance;
                bestResult.localPoint = localRay.at(distance);
            }
        }

        return bestResult;
    }

protected:

    // -------------------------------------------------------------------------
    // Draw hooks (for clipping, etc.)
    // -------------------------------------------------------------------------

    // Called before draw() and drawChildren()
    virtual void beginDraw() {}

    // Called after draw() and drawChildren()
    virtual void endDraw() {}

    // -------------------------------------------------------------------------
    // Draw children (overridable)
    // -------------------------------------------------------------------------

    virtual void drawChildren() {
        // Snapshot — see updateTree() for rationale.
        auto childrenSnapshot = children_;
        for (auto& child : childrenSnapshot) {
            if (child->isChildOf(this)) child->drawTree();
        }
    }

    // -------------------------------------------------------------------------
    // Events (overridable)
    // -------------------------------------------------------------------------

    // -------------------------------------------------------------------------
    // Hit Test (Ray-based - unified 2D/3D approach)
    // -------------------------------------------------------------------------

    // Ray-based hit test (in local space)
    // localRay: Ray already transformed to this node's local coordinate system
    // outDistance: Distance from ray origin (t value) if hit
    // return: true if hit
    virtual bool hitTest(const Ray& localRay, float& outDistance) {
        (void)localRay;
        (void)outDistance;
        return false;
    }

    // 2D hit test - Return true to receive events on this node
    virtual bool hitTest(Vec2 local) {
        (void)local;
        return false;
    }

    // Mouse events. `e` is localized to this node (e.pos in local space,
    // e.globalPos in screen space). Return true to consume (stops propagation).
    //
    // Each has a rich form (canonical, carries globalPos / delta / modifiers)
    // and a simple form (convenience, oF-style local pos + int button). The
    // default rich impl forwards to the deprecated simple one until v1.0.
    virtual bool onMousePress(const MouseEventArgs& e) {
        shortNodeMouseBaseCalled_ = false;
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4996)
#else
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
        const bool handled = onMousePress(e.pos, static_cast<int>(e.button));
#if defined(_MSC_VER)
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#endif
        if (!shortNodeMouseBaseCalled_) {
            static OnceGate warned;
            if (warned.isFirstTime()) logWarning("Node") << "onMousePress(Vec2, int) is deprecated and will be removed in v1.0. Use onMousePress(const MouseEventArgs& e) and e.button (MouseButton).";
        }
        return handled;
    }
    [[deprecated("onMousePress(Vec2, int) is deprecated and will be removed in v1.0. Use onMousePress(const MouseEventArgs& e) and e.button (MouseButton).")]]
    virtual bool onMousePress(Vec2 local, int button) {
        (void)local; (void)button;
        shortNodeMouseBaseCalled_ = true;
        return false;
    }

    virtual bool onMouseRelease(const MouseEventArgs& e) {
        shortNodeMouseBaseCalled_ = false;
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4996)
#else
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
        const bool handled = onMouseRelease(e.pos, static_cast<int>(e.button));
#if defined(_MSC_VER)
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#endif
        if (!shortNodeMouseBaseCalled_) {
            static OnceGate warned;
            if (warned.isFirstTime()) logWarning("Node") << "onMouseRelease(Vec2, int) is deprecated and will be removed in v1.0. Use onMouseRelease(const MouseEventArgs& e) and e.button (MouseButton).";
        }
        return handled;
    }
    [[deprecated("onMouseRelease(Vec2, int) is deprecated and will be removed in v1.0. Use onMouseRelease(const MouseEventArgs& e) and e.button (MouseButton).")]]
    virtual bool onMouseRelease(Vec2 local, int button) {
        (void)local; (void)button;
        shortNodeMouseBaseCalled_ = true;
        return false;
    }

    virtual bool onMouseMove(const MouseMoveEventArgs& e) { return onMouseMove(e.pos); }
    virtual bool onMouseMove(Vec2 local) { (void)local; return false; }

    virtual bool onMouseDrag(const MouseDragEventArgs& e) {
        shortNodeMouseBaseCalled_ = false;
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4996)
#else
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
        const bool handled = onMouseDrag(e.pos, static_cast<int>(e.button));
#if defined(_MSC_VER)
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#endif
        if (!shortNodeMouseBaseCalled_) {
            static OnceGate warned;
            if (warned.isFirstTime()) logWarning("Node") << "onMouseDrag(Vec2, int) is deprecated and will be removed in v1.0. Use onMouseDrag(const MouseDragEventArgs& e) and e.button (MouseButton).";
        }
        return handled;
    }
    [[deprecated("onMouseDrag(Vec2, int) is deprecated and will be removed in v1.0. Use onMouseDrag(const MouseDragEventArgs& e) and e.button (MouseButton).")]]
    virtual bool onMouseDrag(Vec2 local, int button) {
        (void)local; (void)button;
        shortNodeMouseBaseCalled_ = true;
        return false;
    }

    virtual bool onMouseScroll(const ScrollEventArgs& e) { return onMouseScroll(e.pos, e.scroll); }
    virtual bool onMouseScroll(Vec2 local, Vec2 scroll) { (void)local; (void)scroll; return false; }

    // Key events (broadcast to all nodes). The rich form (canonical) carries
    // modifiers + isRepeat; the simple int form is a convenience the default
    // rich impl forwards to — override either.
    virtual bool onKeyPress(const KeyEventArgs& e) { return onKeyPress(e.key); }
    virtual bool onKeyPress(int key) { (void)key; return false; }

    virtual bool onKeyRelease(const KeyEventArgs& e) { return onKeyRelease(e.key); }
    virtual bool onKeyRelease(int key) { (void)key; return false; }

    // Mouse Enter/Leave (called when hover state changes)
    virtual void onMouseEnter() {}
    virtual void onMouseLeave() {}

    // State change callbacks
    virtual void onActiveChanged(bool active) { (void)active; }
    virtual void onVisibleChanged(bool visible) { (void)visible; }

public:
    // -------------------------------------------------------------------------
    // Timers — public API: schedule callbacks on a node (call from anywhere)
    // -------------------------------------------------------------------------

    // Frame timers are countdowns driven by this node's updates (#228): each
    // update subtracts getDeltaTime() (the nominal 1/updateFps per step in
    // fixed-Hz mode), so they follow the loop, pause while the node is
    // inactive, and are not affected by resetElapsedTimeCounter(). A timer
    // starts counting with the next update after the one it was created in.
    // In every window it counts only the time after its creation, so time
    // spent before the call (earlier in a long update or setup(), an idle gap,
    // a stall) can't make it fire early; one created during a fixed-Hz step
    // counts whole steps (step time). With a fixed update rate timers count
    // steps, so when a frame runs several steps (after a stall, or when the
    // update rate is above the display rate and the timer was made in an
    // earlier step of the frame) a timer can fire within that frame, before
    // its delay has passed in wall time.


    // Execute callback once after specified delay in seconds
    uint64_t callAfter(double delay, std::function<void()> callback) {
        return addTimer(delay, 0.0, false, std::move(callback));
    }

    // Execute callback repeatedly at specified interval. Keeps its phase (each
    // due time = previous due time + interval); when late by more than one
    // interval it fires once, not once per missed interval (callEveryCatchUp
    // does that).
    uint64_t callEvery(double interval, std::function<void()> callback) {
        return addTimer(interval, interval, true, std::move(callback));
    }

    // Like callEvery, but calls back once for every interval that came due,
    // at most maxCatchUp times per update, so a
    // counter or a simulation driven by it catches up after a late update.
    // Past the limit the remaining due intervals are dropped; the phase is
    // kept. Canceling the timer from the callback stops the remaining calls.
    // Without a limit, a long stall in a loop whose delta is measured (VSYNC or
    // setFps(), including an EVENT_DRIVEN idle stretch) makes it fire that
    // many times at once. In fixed-Hz update mode it counts step time, so time
    // dropped by the update step cap is not counted. maxCatchUp has no
    // default, so the caller decides: 0 or -1 (any value <= 0) means no limit.
    uint64_t callEveryCatchUp(double interval, std::function<void()> callback,
                              int maxCatchUp) {
        return addTimer(interval, interval, true, std::move(callback),
                        true, maxCatchUp);
    }

    // Cancel timer
    void cancelTimer(uint64_t id) {
        timers_.erase(
            std::remove_if(timers_.begin(), timers_.end(),
                [id](const Timer& t) { return t.id == id; }),
            timers_.end()
        );
    }

    // Cancel all timers
    void cancelAllTimers() {
        timers_.clear();
    }

    // -------------------------------------------------------------------------
    // Async timers (off-thread, precise)
    // -------------------------------------------------------------------------
    // Like callAfter / callEvery, but fired by a background scheduler thread at
    // precise times instead of the frame-quantized update loop - use these when
    // timing jitter matters (sequencer clocks, LED/MIDI output, ...).
    //
    // The callback runs ON THE SCHEDULER THREAD: guard state shared with
    // update()/draw() behind a mutex, never draw from it (AudioEngine::play is
    // fine). The framework's onCleanupStart() hook (not overridable by apps)
    // cancels and waits before cleanupTree() calls cleanup().
    // ~Node also cancels leftovers, but derived members have already died by
    // then. A standalone node destroyed without cleanupTree() must cancel in
    // its own destructor before the members its callbacks touch are destroyed.
    //
    // TC_LUA_SKIP: not exposed to Lua. Lua code only runs on the main thread;
    // Lua scripts use callAfter / callEvery.
    TC_LUA_SKIP TC_PLATFORMS_PTHREADS("macos, windows, linux, android, ios") uint64_t callAfterAsync(double delay, std::function<void()> callback) {
        return internal::AsyncScheduler::get().after(asyncOwner(), delay, std::move(callback));
    }

    TC_LUA_SKIP TC_PLATFORMS_PTHREADS("macos, windows, linux, android, ios") uint64_t callEveryAsync(double interval, std::function<void()> callback) {
        return internal::AsyncScheduler::get().every(asyncOwner(), interval, std::move(callback));
    }

    TC_LUA_SKIP TC_PLATFORMS_PTHREADS("macos, windows, linux, android, ios") void cancelAsyncTimer(uint64_t id) {
        internal::AsyncScheduler::get().cancel(id);
    }

    TC_LUA_SKIP void cancelAllAsyncTimers() {
        if (asyncOwner_) internal::AsyncScheduler::get().cancelOwner(asyncOwner_);
    }

private:
    uint64_t asyncOwner_ = 0;   // lazily assigned scheduler owner token
    uint64_t asyncOwner() {
        if (!asyncOwner_) asyncOwner_ = internal::AsyncScheduler::newOwner();
        return asyncOwner_;
    }

    bool setupCalled_ = false;    // Ensures setup() is called only once
    // Set on a window's root by internal::setupNodeOnce(): nodes joining its
    // tree are set up at once, with this context current.
    bool liveRoot_ = false;
    internal::WindowContext* liveContext_ = nullptr;
#if TC_PROFILER
    bool profileRetired_ = false; // cleanupTree already recorded retirement.
#endif
    std::atomic<bool> dead_{false};  // Marked for removal by destroy() (atomic: destroy() is thread-safe)
    std::string name_;            // Optional instance name (see getName())
    const uint64_t instanceId_;   // Per-process unique id, fixed at construction
    WeakPtr parent_;
    std::vector<Ptr> children_;
    std::vector<Ptr> shadowChildren_;
    bool eventsEnabled_ = false;  // Enabled via enableEvents()
    bool isActive_ = true;        // false: update/draw are skipped
    bool castShadow_ = true;
    bool isVisible_ = true;       // false: this node and its subtree are not drawn (update runs)

    // Camera this node was last drawn under (stamped each drawTree). Drives
    // per-context pick rays; see tcCameraContext.h.
    std::shared_ptr<const CameraContext> cameraContext_;

    // Mod system
    std::unordered_map<std::type_index, std::unique_ptr<Mod>> mods_;
    int modDispatchDepth_ = 0;   // >0 while iterating mods (forEachMod)
    std::vector<std::unique_ptr<Mod>> modsPendingDestroy_;  // removed mid-iteration

    // -------------------------------------------------------------------------
    // Transform data (private)
    // -------------------------------------------------------------------------
    Vec3 position_;
    Quaternion rotation_;
    Vec3 scale_ = Vec3(1.0f, 1.0f, 1.0f);

    // -------------------------------------------------------------------------
    // Matrix cache
    // -------------------------------------------------------------------------
    mutable Mat4 localMatrix_;
    mutable Mat4 globalMatrix_;
    mutable bool localMatrixDirty_ = true;
    mutable bool globalMatrixDirty_ = true;

    void updateLocalMatrix() const {
        localMatrix_ = Mat4::translate(position_) * rotation_.toMatrix() * Mat4::scale(scale_);
        localMatrixDirty_ = false;
    }

    void updateGlobalMatrix() const {
        if (auto p = parent_.lock()) {
            globalMatrix_ = p->getChildGlobalMatrix() * getLocalMatrix();
        } else {
            globalMatrix_ = getLocalMatrix();
        }
        globalMatrixDirty_ = false;
    }

    void markMatrixDirty() {
        localMatrixDirty_ = true;
        globalMatrixDirty_ = true;
        // Mark children's global matrix as dirty
        for (auto& child : children_) {
            child->markGlobalMatrixDirty();
        }
    }

    void markGlobalMatrixDirty() {
        globalMatrixDirty_ = true;
        for (auto& child : children_) {
            child->markGlobalMatrixDirty();
        }
    }

    void notifyLocalMatrixChanged() {
        markMatrixDirty();
        onLocalMatrixChanged();
        localMatrixChanged.notify();
    }

protected:
    // Override for custom behavior when local matrix changes
    virtual void onLocalMatrixChanged() {}

    // Timer structure (a countdown, see callAfter / callEvery)
    struct Timer {
        uint64_t id;
        double remaining;     // seconds until due; due when <= 0
        double interval;      // repeat interval (callEvery), 0 for callAfter
        std::function<void()> callback;
        bool repeating;
        // callEveryCatchUp: one call per due interval, at most maxCatchUp per
        // update (<= 0: no limit). callEvery calls once however late it is.
        bool catchUp;
        int maxCatchUp;
        uint64_t createdUpdate;  // getUpdateCount() when created
        // Not counting yet: the first update after `created` is charged only
        // the time since `created`. Every timer starts pending except one
        // created during a fixed-Hz step, which counts whole steps from the
        // next one.
        bool pending;
        // Created during a fixed-Hz step and not counted down yet. If its
        // first countdown comes in a measured update (the step switched to
        // VSYNC / setFps() after creating it), that update is charged only
        // the time since `created`, like for a timer created in a measured
        // update.
        bool stepCreated;
        std::chrono::steady_clock::time_point created;
    };

    std::vector<Timer> timers_;   // ids from internal::nextNodeTimerId()
    // The update (getUpdateCount()) this node's timers were last counted down
    // in. A node re-parented during an update under a parent that is
    // traversed later runs updateTree() twice in that update; its timers are
    // counted down only once.
    uint64_t timersChargedUpdate_ = UINT64_MAX;

private:
    uint64_t addTimer(double delay, double interval, bool repeating,
                      std::function<void()> callback,
                      bool catchUp = false, int maxCatchUp = 0) {
        uint64_t id = internal::nextNodeTimerId();
        const bool inUpdate = internal::isInUpdate();
        auto created = internal::windowClockNow();
        // Created during an update: never before that update's time, so the
        // update it was created in isn't charged for it (a nominal or simulated
        // update time can be ahead of the clock).
        if (inUpdate) created = std::max(created, internal::getUpdateTime());
        const bool inFixedStep = inUpdate && internal::isFixedStepUpdate();
        timers_.push_back({id, delay, interval, std::move(callback), repeating,
                           catchUp, maxCatchUp,
                           getUpdateCount(),
                           !inFixedStep, inFixedStep,
                           created});
        return id;
    }

protected:
    // Process timers (called within updateTree, before update())
    //
    // Countdown: every timer subtracts this update's delta time, except
    // - a pending one (all but those created during a fixed-Hz step): the
    //   first update after its creation subtracts only the time since then
    //   (capped at the delta time), and the update it was created in (by this
    //   node's setup(), which runs just before, or a parent's update())
    //   subtracts nothing. Without this, the first measured delta would
    //   include time from before the timer existed: after a long setup() or
    //   a synchronous load earlier in its update, an EVENT_DRIVEN idle gap or
    //   a stall (a blocking dialog in a key handler) it would fire on the
    //   next update;
    // - one created during a fixed-Hz step: it starts with the next step and
    //   counts step time, so it can't fire a step early. If the step switched
    //   to a measured mode after creating it, its first (measured) update is
    //   charged only the time since its creation, as for a pending timer.
    // A node's timers are counted down at most once per update, even if a
    // re-parent makes updateTree() reach the node twice. A tiny epsilon
    // absorbs rounding, so callAfter(1.0) created in an update at a fixed
    // 60 Hz fires on exactly the 60th step.
    //
    // Reentrancy-safe: a callback may invoke callAfter / callEvery / cancelTimer
    // / cancelAllTimers on this same node. We snapshot the ready-timer IDs up
    // front, then look each one up by ID before firing, copying out the
    // callback and metadata so vector reallocation during the callback can't
    // dangle the in-flight reference. Timers added by a callback wait for the
    // next update. A catch-up timer looks itself up again before each further
    // call, so canceling it from its callback stops the remaining calls.
    void processTimers() {
        if (timers_.empty()) return;
        constexpr double dueEpsilon = 1e-9;
        const double dt = getDeltaTime();
        const uint64_t thisUpdate = getUpdateCount();
        const bool chargedAlready = (timersChargedUpdate_ == thisUpdate);
        timersChargedUpdate_ = thisUpdate;
        const auto updateTime = internal::getUpdateTime();
        // No update time (a manually driven tree): pending timers count
        // whole deltas from the update
        // after the one they were created in.
        const bool haveUpdateTime = updateTime != std::chrono::steady_clock::time_point{};
        const bool measuredUpdate = haveUpdateTime && !internal::isFixedStepUpdate();

        std::vector<uint64_t> readyIds;
        readyIds.reserve(timers_.size());
        for (auto& t : timers_) {
            double charge = 0.0;
            if (chargedAlready) {
                // Second traversal in this update (re-parented): no charge.
            } else if (t.pending && haveUpdateTime) {
                if (updateTime > t.created) {
                    t.pending = false;
                    charge = std::min(dt, std::chrono::duration<double>(updateTime - t.created).count());
                }
            } else if (t.createdUpdate != thisUpdate) {
                t.pending = false;
                charge = dt;
                if (t.stepCreated && measuredUpdate) {
                    // Created in a fixed step that then switched to a measured
                    // mode: this update's dt runs from the step's start, so
                    // count only the time since the timer's creation.
                    const double since = std::chrono::duration<double>(updateTime - t.created).count();
                    charge = std::min(dt, since > 0.0 ? since : 0.0);
                }
                t.stepCreated = false;
            }
            if (charge > 0.0) t.remaining -= charge;
            if (t.remaining <= dueEpsilon) {
                readyIds.push_back(t.id);
            }
        }

        for (uint64_t id : readyIds) {
            auto it = std::find_if(timers_.begin(), timers_.end(),
                [id](const Timer& t) { return t.id == id; });
            if (it == timers_.end()) continue;  // canceled by an earlier callback in this batch

            std::function<void()> callback = it->callback;

            if (it->repeating) {
                // Keep the phase: next due = this due time + interval, past
                // every interval that came due in this update. callEvery
                // fires once for them; callEveryCatchUp once per interval, up
                // to its limit (the rest are dropped).
                uint64_t calls = 1;
                if (it->interval > 0.0) {
                    double late = -it->remaining;
                    double skipped = late > 0.0
                        ? std::floor(late / it->interval + dueEpsilon) : 0.0;
                    it->remaining += it->interval * (skipped + 1.0);
                    if (it->catchUp) {
                        double due = skipped + 1.0;
                        calls = due < 1.8e19 ? (uint64_t)due : UINT64_MAX;
                    }
                } else {
                    it->remaining = 0.0;   // interval <= 0: every update, once
                }
                if (it->catchUp && it->maxCatchUp > 0 && calls > (uint64_t)it->maxCatchUp) {
                    calls = (uint64_t)it->maxCatchUp;
                }
                // safe: we already captured what we need from `it`
                for (uint64_t n = 0; n < calls; ++n) {
                    if (n > 0 && std::none_of(timers_.begin(), timers_.end(),
                            [id](const Timer& t) { return t.id == id; })) {
                        break;   // canceled by the callback
                    }
                    if (callback) callback();
                }
            } else {
                // Remove before firing so the timer is gone even if the
                // callback throws or registers a new timer that reallocates.
                cancelTimer(id);
                if (callback) callback();
            }
        }
    }
};

namespace internal {
inline void setupNodeOnce(Node& node) {
    node.liveRoot_ = true;
    node.liveContext_ = &currentWindowContext();
    if (node.setupCalled_) return;
    EntryStackGuard guard(AppEntry::Setup);
    node.setupTree();
}

inline void warnFboOpenAtDraw() {
    auto& target = currentTarget();
    if (!target.isFbo || !target.activation || target.openAtDrawWarned) return;
    target.openAtDrawWarned = true;
    logWarning("Fbo") << "an Fbo is still active when draw() starts (begin() was called "
        "earlier, e.g. in update()); call end() in the same callback that called begin()";
}
}

// Mod::removeSelf — defined here now that Node is complete. Uses the mod's
// dynamic type so it removes the right entry without the mod naming its type.
inline void Mod::removeSelf() {
    if (owner_) owner_->removeModByType(std::type_index(typeid(*this)));
}

// Selection — the last-clicked node, held by the Node system (set in
// dispatchMousePress, cleared when the node is destroyed). A tool such as an
// inspector can both read it and drive it via setSelectedNode(). Held weakly:
// once the node is freed, getSelectedNode() returns null. The pointer it
// returns is for the current call; to keep the node, keep
// n->weak_from_this(), not the pointer. setSelectedNode() with a node that is
// not owned by a shared_ptr (weak_from_this() empty) clears the selection.
inline Node* getSelectedNode() {
    auto* ctx = internal::findWindowApiContext();
    return ctx ? ctx->selectedNode.lock().get() : nullptr;
}
inline void setSelectedNode(Node* n) {
    if (auto* ctx = internal::findWindowApiContext()) ctx->selectedNode = n ? n->weak_from_this() : NodeWeakPtr();
}

// The running App as the root of the node tree (set by the framework while the
// app is alive, null otherwise). Lets tools — e.g. the MCP node tools — walk
// the whole tree without the app passing itself around. Held weakly, so the
// framework registers the App once it is made (runApp(), runHeadlessApp(),
// the hot reload host): inside the App's own constructor this is not the App
// yet. Use it from setup() on.
inline Node* getRootNode() {
    auto* ctx = internal::findWindowApiContext();
    return ctx ? ctx->rootNode.lock().get() : nullptr;
}

} // namespace trussc
