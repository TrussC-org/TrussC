#pragma once

namespace trussc::internal {

// Clear color and depth in the installed viewport, without restarting the attachment.
void clearCameraViewport(const Color& color);

// Shared subtree boundary. TargetPassScope owns activation; the viewport stack
// captures camera/scissor state, independently of user pushes and pops.
class RenderPassScope {
public:
    RenderPassScope()
        : window_(currentWindowContext()), target_(currentTarget()), rc_(getDefaultContext()),
          targetDepth_(std::max(size_t(1), window_.targetStack.size())), matrix_(target_.currentMatrix),
          matrices_(target_.matrixStack), style_(rc_.style_), styles_(rc_.styleStack_),
          floor_(rc_.stackFloor_), blend_(target_.currentBlendMode),
          customBlend_(target_.customBlendDesc), customBlendId_(target_.customBlendId),
          stencil_(target_.requestedStencilDescKey) {
        pushViewportImpl();
        try { viewports_ = target_.viewportStack; }
        catch (...) { target_.restoreViewport(); throw; }
    }

    explicit RenderPassScope(const Rect& rect) : RenderPassScope() {
        try {
            active_ = pushViewportImpl(rect) != 0;
            if (active_) rc_.resetMatrix();
        } catch (...) { restore(); throw; }
    }

    RenderPassScope(Fbo& fbo, const Color* clearColor) : RenderPassScope() {
        try {
            const auto previousActivation = fbo.target_.activation;
            if (clearColor) fbo.begin(clearColor->r, clearColor->g, clearColor->b, clearColor->a);
            else fbo.begin();
            active_ = !previousActivation && fbo.target_.activation &&
                window_.currentTarget == &fbo.target_;
            if (active_) {
                // Allocate the guard only after activation; restoration below also
                // closes the pass if this allocation throws.
                pass_.reset(new TargetPassScope(fbo.target_, fbo.target_.activation));
                rc_.setStackFloor(0, rc_.getStyleStackDepth(), nullptr);
            } else {
                logWarning("RenderPassScope") << "Fbo activation failed; subtree skipped";
            }
        } catch (...) { restore(); throw; }
    }

    // Camera rectangles use integer pixel edges within the selected destination, unlike
    // nested ViewportNode rectangles. Never use Fbo::begin(clear) here.
    RenderPassScope(Fbo* fbo, const Rect& rect, const Color* clearColor) : RenderPassScope() {
        try {
            if (fbo && &fbo->target_ != &currentTarget()) {
                const auto previousActivation = fbo->target_.activation;
                if (!headless::isActive()) fbo->beginInternal(0, 0, 0, 0, false, true);
                active_ = !previousActivation && fbo->target_.activation &&
                    window_.currentTarget == &fbo->target_;
                if (!active_) {
                    logWarning("RenderPassScope") << "Fbo activation failed; camera skipped";
                    return;
                }
                pass_.reset(new TargetPassScope(fbo->target_, fbo->target_.activation));
                rc_.setStackFloor(0, rc_.getStyleStackDepth(), nullptr);
            }
            const float scale = targetPixelScale();
            const Rect logical(rect.x / scale, rect.y / scale, rect.width / scale, rect.height / scale);
            if (!validViewportRect(logical, Rect{})) { active_ = false; return; }
            installViewport(logical, Rect{});
            auto& target = currentTarget();
            // Keep exact pixel edges through fractional-DPI logical conversion.
            target.viewport = {rect.x, rect.y, rect.width, rect.height, true};
            target.currentScissor = target.viewport;
            rc_.resetMatrix();
            if (sg_isvalid()) {
                applyTargetDrawingState();
                if (clearColor) clearCameraViewport(*clearColor);
            }
        } catch (...) { restore(); throw; }
    }

    ~RenderPassScope() noexcept { restore(); }
    RenderPassScope(const RenderPassScope&) = delete;
    RenderPassScope& operator=(const RenderPassScope&) = delete;
    bool active() const { return active_; }

private:
    void restore() noexcept {
        if (restored_ || frameworkShutdown()) return;
        restored_ = true;
        TeardownSteps steps;
        // Close leaked child passes before destroying the owned pass guard.
        while (window_.targetStack.size() > targetDepth_) {
            const auto depth = window_.targetStack.size();
            const auto entry = window_.targetStack.back();
            steps.run("render subtree targets", [&] { popTarget(*entry.target, entry.token); });
            if (window_.targetStack.size() == depth) break;
        }
        pass_.reset();
        steps.run("render subtree flush", [&] { target_.flushLayers(); });
        steps.run("render subtree state", [&] {
            target_.viewportStack = std::move(viewports_);
            target_.restoreViewport();
            target_.currentMatrix = matrix_;
            target_.matrixStack = std::move(matrices_);
            rc_.style_ = style_;
            rc_.styleStack_ = std::move(styles_);
            rc_.stackFloor_ = floor_;
            rc_.style_.customBlendDesc = customBlend_;
            rc_.style_.customBlendId = customBlendId_;
            rc_.style_.stencilDescKey = stencil_;
            const auto selection = target_.selectedPipeline;
            rc_.applyBlend(blend_);
            target_.selectedPipeline = selection;
            if (sg_isvalid()) applyTargetDrawingState();
        });
    }
    WindowContext& window_;
    RenderTarget& target_;
    RenderContext& rc_;
    size_t targetDepth_;
    Mat4 matrix_;
    std::vector<Mat4> matrices_;
    RenderContext::Style style_;
    std::vector<RenderContext::Style> styles_;
    RenderContext::StackFloor floor_;
    BlendMode blend_;
    BlendDesc customBlend_;
    uint32_t customBlendId_, stencil_;
    std::vector<TargetViewportScope> viewports_;
    std::unique_ptr<TargetPassScope> pass_;
    bool active_ = true, restored_ = false;
};

} // namespace trussc::internal
