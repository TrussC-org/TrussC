#pragma once

#include "tcNode.h"
#include "tc/graphics/tcFont.h"  // Font (RectNodeButton label)

namespace trussc {

// =============================================================================
// RectNode - 2D UI node with rectangle
// Supports accurate hit testing via ray-based approach, even with rotation/scale in 3D space
// =============================================================================

class RectNode : public Node {
public:
    using Ptr = std::shared_ptr<RectNode>;
    using WeakPtr = std::weak_ptr<RectNode>;

    // -------------------------------------------------------------------------
    // Events (listeners can be registered externally)
    // -------------------------------------------------------------------------
    Event<MouseEventArgs> mousePressed;
    Event<MouseEventArgs> mouseReleased;
    Event<MouseDragEventArgs> mouseDragged;
    Event<ScrollEventArgs> mouseScrolled;

    // -------------------------------------------------------------------------
    // Size settings
    // -------------------------------------------------------------------------

    float getWidth() const { return width_; }
    float getHeight() const { return height_; }
    Vec2 getSize() const { return Vec2(width_, height_); }

    void setWidth(float w) {
        if (width_ != w) {
            width_ = w;
            onSizeChanged();
        }
    }

    void setHeight(float h) {
        if (height_ != h) {
            height_ = h;
            onSizeChanged();
        }
    }

    virtual void setSize(float w, float h) {
        if (width_ != w || height_ != h) {
            width_ = w;
            height_ = h;
            onSizeChanged();
        }
    }

    virtual void setSize(float size) {
        setSize(size, size);
    }

    void setSize(const Vec2& s) {
        setSize(s.x, s.y);
    }

    // Set position and size at once
    void setRect(float x, float y, float w, float h) {
        setPos(x, y);
        setSize(w, h);
    }

    // -------------------------------------------------------------------------
    // Reflection
    // -------------------------------------------------------------------------
    TC_REFLECT(RectNode, Node) {
        TC_VALUE(size, getSize, setSize)
        TC_VALUE(clipping, isClipping, setClipping)
    }

    // -------------------------------------------------------------------------
    // Clipping settings
    // -------------------------------------------------------------------------

    void setClipping(bool enabled) {
        clipping_ = enabled;
    }

    bool isClipping() const {
        return clipping_;
    }

    // -------------------------------------------------------------------------
    // Get rectangle (in local coordinates)
    // -------------------------------------------------------------------------

    // Treat as rectangle starting from origin (0,0)
    // To center at origin, offset by -width/2, -height/2 when drawing
    float getLeft() const { return 0; }
    float getRight() const { return width_; }
    float getTop() const { return 0; }
    float getBottom() const { return height_; }

    // -------------------------------------------------------------------------
    // Ray-based Hit Test
    // -------------------------------------------------------------------------

    // Hit test using ray (intersection with Z=0 plane)
    // In local space, this node exists as a width x height rectangle on Z=0 plane
    bool hitTest(const Ray& localRay, float& outDistance) override {
        // No hit if events are not enabled
        if (!isEventsEnabled()) {
            return false;
        }

        // Calculate intersection with Z=0 plane
        const Ray::Hit h = localRay.intersectZPlane();
        if (!h.hit) {
            return false;
        }

        // Check if intersection point is within rectangle
        if (h.point.x >= 0 && h.point.x <= width_ &&
            h.point.y >= 0 && h.point.y <= height_) {
            outDistance = h.t;
            return true;
        }

        return false;
    }

    // 2D hit test
    bool hitTest(Vec2 local) override {
        if (!isEventsEnabled()) {
            return false;
        }
        return local.x >= 0 && local.x <= width_ &&
               local.y >= 0 && local.y <= height_;
    }

    // -------------------------------------------------------------------------
    // Clipping-aware hit test: when clipping is enabled, reject children
    // outside this node's rectangle (prevents scrolled-out items from
    // receiving events through overlapping siblings)
    // -------------------------------------------------------------------------

