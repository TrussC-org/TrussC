#pragma once

// trussc::EasyCam - oF-compatible 3D camera
// Interactive camera with mouse-controlled rotation, zoom, and pan
// Supports configurable up axis (Y-up default, Z-up for scientific/VQF coords)

#include <cmath>
#include "internal/tcOrbitState.h"
#include "tc/events/tcCoreEvents.h"

namespace trussc {

class EasyCam {
public:
    // Modifier key that must be held for camera mouse input (orbit / pan /
    // zoom). Lets the camera share the mouse with scene interaction — e.g.
    // require Shift for the camera so plain drags go to gizmos / nodes.
    enum class Modifier { None, Shift, Ctrl, Alt, Super };

    EasyCam()
        : fov_(0.785398f)  // 45 degrees (radians)
        , nearClip_(0.1f)
        , farClip_(10000.0f)
        , mouseInputEnabled_(false)  // Call enableMouseInput() to enable
        , isDragging_(false)
        , isPanning_(false)
        , lastMouseX_(0.0f)
        , lastMouseY_(0.0f)
    {}

    // ---------------------------------------------------------------------------
    // Camera control
    // ---------------------------------------------------------------------------

    // Start camera mode (set 3D perspective + view matrix)
    void begin() {
        auto& target = internal::currentTarget();
        target.cameraStack.push_back({target.camera, target.selectedPipeline, this,
                                      target.automaticScreenProjection, target.depthTestEnabled});
        // Use the target's current blend mode, with depth preserved by style resets.
        enableDepthTest();

        const auto size = internal::targetLogicalSize();
        float w = size.x;
        float h = size.y;
        float aspect = w / h;

        // Camera basis from orientation quaternion (no gimbal lock / no pole
        // singularity, so straight-down top-down views are valid).
        Vec3 eye   = orbit_.eyePosition();
        Vec3 camUp = orbit_.orientation_.rotate(Vec3(0.0f, 1.0f, 0.0f));

        // Create matrices using Mat4 (row-major)
        Mat4 projection;
        if (orthoEnabled_) {
            // Zoom is driven by distance_ in both modes, so toggling ortho /
            // perspective keeps the same apparent size at the target plane.
            // Perspective shows a world height of 2*distance*tan(fov/2) there;
            // ortho uses the same extent (no orthoZoom_ — distance_ is the one
            // source of zoom).
            float halfH = orbit_.distance_ * std::tan(fov_ * 0.5f);
            float halfW = halfH * aspect;
            projection = Mat4::ortho(-halfW, halfW, -halfH, halfH, nearClip_, farClip_);
        } else {
            projection = Mat4::perspective(fov_, aspect, nearClip_, farClip_);
        }

        // Mat4::ortho/perspective emit the GL clip-z convention (NDC z in
        // [-1, 1]); D3D11/Metal/WebGPU expect [0, 1]. Without remapping,
        // ortho geometry near the target plane lands in the clipped near
        // half and disappears (perspective only survives because its
        // non-linear depth keeps far geometry inside [0,1]). All projection
        // matrices are stored and uploaded backend-native — see
        // tc/graphics/tcClipSpace.h (#134).
        projection = internal::toBackendClip(projection);

        // camUp is orthogonal to the view direction by construction, so lookAt
        // never degenerates (even looking straight down the world up axis).
        Mat4 view = Mat4::lookAt(eye, orbit_.target_, camUp);

        // Save for worldToScreen/screenToWorld
        internal::currentWindowContext().currentTarget->camera.currentProjectionMatrix = projection;
        internal::currentWindowContext().currentTarget->camera.currentViewMatrix = view;
        internal::currentWindowContext().currentTarget->camera.currentViewW = w;
        internal::currentWindowContext().currentTarget->camera.currentViewH = h;

        // Register this camera scope: nodes drawn between begin()/end() stamp
        // it, so mouse picking unprojects through THIS camera for them.
        internal::registerCameraContext(view, projection, w, h, true);
        inputCamera_ = target.camera.currentCameraContext;

        internal::applyTargetDrawingState();
    }

