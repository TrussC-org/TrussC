#pragma once

#include "tcRectNode.h"
#include "../gpu/tcFbo.h"
#include <algorithm>
#include <cmath>
#include <optional>

namespace trussc {

// How the selected texture region is placed inside a TextureNode.
enum class FitMode { None, Fit, Fill, Stretch };

class TextureNode : public RectNode {
public:
    explicit TextureNode(const HasTexture& source)
        : source_(&source), alive_(source.lifetimeToken()) {}
    explicit TextureNode(const Texture& source)
        : texture_(&source), alive_(source.lifetimeToken()) {}
    // Destruction never accesses the borrowed source.
    ~TextureNode() override = default;

    // Rebind the borrowed source without changing placement or subsection.
    void setSource(const HasTexture& source) {
        source_ = &source;
        texture_ = nullptr;
        alive_ = source.lifetimeToken();
        warnedExpired_ = false;
    }
    void setSource(const Texture& source) {
        source_ = nullptr;
        texture_ = &source;
        alive_ = source.lifetimeToken();
        warnedExpired_ = false;
    }

    void setFitMode(FitMode mode) { fitMode_ = mode; }
    FitMode getFitMode() const { return fitMode_; }
    void setSubsection(const Rect& source) { subsection_ = source; }
    void resetSubsection() { subsection_.reset(); }

    // Node-local point -> top-left-origin texture pixels (not normalized UV).
    // Returns false in transparent margins, outside the node, or for an
    // unavailable/invalid source. The output is unchanged on failure.
    bool localToTexture(const Vec2& local, Vec2& texturePoint) const {
        const Texture* texture = resolveTexture();
        Rect source, destination;
        if (!texture || !mapping(*texture, source, destination)) return false;
        if (!std::isfinite(local.x) || !std::isfinite(local.y) ||
            local.x < destination.x || local.y < destination.y ||
            local.x >= destination.x + destination.width ||
            local.y >= destination.y + destination.height) return false;
        const Vec2 result(source.x + (local.x - destination.x) * source.width / destination.width,
                          source.y + (local.y - destination.y) * source.height / destination.height);
        if (!std::isfinite(result.x) || !std::isfinite(result.y)) return false;
        texturePoint = result;
        return true;
    }

    void draw() override {
        const Texture* texture = resolveTexture(); // Fbo versions can change on every draw.
        Rect source, destination;
        if (!texture || !mapping(*texture, source, destination)) return;
        // Preserve Fbo's versioning and backend storage orientation, including
        // subsections. Public texture coordinates always have a top-left origin.
        if (const auto* fbo = dynamic_cast<const Fbo*>(source_)) {
            fbo->markDrawnThisFrame_();
            if (Fbo::needsGlYFlip()) {
                source.y = texture->getHeight() - source.y;
                source.height = -source.height;
            }
        }
        if (source_) {
            source_->drawSubsectionForNode(destination.x, destination.y, destination.width, destination.height,
                                          source.x, source.y, source.width, source.height);
        } else {
            texture->drawSubsection(destination.x, destination.y, destination.width, destination.height,
                                    source.x, source.y, source.width, source.height);
        }
    }

private:
    const HasTexture* source_ = nullptr;
    const Texture* texture_ = nullptr;
    std::weak_ptr<void> alive_;
    mutable bool warnedExpired_ = false;
    FitMode fitMode_ = FitMode::Stretch;
    std::optional<Rect> subsection_;

    const Texture* resolveTexture() const {
        if (alive_.expired()) {
            if (!warnedExpired_) {
                warnedExpired_ = true;
                logWarning("TextureNode") << "borrowed source was destroyed or moved; drawing skipped";
            }
            return nullptr;
        }
        return source_ ? &source_->getTexture() : texture_;
    }

    bool mapping(const Texture& texture, Rect& source, Rect& destination) const {
        const Vec2 size = source_ ? source_->sizeForNode(texture)
                                  : Vec2(texture.getWidth(), texture.getHeight());
        source = subsection_.value_or(Rect(0, 0, size.x, size.y));
        const float width = getWidth(), height = getHeight();
        auto positive = [](float value) { return std::isfinite(value) && value > 0; };
        // Bound (numeric): validate representable subsection mapping, not a source size cap.
        if (!(texture.isAllocated() || (source_ && source_->hasTexture())) ||
            !positive(size.x) || !positive(size.y) || !positive(width) || !positive(height) ||
            !positive(source.width) || !positive(source.height) ||
            !std::isfinite(source.x) || !std::isfinite(source.y) ||
            source.x < 0 || source.y < 0 ||
            source.width > size.x - source.x ||
            source.height > size.y - source.y) return false;
        destination = Rect(0, 0, width, height);
        if (fitMode_ == FitMode::Stretch) return true;
        float scale = 1;
        if (fitMode_ == FitMode::Fit || fitMode_ == FitMode::Fill) {
            const float horizontal = width / source.width, vertical = height / source.height;
            if (!positive(horizontal) || !positive(vertical)) return false;
            scale = fitMode_ == FitMode::Fit ? std::min(horizontal, vertical) : std::max(horizontal, vertical);
        }
        if (!positive(scale) || !positive(source.width * scale) ||
            !positive(source.height * scale)) return false;
        // None is unscaled and top-left aligned. Fit/Fill are centered.
        if (fitMode_ != FitMode::None) {
            destination.x = (width - source.width * scale) * 0.5f;
            destination.y = (height - source.height * scale) * 0.5f;
        }
        destination.width = source.width * scale;
        destination.height = source.height * scale;
        // Clip the mapping itself, so transforms need no axis-aligned scissor.
        const float left = std::max(0.0f, destination.x);
        const float top = std::max(0.0f, destination.y);
        const float right = std::min(width, destination.x + destination.width);
        const float bottom = std::min(height, destination.y + destination.height);
        source.x += (left - destination.x) / scale;
        source.y += (top - destination.y) / scale;
        source.width = (right - left) / scale;
        source.height = (bottom - top) / scale;
        destination = Rect(left, top, right - left, bottom - top);
        return positive(destination.width) && positive(destination.height) &&
               positive(source.width) && positive(source.height) &&
               std::isfinite(source.x) && std::isfinite(source.y) &&
               std::isfinite(destination.x) && std::isfinite(destination.y);
    }
};

} // namespace trussc