    HitResult findHitNodeRecursive(internal::PickRaySource& pick,
                                   const CameraContext* inheritedCtx,
                                   Ray globalRay,
                                   const Mat4& parentInverseMatrix) override {
#if TC_PROFILER
        internal::ProfileScope profileScope(getInstanceId(), &typeid(*this));
#endif
        if (!isActive() || !isVisible()) return HitResult{};

        if (clipping_) {
            // Pre-check: ray must hit this rect before we check children.
            // Use this node's effective camera context, same as the base does.
            auto [ctx, ray] = resolvePickRay(pick, inheritedCtx, globalRay);
            (void)ctx;
            // Degenerate local matrix (an axis scaled to 0): no area, so
            // nothing in this subtree can be hit.
            Mat4 localInverse;
            if (!getLocalMatrix().tryInvert(localInverse)) return HitResult{};
            Mat4 globalInverse = pick.compositedSubtree ? getGlobalMatrixInverse() : localInverse * parentInverseMatrix;
            Ray localRay = ray.transformed(globalInverse);

            const Ray::Hit h = localRay.intersectZPlane();
            if (!h.hit ||
                h.point.x < 0 || h.point.x > width_ || h.point.y < 0 || h.point.y > height_) {
                return HitResult{};
            }
        }

        return Node::findHitNodeRecursive(pick, inheritedCtx, globalRay, parentInverseMatrix);
    }

    // -------------------------------------------------------------------------
    // Drawing helpers (for overriding)
    // -------------------------------------------------------------------------

    // Draw rectangle (can be overridden in derived classes)
    void draw() override {
        // By default, draw nothing
        // Derived classes call drawRect(0, 0, width, height) etc.
    }

private:
    friend class LayerNode;
    friend class ViewportNode;

    // A composed subtree is bounded by its visible canvas. Its descendants'
    // draw-time camera stamps describe the intermediate pass, not the image.
    HitResult findCompositedHit(internal::PickRaySource& pick,
                               const CameraContext* inheritedCtx, Ray ray,
                               const Mat4& parentInverse) {
        if (!isActive() || !isVisible()) return {};
        auto [ctx, enclosingRay] = resolvePickRay(pick, inheritedCtx, ray);
        Mat4 inverse;
        if (!getChildGlobalMatrix().tryInvert(inverse)) return {};
        const auto hit = enclosingRay.transformed(inverse).intersectZPlane();
        if (!hit.hit || hit.point.x < 0 || hit.point.y < 0 ||
            hit.point.x >= getWidth() || hit.point.y >= getHeight()) return {};
        const bool previous = pick.compositedSubtree;
        pick.compositedSubtree = true;
        auto result = Node::findHitNodeRecursive(pick, ctx, enclosingRay, parentInverse);
        pick.compositedSubtree = previous;
        return result;
    }

protected:
    // -------------------------------------------------------------------------
    // Clipping via beginDraw/endDraw hooks
    // -------------------------------------------------------------------------

    void beginDraw() override {
        if (clipping_) {
            // Use the active pass model matrix: layer coordinates stay in the
            // Fbo and pushScissor applies the viewport origin exactly once.
            Vec3 g1 = getMatrix() * Vec3(0, 0, 0);
            Vec3 g2 = getMatrix() * Vec3(width_, height_, 0);
            float gx1 = g1.x, gy1 = g1.y, gx2 = g2.x, gy2 = g2.y;

            // Scissor rectangles are in the target's logical coordinates, the
            // same units as the model positions above.
            float sx = std::min(gx1, gx2);
            float sy = std::min(gy1, gy2);
            float sw = std::abs(gx2 - gx1);
            float sh = std::abs(gy2 - gy1);

            pushScissor(sx, sy, sw, sh);
        }
    }

    void endDraw() override {
        if (clipping_) {
            popScissor();
        }
    }

    // -------------------------------------------------------------------------
    // Mouse events (fire events)
    // -------------------------------------------------------------------------