    // Camera scopes must be balanced on the target where they began.
    void end() {
        auto& target = internal::currentTarget();
        if (target.cameraStack.empty() || target.cameraStack.back().owner != this) {
            static OnceGate warned;
            if (warned.isFirstTime()) logWarning("EasyCam") << "end() has no matching begin() on this target";
            return;
        }
        target.camera = target.cameraStack.back().camera;
        target.selectedPipeline = target.cameraStack.back().selectedPipeline;
        target.automaticScreenProjection = target.cameraStack.back().automaticScreenProjection;
        target.depthTestEnabled = target.cameraStack.back().depthTestEnabled;
        target.cameraStack.pop_back();
        // A resize may have been reconciled while this explicit camera was
        // active. Repair the saved automatic screen camera before recording.
        if (target.automaticScreenProjection &&
            &target == &internal::currentWindowContext().swapchainTarget)
            internal::refreshWindowDrawingSize();
        internal::applyTargetDrawingState();
    }

    // Reset camera
    void reset() {
        orbit_.target_ = {0.0f, 0.0f, 0.0f};
        orbit_.distance_ = 400.0f;
        orbit_.orientation_ = orbit_.baseOrientation();   // azimuth 0, elevation 0
    }

    // ---------------------------------------------------------------------------
    // Parameter settings
    // ---------------------------------------------------------------------------

    // Set target position
    void setTarget(float x, float y, float z) {
        orbit_.target_ = {x, y, z};
    }

    void setTarget(const Vec3& t) {
        orbit_.target_ = t;
    }

    Vec3 getTarget() const {
        return orbit_.target_;
    }

    // Set up axis for the camera coordinate system.
    // Default is Y-up (0,1,0). Use (0,0,1) for Z-up (scientific/VQF convention).
    // Rebuilds orientation to the azimuth-0 / elevation-0 pose for the new up
    // axis. Call this at setup time, before any setAzimuth/setElevation.
    void setUpAxis(const Vec3& up) {
        orbit_.upAxis_ = up;
        orbit_.orientation_ = orbit_.baseOrientation();
    }

    void setUpAxis(float x, float y, float z) {
        setUpAxis(Vec3{x, y, z});
    }

    Vec3 getUpAxis() const {
        return orbit_.upAxis_;
    }

    // Set distance between camera and target
    void setDistance(float d) {
        orbit_.distance_ = d;
        // Bound (camera separation): keep the eye distinct from the orbit target.
        if (orbit_.distance_ < 0.1f) orbit_.distance_ = 0.1f;
    }

    float getDistance() const {
        return orbit_.distance_;
    }

    // ---------------------------------------------------------------------------
    // Orbit angles
    // ---------------------------------------------------------------------------
    // The camera orbits the target on a sphere, placed by two angles:
    //   azimuth   - horizontal angle (yaw): which side you view from, spinning
    //               around the up axis. 0 looks along the forward axis.
    //   elevation - vertical angle (pitch): how high above the target you look
    //               down from. 0 = level (side-on); positive looks downward.
    // Both in radians. Set them to frame an oblique 3/4 view at startup instead
    // of the default head-on side view. With the quaternion orientation there is
    // no pole singularity, so elevation is NOT clamped: deg2rad(90) gives a true
    // straight-down top-down view.
    void setAzimuth(float radians) {
        orbit_.setOrbit(radians, getElevation());
    }

    void setElevation(float radians) {
        orbit_.setOrbit(getAzimuth(), radians);
    }

    // Derived live from the orientation (consistent with mouse-drag too).
    float getElevation() const { return orbit_.getElevation(); }
    float getAzimuth() const { return orbit_.getAzimuth(); }

