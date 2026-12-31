#pragma once

#include "tc/types/tcCameraNode.h"
#include "tc/3d/internal/tcOrbitState.h"
#include "tc/3d/tcEasyCam.h"
#include <limits>

namespace trussc {

// Screen viewport controls with EasyCam's orbit, pan and wheel gestures.
// OrbitMod owns the camera's local position and orientation in parent coordinates:
// each pose application overwrites setPos()/setQuaternion() and cancels setMatrices().
// Mouse input needs a camera that draws to the window in this version.
class OrbitMod : public Mod {
public:
    using Modifier = EasyCam::Modifier;
    ~OrbitMod() override { disableMouseInput(); }

    void reset() {
        orbit_.target_ = {0, 0, 0};
        updateDistance(400);
        orbit_.orientation_ = orbit_.baseOrientation();
        applyPose();
    }

    // Set target position
    void setTarget(float x, float y, float z) {
        orbit_.target_ = {x, y, z};
        applyPose();
    }

    void setTarget(const Vec3& t) {
        orbit_.target_ = t;
        applyPose();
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
        applyPose();
    }

    void setUpAxis(float x, float y, float z) {
        setUpAxis(Vec3{x, y, z});
    }

    Vec3 getUpAxis() const {
        return orbit_.upAxis_;
    }

    // Set distance between camera and target
    void setDistance(float d) {
        if (!std::isfinite(d)) return;
        // Bound (camera separation): keep the eye distinct from the orbit target.
        if (!updateDistance(std::max(0.1f, d))) return;
        applyPose();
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
        applyPose();
    }

    void setElevation(float radians) {
        orbit_.setOrbit(getAzimuth(), radians);
        applyPose();
    }

    // Derived live from the orientation (consistent with mouse-drag too).
    float getElevation() const { return orbit_.getElevation(); }
    float getAzimuth() const { return orbit_.getAzimuth(); }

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

    // Mouse button that orbits (default: left)
    OrbitMod& setOrbitMouseButton(MouseButton button) { orbitButton_ = button; return *this; }
    MouseButton getOrbitMouseButton() const { return static_cast<MouseButton>(orbitButton_); }

    // Mouse button that pans (default: middle)
    OrbitMod& setPanMouseButton(MouseButton button) { panButton_ = button; return *this; }
    MouseButton getPanMouseButton() const { return static_cast<MouseButton>(panButton_); }

    // Modifier key required for camera input (orbit / pan / zoom). Checked at
    // press / scroll time; a drag that started with the modifier held keeps
    // the camera until release even if the modifier is let go mid-gesture.
    // Default: Modifier::None (no modifier needed).
    OrbitMod& setDragModifier(Modifier m) { dragModifier_ = m; return *this; }
    Modifier getDragModifier() const { return dragModifier_; }


    void enableMouseInput() {
        if (auto* cam = camera(); cam && cam->fbo_)
            logWarning("OrbitMod") << "mouse input needs a camera that draws to the window in this version";
        if (mouseInputEnabled_) return;
        if (!camera()) {
            logWarning("OrbitMod") << "mouse input requires a CameraNode owner";
            return;
        }
        window_ = &internal::currentWindowContext();
        mouseInputEnabled_ = true;
        const std::weak_ptr<int> alive = lifetime_;
        applyPose();
        if (alive.expired() || !mouseInputEnabled_) return;
        listenerPressed_ = events().mousePressed.listen([this](MouseEventArgs& e) {
            if (e.consumed || !modifierHeld(e.shift, e.ctrl, e.alt, e.super)) return;
            Rect area;
            if (!inputArea(area, true) || !contains(area, e.pos)) return;
            if (e.button == orbitButton_) {
                dragging_ = true;
            } else if (e.button == panButton_) {
                panning_ = true;
            } else return;
            lastMouse_ = e.pos;
            e.consumed = true;
        }, EventPriority::AfterApp);
        listenerReleased_ = events().mouseReleased.listen([this](MouseEventArgs& e) {
            if (e.button == orbitButton_ && dragging_) {
                dragging_ = false;
                e.consumed = true;
            } else if (e.button == panButton_ && panning_) {
                panning_ = false;
                e.consumed = true;
            }
        }, EventPriority::BeforeApp);
        listenerMoved_ = events().mouseMoved.listen([this](MouseMoveEventArgs& e) {
            lastMouse_ = e.pos;
        }, EventPriority::BeforeApp);
        listenerDragged_ = events().mouseDragged.listen([this](MouseDragEventArgs& e) {
            const Vec2 delta = e.pos - lastMouse_;
            bool claimed = false;
            if (dragging_ && e.button == orbitButton_) {
                orbit_.rotate(delta.x, delta.y);
                claimed = true;
            } else if (panning_ && e.button == panButton_) {
                orbit_.pan(delta.x, delta.y);
                claimed = true;
            }
            lastMouse_ = e.pos;
            if (claimed) { applyPose(); e.consumed = true; }
        }, EventPriority::BeforeApp);
        listenerScrolled_ = events().mouseScrolled.listen([this](ScrollEventArgs& e) {
            if (e.consumed || !std::isfinite(e.scroll.x) ||
                !modifierHeld(e.shift, e.ctrl, e.alt, e.super) || e.scroll.y == 0) return;
            Rect area;
            if (!inputArea(area) || !contains(area, e.pos)) return;
            if (!zoom(e.scroll.y)) return;
            e.consumed = true;
            applyPose();
        }, EventPriority::AfterApp);
    }

