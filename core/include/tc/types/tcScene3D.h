#pragma once

#include "tcCameraNode.h"
#include "tcLightNode.h"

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
        drawCameras_ = cameras_;
        // Retain selected nodes through all camera passes, including removal in draw().
        struct ReleaseLights {
            Scene3D& scene;
            ~ReleaseLights() { scene.lights_.clear(); }
        } release{*this};
        collectLights(*this);
        for (const auto& camera : drawCameras_) {
            internal::ScopedLightList lights(internal::currentWindowContext());
            auto& active = internal::currentWindowContext().activeLights;
            for (const auto& light : lights_) {
                if (active.size() >= size_t(internal::maxLights)) break;
                active.push_back(&light->resolved_);
            }
            auto view = camera->scopedView();
            if (!view.active()) continue;
            views_.push_back(internal::currentTarget().camera.currentCameraContext);
            Node::drawChildren();
        }
    }

private:
    void collectLights(Node& parent) {
        // No callbacks or copied child arrays: this scan allocates only as capacity grows.
        for (const auto& child : parent.children_) {
            if (!child->isActive() || !child->isVisible()) continue;
            const SceneKind kind = child->sceneKind();
            if (kind == SceneKind::Scene) continue;
            if (kind == SceneKind::Light && static_cast<LightNode*>(child.get())->resolve()) {
                if (internal::currentWindowContext().activeLights.size() + lights_.size() < size_t(internal::maxLights)) {
                    lights_.push_back(std::static_pointer_cast<LightNode>(child));
                } else if (!warnedOverflow_) {
                    warnedOverflow_ = true;
                    logWarning("Scene3D") << "more than 8 lights; lights beyond the limit are ignored";
                }
            }
            collectLights(*child);
        }
    }
    SceneKind sceneKind() const override { return SceneKind::Scene; }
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
    std::vector<std::shared_ptr<CameraNode>> cameras_, drawCameras_;
    std::vector<std::shared_ptr<LightNode>> lights_;
    bool warnedOverflow_ = false;
    std::vector<std::shared_ptr<const CameraContext>> views_;
    bool warnedEmpty_ = false;
};

} // namespace trussc