    // ---------------------------------------------------------------------------
    // Orthographic projection (oF-compatible: ofCamera::enableOrtho)
    // ---------------------------------------------------------------------------
    // When enabled, begin() uses an orthographic projection instead of
    // perspective. distance_ (mouse wheel / setDistance) still acts as zoom.
    void enableOrtho()  { orthoEnabled_ = true; }
    void disableOrtho() { orthoEnabled_ = false; }
    void setOrtho(bool ortho) { orthoEnabled_ = ortho; }
    bool getOrtho() const { return orthoEnabled_; }

    // Set field of view (FOV) in radians
    void setFov(float fov) {
        fov_ = fov;
    }

    float getFov() const {
        return fov_;
    }

    // Set field of view (FOV) in degrees
    void setFovDeg(float degrees) {
        fov_ = deg2rad(degrees);
    }

    // Set clipping planes
    void setNearClip(float nearClip) {
        nearClip_ = nearClip;
    }

    void setFarClip(float farClip) {
        farClip_ = farClip;
    }

    // Sensitivity settings
    void setSensitivity(float s) {
        orbit_.sensitivity_ = s;
    }

    void setZoomSensitivity(float s) {
        orbit_.zoomSensitivity_ = s;
    }

    void setPanSensitivity(float s) {
        orbit_.panSensitivity_ = s;
    }

    // ---------------------------------------------------------------------------
    // Mouse bindings — which inputs drive the camera
    // ---------------------------------------------------------------------------

    // Mouse button that orbits (default: left)
    EasyCam& setOrbitMouseButton(MouseButton button) { orbitButton_ = static_cast<int>(button); return *this; }
    MouseButton getOrbitMouseButton() const { return static_cast<MouseButton>(orbitButton_); }
    [[deprecated("Use setOrbitMouseButton(MouseButton). Will be removed in v1.0.")]]
    EasyCam& setOrbitButton(int button) { orbitButton_ = button; return *this; }
    [[deprecated("Use getOrbitMouseButton(). Will be removed in v1.0.")]]
    int getOrbitButton() const { return orbitButton_; }

    // Mouse button that pans (default: middle)
    EasyCam& setPanMouseButton(MouseButton button) { panButton_ = static_cast<int>(button); return *this; }
    MouseButton getPanMouseButton() const { return static_cast<MouseButton>(panButton_); }
    [[deprecated("Use setPanMouseButton(MouseButton). Will be removed in v1.0.")]]
    EasyCam& setPanButton(int button) { panButton_ = button; return *this; }
    [[deprecated("Use getPanMouseButton(). Will be removed in v1.0.")]]
    int getPanButton() const { return panButton_; }

    // Modifier key required for camera input (orbit / pan / zoom). Checked at
    // press / scroll time; a drag that started with the modifier held keeps
    // the camera until release even if the modifier is let go mid-gesture.
    // Default: Modifier::None (no modifier needed).
    EasyCam& setDragModifier(Modifier m) { dragModifier_ = m; return *this; }
    Modifier getDragModifier() const { return dragModifier_; }

    // Constrain mouse input to a specific screen area.
    // Only mouse events inside this rect will be processed.
    // Pass an empty rect (width or height <= 0) to clear the constraint.
    void setControlArea(const Rect& area) {
        controlArea_ = area;
        hasControlArea_ = (area.width > 0 && area.height > 0);
    }

    void clearControlArea() {
        hasControlArea_ = false;
    }

    // ---------------------------------------------------------------------------
    // Mouse input (auto-subscribe to events)
    //
    // Multi-window contract: the listeners bind to the CURRENT window's event
    // streams at the moment enableMouseInput() is called (events() resolves
    // per window). Call it from within the lifecycle of the App that drives
    // the camera's window -- setup()/update()/draw() of a secondary window's
    // App binds to THAT window; calling it from the main App and then using
    // the camera in a secondary window would listen to the wrong stream.
    // ---------------------------------------------------------------------------

