#pragma once
#include "tc/utils/tcDebugName.h"
#include "tc/utils/tcResourceLoad.h"
#include "impl/tcImageDecode.h"

// =============================================================================
// tcImage.h - Image loading, drawing, and saving
// =============================================================================

// This file is included from TrussC.h
// Pixels, Texture, HasTexture must be included beforehand

#include <filesystem>

namespace trussc {

namespace fs = std::filesystem;

// Image type
enum class ImageType {
    Color,      // RGBA
    Grayscale   // Grayscale
};

// ---------------------------------------------------------------------------
// Image class - Unified class holding Pixels (CPU) + Texture (GPU)
// ---------------------------------------------------------------------------
class Image : public HasTexture {
    struct AsyncState : internal::ResourceLoadState {
        fs::path path;
        Pixels pixels;
        bool mipmaps = false;
        size_t retainedBytes() const noexcept override { return pixels.getTotalBytes(); }
        void discardPayload() noexcept override { pixels.clear(); }
    };
public:
    Image() = default;
    ~Image() { clear(); }

    // Name this object for MCP inspection; empty names are listed by index.
    void setDebugName(const std::string& name) { debugName_.set(name); }
    const std::string& getDebugName() const { return debugName_.get(); }

    // No copy
    Image(const Image&) = delete;
    Image& operator=(const Image&) = delete;

    // Move support
    Image(Image&& other) noexcept
        : debugName_(std::move(other.debugName_), this)
        , pixels_(std::move(other.pixels_))
        , texture_(std::move(other.texture_))
        , dirty_(other.dirty_)
        , mipmaps_(other.mipmaps_)
        , usage_(other.usage_)
    {
        other.invalidateLifetimeObservers_();
        other.dirty_ = false;
        other.mipmaps_ = false;
        other.usage_ = TextureUsage::Dynamic;
    }

    Image& operator=(Image&& other) noexcept {
        async_.cancel();
        if (this != &other) {
            other.invalidateLifetimeObservers_();
            debugName_.moveFrom(other.debugName_);
            pixels_ = std::move(other.pixels_);
            texture_ = std::move(other.texture_);
            dirty_ = other.dirty_;
            mipmaps_ = other.mipmaps_;
            usage_ = other.usage_;
            other.dirty_ = false;
            other.mipmaps_ = false;
            other.usage_ = TextureUsage::Dynamic;
        }
        return *this;
    }

    // === File I/O ===

    // Load image from file (relative paths resolved via getDataPath).
    //
    // `mipmaps=true` builds a full mip chain at load time. Recommended when
    // the image will be sampled at varying scales (most commonly mapped
    // onto a 3D surface that moves toward/away from the camera) — without
    // mipmaps, small projected sizes shimmer/moiré. Costs about +33% GPU
    // memory and a one-time CPU box-average to build the chain.
    LoadResult load(const fs::path& path, bool mipmaps = false) try {
        clear();

        LoadResult r = pixels_.load(path);
        if (!r) {
            return r;
        }

        return finishLoad(path, mipmaps);
    } catch (const std::bad_alloc&) {
        clear();
        return internal::imageDecodeOutOfMemory();
    }

    // Prepare pixels on a worker; apply and notify on main at a later frame.
    // All resource access and lifecycle operations are serialized on main.
    // Web without pthreads decodes in a later frame, which may stall that frame.
    // App exit waits for loads still decoding; canceling never waits.
    // Completions are delivered during runApp / runHeadlessApp; in a bare main()
    // without an app run, no completion event fires.
    void loadAsync(const fs::path& path, bool mipmaps = false);
    Event<LoadResult> onLoad;
    bool isLoading() const { return async_.loading(); }

    // Load image from memory
    LoadResult loadFromMemory(const unsigned char* buffer, int len, bool mipmaps = false) try {
        clear();

        LoadResult r = pixels_.loadFromMemory(buffer, len);
        if (!r) {
            return r;
        }

        r = internal::checkImageSize(pixels_.getWidth(), pixels_.getHeight());
        if (!r) {
            logError("Image") << r.message << " (" << pixels_.getWidth()
                              << "x" << pixels_.getHeight() << ")";
            clear();
            return r;
        }
        mipmaps_ = mipmaps;
        if (!texture_.allocateImageLoad(pixels_, usage_, mipmaps)) {
            clearCommitted();
            return internal::imageDecodeOutOfMemory();
        }
        if (sg_isvalid() && !texture_.isAllocated()) {
            clear();
            return LoadResult::fail(LoadError::Unknown, "image texture upload failed");
        }
        return LoadResult::success();
    } catch (const std::bad_alloc&) {
        clear();
        return internal::imageDecodeOutOfMemory();
    }

    // Save image (override of HasTexture::save())
    // Image has pixels, so save directly (no need to read back from texture)
    SaveResult save(const fs::path& path) const override {
        return pixels_.save(path);
    }

    // === Allocation / Deallocation ===

    // Allocate empty image using the selected usage (Dynamic by default).
    //
    // `mipmaps=true` builds a mip chain alongside the Dynamic texture; each
    // subsequent `update()` regenerates the chain CPU-side (2x2 box average)
    // and re-uploads every level. Costs a per-update CPU pass roughly equal
    // to ~1/3 the base level size. Worth it when the image is sampled at
    // varying scales (3D texture mapping, UI scaling) — otherwise leave off.
    void allocate(int width, int height, int channels = 4, bool mipmaps = false) {
        clear();
        pixels_.allocate(width, height, channels);
        if (!pixels_.isAllocated()) return;  // Pixels logged why
        mipmaps_ = mipmaps;
        texture_.allocate(pixels_, usage_, mipmaps);
    }

    // Release resources
    void clear() {
        async_.cancel();
        clearCommitted();
    }

