#pragma once

#include "tcRectNode.h"
#include "tc/graphics/tcRenderPassScope.h"

namespace trussc {

// A small screen for children. Its position/size are viewport coordinates;
// its rotation and scale do not affect that screen.
class ViewportNode : public RectNode {
private:
    bool resetsChildModelMatrix() const override { return true; }
    HitResult findHitNodeRecursive(internal::PickRaySource& pick,
                                  const CameraContext* inheritedCtx, Ray ray,
                                  const Mat4& parentInverse) override {
        return findCompositedHit(pick, inheritedCtx, ray, parentInverse);
    }
    Mat4 getChildGlobalMatrix() const override { return viewportChildGlobalMatrix(); }
protected:
    void drawChildren() override {
        const auto pos = getMatrix() * Vec3(0, 0, 0);
        internal::RenderPassScope pass(Rect(pos.x, pos.y, getWidth(), getHeight()));
        if (pass.active()) Node::drawChildren();
    }
};

} // namespace trussc
