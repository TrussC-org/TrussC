#pragma once

// =============================================================================
// tcHasTexture.h - Interface for objects that have a texture
// =============================================================================

// This file is included from TrussC.h
// Texture class must be included first

#include <filesystem>
#include <memory>

namespace tcx::hap { class Player; }

namespace trussc {

namespace fs = std::filesystem;

// ---------------------------------------------------------------------------
// HasTexture - Base class for objects that have a texture
// ---------------------------------------------------------------------------
class HasTexture {
public:
    virtual ~HasTexture() = default;

    // Borrowed observers expire on destruction or a move from this object.
    // The token belongs to the object, never to its GPU resources.
    TC_LUA_SKIP std::shared_ptr<void> lifetimeToken() const {
        if (!aliveToken_) aliveToken_ = std::make_shared<char>();
        return aliveToken_;
    }

    // === Texture access (pure virtual) ===

    virtual Texture& getTexture() = 0;
    virtual const Texture& getTexture() const = 0;

    // === State ===

    virtual bool hasTexture() const {
        return getTexture().isAllocated();
    }

    // === Draw (default implementation) ===

    virtual void draw(float x, float y) const {
        if (hasTexture()) {
            getTexture().draw(x, y);
        }
    }

    virtual void draw(float x, float y, float w, float h) const {
        if (hasTexture()) {
            getTexture().draw(x, y, w, h);
        }
    }

    // === Texture setting delegation ===

    virtual void setMinFilter(TextureFilter filter) {
        getTexture().setMinFilter(filter);
    }

    virtual void setMagFilter(TextureFilter filter) {
        getTexture().setMagFilter(filter);
    }

    virtual void setFilter(TextureFilter filter) {
        getTexture().setFilter(filter);
    }

    TextureFilter getMinFilter() const {
        return getTexture().getMinFilter();
    }

    TextureFilter getMagFilter() const {
        return getTexture().getMagFilter();
    }

    virtual void setWrapU(TextureWrap wrap) {
        getTexture().setWrapU(wrap);
    }

    virtual void setWrapV(TextureWrap wrap) {
        getTexture().setWrapV(wrap);
    }

    virtual void setWrap(TextureWrap wrap) {
        getTexture().setWrap(wrap);
    }

    TextureWrap getWrapU() const {
        return getTexture().getWrapU();
    }

    TextureWrap getWrapV() const {
        return getTexture().getWrapV();
    }

    // === Save (override in subclass) ===

    // Save texture contents to file
    // Image: saves pixels directly (no copy needed)
    // Fbo: reads pixels from texture and saves
    virtual SaveResult save(const fs::path& path) const {
        (void)path;
        return SaveResult::fail(SaveError::WriteFailed, "Texture saving is not implemented");
    }

protected:
    // A copy or move never carries the source's lifetime token.
    HasTexture() = default;
    HasTexture(const HasTexture&) {}
    HasTexture& operator=(const HasTexture&) { return *this; }
    HasTexture(HasTexture&& other) noexcept { other.invalidateLifetimeObservers_(); }
    HasTexture& operator=(HasTexture&& other) noexcept {
        if (this != &other) other.invalidateLifetimeObservers_();
        return *this;
    }

private:
    // Internal source rendering/extent contract for borrowed TextureNodes.
    virtual Vec2 sizeForNode(const Texture& texture) const {
        return Vec2(texture.getWidth(), texture.getHeight());
    }
    virtual void drawSubsectionForNode(float x, float y, float w, float h,
                                      float sx, float sy, float sw, float sh) const {
        getTexture().drawSubsection(x, y, w, h, sx, sy, sw, sh);
    }
    void invalidateLifetimeObservers_() { aliveToken_.reset(); }

    friend class TextureNode;
    // Existing explicit moves invalidate borrowed observers on the source.
    friend class Image;
    friend class Fbo;
    friend class VideoPlayer;
    friend class VideoGrabber;
    friend class tcx::hap::Player;
    mutable std::shared_ptr<void> aliveToken_;
};

} // namespace trussc