    // These override the rich form and fire the corresponding Event. They also
    // forward to the simple (Vec2,int) virtual so that a subclass which overrode
    // the legacy simple form (pre-rich, oF-style) still gets called.
    //
    // Propagation: press/release/move/scroll all BUBBLE (v0.7) — returning
    // false hands the event to the parent chain. RectNode consumes
    // press/release/drag by default (return true); override and return false
    // to let an ancestor (e.g. a draggable panel behind this label) take the
    // gesture. The press consumer becomes the grab target for drag/release.
    bool onMousePress(const MouseEventArgs& e) override {
        internal::MouseDispatchScope dispatch(internal::currentWindowContext(), static_cast<int>(e.button));
        if (!dispatch.current(static_cast<int>(e.button))) return false;
        MouseEventArgs args = e;  // already localized to this node
        mousePressed.notify(args);
        if (!dispatch.current(static_cast<int>(e.button))) return false;
        Node::onMousePress(e);  // legacy subclass hook
        return true;  // Consume event (return false to bubble to parent)
    }

    bool onMouseRelease(const MouseEventArgs& e) override {
        internal::MouseDispatchScope dispatch(internal::currentWindowContext());
        if (!dispatch.current(static_cast<int>(e.button))) return false;
        MouseEventArgs args = e;
        mouseReleased.notify(args);
        if (!dispatch.current(static_cast<int>(e.button))) return false;
        Node::onMouseRelease(e);  // legacy subclass hook
        return true;
    }

    bool onMouseDrag(const MouseDragEventArgs& e) override {
        internal::MouseDispatchScope dispatch(internal::currentWindowContext());
        if (!dispatch.current()) return false;
        MouseDragEventArgs args = e;
        mouseDragged.notify(args);
        if (!dispatch.current()) return false;
        Node::onMouseDrag(e);  // legacy subclass hook
        return true;
    }

    bool onMouseScroll(const ScrollEventArgs& e) override {
        ScrollEventArgs args = e;
        mouseScrolled.notify(args);
        // Return false to allow bubbling to parent (e.g., ScrollContainer).
        // The legacy hook may return true to consume.
        return onMouseScroll(e.pos, e.scroll) || args.consumed;
    }

    // Bring the simple-form overloads into scope so the same-named rich
    // overrides above don't hide them (name hiding across overload sets).
    using Node::onMousePress;
    using Node::onMouseRelease;
    using Node::onMouseDrag;
    using Node::onMouseScroll;

    // -------------------------------------------------------------------------
    // Drawing helpers
    // -------------------------------------------------------------------------

    // Helper to draw rectangle with fill
    void drawRectFill() {
        fill();
        drawRect(0, 0, width_, height_);
    }

    // Helper to draw rectangle with stroke
    void drawRectStroke() {
        noFill();
        drawRect(0, 0, width_, height_);
    }

    // Helper to draw rectangle with both fill and stroke
    void drawRectFillAndStroke() {
        fill();
        drawRect(0, 0, width_, height_);
        noFill();
        drawRect(0, 0, width_, height_);
    }

    // Override for custom behavior when size changes
    virtual void onSizeChanged() {}

private:
    float width_ = 100.0f;
    float height_ = 100.0f;
    bool clipping_ = false;
};

// =============================================================================
// RectNodeButton - Simple button (example of RectNode)
// =============================================================================

// Corner shape of a RectNodeButton background.
enum class CornerType {
    Round,        // Circular arc corners (drawRectRounded), sized by cornerRadius
    Squircle,     // Curvature-continuous corners (drawRectSquircle), sized by cornerRadius
    Superellipse  // Whole outline is one Lamé curve (drawSuperellipse), shaped by superellipseN
};

class RectNodeButton : public RectNode {
public:
    using Ptr = std::shared_ptr<RectNodeButton>;

    // Fired when a mouse button (or the primary touch, which arrives as the
    // left button) that was pressed on this button is released while the
    // pointer is still inside it. Every mouse button clicks, each on its own
    // press / release pair; MouseEventArgs::button tells which. Notified after
    // mouseReleased, with the release's (localized) arguments. A press
    // released outside, a release without a press on this button, and a
    // disabled button fire nothing.
    Event<MouseEventArgs> clicked;

