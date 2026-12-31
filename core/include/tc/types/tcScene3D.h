#pragma once

#include "tcCameraNode.h"

namespace trussc {

// An independent world, traversed once per explicitly registered camera.
class Scene3D : public Node {
public:
    void addCamera(std::shared_ptr<CameraNode> camera) {
        if (!camera || std::find(cameras_.begin(), cameras_.end(), camera) != cameras_.end()) return;
        cameras_.push_back(std::move(camera));
        warnedEmpty_ = false;
    }
    void removeCamera(std::shared_ptr<CameraNode> camera) {
        cameras_.erase(std::remove(cameras_.begin(), cameras_.end(), camera), cameras_.end());
    }

protected:
    void drawChildren() override {
        views_.clear();
        if (cameras_.empty()) {
            if (!warnedEmpty_) {
                logWarning("Scene3D") << "no registered camera; subtree skipped";
                warnedEmpty_ = true;
            }
            return;
        }
        // Registration edits during a draw take effect on the next traversal.
        const auto cameras = cameras_;
        for (const auto& camera : cameras) {
            auto view = camera->scopedView();
            if (!view.active()) continue;
            views_.push_back(internal::currentTarget().camera.currentCameraContext);
            Node::drawChildren();
        }
    }

private:
    bool resetsChildModelMatrix() const override { return true; }
    Mat4 getChildGlobalMatrix() const override { return Mat4::identity(); }
    std::pair<const CameraContext*, bool> mouseCameraContext(float screenX, float screenY) const override {
        for (auto it = views_.rbegin(); it != views_.rend(); ++it) {
            if ((*it)->pickable && (*it)->containsScreenPoint(screenX, screenY))
                return {it->get(), true};
        }
        return {nullptr, true};
    }
    HitResult findHitNodeRecursive(internal::PickRaySource& pick,
                                  const CameraContext*, Ray,
                                  const Mat4&) override {
        if (!isActive() || !isVisible()) return {};
        const auto views = views_;
        const auto children = getChildren();
        for (auto it = views.rbegin(); it != views.rend(); ++it) {
            const auto* ctx = it->get();
            if (!ctx->pickable || (!pick.hasFixedRay && !ctx->containsScreenPoint(pick.screenX, pick.screenY))) continue;
            // Descendants were drawn in every view; their last stamp alone
            // cannot select the correct camera for this hit traversal.
            auto cameraPick = pick;
            cameraPick.sceneView = true;
            cameraPick.compositedSubtree = false;
            const Ray ray = cameraPick.rayFor(ctx);
            for (auto child = children.rbegin(); child != children.rend(); ++child) {
                if (!(*child)->isChildOf(this)) continue;
                auto hit = (*child)->findHitNodeRecursive(cameraPick, ctx, ray, Mat4::identity());
                if (hit.hit()) return hit;
            }
        }
        return {};
    }
    std::vector<std::shared_ptr<CameraNode>> cameras_;
    std::vector<std::shared_ptr<const CameraContext>> views_;
    bool warnedEmpty_ = false;
};

} // namespace trussc
