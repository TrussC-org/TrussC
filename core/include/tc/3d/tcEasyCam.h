#pragma once

// trussc::EasyCam - oF-compatible 3D camera
// Interactive camera with mouse-controlled rotation, zoom, and pan
// Supports configurable up axis (Y-up default, Z-up for scientific/VQF coords)

#include <cmath>
#include "tc/events/tcCoreEvents.h"

namespace trussc {

class EasyCam {
public:
    // Modifier key that must be held for camera mouse input (orbit / pan /
    // zoom). Lets the camera share the mouse with scene interaction — e.g.
    // require Shift for the camera so plain drags go to gizmos / nodes.
    enum class Modifier { None, Shift, Ctrl, Alt, Super };

    EasyCam()
        : target_{0.0f, 0.0f, 0.0f}
        , upAxis_{0.0f, 1.0f, 0.0f}
        , distance_(400.0f)
        , fov_(0.785398f)  // 45 degrees (radians)
        , nearClip_(0.1f)
        , farClip_(10000.0f)
        , mouseInputEnabled_(false)  // Call enableMouseInput() to enable
        , isDragging_(false)
        , isPanning_(false)
        , lastMouseX_(0.0f)
        , lastMouseY_(0.0f)
        , sensitivity_(1.0f)
        , zoomSensitivity_(10.0f)
        , panSensitivity_(1.0f)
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
        Vec3 eye   = eyePosition();
        Vec3 camUp = orientation_.rotate(Vec3(0.0f, 1.0f, 0.0f));

        // Create matrices using Mat4 (row-major)
        Mat4 projection;
        if (orthoEnabled_) {
            // Zoom is driven by distance_ in both modes, so toggling ortho /
            // perspective keeps the same apparent size at the target plane.
            // Perspective shows a world height of 2*distance*tan(fov/2) there;
            // ortho uses the same extent (no orthoZoom_ — distance_ is the one
            // source of zoom).
            float halfH = distance_ * std::tan(fov_ * 0.5f);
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
        Mat4 view = Mat4::lookAt(eye, target_, camUp);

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
        target_ = {0.0f, 0.0f, 0.0f};
        distance_ = 400.0f;
        orientation_ = baseOrientation();   // azimuth 0, elevation 0
    }

    // ---------------------------------------------------------------------------
    // Parameter settings
    // ---------------------------------------------------------------------------

    // Set target position
    void setTarget(float x, float y, float z) {
        target_ = {x, y, z};
    }

    void setTarget(const Vec3& t) {
        target_ = t;
    }

    Vec3 getTarget() const {
        return target_;
    }

    // Set up axis for the camera coordinate system.
    // Default is Y-up (0,1,0). Use (0,0,1) for Z-up (scientific/VQF convention).
    // Rebuilds orientation to the azimuth-0 / elevation-0 pose for the new up
    // axis. Call this at setup time, before any setAzimuth/setElevation.
    void setUpAxis(const Vec3& up) {
        upAxis_ = up;
        orientation_ = baseOrientation();
    }

    void setUpAxis(float x, float y, float z) {
        setUpAxis(Vec3{x, y, z});
    }

    Vec3 getUpAxis() const {
        return upAxis_;
    }

    // Set distance between camera and target
    void setDistance(float d) {
        distance_ = d;
        if (distance_ < 0.1f) distance_ = 0.1f;
    }

    float getDistance() const {
        return distance_;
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
        setOrbit(radians, getElevation());
    }

    void setElevation(float radians) {
        setOrbit(getAzimuth(), radians);
    }

    // Derived live from the orientation (consistent with mouse-drag too).
    float getElevation() const {
        Vec3 back = orientation_.rotate(Vec3(0.0f, 0.0f, 1.0f));
        float d = back.dot(upAxis_);
        if (d >  1.0f) d =  1.0f;
        if (d < -1.0f) d = -1.0f;
        return std::asin(d);
    }

    float getAzimuth() const {
        Vec3 right, forward;
        getOrbitAxes(right, forward);
        Vec3 back = orientation_.rotate(Vec3(0.0f, 0.0f, 1.0f));
        return std::atan2(back.dot(right), back.dot(forward));
    }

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
        sensitivity_ = s;
    }

    void setZoomSensitivity(float s) {
        zoomSensitivity_ = s;
    }