    void enableMouseInput() {
        if (mouseInputEnabled_) return;
        mouseInputEnabled_ = true;

        // Subscribe to mouse events
        listenerMoved_ = events().mouseMoved.listen([this](MouseMoveEventArgs& e) {
            lastMouseX_ = e.pos.x - inputOriginX();
            lastMouseY_ = e.pos.y - inputOriginY();
        }, EventPriority::BeforeApp);
        // Start gestures only after the App/tree had a chance to consume.
        // Track moves and end owned gestures before the tree, so a release
        // over a UI node cannot leave an orbit/pan active.
        listenerPressed_ = events().mousePressed.listen([this](MouseEventArgs& e) {
            // Gestures are claimed at press time: no modifier, no camera.
            if (!modifierHeld(e.shift, e.ctrl, e.alt, e.super)) return;
            if (onMousePressed(e.pos.x, e.pos.y, static_cast<int>(e.button))) e.consumed = true;
        }, EventPriority::AfterApp);
        listenerReleased_ = events().mouseReleased.listen([this](MouseEventArgs& e) {
            // Never gated on the modifier — a release must always be able to
            // end an in-flight gesture (even if the modifier was let go).
            if (onMouseReleased(e.pos.x, e.pos.y, static_cast<int>(e.button))) e.consumed = true;
        }, EventPriority::BeforeApp);
        listenerDragged_ = events().mouseDragged.listen([this](MouseDragEventArgs& e) {
            if (onMouseDragged(e.pos.x, e.pos.y, static_cast<int>(e.button))) e.consumed = true;
        }, EventPriority::AfterApp);
        listenerScrolled_ = events().mouseScrolled.listen([this](ScrollEventArgs& e) {
            if (!modifierHeld(e.shift, e.ctrl, e.alt, e.super)) return;
            if (isInsideControlArea(e.pos.x, e.pos.y) && applyScroll(e.scroll.y)) e.consumed = true;
        }, EventPriority::AfterApp);
    }

    void disableMouseInput() {
        if (!mouseInputEnabled_) return;
        mouseInputEnabled_ = false;

        // Disconnect listeners
        listenerMoved_.disconnect();
        listenerPressed_.disconnect();
        listenerReleased_.disconnect();
        listenerDragged_.disconnect();
        listenerScrolled_.disconnect();

        isDragging_ = false;
        isPanning_ = false;
    }

    bool isMouseInputEnabled() const {
        return mouseInputEnabled_;
    }

    // Manual mouse handlers (for custom routing or override scenarios)
    void mousePressed(int x, int y, int button) { onMousePressed((float)x, (float)y, button); }
    void mouseReleased(int x, int y, int button) { onMouseReleased((float)x, (float)y, button); }
    void mouseDragged(int x, int y, int button) { onMouseDragged((float)x, (float)y, button); }
    void mouseScrolled(float dx, float dy) { onMouseScrolled(dx, dy); }

private:
    float inputOriginX() const { return inputCamera_ ? inputCamera_->viewX : 0; }
    float inputOriginY() const { return inputCamera_ ? inputCamera_->viewY : 0; }
    bool isInsideControlArea(float x, float y) const {
        if (inputCamera_ && (!inputCamera_->pickable || !inputCamera_->containsScreenPoint(x, y))) return false;
        x -= inputOriginX();
        y -= inputOriginY();
        if (!hasControlArea_) return true;
        return x >= controlArea_.x && x <= controlArea_.x + controlArea_.width
            && y >= controlArea_.y && y <= controlArea_.y + controlArea_.height;
    }

    // Required drag modifier held? (None -> always true)
    bool modifierHeld(bool shift, bool ctrl, bool alt, bool super) const {
        switch (dragModifier_) {
            case Modifier::Shift: return shift;
            case Modifier::Ctrl:  return ctrl;
            case Modifier::Alt:   return alt;
            case Modifier::Super: return super;
            case Modifier::None:  return true;
        }
        return true;
    }

