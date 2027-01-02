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
        hasShadowLights_ = false;
        collectLights(*this);
        ShadowFrame* shadowFrame = nullptr;
        // The unused path adds just the eligibility check in collectLights and
        // this branch. No cache, matrix, replay, or GPU resource is created.
        if (hasShadowLights_ || !shadowFrames_.empty()) shadowFrame = prepareShadows();
        for (const auto& camera : drawCameras_) {
            internal::ScopedLightList lights(internal::currentWindowContext());
            auto& active = internal::currentWindowContext().activeLights;
            appendLights(active, shadowFrame);
            auto view = camera->scopedView();
            if (!view.active()) continue;
            views_.push_back(internal::currentTarget().camera.currentCameraContext);
            Node::drawChildren();
        }
    }

private:
    struct ShadowFrame {
        uint64_t window = 0, frame = static_cast<uint64_t>(-1);
        internal::WindowContext* context = nullptr;
        std::array<Light, internal::maxLights> values;
        std::array<std::shared_ptr<LightNode>, internal::maxLights> nodes;
        size_t count = 0;
    };
    void appendLights(std::vector<Light*>& active, ShadowFrame* frame) {
        const size_t count = frame ? frame->count : lights_.size();
        for (size_t i = 0; i < count && active.size() < size_t(internal::maxLights); ++i)
            active.push_back(frame ? &frame->values[i] : &lights_[i]->resolved_);
    }
    ShadowFrame* prepareShadows() {
        auto& context = internal::currentWindowContext();
        const uint64_t key = internal::resourceFrameKey();
        const uint64_t window = internal::shadowWindowLifetimeKey(context);
        ShadowFrame* frame = nullptr;
        for (auto& entry : shadowFrames_) {
            if (entry->context == &context && entry->window == window) { frame = entry.get(); break; }
        }
        if (frame && frame->frame == key) return frame;
        if (!hasShadowLights_) {
            if (frame) {
                for (auto& node : frame->nodes) node.reset();
                frame->count = 0;
            }
            return nullptr;
        }
        if (!frame) {
            auto entry = std::make_unique<ShadowFrame>();
            entry->window = window;
            entry->context = &context;
            frame = entry.get();
            shadowFrames_.push_back(std::move(entry));
            ++context.shadow.automaticCacheAllocations;
        }
        frame->frame = key; // Also cache unsupported, overflow, and failed attempts.
        frame->count = lights_.size();
        for (size_t i = 0; i < frame->nodes.size(); ++i) {
            frame->nodes[i] = i < lights_.size() ? lights_[i] : nullptr;
            if (i < lights_.size()) frame->values[i] = lights_[i]->resolved_;
        }
        ++context.shadow.automaticPreparations;
        internal::ScopedLightList lights(context);
        appendLights(context.activeLights, frame);
        // Preflight the largest supported request in this batch. A later
        // manual request can grow again; storage growth preserves live layers.
        int resolution = 0;
        if (!sg_isvalid()) return frame;
        const auto limits = sg_query_limits();
        for (size_t i = 0; i < frame->count; ++i) {
            const auto& light = frame->values[i];
            const int requested = light.getShadowResolution();
            if (light.isEnabled() && light.isShadowEnabled() && light.getType() != LightType::Point &&
                requested > 0 && requested <= limits.max_image_size_2d && requested <= limits.max_image_size_array)
                resolution = std::max(resolution, requested);
        }
        if (resolution > 0 && (context.shadow.frame != key || context.shadow.count < internal::maxShadowLights))
            internal::ensureShadowStorage(context, resolution);
        for (size_t i = 0; i < frame->count; ++i) {
            auto& light = frame->values[i];
            if (!light.isEnabled() || !light.isShadowEnabled()) continue;
            internal::ScopedMaterialState material(context);
            beginShadowPass(light);
            auto& sh = context.shadow;
            if (!sh.inPass) continue;
            struct EndPass {
                ~EndPass() { endShadowPass(); }
            } end;
            sh.automatic[sh.current] = true;
            sh.lightLifetimeOwner[sh.current] = &frame->nodes[i]->resolved_;
            sh.target.automaticShadowReplay = true;
            struct ReplayScope {
                internal::RenderTarget& target;
                ~ReplayScope() { target.automaticShadowReplay = false; }
            } replay{sh.target};
            ++sh.automaticTraversals;
            auto matrix = scopedMatrix();
            resetMatrix(); // Scene3D starts an independent world.
            if (isCastShadow()) drawShadowChildren();
        }
        return frame;
    }
    void collectLights(Node& parent) {
        // No callbacks or copied child arrays: this scan allocates only as capacity grows.
        for (const auto& child : parent.children_) {
            if (!child->isActive() || !child->isVisible()) continue;
            const SceneKind kind = child->sceneKind();
            if (kind == SceneKind::Scene) continue;
            if (kind == SceneKind::Light && static_cast<LightNode*>(child.get())->resolve()) {
                if (internal::currentWindowContext().activeLights.size() + lights_.size() < size_t(internal::maxLights)) {
                    auto light = std::static_pointer_cast<LightNode>(child);
                    hasShadowLights_ = hasShadowLights_ ||
                        (light->resolved_.isEnabled() && light->resolved_.isShadowEnabled());
                    lights_.push_back(std::move(light));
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
    std::vector<std::unique_ptr<ShadowFrame>> shadowFrames_;
    bool hasShadowLights_ = false;
    bool warnedOverflow_ = false;
    std::vector<std::shared_ptr<const CameraContext>> views_;
    bool warnedEmpty_ = false;
};

} // namespace trussc
