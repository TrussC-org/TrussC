#pragma once

#include "../../tcNode.h"
#include "tc/3d/tcLight.h"

namespace trussc {

// A light descriptor. The nearest Scene3D resolves its Node pose before drawing.
class LightNode : public Node {
public:
    LightNode& setDirectional() { light_.type_ = LightType::Directional; return *this; }
    LightNode& setDirectional(const Vec3& direction) {
        setDirectional();
        orient(direction);
        return *this;
    }
    LightNode& setDirectional(float dx, float dy, float dz) { return setDirectional(Vec3(dx, dy, dz)); }
    LightNode& setPoint() { light_.type_ = LightType::Point; return *this; }
    LightNode& setPoint(const Vec3& position) { setPoint(); setPos(position); return *this; }
    LightNode& setPoint(float x, float y, float z) { return setPoint(Vec3(x, y, z)); }
    LightNode& setSpot(float innerHalfAngle = 0.0f, float outerHalfAngle = 0.7854f) {
        light_.type_ = LightType::Spot;
        light_.spotInnerCos_ = std::cos(innerHalfAngle);
        light_.spotOuterCos_ = std::cos(outerHalfAngle);
        return *this;
    }
    LightNode& setSpot(const Vec3& position, const Vec3& direction,
                       float innerHalfAngle = 0.0f, float outerHalfAngle = 0.7854f) {
        setSpot(innerHalfAngle, outerHalfAngle);
        setPos(position);
        orient(direction);
        return *this;
    }
    LightNode& setSpot(float px, float py, float pz, float dx, float dy, float dz,
                       float innerHalfAngle = 0.0f, float outerHalfAngle = 0.7854f) {
        return setSpot(Vec3(px, py, pz), Vec3(dx, dy, dz), innerHalfAngle, outerHalfAngle);
    }
    LightNode& setAmbient(const Color& color) { light_.setAmbient(color); return *this; }
    LightNode& setAmbient(float r, float g, float b, float a = 1.0f) { light_.setAmbient(r, g, b, a); return *this; }
    LightNode& setDiffuse(const Color& color) { light_.setDiffuse(color); return *this; }
    LightNode& setDiffuse(float r, float g, float b, float a = 1.0f) { light_.setDiffuse(r, g, b, a); return *this; }
    LightNode& setSpecular(const Color& color) { light_.setSpecular(color); return *this; }
    LightNode& setSpecular(float r, float g, float b, float a = 1.0f) { light_.setSpecular(r, g, b, a); return *this; }
    LightNode& setIntensity(float intensity) { light_.setIntensity(intensity); return *this; }
    LightNode& setAttenuation(float constant, float linear, float quadratic) {
        light_.setAttenuation(constant, linear, quadratic);
        return *this;
    }
    LightNode& enable() { light_.enable(); return *this; }
    LightNode& disable() { light_.disable(); return *this; }
    LightNode& setProjectionTexture(const Texture* texture) { light_.setProjectionTexture(texture); return *this; }
    LightNode& setLensShift(float sx, float sy) { light_.setLensShift(sx, sy); return *this; }
    LightNode& setProjectorAspect(float aspect) { light_.setProjectorAspect(aspect); return *this; }
    LightNode& setIesProfile(const IesProfile* profile) { light_.setIesProfile(profile); return *this; }

    LightNode& enableShadow(int resolution = 1024) { light_.enableShadow(resolution); return *this; }
    LightNode& disableShadow() { light_.disableShadow(); return *this; }
    bool isShadowEnabled() const { return light_.isShadowEnabled(); }
    int getShadowResolution() const { return light_.getShadowResolution(); }
    LightNode& setShadowBias(float bias) { light_.setShadowBias(bias); return *this; }
    float getShadowBias() const { return light_.getShadowBias(); }
    LightNode& setShadowArea(const Vec3& center, float radius) { light_.setShadowArea(center, radius); return *this; }
    const Vec3& getShadowAreaCenter() const { return light_.getShadowAreaCenter(); }
    float getShadowAreaRadius() const { return light_.getShadowAreaRadius(); }
    LightNode& setShadowSoftness(float size) { light_.setShadowSoftness(size); return *this; }
    float getShadowSoftness() const { return light_.getShadowSoftness(); }
    LightNode& setShadowSamples(int taps) { light_.setShadowSamples(taps); return *this; }
    int getShadowSamples() const { return light_.getShadowSamples(); }

private:
    SceneKind sceneKind() const override { return SceneKind::Light; }
    static bool normalize(Vec3& value) {
        const double length = std::hypot(double(value.x), double(value.y), double(value.z));
        if (!(length > 0) || !std::isfinite(length)) return false;
        value = Vec3(float(value.x / length), float(value.y / length), float(value.z / length));
        return true;
    }
    void orient(Vec3 direction) {
        if (!normalize(direction)) return;
        // Y-X-Z Euler convention: zero roll keeps +Y up. At a vertical pole,
        // yaw zero selects +Z as the fallback up axis (with the appropriate sign).
        const float horizontal = std::hypot(direction.x, direction.z);
        setEuler(std::atan2(direction.y, horizontal),
                 horizontal > 0 ? std::atan2(-direction.x, -direction.z) : 0.0f, 0);
    }
    bool resolve() {
        const Mat4& world = getGlobalMatrix();
        const Vec3 position = world * Vec3(0, 0, 0);
        Vec3 direction(-world.m[2], -world.m[6], -world.m[10]);
        bool valid = true;
        for (float value : world.m) valid = valid && std::isfinite(value);
        if (!valid || !normalize(direction) || !std::isfinite(position.x) ||
            !std::isfinite(position.y) || !std::isfinite(position.z)) {
            if (!warnedPose_) {
                warnedPose_ = true;
                logWarning("LightNode") << "invalid light pose; light skipped";
            }
            return false;
        }
        resolved_ = light_;
        resolved_.position_ = position;
        resolved_.direction_ = direction;
        Vec3 up(world.m[1], world.m[5], world.m[9]);
        if (normalize(up)) { resolved_.projectorUp_ = up; resolved_.nodeProjectorUp_ = true; }
        return true;
    }
    Light light_, resolved_;
    bool warnedPose_ = false;
    friend class Scene3D;
};

} // namespace trussc
