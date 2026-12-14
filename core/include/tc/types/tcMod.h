#pragma once

#include <memory>
#include <vector>
#include <algorithm>
#include "../events/tcEventArgs.h"
#include "../math/tcRay.h"
#include "../utils/tcReflect.h"

namespace trussc {

// Forward declaration
class Node;

// =============================================================================
// Mod - Attachable behavior for Node
//
// Lifecycle:
//   1. addMod<T>() creates the Mod; setup() runs once the owner is set up in
//      the App's tree (at once if it already is, else right after the
//      owner's own setup() when it joins)
//   2. Each frame: earlyUpdate() -> Node::update() -> update() -> draw()
//   3. When Node is destroyed or Mod removed: onDestroy()
//
// Usage:
//   node->addMod<DraggableMod>();
//   node->addMod<LayoutMod>(Layout::VStack, 10.0f);
//
// Exclusive Mods:
//   Override isExclusive() to return true to prevent multiple instances
//   of the same Mod type on a single Node. A duplicate addMod<T>() returns
//   nullptr with a warning and keeps the existing instance. Non-exclusive
//   types still use one slot per exact C++ type; adding again replaces it.
// =============================================================================

class Mod {
    friend class Node;

public:
    virtual ~Mod() = default;

    // Get owner node
    Node* getOwner() { return owner_; }
    const Node* getOwner() const { return owner_; }

    // -------------------------------------------------------------------------
    // Reflection (TC_REFLECT)
    // -------------------------------------------------------------------------
    // Mod is its own reflection root (parallel to Node's). Subclasses expose
    // values with TC_REFLECT(MyMod, Mod) { TC_VALUE(...) }; they then show up
    // in inspectors and in the MCP node tree dump.
    TC_REFLECT_ROOT(Mod) {}

protected:
    // Remove this mod from its owner (no need to name its own type). Safe to
    // call from inside a mod's own update/draw/event handler — destruction is
    // deferred until the current dispatch finishes. Defined in tcNode.h.
    void removeSelf();

    // -------------------------------------------------------------------------
    // Lifecycle (override in derived classes)
    // -------------------------------------------------------------------------

    // Called once, when the owner node is set up in the App's tree
    virtual void setup() {}

    // Called every frame BEFORE Node::update()
    // Use for: applying transforms, tweens, physics
    virtual void earlyUpdate() {}

    // Called every frame AFTER Node::update()
    // Use for: reactions to node state changes
    virtual void update() {}

    // Called during draw phase (after Node::draw())
    virtual void draw() {}

    // Called when Mod is removed or Node is destroyed
    virtual void onDestroy() {}

    // -------------------------------------------------------------------------
    // Input events (forwarded from the owner Node)
    // -------------------------------------------------------------------------
    // Same args as Node's handlers. Mouse events reach mods on the hit node;
    // key events broadcast to mods on every node. Return true from a mouse
    // handler to consume the event (counts as the node consuming it).
    virtual bool onMousePress(const MouseEventArgs& e)    { (void)e; return false; }
    virtual bool onMouseRelease(const MouseEventArgs& e)  { (void)e; return false; }
    virtual bool onMouseMove(const MouseMoveEventArgs& e) { (void)e; return false; }
    virtual bool onMouseDrag(const MouseDragEventArgs& e) { (void)e; return false; }
    virtual bool onMouseScroll(const ScrollEventArgs& e)  { (void)e; return false; }
    virtual bool onKeyPress(const KeyEventArgs& e)        { (void)e; return false; }
    virtual bool onKeyRelease(const KeyEventArgs& e)      { (void)e; return false; }
    virtual void onMouseEnter() {}
    virtual void onMouseLeave() {}

    // -------------------------------------------------------------------------
    // Hit test (mouse / pointer picking)
    // -------------------------------------------------------------------------
    // Screen-space picking only — NOT physics collision (physics colliders are
    // a separate concept in the tcxPhysics addon). Override to define a hit
    // shape in the node's LOCAL space. Checked together with Node::hitTest;
    // when the owner enables events. If the node's own test OR any mod's
    // returns true, the node is the hit.
    virtual bool hitTest(const Ray& localRay, float& outDistance) {
        (void)localRay; (void)outDistance; return false;
    }

    // -------------------------------------------------------------------------
    // Exclusivity
    // -------------------------------------------------------------------------

    // Override to return true if only one instance of this Mod type
    // should be allowed per Node (e.g., LayoutMod)
    virtual bool isExclusive() const { return false; }

    // -------------------------------------------------------------------------
    // Node attachment restriction (optional)
    // -------------------------------------------------------------------------

    // Override to restrict which Node types this Mod can attach to
    // Called before the owner is set or setup() runs. Return false to reject
    // attachment: addMod<T>() warns and returns nullptr, leaving mods unchanged.
    virtual bool canAttachTo(Node* node) {
        (void)node;
        return true;
    }

private:
    Node* owner_ = nullptr;
    bool setupCalled_ = false;   // set by Node: setup() runs once
};

} // namespace trussc