    // Fired right after the second `clicked` of two clicks of the same mouse
    // button that are at most doubleClickInterval apart (clicked, clicked,
    // doubleClicked: the first click is never delayed). The pair is then
    // used up, so a third quick click starts a new count.
    Event<MouseEventArgs> doubleClicked;

    // Longest time between two clicks of a double click, in seconds. 0 or
    // below turns doubleClicked off.
    double doubleClickInterval = 0.4;

    // Color settings
    Color normalColor = Color(0.3f, 0.3f, 0.3f);
    Color hoverColor = Color(0.4f, 0.4f, 0.5f);
    Color pressColor = Color(0.2f, 0.2f, 0.3f);
    Color disabledColor = Color(0.22f, 0.22f, 0.22f);  // Background while disabled

    // Corner shape. The default (Round with radius 0) is the plain rectangle.
    //   Round / Squircle: cornerRadius (logical px) sizes the corners;
    //                     superellipseN is ignored.
    //   Superellipse:     superellipseN is the exponent n of drawSuperellipse;
    //                     cornerRadius is ignored.
    // Hit testing stays the full rectangle for every corner type.
    CornerType cornerType = CornerType::Round;
    float cornerRadius = 0.0f;
    float superellipseN = 5.0f;

    // Label
    std::string label;
    Color labelColor = Color(1.0f, 1.0f, 1.0f);
    // Scale of the bitmap label (1 = normal size). Ignored while a loaded
    // Font is set.
    float labelScale = 1.0f;
    // Bitmap label only. true (default): the label is fixed to the screen;
    // it keeps its pixel size and stays upright, centered on the button,
    // while the node is rotated or scaled. false: it rotates and scales with
    // the node. A Font label always follows the node (Font has no
    // screen-fixed drawing).
    bool labelScreenFixed = true;

    RectNodeButton() {
        enableEvents();  // Enable events
    }

    // State getters
    bool isPressed() const { return isPressed_; }

    // Enabled state (not to be confused with enableEvents() / setActive()).
    // A disabled button is still drawn (disabledColor, dimmed label) and is
    // still a hit target, so it swallows press / drag / release instead of
    // letting them reach the nodes behind it, but it notifies no mousePressed
    // / mouseDragged / mouseReleased / clicked / doubleClicked and shows no
    // hover or press color. Disabling a pressed button clears the pressed
    // state and drops the pending click and double-click count.
    void setEnabled(bool enabled) {
        if (enabled_ == enabled) return;
        enabled_ = enabled;
        if (!enabled_) resetPressState();
        redraw();  // Show the new state in EVENT_DRIVEN apps too
    }
    bool isEnabled() const { return enabled_; }

    // Label font. The button keeps its own copy (Font copies share the glyph
    // atlas, so this is cheap) and draws the label centered with it; labelScale
    // and labelScreenFixed are then ignored: a Font label always follows the
    // node's transform. A Font that is not loaded (never loaded, failed, or
    // still loading when it was passed) falls back to the bitmap label.
    void setFont(const Font& font) { labelFont_ = font; }
    void clearFont() { labelFont_ = Font(); }
    const Font& getFont() const { return labelFont_; }

