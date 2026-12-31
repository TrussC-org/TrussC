#pragma once

#include "tcRectNode.h"
#include "tc/graphics/tcRenderPassScope.h"

namespace trussc {

// Owns an offscreen canvas and composites the children once in tree order.
class LayerNode : public RectNode {
public:
    Fbo& getFbo() { return fbo_; }
    const Fbo& getFbo() const { return fbo_; }
    void setClearColor(const Color& color) { clearColor_ = color; }
    Color getClearColor() const { return clearColor_; }
    bool isClearEnabled() const { return clearEnabled_; }
    void enableClear() { clearEnabled_ = true; }
    void disableClear() { clearEnabled_ = false; }
    void setOpacity(float opacity) { opacity_ = std::isfinite(opacity) ? std::clamp(opacity, 0.0f, 1.0f) : 0.0f; }
    float getOpacity() const { return opacity_; }

private:
    bool resetsChildModelMatrix() const override { return true; }
    HitResult findHitNodeRecursive(internal::PickRaySource& pick,
                                  const CameraContext* inheritedCtx, Ray ray,
                                  const Mat4& parentInverse) override {
        return findCompositedHit(pick, inheritedCtx, ray, parentInverse);
    }
protected:
    void drawChildren() override {
        const double width = std::ceil(double(getWidth()));
        const double height = std::ceil(double(getHeight()));
        // Bound (Fbo ABI): dimensions must fit int before conversion; this is not a size cap.
        if (!std::isfinite(width) || !std::isfinite(height) || width <= 0 || height <= 0 ||
            width > std::numeric_limits<int>::max() || height > std::numeric_limits<int>::max()) {
            logWarning("LayerNode") << "invalid size; subtree skipped";
            return;
        }
        if (!fbo_.isAllocated() || fbo_.getWidth() != width || fbo_.getHeight() != height)
            fbo_.allocate(int(width), int(height));
        {
            const Color clear(clearColor_.r * clearColor_.a, clearColor_.g * clearColor_.a,
                              clearColor_.b * clearColor_.a, clearColor_.a);
            internal::RenderPassScope pass(fbo_, clearEnabled_ ? &clear : nullptr);
            if (!pass.active()) return;
            Node::drawChildren();
        }
        // Texture::draw premultiplies the tint: pass straight white so opacity
        // modulates the premultiplied Fbo's RGB and alpha exactly once.
        auto style = scopedStyle();
        setColor(1, 1, 1, opacity_);
        fbo_.draw(0, 0, getWidth(), getHeight());
    }

private:
    Fbo fbo_;
    Color clearColor_ = Color(0, 0, 0, 0);
    float opacity_ = 1;
    bool clearEnabled_ = true;
};

} // namespace trussc