    void disableMouseInput() {
        listenerMoved_.disconnect();
        listenerPressed_.disconnect();
        listenerReleased_.disconnect();
        listenerDragged_.disconnect();
        listenerScrolled_.disconnect();
        mouseInputEnabled_ = dragging_ = panning_ = false;
        window_ = nullptr;
    }
    bool isMouseInputEnabled() const { return mouseInputEnabled_; }

protected:
    bool isExclusive() const override { return true; }
    bool canAttachTo(Node* node) override {
        if (dynamic_cast<CameraNode*>(node)) return true;
        logWarning("OrbitMod") << "can only attach to CameraNode";
        return false;
    }
    void setup() override { applyPose(); }
    void earlyUpdate() override { applyPose(); }
    void onDestroy() override { disableMouseInput(); }

private:
    CameraNode* camera() { return dynamic_cast<CameraNode*>(getOwner()); }
    void applyPose() {
        if (auto* cam = camera()) {
            // Keep shared owners alive through synchronous transform notifications.
            // Unmanaged owners and removal are covered by the controller lifetime token.
            const auto owner = cam->weak_from_this().lock();
            const std::weak_ptr<int> alive = lifetime_;
            const Vec3 eye = orbit_.eyePosition();
            const Quaternion orientation = orbit_.orientation_;
            if (cam->direct_)
                logWarning("OrbitMod") << "owns camera local position and orientation; overwrites setPos/setQuaternion and cancels setMatrices";
            cam->useNodePose();
            cam->setPos(eye);
            if (alive.expired()) return;
            const auto attached = cam->getMods();
            if (std::find(attached.begin(), attached.end(), this) == attached.end()) return;
            cam->setQuaternion(orientation);
        }
    }
    bool inputArea(Rect& area, bool warnFbo = false) {
        auto* cam = camera();
        if (!cam || !window_) return false;
        if (cam->fbo_) {
            if (warnFbo)
                logWarning("OrbitMod") << "mouse input needs a camera that draws to the window in this version";
            return false;
        }
        const float scale = internal::pixelPerfectMode() ? 1.0f : window_->dpiScale;
        if (!(scale > 0)) return false;
        area = cam->pixelViewport(float(window_->fbWidth), float(window_->fbHeight));
        area.x /= scale; area.y /= scale; area.width /= scale; area.height /= scale;
        return area.width > 0 && area.height > 0;
    }
    static bool contains(const Rect& area, const Vec2& pos) {
        // Half-open edges make adjacent viewports own their shared boundary once.
        return pos.x >= area.x && pos.x < area.x + area.width &&
               pos.y >= area.y && pos.y < area.y + area.height;
    }
    bool modifierHeld(bool shift, bool ctrl, bool alt, bool super) const {
        switch (dragModifier_) {
            case Modifier::Shift: return shift;
            case Modifier::Ctrl: return ctrl;
            case Modifier::Alt: return alt;
            case Modifier::Super: return super;
            case Modifier::None: return true;
        }
        return true;
    }
    bool updateDistance(float distance) {
        auto* cam = camera();
        if (cam && cam->ortho_ && !cam->suppliedProjection_) {
            // Preserve configured framing; EasyCam likewise scales ortho height with distance.
            const double height = double(cam->orthoHeight_) * distance / orbit_.distance_;
            if (!std::isfinite(height) || height > std::numeric_limits<float>::max() ||
                !cam->validLens(true, cam->fov_, float(height), cam->nearClip_, cam->farClip_)) return false;
            cam->setOrtho(float(height), cam->nearClip_, cam->farClip_);
        }
        orbit_.distance_ = distance;
        return true;
    }
    bool zoom(float delta) {
        if (!std::isfinite(delta) || !std::isfinite(orbit_.zoomSensitivity_)) return false;
        const double next = double(orbit_.distance_) - double(delta) * orbit_.zoomSensitivity_;
        // Bound (finite camera geometry): leave headroom for squared vector lengths.
        const double limit = std::sqrt(double(std::numeric_limits<float>::max())) / 4;
        if (!std::isfinite(next) || std::abs(next) > limit) return false;
        // Bound (camera separation): retain EasyCam's minimum distance.
        return updateDistance(float(std::max(0.1, next)));
    }
    std::shared_ptr<int> lifetime_ = std::make_shared<int>(0);
    internal::OrbitState orbit_;
    internal::WindowContext* window_ = nullptr;
    bool mouseInputEnabled_ = false, dragging_ = false, panning_ = false;
    Vec2 lastMouse_;
    MouseButton orbitButton_ = MouseButton::Left, panButton_ = MouseButton::Middle;
    Modifier dragModifier_ = Modifier::None;
    EventListener listenerMoved_, listenerPressed_, listenerReleased_, listenerDragged_, listenerScrolled_;
};

} // namespace trussc