    void draw() override {
        // Set color based on state
        if (!enabled_) {
            setColor(disabledColor);
        } else if (isPressed_) {
            setColor(pressColor);
        } else if (isMouseOver()) {
            setColor(hoverColor);
        } else {
            setColor(normalColor);
        }

        if (cornerType == CornerType::Superellipse) {
            fill();
            drawSuperellipse(0, 0, getWidth(), getHeight(), superellipseN);
        } else if (cornerRadius > 0.0f) {
            fill();
            if (cornerType == CornerType::Squircle) {
                drawRectSquircle(0, 0, getWidth(), getHeight(), cornerRadius);
            } else {
                drawRectRounded(0, 0, getWidth(), getHeight(), cornerRadius);
            }
        } else {
            drawRectFill();
        }

        // Draw label at center
        if (!label.empty()) {
            // Disabled: mix halfway into the background instead of using
            // alpha, so the result does not depend on the blend mode.
            setColor(enabled_ ? labelColor : labelColor.lerpRGB(disabledColor, 0.5f));
            const float cx = getWidth() / 2;
            const float cy = getHeight() / 2;
            if (labelFont_.isLoaded()) {
                labelFont_.drawString(label, cx, cy, Direction::Center, Direction::Center);
            } else {
                drawBitmapString(label, cx, cy, labelScale,
                                 Direction::Center, Direction::Center, labelScreenFixed);
            }
        }
    }

protected:
    bool onMousePress(const MouseEventArgs& e) override {
        // Disabled: swallow the press (and grab the pointer) without
        // notifying anything, so it does not fall through to nodes behind.
        if (!enabled_) return true;
        isPressed_ = true;
        redraw();
        // Arm the click for this press. The press generation ties it to this
        // very press: a release that belongs to another press of the same
        // mouse button (this one's release was never delivered here, e.g. the
        // grab moved to another button's press) must not click. Joining the
        // dispatch scope first (as RectNode::onMousePress does) reads the
        // generation after the press was admitted.
        const int button = static_cast<int>(e.button);
        auto& ctx = internal::currentWindowContext();
        internal::MouseDispatchScope dispatch(ctx, button);
        if (button >= 0 && button < SAPP_MAX_MOUSEBUTTONS) {
            clicks_[button].armed = dispatch.current(button);
            clicks_[button].generation = ctx.mousePressGenerations[button];
        }
        return RectNode::onMousePress(e);  // Also fire parent's event
    }

    bool onMouseRelease(const MouseEventArgs& e) override {
        if (!enabled_) {
            // Disabled between press and release: never left pressed.
            resetPressState();
            return true;
        }
        isPressed_ = false;
        redraw();
        const int button = static_cast<int>(e.button);
        if (button < 0 || button >= SAPP_MAX_MOUSEBUTTONS) return RectNode::onMouseRelease(e);

        auto& ctx = internal::currentWindowContext();
        internal::MouseDispatchScope dispatch(ctx);
        ClickState& state = clicks_[button];
        const bool click = state.armed &&
                           state.generation == ctx.mousePressGenerations[button] &&
                           hitTest(e.pos);
        if (!click) state.armed = false;

        const bool handled = RectNode::onMouseRelease(e);

        // Still armed and current: no mouseReleased listener disabled the
        // button (even for a moment) or let a newer press of this mouse
        // button in; either ends this click.
        if (click && state.armed && dispatch.current(button)) {
            state.armed = false;
            const auto now = internal::windowClockNow();
            const bool isDouble = state.counting && doubleClickInterval > 0.0 &&
                std::chrono::duration<double>(now - state.lastClick).count() <= doubleClickInterval;
            state.counting = !isDouble;  // A double click uses up the pair
            state.lastClick = now;
            MouseEventArgs args = e;
            clicked.notify(args);
            if (isDouble && enabled_ && dispatch.current(button)) {
                MouseEventArgs doubleArgs = e;
                doubleClicked.notify(doubleArgs);
            }
        }
        return handled;
    }

    bool onMouseDrag(const MouseDragEventArgs& e) override {
        // Disabled: the swallowed press made this the grab target; keep its
        // drag silent too.
        if (!enabled_) return true;
        return RectNode::onMouseDrag(e);
    }

    // Keep the simple-form overloads visible next to the override above.
    using RectNode::onMouseDrag;

    void onMouseEnter() override {
        redraw();
    }

    void onMouseLeave() override {
        redraw();
    }

private:
    // Click tracking, one per mouse button.
    struct ClickState {
        bool armed = false;        // A press on this button awaits its release
        uint64_t generation = 0;   // Press generation of that press
        bool counting = false;     // A click awaits a possible second one
        std::chrono::steady_clock::time_point lastClick{};
    };

    void resetPressState() {
        isPressed_ = false;
        for (auto& state : clicks_) state = ClickState{};
    }

    bool isPressed_ = false;
    bool enabled_ = true;
    ClickState clicks_[SAPP_MAX_MOUSEBUTTONS];
    Font labelFont_;               // Unloaded = bitmap label
};

} // namespace trussc