    // Internal mouse handlers. Each returns true when the camera claimed the
    // input (drives event consumption in the listeners above).
    bool onMousePressed(float x, float y, int button) {
        if (!isInsideControlArea(x, y)) return false;

        lastMouseX_ = x - inputOriginX();
        lastMouseY_ = y - inputOriginY();

        if (button == orbitButton_) {
            isDragging_ = true;
            return true;
        } else if (button == panButton_) {
            isPanning_ = true;
            return true;
        }
        return false;
    }

    bool onMouseReleased(float x, float y, int button) {
        (void)x; (void)y;
        if (button == orbitButton_ && isDragging_) {
            isDragging_ = false;
            return true;
        } else if (button == panButton_ && isPanning_) {
            isPanning_ = false;
            return true;
        }
        return false;
    }

    bool onMouseDragged(float x, float y, int button) {
        x -= inputOriginX();
        y -= inputOriginY();
        float dx = x - lastMouseX_;
        float dy = y - lastMouseY_;
        bool claimed = false;

        if (isDragging_ && button == orbitButton_) {
            claimed = true;
            // Yaw about the world up axis, pitch about the camera's right axis.
            // Accumulated on the quaternion, so it can orbit fully overhead with
            // no gimbal lock and no elevation clamp.
            orbit_.rotate(dx, dy);
        } else if (isPanning_ && button == panButton_) {
            claimed = true;
            // Pan in the camera's own right/up plane.
            orbit_.pan(dx, dy);
        }

        lastMouseX_ = x;
        lastMouseY_ = y;
        return claimed;
    }

    bool onMouseScrolled(float dx, float dy) {
        (void)dx;
        // Check control area using current mouse position
        float mx = lastMouseX_;
        float my = lastMouseY_;
        if (!isInsideControlArea(mx + inputOriginX(), my + inputOriginY())) return false;

        return applyScroll(dy);
    }

    bool applyScroll(float dy) {
        if (dy == 0.0f) return false;
        // Wheel changes distance to the target in both modes; ortho derives its
        // extent from distance_, so the zoom feel stays consistent across toggle.
        orbit_.zoom(dy);
        return true;
    }

public:

    // ---------------------------------------------------------------------------
    // Camera info
    // ---------------------------------------------------------------------------

    // Get camera position
    Vec3 getPos() const {
        return orbit_.eyePosition();
    }

    [[deprecated("Use getPos() instead. Will be removed in v1.0.0")]] Vec3 getPosition() const { return getPos(); }

    // Direct access to the camera orientation quaternion.
    Quaternion getOrientation() const { return orbit_.orientation_; }
    void setOrientation(const Quaternion& q) { orbit_.orientation_ = q.normalized(); }

private:
    internal::OrbitState orbit_;

    float fov_;           // Field of view (radians)
    float nearClip_;      // Near clipping plane
    float farClip_;       // Far clipping plane

    bool orthoEnabled_ = false;  // Orthographic projection (vs perspective)
    bool mouseInputEnabled_;
    bool isDragging_;     // Orbit-button dragging
    bool isPanning_;      // Pan-button dragging
    float lastMouseX_;
    float lastMouseY_;

    // Mouse bindings (see setOrbitMouseButton / setPanMouseButton / setDragModifier)
    int orbitButton_ = static_cast<int>(MouseButton::Left);
    int panButton_ = static_cast<int>(MouseButton::Middle);
    Modifier dragModifier_ = Modifier::None;

    std::shared_ptr<const CameraContext> inputCamera_;
    Rect controlArea_;        // Constraint area for mouse input
    bool hasControlArea_ = false;

    // Event listeners (RAII - auto disconnect on destruction)
    EventListener listenerMoved_;
    EventListener listenerPressed_;
    EventListener listenerReleased_;
    EventListener listenerDragged_;
    EventListener listenerScrolled_;
};

} // namespace trussc