    // Select usage for future loads/allocations. Rebuild an existing texture
    // from current CPU pixels, retaining its mipmap setting.
    // Accepts Immutable, Dynamic and Stream; other usages warn and are ignored.
    void setUsage(TextureUsage usage) {
        if (usage != TextureUsage::Immutable && usage != TextureUsage::Dynamic &&
            usage != TextureUsage::Stream) {
            logWarning("Image") << "Image::setUsage() accepts only TextureUsage::Immutable, TextureUsage::Dynamic or TextureUsage::Stream; keeping current usage";
            return;
        }
        if (usage_ == usage) return;
        usage_ = usage;
        if (pixels_.isAllocated()) rebuildTexture_();
    }

    // === State ===

    bool isAllocated() const { return pixels_.isAllocated(); }
    int getWidth() const { return pixels_.getWidth(); }
    int getHeight() const { return pixels_.getHeight(); }
    int getChannels() const { return pixels_.getChannels(); }

    // === Pixels access ===

    Pixels& getPixels() { return pixels_; }
    const Pixels& getPixels() const { return pixels_; }

    // Shortcut to raw pointer
    unsigned char* getPixelsData() { return pixels_.getData(); }
    const unsigned char* getPixelsData() const { return pixels_.getData(); }

    // === Pixel operations ===

    Color getColor(int x, int y) const {
        return pixels_.getColor(x, y);
    }

    void setColor(int x, int y, const Color& c) {
        async_.cancel();
        pixels_.setColor(x, y, c);
        dirty_ = true;
    }

    // === Image operations ===
    //
    // These all delegate to the matching Pixels method (which is where the
    // gamma-correct math lives). Because they change pixel data and often
    // image dimensions, the underlying GPU texture is rebuilt at the same
    // time, preserving the usage (Immutable vs Dynamic) and `mipmaps` flag
    // the Image was originally allocated/loaded with.

    // Replace the buffer with its 2x2 box-averaged half. New dimensions are
    // max(width/2, 1) x max(height/2, 1). Useful for cheap downsampling.
    void halve() {
        async_.cancel();
        if (!pixels_.isAllocated()) return;
        pixels_.halve();
        rebuildTexture_();
    }

    // Replace the buffer with a quality-first (newW x newH) resampled
    // version. Each axis is BoxArea on downscale, Catmull-Rom bicubic on
    // upscale; computations run in linear light for U8 buffers.
    void resize(int newW, int newH) {
        async_.cancel();
        if (!pixels_.isAllocated() || newW <= 0 || newH <= 0) return;
        pixels_.resize(newW, newH);
        rebuildTexture_();
    }

    // Replace the buffer with a (w x h) region starting at (x, y).
    // clamp-to-edge for out-of-bounds samples so the destination is always
    // exactly (w x h).
    void crop(int x, int y, int w, int h) {
        async_.cancel();
        if (!pixels_.isAllocated() || w <= 0 || h <= 0) return;
        pixels_.crop(x, y, w, h);
        rebuildTexture_();
    }

    // Flip the image. `horizontal=true` mirrors left↔right, `vertical=true`
    // mirrors top↔bottom. Both true is a 180° rotation. Size is unchanged,
    // and the rebuilt GPU texture receives the pixels immediately for both
    // Dynamic and Immutable images (no need to call update() separately).
    void mirror(bool horizontal, bool vertical) {
        async_.cancel();
        if (!pixels_.isAllocated() || (!horizontal && !vertical)) return;
        pixels_.mirror(horizontal, vertical);
        rebuildTexture_();
    }
    void mirrorH() { mirror(true, false); }
    void mirrorV() { mirror(false, true); }

    // === Texture update ===

    // Apply pixel changes to texture
    // Call after editing with setColor() or getPixels()
    // Uploads immediately; calling it more than once per frame is fine
    void update() {
        if (usage_ == TextureUsage::Immutable) {
            if (!immutableUpdateWarned_) {
                immutableUpdateWarned_ = true;
                logWarning("Image") << "Image::update() on an Immutable image does nothing; call setUsage(TextureUsage::Dynamic)";
            }
            return;
        }
        if (dirty_ && texture_.isAllocated()) {
            texture_.loadData(pixels_);
            dirty_ = false;
        }
    }

    // Manually set dirty flag (when directly editing via getPixels())
    void setDirty() { dirty_ = true; }

    // === HasTexture implementation ===

    Texture& getTexture() override { return texture_; }
    const Texture& getTexture() const override { return texture_; }

    // draw() uses HasTexture default implementation

private:
    internal::ResourceLoadSlot<AsyncState> async_;
    void clearCommitted() noexcept {
        pixels_.clear();
        texture_.clear();
        dirty_ = false;
        mipmaps_ = false;
    }
    LoadResult finishLoad(const fs::path& path, bool mipmaps);
    internal::DebugName debugName_{internal::DebugObjectKind::Image, this};
    // Re-allocate the GPU texture from the current pixels_ contents using the
    // Image's stored usage and mipmaps flag. Called by halve/resize/crop/
    // mirror and setUsage; works with either Immutable or Dynamic usage.
    //
    // Immutable allocation includes the pixels. Dynamic allocation creates a
    // new sg_image, then loadData() uploads immediately (also outside a pass).
    // Both paths finish synchronized; a subsequent update() has no work.
    void rebuildTexture_() {
        texture_.allocate(pixels_, usage_, mipmaps_);
        if (usage_ != TextureUsage::Immutable) texture_.loadData(pixels_);
        dirty_ = false;
    }

    Pixels pixels_;
    Texture texture_;
    bool dirty_ = false;
    bool mipmaps_ = false;
    TextureUsage usage_ = TextureUsage::Dynamic;
    bool immutableUpdateWarned_ = false;
};

} // namespace trussc
