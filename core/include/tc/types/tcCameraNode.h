#pragma once

#include "../../tcNode.h"
#include "tc/graphics/tcRenderPassScope.h"
#include "tc/utils/tcOnceGate.h"

namespace trussc {

class CameraNode;

// One explicit camera pass. Draw only when active() is true.
class [[nodiscard]] TC_LUA_SKIP CameraViewScope {
public:
    bool active() const { return pass_ && pass_->active(); }
    explicit operator bool() const { return active(); }
    CameraViewScope(const CameraViewScope&) = delete;
    CameraViewScope& operator=(const CameraViewScope&) = delete;
    CameraViewScope(CameraViewScope&&) = delete;
    CameraViewScope& operator=(CameraViewScope&&) = delete;
private:
    explicit CameraViewScope(const CameraNode& camera);
    std::unique_ptr<internal::RenderPassScope> pass_;
    friend class CameraNode;
};

// A camera descriptor; ordinary Node drawing does not activate a view.
class CameraNode : public Node {
public:
    void setFbo(Fbo& fbo) {
        fbo_ = &fbo;
        alive_ = fbo.lifetimeToken();
        warnedExpired_ = false;
    }
    void resetFbo() { fbo_ = nullptr; alive_.reset(); warnedExpired_ = false; }
    void setViewportNormalized(const Rect& viewport) {
        // Bound (destination): normalized edges must stay inside the selected target.
        if (!std::isfinite(viewport.x) || !std::isfinite(viewport.y) ||
            !std::isfinite(viewport.width) || !std::isfinite(viewport.height) ||
            viewport.x < 0 || viewport.y < 0 || viewport.width <= 0 || viewport.height <= 0 ||
            viewport.x + viewport.width > 1 || viewport.y + viewport.height > 1) {
            invalid(); return;
        }
        viewport_ = viewport;
    }
    void setClearColor(const Color& color) { clearColor_ = color; }
    void enableClear() { clearEnabled_ = true; }
    void disableClear() { clearEnabled_ = false; }
    // Last valid lens call selects the computed lens and Node pose; setProjection selects
    // a supplied lens and Node pose; setMatrices overrides both; useNodePose preserves
    // a setProjection lens, but returns from setMatrices to the computed lens.
    void setPerspective(float fovRadians, float nearClip, float farClip) {
        if (!validLens(false, fovRadians, orthoHeight_, nearClip, farClip)) { invalid(); return; }
        fov_ = fovRadians; nearClip_ = nearClip; farClip_ = farClip; ortho_ = false; direct_ = suppliedProjection_ = false;
    }
    void setOrtho(float viewHeight, float nearClip, float farClip) {
        if (!validLens(true, fov_, viewHeight, nearClip, farClip)) {
            invalid(); return;
        }
        orthoHeight_ = viewHeight; nearClip_ = nearClip; farClip_ = farClip; ortho_ = true; direct_ = suppliedProjection_ = false;
    }
    void setFov(float fovRadians) {
        if (!validLens(false, fovRadians, orthoHeight_, nearClip_, farClip_)) { invalid(); return; }
        fov_ = fovRadians; direct_ = suppliedProjection_ = false;
    }
    void setFovDeg(float fovDegrees) { setFov(fovDegrees * (TAU / 360.0f)); }
    void setNearClip(float nearClip) {
        if (!validLens(ortho_, fov_, orthoHeight_, nearClip, farClip_)) { invalid(); return; }
        nearClip_ = nearClip; direct_ = suppliedProjection_ = false;
    }
    void setFarClip(float farClip) {
        if (!validLens(ortho_, fov_, orthoHeight_, nearClip_, farClip)) { invalid(); return; }
        farClip_ = farClip; direct_ = suppliedProjection_ = false;
    }
    float getFov() const { return fov_; }
    float getFovDeg() const { return fov_ * (360.0f / TAU); }
    float getNearClip() const { return nearClip_; }
    float getFarClip() const { return farClip_; }
    bool isOrtho() const { return ortho_; }
    float getOrthoHeight() const { return orthoHeight_; }
    Rect getViewportNormalized() const { return viewport_; }
    Color getClearColor() const { return clearColor_; }
    bool isClearEnabled() const { return clearEnabled_; }
    bool hasFbo() const { return fbo_ != nullptr; }
    // Projection input uses GL clip-Z [-1, 1], on every backend.
    // View and lighting eye follow the Node and its parents. Invalid input retains settings.
    void setProjection(const Mat4& projection) {
        Mat4 inverse;
        if (!finite(projection) || !projection.tryInvert(inverse)) { invalid(); return; }
        directProjection_ = projection; suppliedProjection_ = true; direct_ = false;
    }
    // Both matrices are world-space inputs; the Node pose is ignored.
    void setMatrices(const Mat4& view, const Mat4& projection) {
        Mat4 inverseView, inverseProjection;
        if (!finite(view) || !finite(projection) || !view.tryInvert(inverseView) ||
            !projection.tryInvert(inverseProjection)) { invalid(); return; }
        const Vec4 eye = inverseView * Vec4(0, 0, 0, 1);
        if (!std::isfinite(eye.w) || eye.w == 0) { invalid(); return; }
        const Vec3 position(eye.x / eye.w, eye.y / eye.w, eye.z / eye.w);
        if (!finite(position)) { invalid(); return; }
        directView_ = view; directProjection_ = projection; directEye_ = position; direct_ = true; suppliedProjection_ = false;
    }
    void useNodePose() { direct_ = false; }
    TC_LUA_SKIP [[nodiscard]] CameraViewScope scopedView() const { return CameraViewScope(*this); }

private:
    static bool finite(const Mat4& matrix) {
        for (float value : matrix.m) if (!std::isfinite(value)) return false;
        return true;
    }
    static bool finite(const Vec3& value) {
        return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
    }
    // Bound (perspective): a finite angle strictly between zero and a half turn defines the frustum.
    static bool validFov(float value) { return std::isfinite(value) && value > 0 && value < TAU / 2; }
    // Bound (depth): ordered positive finite clips define a nonempty camera depth interval.
    static bool validClips(float a, float b) { return std::isfinite(a) && std::isfinite(b) && a > 0 && b > a; }
    static Mat4 lensProjection(bool ortho, float fov, float height, float nearClip, float farClip, float aspect) {
        const float halfH = height * 0.5f, halfW = halfH * aspect;
        return internal::toBackendClip(ortho
            ? Mat4::ortho(-halfW, halfW, -halfH, halfH, nearClip, farClip)
            : Mat4::perspective(fov, aspect, nearClip, farClip));
    }
    bool validLens(bool ortho, float fov, float height, float nearClip, float farClip) const {
        if (!validClips(nearClip, farClip) || (ortho
            ? !std::isfinite(height) || height <= 0 : !validFov(fov))) return false;
        // Validate before committing; scalar validity alone does not guarantee a usable matrix.
        auto usable = [&](float aspect) {
            const Mat4 projection = lensProjection(ortho, fov, height, nearClip, farClip, aspect);
            Mat4 inverse;
            return finite(projection) && projection.tryInvert(inverse);
        };
        if (!usable(1)) return false;
        // A selected destination can also make the horizontal extent unusable.
        if (fbo_ && !alive_.expired()) {
            const Rect pixels = pixelViewport(float(fbo_->getWidth()), float(fbo_->getHeight()));
            if (pixels.width > 0 && pixels.height > 0 && !usable(pixels.width / pixels.height)) return false;
        } else if (!fbo_ && internal::currentWindowCtx()) {
            const auto& target = internal::currentTarget();
            const Rect pixels = pixelViewport(float(target.width), float(target.height));
            if (pixels.width > 0 && pixels.height > 0 && !usable(pixels.width / pixels.height)) return false;
        }
        return true;
    }
    Rect pixelViewport(float width, float height) const {
        const float x0 = std::round(viewport_.x * width), x1 = std::round((viewport_.x + viewport_.width) * width);
        const float y0 = std::round(viewport_.y * height), y1 = std::round((viewport_.y + viewport_.height) * height);
        return Rect(x0, y0, x1 - x0, y1 - y0);
    }
    static void invalid() { logWarning("CameraNode") << "invalid camera settings; previous settings retained"; }
    static bool normalize(Vec3& value) {
        const double length = std::hypot(double(value.x), double(value.y), double(value.z));
        if (!(length > 0) || !std::isfinite(length)) return false;
        value = Vec3(float(value.x / length), float(value.y / length), float(value.z / length));
        return true;
    }
    bool matrices(float aspect, Mat4& view, Mat4& projection, Vec3& eye) const {
        if (direct_) {
            view = directView_; projection = internal::toBackendClip(directProjection_); eye = directEye_;
            return finite(projection);
        }
        const Mat4& world = getGlobalMatrix();
        Mat4 inverse;
        if (!finite(world) || !world.tryInvert(inverse)) return false;
        eye = world * Vec3(0, 0, 0);
        Vec3 forward(-world.m[2], -world.m[6], -world.m[10]);
        Vec3 up(world.m[1], world.m[5], world.m[9]);
        if (!finite(eye) || !normalize(forward) || !normalize(up)) return false;
        Vec3 right = forward.cross(up);
        // Bound (basis): reject nearly parallel directions before normalizing the cross product.
        if (right.lengthSquared() < 1e-12f || !normalize(right)) return false;
        up = right.cross(forward);
        // Build directly: eye + forward can lose the direction for large eyes.
        view = Mat4(right.x, right.y, right.z, -right.dot(eye),
                    up.x, up.y, up.z, -up.dot(eye),
                    -forward.x, -forward.y, -forward.z, forward.dot(eye),
                    0, 0, 0, 1);
        projection = suppliedProjection_ ? internal::toBackendClip(directProjection_)
            : lensProjection(ortho_, fov_, orthoHeight_, nearClip_, farClip_, aspect);
        Mat4 inverseProjection;
        return finite(view) && finite(projection) && projection.tryInvert(inverseProjection);
    }
    Fbo* fbo_ = nullptr;
    std::weak_ptr<void> alive_;
    mutable bool warnedExpired_ = false;
    Rect viewport_{0, 0, 1, 1};
    Color clearColor_{0, 0, 0, 0};
    bool clearEnabled_ = true, ortho_ = false, direct_ = false, suppliedProjection_ = false;
    float fov_ = TAU / 8, nearClip_ = 0.1f, farClip_ = 10000, orthoHeight_ = 2;
    Mat4 directView_, directProjection_;
    Vec3 directEye_;
    friend class CameraViewScope;
    friend class OrbitMod;
};

inline CameraViewScope::CameraViewScope(const CameraNode& camera) {
    if (camera.fbo_ && camera.alive_.expired()) {
        if (!camera.warnedExpired_) {
            camera.warnedExpired_ = true;
            logWarning("CameraNode") << "borrowed Fbo was destroyed or moved; pass skipped";
        }
        return;
    }
    const auto& target = internal::currentTarget();
    const float scale = camera.fbo_ ? 1.0f : internal::targetPixelScale();
    const float width = camera.fbo_ ? float(camera.fbo_->getWidth()) : float(target.width);
    const float height = camera.fbo_ ? float(camera.fbo_->getHeight()) : float(target.height);
    auto warnZeroSize = [] {
        static OnceGate zeroSizeWarned{60.0};
        if (zeroSizeWarned.isFirstTime())
            logWarning("CameraNode") << "destination size is 0; pass skipped";
    };
    if (!(width > 0 && height > 0)) { warnZeroSize(); return; }
    const Rect pixels = camera.pixelViewport(width, height);
    const float viewWidth = pixels.width / scale, viewHeight = pixels.height / scale;
    if (!(viewWidth > 0 && viewHeight > 0)) { warnZeroSize(); return; }
    Mat4 view, projection;
    Vec3 eye;
    if (!camera.matrices(viewWidth / viewHeight, view, projection, eye)) {
        logWarning("CameraNode") << "degenerate camera pose or projection; pass skipped";
        return;
    }
    pass_ = std::make_unique<internal::RenderPassScope>(camera.fbo_,
        pixels,
        camera.clearEnabled_ ? &camera.clearColor_ : nullptr);
    if (!pass_->active()) return;
    auto& activeTarget = internal::currentTarget();
    activeTarget.currentMatrix = Mat4::identity();
    activeTarget.camera.currentViewMatrix = view;
    activeTarget.camera.currentProjectionMatrix = projection;
    activeTarget.camera.currentViewW = viewWidth;
    activeTarget.camera.currentViewH = viewHeight;
    activeTarget.camera.cameraPosition = eye;
    internal::registerCameraContext(view, projection, viewWidth, viewHeight, !activeTarget.isFbo);
    enableDepthTest();
    if (sg_isvalid()) internal::applyTargetDrawingState();
}

} // namespace trussc