    void setPanSensitivity(float s) {
        panSensitivity_ = s;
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
    // Compute right and forward axes from upAxis
    void getOrbitAxes(Vec3& right, Vec3& forward) const {
        // Choose a reference axis that isn't parallel to upAxis
        if (std::fabs(upAxis_.z) > 0.9f) {
            // Z-up: right=X, forward=-Y
            right   = {1.0f, 0.0f, 0.0f};
            forward = {0.0f, -1.0f, 0.0f};
        } else {
            // Y-up (default): right=X, forward=Z
            right   = {1.0f, 0.0f, 0.0f};
            forward = {0.0f, 0.0f, 1.0f};
        }
    }

    // Shortest-arc rotation that takes unit vector a onto unit vector b.
    static Quaternion rotationFromTo(Vec3 a, Vec3 b) {
        a = a.normalized();
        b = b.normalized();
        float d = a.dot(b);
        if (d >  0.999999f) return Quaternion();                 // already aligned
        if (d < -0.999999f) {                                    // opposite: 180°
            Vec3 axis = Vec3(1.0f, 0.0f, 0.0f).cross(a);
            if (axis.dot(axis) < 1e-6f) axis = Vec3(0.0f, 0.0f, 1.0f).cross(a);
            return Quaternion::fromAxisAngle(axis.normalized(), HALF_TAU);
        }
        Vec3 axis = a.cross(b).normalized();
        return Quaternion::fromAxisAngle(axis, std::acos(d));
    }

    // Orientation for azimuth 0 / elevation 0 with the current up axis.
    // Maps local +Y -> upAxis (and consistently +Z -> forward, +X -> right).
    Quaternion baseOrientation() const {
        return rotationFromTo(Vec3(0.0f, 1.0f, 0.0f), upAxis_);
    }

    // Build orientation_ from spherical orbit angles via composed axis-angle
    // rotations (valid at every angle, including the poles).
    void setOrbit(float azimuth, float elevation) {
        Quaternion base    = baseOrientation();
        Quaternion qAz     = Quaternion::fromAxisAngle(upAxis_, azimuth);
        Quaternion afterAz = (qAz * base);
        Vec3 right         = afterAz.rotate(Vec3(1.0f, 0.0f, 0.0f));
        Quaternion qEl     = Quaternion::fromAxisAngle(right, -elevation);
        orientation_       = (qEl * afterAz).normalized();
    }

    // Eye position: target plus the camera's "back" direction times distance.
    Vec3 eyePosition() const {
        Vec3 back = orientation_.rotate(Vec3(0.0f, 0.0f, 1.0f));
        return target_ + back * distance_;
    }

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
            Quaternion qYaw   = Quaternion::fromAxisAngle(upAxis_, -dx * 0.01f * sensitivity_);
            Vec3 camRight     = orientation_.rotate(Vec3(1.0f, 0.0f, 0.0f));
            Quaternion qPitch = Quaternion::fromAxisAngle(camRight, -dy * 0.01f * sensitivity_);
            orientation_ = (qYaw * qPitch * orientation_).normalized();
        } else if (isPanning_ && button == panButton_) {
            claimed = true;
            // Pan in the camera's own right/up plane.
            Vec3 camRight = orientation_.rotate(Vec3(1.0f, 0.0f, 0.0f));
            Vec3 camUp    = orientation_.rotate(Vec3(0.0f, 1.0f, 0.0f));

            float panX = dx * 0.5f * panSensitivity_;
            float panY = dy * 0.5f * panSensitivity_;

            target_ = target_ - camRight * panX + camUp * panY;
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
        distance_ -= dy * zoomSensitivity_;
        if (distance_ < 0.1f) distance_ = 0.1f;
        return true;
    }

public:

    // ---------------------------------------------------------------------------
    // Camera info
    // ---------------------------------------------------------------------------

    // Get camera position
    Vec3 getPos() const {
        return eyePosition();
    }

    [[deprecated("Use getPos() instead. Will be removed in v1.0.0")]] Vec3 getPosition() const { return getPos(); }

    // Direct access to the camera orientation quaternion.
    Quaternion getOrientation() const { return orientation_; }
    void setOrientation(const Quaternion& q) { orientation_ = q.normalized(); }

private:
    Vec3 target_;         // Look-at target
    Vec3 upAxis_;         // Up axis (default Y-up, set to Z-up for scientific coords)
    float distance_;      // Distance from target
    Quaternion orientation_;  // Camera orientation (gimbal-lock free)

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

    float sensitivity_;       // Rotation sensitivity
    float zoomSensitivity_;   // Zoom sensitivity
    float panSensitivity_;    // Pan sensitivity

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
