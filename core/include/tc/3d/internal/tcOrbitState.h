#pragma once

#include <cmath>

namespace trussc::internal {

// Shared orbit calculations. Keep operation order identical to EasyCam.
struct OrbitState {
    Vec3 target_{0, 0, 0};
    Vec3 upAxis_{0, 1, 0};
    float distance_ = 400;
    Quaternion orientation_;
    float sensitivity_ = 1;
    float zoomSensitivity_ = 10;
    float panSensitivity_ = 1;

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

    void rotate(float dx, float dy) {
        Quaternion qYaw   = Quaternion::fromAxisAngle(upAxis_, -dx * 0.01f * sensitivity_);
        Vec3 camRight     = orientation_.rotate(Vec3(1.0f, 0.0f, 0.0f));
        Quaternion qPitch = Quaternion::fromAxisAngle(camRight, -dy * 0.01f * sensitivity_);
        orientation_ = (qYaw * qPitch * orientation_).normalized();
    }

    void pan(float dx, float dy) {
        Vec3 camRight = orientation_.rotate(Vec3(1.0f, 0.0f, 0.0f));
        Vec3 camUp    = orientation_.rotate(Vec3(0.0f, 1.0f, 0.0f));

        float panX = dx * 0.5f * panSensitivity_;
        float panY = dy * 0.5f * panSensitivity_;

        target_ = target_ - camRight * panX + camUp * panY;
    }

    void zoom(float dy) {
        distance_ -= dy * zoomSensitivity_;
        // Bound (camera separation): keep the eye distinct from the orbit target.
        if (distance_ < 0.1f) distance_ = 0.1f;
    }
};

} // namespace trussc::internal
