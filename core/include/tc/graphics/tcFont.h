#pragma once
#include "impl/tcImportError.h"
#include <optional>

// =============================================================================
// TrussC TrueType Font
// TrueType font rendering based on stb_truetype
//
// Design: Inspired by ofxTrueTypeFontLowRAM
// - SharedFontCache: Shares atlas for same font+size
// - FontAtlasManager: Atlas management (multi-atlas, dynamic expansion)
// - Font: User-facing class
//
// Atlas pages are R8: one byte of glyph coverage per texel, on the CPU and on
// the GPU. They are drawn with internal::activeCoverage2D(), whose shader
// (core/shaders/sglCoverage.glsl) uses R as alpha. New pages reserve about
// 32 scaled metric cells, from 256x256 up to the GPU limit (capped at 8192).
// They may grow on the CPU until the first recorded draw fixes their size
// so earlier UVs remain valid. Glyph raster origins are 16-texel aligned.
// Full pages spill into another page. Dirty pages
// publish one immutable image, including requested mips, at the consuming flush.
// =============================================================================

#include <string>
#include <vector>
#include <unordered_map>
#include <memory>
#include <cstdint>
#include <fstream>
#include <filesystem>
#include <functional>
#include <cstring>
#include <cmath>

#ifdef __EMSCRIPTEN__
#include "tcBoundedFontFetch.h"
#include <emscripten.h>
#include <emscripten/eventloop.h>
#endif

// sokol headers
#include "tc/app/backend/tc_app.h"
#include "sokol/sokol_gfx.h"
#include "sokol/util/sokol_gl_tc.h"

// stb_truetype
#include "stb/stb_truetype.h"
#include "impl/tcFontInput.h"
#include "impl/tcFontScratch.h"

#include "../utils/tcLog.h"
#include "../utils/tcOnceGate.h"
#include "tc/utils/tcLoadResult.h"
#include "tc/utils/tcResourceLoad.h"
#include "../utils/tcSystemFont.h"
#include "../types/tcDirection.h"
#include "../types/tcRectangle.h"
#include "../../tcMath.h"  // Vec2
#include "tcFontVertical.h"
#include "tcPath.h"

// ---------------------------------------------------------------------------
// System font paths - use these for cross-platform font loading
// ---------------------------------------------------------------------------
// Names are resolved at load time via trussc::systemFontPath (CoreText / DirectWrite
// / fontconfig per platform). Web resolves these names to pinned CDN files.
#ifdef __EMSCRIPTEN__
    #define TC_FONT_SANS     "Noto Sans"
    #define TC_FONT_SERIF    "Noto Serif"
    #define TC_FONT_MONO     "Noto Sans Mono"
    #define TC_FONT_SANS_JA  "Noto Sans JP"
    #define TC_FONT_SERIF_JA "Noto Serif JP"
#elif defined(_WIN32)
    // Windows — resolved via DirectWrite
    #define TC_FONT_SANS     "Segoe UI"
    #define TC_FONT_SERIF    "Times New Roman"
    #define TC_FONT_MONO     "Consolas"
    #define TC_FONT_SANS_JA  "Yu Gothic"
    #define TC_FONT_SERIF_JA "Yu Mincho"
#elif defined(__APPLE__)
    // macOS — resolved via CoreText (PostScript / family names)
    #define TC_FONT_SANS     "Helvetica"
    #define TC_FONT_SERIF    "Times New Roman"
    #define TC_FONT_MONO     "Menlo"
    #define TC_FONT_SANS_JA  "HiraginoSans-W3"
    #define TC_FONT_SERIF_JA "HiraMinProN-W3"
#elif defined(__ANDROID__)
    // Android — name resolution not yet implemented; system_fonts path-based lookup planned
    #define TC_FONT_SANS     "Roboto"
    #define TC_FONT_SERIF    "Noto Serif"
    #define TC_FONT_MONO     "Droid Sans Mono"
    #define TC_FONT_SANS_JA  "Noto Sans CJK JP"
    #define TC_FONT_SERIF_JA "Noto Serif CJK JP"
#else
    // Linux — resolved via fontconfig
    #define TC_FONT_SANS     "DejaVu Sans"
    #define TC_FONT_SERIF    "DejaVu Serif"
    #define TC_FONT_MONO     "DejaVu Sans Mono"
    #define TC_FONT_SANS_JA  "Noto Sans CJK JP"
    #define TC_FONT_SERIF_JA "Noto Serif CJK JP"
#endif

namespace trussc {

// Atlas / cache internals — not part of the public Font API. The user-facing
// Font class below wraps all of this.
namespace internal {

// Kept available on native too so the Web name table can be unit-tested offline.
inline std::vector<std::string> webFontUrls(const std::string& name) {
    const std::string root = "https://cdn.jsdelivr.net/fontsource/fonts/";
    if (name == "Noto Sans") return {root + "noto-sans@5.3.1/latin-400-normal.ttf"};
    if (name == "Noto Serif") return {root + "noto-serif@5.3.1/latin-400-normal.ttf"};
    if (name == "Noto Sans Mono") return {root + "noto-sans-mono@5.3.1/latin-400-normal.ttf"};
    if (name == "Noto Sans JP") return {root + "noto-sans-jp@5.3.2/latin-400-normal.ttf",
                                       root + "noto-sans-jp@5.3.2/japanese-400-normal.ttf"};
    if (name == "Noto Serif JP") return {root + "noto-serif-jp@5.3.2/latin-400-normal.ttf",
                                        root + "noto-serif-jp@5.3.2/japanese-400-normal.ttf"};
    return {};
}
struct FontFallbackTestAccess;

// Test hooks, not user settings (core/tests/fontSfntCheck): lower the vertex
// limit of stb_truetype's CFF counting pass and its flattened point limit,
// and cap the size STBTT_malloc allocates, so a test reaches these limits
// with small fonts. Values above the defaults are clamped to them. The reset
// restores the defaults (stb's vertex and point limits, no size cap). State
// lives in core/include/impl/stb_impl.cpp.
void setStbttLimitsForTests(int maxVertices, int maxPoints, size_t mallocMax);
void resetStbttLimitsForTests();

// ---------------------------------------------------------------------------
// Font cache key (font path + face index + size)
// ---------------------------------------------------------------------------
struct FontCacheKey {
    std::string fontPath;
    int fontSize;
    int faceIndex = 0;      // face inside a collection (.ttc / .otc); 0 for a single font
    bool mipmaps = true;    // build a mip chain when drawn
    int oversample = 1;     // rasterize NxN finer, then box-prefilter back down

    // Grid fit is deliberately absent: it is a draw-time placement decision
    // (see Font::fitY) and does not touch the atlas, so two fonts that differ
    // only in gridFit can and should share one.

    bool operator==(const FontCacheKey& other) const {
        return fontPath == other.fontPath && fontSize == other.fontSize
            && faceIndex == other.faceIndex
            && mipmaps == other.mipmaps && oversample == other.oversample;
    }
};

struct FontCacheKeyHash {
    size_t operator()(const FontCacheKey& key) const {
        size_t h1 = std::hash<std::string>()(key.fontPath);
        size_t h2 = std::hash<int>()(key.fontSize);
        size_t h3 = std::hash<bool>()(key.mipmaps);
        size_t h4 = std::hash<int>()(key.oversample);
        size_t h5 = std::hash<int>()(key.faceIndex);
        return h1 ^ (h2 << 1) ^ (h3 << 2) ^ (h4 << 3) ^ (h5 << 4);
    }
};

// ---------------------------------------------------------------------------
// Glyph information
// ---------------------------------------------------------------------------
class GlyphInfo {
public:
    size_t getAtlasIndex() const { return atlasIndex_; }
    float getU0() const { return u0_; }
    float getV0() const { return v0_; }
    float getU1() const { return u1_; }
    float getV1() const { return v1_; }
    float getXoff() const { return xoff_; }
    float getYoff() const { return yoff_; }
    float getWidth() const { return width_; }
    float getHeight() const { return height_; }
    float getAdvance() const { return advance_; }
    bool isValid() const { return valid_; }

private:
    friend class FontAtlasManager;
    friend struct FontAtlasCompactionTestAccess;

    size_t atlasIndex_;          // Which atlas contains this glyph
    float u0_, v0_, u1_, v1_;    // Texture coordinates (normalized)
    float xoff_, yoff_;          // Drawing offset
    float width_, height_;       // Glyph size (pixels)
    float advance_;              // Advance width to next character
    bool valid_ = false;
};

// One glyph's drawn quad: position (x, y, w, h in layout units) and UVs in
// atlas TEXELS. Both glyph paths (Font::drawString and GlyphBatch) build their
// quads here, so they stay pixel-identical.
//
// The quad is grown into the empty gap the packer reserves around every glyph
// (half of it on each side, so neighbors are never reached), with the UVs
// grown at the same texel-to-unit ratio, so the glyph itself does not move. A
// minified glyph's filtered coverage spreads past its tight bitmap: a tight
// quad clipped that spread at its edge (ink that comes and goes with the
// subpixel phase), and a quad thinner than a pixel ("一", "ー") could miss
// every pixel center and vanish.
//
// The gap is one value per font (FontAtlasManager::getGlyphGap): a quarter of
// the font's raster line height (it was an eighth of each glyph's own box). One value means every neighbor pair is at least one gap apart, so two
// half-gap pads meet in the middle and never reach the other glyph; per-glyph
// gaps let a big glyph's pad reach a small neighbor packed close to it. A
// quarter (not an eighth) keeps the padded quad's mip footprint clear of the
// neighbors: with an eighth, a 24 px font drawn 3x smaller picked up ~13% of
// its ink from neighbors.
inline int glyphAtlasGap(int rasterSize) { return std::max(2, (rasterSize + 3) / 4); }

struct GlyphQuad {
    float x, y, w, h;
    float u0, v0, u1, v1;
};
inline GlyphQuad paddedGlyphQuad(const GlyphInfo& glyph, float x, float y, float w, float h,
                                 float atlasWidth, float atlasHeight, int glyphGap) {
    GlyphQuad q{x, y, w, h,
                glyph.getU0() * atlasWidth, glyph.getV0() * atlasHeight,
                glyph.getU1() * atlasWidth, glyph.getV1() * atlasHeight};
    const float tw = q.u1 - q.u0, th = q.v1 - q.v0;
    if (tw <= 0.0f || th <= 0.0f) return q;
    // The packer leaves at least one gap after every glyph and below every row,
    // and half a gap of slack to the page's right and bottom edges. The right
    // and bottom pads are still clamped to the page: a glyph that only fits a
    // full-size page flush to its edge keeps no pad there (clamp-to-edge
    // sampling would smear its own edge texels instead). Left and top need no
    // clamp: the page inset in front of the first row/column is never written,
    // so sampling past it reads empty coverage.
    const float m = std::floor(glyphGap * 0.5f);
    const float l = m, r = std::min(m, atlasWidth - q.u1);
    const float t = m, b = std::min(m, atlasHeight - q.v1);
    const float sx = w / tw, sy = h / th;
    q.x -= l * sx; q.w += (l + r) * sx;
    q.y -= t * sy; q.h += (t + b) * sy;
    q.u0 -= l; q.u1 += r; q.v0 -= t; q.v1 += b;
    return q;
}

// ---------------------------------------------------------------------------
// Atlas state
// ---------------------------------------------------------------------------
class AtlasState {
public:
    int getWidth() const { return width_; }
    int getHeight() const { return height_; }
    sg_image getTexture() const { return texture_; }
    sg_view getView() const { return pendingView_.id ? pendingView_ : view_; }
    bool isTextureValid() const { return textureValid_; }
    // CPU copy of the page: width * height bytes, glyph coverage per texel.
    const std::vector<uint8_t>& getPixels() const { return pixels_; }

    ~AtlasState() {
        if (!texture_.id && !view_.id && !pendingView_.id) return;
        if (!internal::frameworkShutdown() && sg_isvalid()) {
            internal::deferGpuDestroy(pendingView_);
            internal::deferGpuDestroy(view_);
            internal::deferGpuDestroy(texture_);
        }
    }

private:
    friend class FontAtlasManager;
    friend struct FontAtlasCompactionTestAccess;

    int currentX_ = 0;           // X position for next glyph
    int currentY_ = 0;           // Y position for next glyph
    int rowHeight_ = 0;          // Current row height
    int width_ = 0;
    int height_ = 0;
    bool expanded_ = false;     // Only grown pages have an occupied top-left quadrant.

    // GPU resources
    sg_image texture_ = {};
    sg_view view_ = {};
    sg_view pendingView_ = {}; // Reserved before recording, initialized at flush.
    bool frozen_ = false;     // Closed to new glyphs; compacted pages stay immutable.
    bool compacted_ = false;
    bool sealed_ = false;     // Recorded UVs require a fixed page size.
    bool mipmaps_ = false;
    bool textureValid_ = false;
    bool textureDirty_ = false;

    // CPU-side pixel data (for expansion/update)
    std::vector<uint8_t> pixels_;  // R8: glyph coverage, one byte per texel
};

// ---------------------------------------------------------------------------
// Font atlas manager class
// Shared for same font+size combination
// ---------------------------------------------------------------------------
class FontAtlasManager {
public:
    FontAtlasManager() = default;
    ~FontAtlasManager() { cleanup(); }

    // Non-copyable
    FontAtlasManager(const FontAtlasManager&) = delete;
    FontAtlasManager& operator=(const FontAtlasManager&) = delete;

    // -------------------------------------------------------------------------
    // Initialization
    // -------------------------------------------------------------------------
    // `faceIndex` picks the face inside a font collection (.ttc / .otc); a
    // single font has only face 0.
    static int atlasLimit() {
        if (!sg_isvalid()) return 4096;
        const int limit = sg_query_limits().max_image_size_2d;
        // Bound (gpu): font glyph atlases must fit the GPU limit; the 8192 ceiling also bounds each page allocation. Overflow caps atlas dimensions and uses further pages as needed.
        return limit > 0 ? std::min(limit, 8192) : 4096;
    }
    bool setup(const std::string& fontPath, int fontSize, int faceIndex = 0) {
        return prepareFile(fontPath, fontSize, faceIndex, atlasLimit());
    }
    bool prepareFile(const std::string& fontPath, int fontSize, int faceIndex, int atlasLimit);

    bool setupFromMemory(const uint8_t* data, size_t size, int fontSize, int faceIndex = 0);

    // Mipmapping is enabled by default. Set before glyphs are uploaded (the atlas
    // texture is (re)built lazily in updateAtlasTexture, which reads this).
    void setMipmaps(bool enabled) { wantMipmaps_ = enabled; }

    // Request the chain before recording. Publication at the consuming flush
    // includes every glyph rasterized during that recording burst.
    void requestMipmaps() {
        if (!wantMipmaps_ || mipsBuilt_) return;
        mipsBuilt_ = true;
        for (auto& atlas : atlases_) if (!atlas->compacted_) { atlas->textureDirty_ = true; atlas->mipmaps_ = true; }
    }
    bool hasMipmaps() const { return mipsBuilt_; }

    // Must be set before any glyph is rasterized (glyphs are lazy, so setting
    // it right after setup() is early enough). Clamped to at least 1.
    void setOversample(int n) {
        oversample_ = (n < 1) ? 1 : n;
        if (loaded_) warnIfGlyphsExceedPage();
    }
    int getOversample() const { return oversample_; }

    // Test hooks, not part of the Font API.
    size_t getFontDataCapacityForTests() const { return fontData_.capacity(); }
    // Largest atlas page side in texels (GPU limit, capped at 8192).
    int getMaxAtlasSizeForTests() const { return maxAtlasSize_; }

private:
    bool initializationFailed(const char* sourcePath = nullptr) {
        // Preparation owns CPU-only pages; release the rejected source/atlas
        // before reporting, even when every subsequent allocation still fails.
        cleanup();
        internal::reportImportError("Font", sourcePath ? "font initialization failed: " : "font initialization failed",
                                    sourcePath ? sourcePath : "");
        return false;
    }

    // Empty release slots are constructed while initialization is guarded,
    // before source/name storage is acquired. Failure cleanup only swaps and
    // destroys existing containers, including with MSVC iterator debugging.
    void prepareReleaseStorage() {
        if (!emptyFontData_) emptyFontData_.emplace();
        if (!emptyFontName_) emptyFontName_.emplace();
    }

    // A glyph fits the largest page when its padded box fits the region the
    // packer fills first on a page grown to maxAtlasSize_: the right half,
    // starting at the aligned inset from the top and from the middle.
    bool fitsLargestPage(int paddedWidth, int paddedHeight) const {
        // Bound (gpu): file glyphs must fit the atlas page packing region. Overflow triggers downsampling, then invalidation with a log if the glyph still cannot fit.
        return paddedWidth <= maxAtlasSize_ / 2 - alignGlyphOffset(GLYPH_PADDING) &&
               paddedHeight <= maxAtlasSize_ - alignGlyphOffset(GLYPH_PADDING);
    }

    // Load-time check: the font's overall bounding box at this size and
    // oversampling against the largest page. When some glyphs can be larger
    // than a page, those glyphs are rasterized at a lower resolution (see
    // addGlyphToAtlas); one warning per loaded font says so.
    void warnIfGlyphsExceedPage();

    bool initFromFontData(int fontSize, int fontIndex, const fs::path* sourcePath = nullptr);

    // Glyph index for a codepoint. A glyph index from the cmap past numGlyphs
    // (for CFF, past the CharStrings count) maps to .notdef (0), and so does a
    // codepoint above U+10FFFF.
    int findGlyphIndex(uint32_t codepoint) const {
        if (codepoint > 0x10FFFF) return 0;
        const int glyph = stbtt_FindGlyphIndex(&fontInfo_, (int)codepoint);
        if (glyph < 0 || glyph >= glyphLimit_) return 0;
        return glyph;
    }

    // Number of entries in a CFF INDEX (stb's view of the CharStrings INDEX,
    // which lies within the CFF table), or 0 when the count and its offset
    // array do not fit in the buffer.
    static int cffCharStringsCount(const stbtt__buf& index) {
        if (!index.data || index.size < 3) return 0;
        const uint64_t count = ((uint64_t)index.data[0] << 8) | index.data[1];
        const uint64_t offSize = index.data[2];
        if (count == 0 || offSize < 1 || offSize > 4) return 0;
        if (3 + (count + 1) * offSize > (uint64_t)index.size) return 0;
        return (int)count;
    }

    // -------------------------------------------------------------------------
    // sfnt skeleton check (stb_truetype backend)
    //
    // Checks the collection header, the table directory, the fixed fields of
    // head / hhea / maxp / cmap, loca and hmtx against the data size before
    // the data is given to stb_truetype. For cmap subtables it checks only
    // the format, not their contents, glyph outlines or CFF data. It belongs
    // to the stb backend: drop it together with stb if the backend is replaced.
    // Offsets and lengths are added in 64 bits.
    // -------------------------------------------------------------------------
    // Bound (abi): the bundled font decoder uses signed offsets; font data must leave room for offset arithmetic. Overflow rejects the font.
    static constexpr uint64_t kMaxFontDataSize = 0x40000000u;
    static constexpr const char* kTooLargeReason =
        "the bundled font engine (stb_truetype) cannot handle fonts larger than 1 GiB";

    // Number of faces in font data: the font count of a collection whose
    // header and offset table fit in the data, 1 for any other data of at
    // least 12 bytes, 0 when the header cannot be read (checkFontSfnt
    // gives the reason then).
    static uint64_t faceCount(const uint8_t* data, size_t size) {
        if (!data || size < 12) return 0;
        auto u32 = [data](uint64_t o) -> uint64_t {
            return ((uint64_t)data[o] << 24) | ((uint64_t)data[o + 1] << 16) |
                   ((uint64_t)data[o + 2] << 8) | data[o + 3];
        };
        if (u32(0) != 0x74746366u) return 1;  // 'ttcf'
        const uint64_t numFonts = u32(8);
        if (numFonts == 0 || 12 + 4 * numFonts > (uint64_t)size) return 0;
        return numFonts;
    }


public:

    void cleanup() {
        if (internal::frameworkShutdown()) return;
        // Only release GPU resources if sokol is still valid
        // (may have already shut down at program exit). Destruction is
        // deferred: cleanup() also runs mid-frame when a font is re-loaded
        // via setup(), and draws recorded earlier that frame may still
        // reference the old atlas views.
        const bool hasGpuResources = std::any_of(atlases_.begin(), atlases_.end(),
            [](const auto& atlas) { return atlas->texture_.id || atlas->pendingView_.id; });
        // A canceled worker owns CPU-only pages. Short-circuit before even
        // sg_isvalid(): sokol queries also belong to main, not the decoder.
        if (!hasGpuResources && !atlases_.empty() && !isMainThread()) {
            internal::probeResourceLoad("font.cpu-atlas-retired", {});
        }
        atlases_.clear();
        glyphs_.clear();
        if (emptyFontData_) {
            fontData_.swap(*emptyFontData_);
            emptyFontData_.reset();
        }
        if (emptyFontName_) {
            fontName_.swap(*emptyFontName_);
            emptyFontName_.reset();
        }
        fontInfo_ = {};
        fontSize_ = 0;
        cachedGap_ = -1;
        scale_ = ascent_ = descent_ = lineGap_ = spaceAdvance_ = 0;
        mipsBuilt_ = false;
        pageLimitWarned_.reset();
        glyphLimit_ = 0;
        loaded_ = false;
    }

    // -------------------------------------------------------------------------
    // Get glyph (lazy loading)
    // -------------------------------------------------------------------------
    const GlyphInfo* getOrLoadGlyph(uint32_t codepoint) {
        auto it = glyphs_.find(codepoint);
        if (it != glyphs_.end()) {
            return &it->second;
        }

        // Add glyph. A glyph that cannot be placed is kept with valid_ = false,
        // so it is not tried again until clearAtlas().
        GlyphInfo info{};
        if (!addGlyphToAtlas(codepoint, info)) info.valid_ = false;
        return &(glyphs_[codepoint] = info);
    }

    // Outline ink box in physical pixels, relative to the horizontal baseline.
    Rect getGlyphInkBox(uint32_t codepoint) const {
        if (!loaded_) return {};
        const int glyph = findGlyphIndex(codepoint);
        if (!fontGlyphRangeFits(&fontInfo_, fontData_.size(), glyph)) return {};
        FontScratchScope scratch(fontData_.size());
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        if (!stbtt_GetGlyphBox(&fontInfo_, glyph, &x0, &y0, &x1, &y1) || scratch.failed()) return {};
        return {float(x0) * scale_, -float(y1) * scale_,
                (float(x1) - float(x0)) * scale_, (float(y1) - float(y0)) * scale_};
    }

    bool hasGlyph(uint32_t codepoint) const {
        return glyphs_.find(codepoint) != glyphs_.end();
    }

    // Check whether the underlying font file actually contains a glyph for
    // this codepoint (vs. .notdef). Used by vertical writing to decide whether
    // a CJK Compatibility Forms variant (U+FE10–FE4F) is usable.
    bool fontHasGlyph(uint32_t codepoint) const {
        if (!loaded_) return false;
        return findGlyphIndex(codepoint) != 0;
    }

    // -------------------------------------------------------------------------
    // Vector glyph outline (em-normalized, screen Y-down).
    //
    // Returns a single Path with one subpath per contour (use moveTo to walk
    // them). Coordinates are in em units (1.0 = em), so a glyph above the
    // baseline has Y < 0. Each subpath is closed. Glyphs with no outline
    // (e.g. the space character) return an empty Path without logging.
    // Subpath layout matches stbtt's contour order — for TrueType fonts the
    // outer ring comes first (CCW in font Y-up, CW in our screen Y-down),
    // followed by holes (opposite winding). Path::drawFill() detects this
    // via spatial containment so callers don't need to think about it.
    // -------------------------------------------------------------------------
    Path getGlyphPath(uint32_t codepoint) const {
        Path result;
        if (!loaded_) return result;

        int glyphIndex = findGlyphIndex(codepoint);
        if (glyphIndex == 0) {
            logWarning() << "FontAtlasManager: no glyph for U+" << std::hex
                         << codepoint << std::dec;
            return result;
        }

        if (!fontGlyphRangeFits(&fontInfo_, fontData_.size(), glyphIndex)) {
            internal::reportImportError("Font", "invalid glyph structure");
            return result;
        }
        FontScratchScope scratch(fontData_.size());
        stbtt_vertex* vertices = nullptr;
        const int numVerts = stbtt_GetGlyphShape(&fontInfo_, glyphIndex, &vertices);
        if (numVerts <= 0 || !vertices || scratch.failed()) {
            if (scratch.failed()) internal::reportImportError("Font", "glyph outline workspace could not be allocated");
            if (vertices) stbtt_FreeShape(&fontInfo_, vertices);
            return result;  // valid but empty outline (space etc.)
        }

        const auto freeShape = [&](stbtt_vertex* shape) { stbtt_FreeShape(&fontInfo_, shape); };
        std::unique_ptr<stbtt_vertex, decltype(freeShape)> shape(vertices, freeShape);
        try {
        // stbtt returns vertex coords in font design units, Y-up.
        // Multiply by emScale to get em units (1.0 = em); negate Y for screen Y-down.
        const float emScale = stbtt_ScaleForMappingEmToPixels(&fontInfo_, 1.0f);

        bool subpathOpen = false;
        for (int i = 0; i < numVerts; i++) {
            const stbtt_vertex& v = vertices[i];
            const float x = (float)v.x * emScale;
            const float y = -(float)v.y * emScale;
            switch (v.type) {
                case STBTT_vmove:
                    if (subpathOpen) result.close();
                    result.moveTo(x, y);
                    subpathOpen = true;
                    break;
                case STBTT_vline:
                    result.lineTo(x, y);
                    break;
                case STBTT_vcurve: {
                    // Explicit resolution: Path's adaptive tessellation uses an
                    // absolute tolerance, but our coords are em-normalized
                    // (~1.0 max), so without an explicit count curves collapse
                    // to straight chords. 12 segments is plenty for glyph quads.
                    const float cx = (float)v.cx * emScale;
                    const float cy = -(float)v.cy * emScale;
                    result.quadBezierTo(Vec2{cx, cy}, Vec2{x, y}, 12);
                    break;
                }
                case STBTT_vcubic: {
                    const float cx  = (float)v.cx  * emScale;
                    const float cy  = -(float)v.cy * emScale;
                    const float cx1 = (float)v.cx1 * emScale;
                    const float cy1 = -(float)v.cy1 * emScale;
                    result.bezierTo(Vec3{cx, cy, 0.f}, Vec3{cx1, cy1, 0.f}, Vec3{x, y, 0.f}, 16);
                    break;
                }
            }
        }
        if (subpathOpen) result.close();

        return result;
        } catch (const std::bad_alloc&) {
            internal::reportImportError("Font", "cannot allocate glyph path");
            return Path();
        }
    }

    // Em-normalized horizontal advance for this codepoint (1.0 = em).
    float getGlyphAdvanceEm(uint32_t codepoint) const {
        if (!loaded_) return 0.f;
        int glyphIndex = findGlyphIndex(codepoint);
        if (glyphIndex == 0) return 0.f;
        int advanceWidth = 0, lsb = 0;
        stbtt_GetGlyphHMetrics(&fontInfo_, glyphIndex, &advanceWidth, &lsb);
        const float emScale = stbtt_ScaleForMappingEmToPixels(&fontInfo_, 1.0f);
        return (float)advanceWidth * emScale;
    }

    // -------------------------------------------------------------------------
    // Get texture
    // -------------------------------------------------------------------------
    // The target retains the page, including when Font::clearAtlas/reload drops
    // the cache. Its reserved view becomes valid before any layer is replayed.
    sg_view recordAtlas(size_t index) {
        auto& page = atlases_[index];
        auto& atlas = *page;
        atlas.sealed_ = true;
        atlas.mipmaps_ = wantMipmaps_ && mipsBuilt_;
        if (atlas.textureDirty_ && !atlas.pendingView_.id) {
            atlas.pendingView_ = sg_alloc_view();
        }
        auto& uploads = internal::currentTarget().fontAtlasUploads;
        if (std::find(uploads.begin(), uploads.end(), page) == uploads.end())
            uploads.push_back(page);
        return atlas.getView();
    }

    static void publishAtlas(AtlasState& atlas) {
        if (atlas.textureDirty_) updateAtlasTexture(atlas);
    }

    void scheduleCompaction() { compactRequested_ = true; }
    uint64_t getAtlasGeneration() const { return atlasGeneration_; }
    // Host frame boundary only; CPU-only tests may call this without a GPU.
    void processCompaction();

    size_t getAtlasCount() const { return atlases_.size(); }
    const AtlasState& getAtlas(size_t index) const { return *atlases_[index]; }

    // -------------------------------------------------------------------------
    // Metrics
    // -------------------------------------------------------------------------
    float getLineHeight() const { return ascent_ - descent_ + lineGap_; }
    float getAscent() const { return ascent_; }
    float getDescent() const { return descent_; }

    float getSpaceAdvance() const { return spaceAdvance_; }
    int getFontSize() const { return fontSize_; }

    // -------------------------------------------------------------------------
    // Atlas management
    // -------------------------------------------------------------------------

    // Clear all atlas pages and cached glyphs.
    // Font data and metrics are preserved, so glyphs are re-rasterized on demand.
    void clearAtlas() {
        // Pending target uploads retain their pages through replay.
        atlases_.clear();
        glyphs_.clear();
        ++atlasGeneration_;
        compactRequested_ = false;
        if (loaded_) {
            createNewAtlas();
        }
    }

    // -------------------------------------------------------------------------
    // Memory usage
    // -------------------------------------------------------------------------
    size_t getMemoryUsage() const {
        size_t total = 0;
        for (const auto& atlas : atlases_) {
            total += atlas->pixels_.size();
        }
        return total;
    }

    // Charge retained backing storage, including the initial CPU atlas.
    size_t preparedResourceBytes() const noexcept {
        size_t bytes = fontData_.capacity();
        for (const auto& atlas : atlases_) {
            if (atlas->pixels_.capacity() > SIZE_MAX - bytes) return SIZE_MAX;
            bytes += atlas->pixels_.capacity();
        }
        return bytes;
    }

    size_t getLoadedGlyphCount() const { return glyphs_.size(); }

    // The empty gap the packer leaves after every glyph and below every row, in
    // atlas texels: one value for the whole font (see internal::paddedGlyphQuad),
    // a quarter of the raster line height at the current oversampling.
    int getGlyphGap() const;

private:
    friend struct FontAtlasCompactionTestAccess;
    static constexpr int INITIAL_ATLAS_SIZE = 256;
    static constexpr int GLYPH_PADDING = 2;
    // The gap never lowers raster oversampling or rejects a bitmap that fits.
    static int glyphGap(int size) { return std::max(GLYPH_PADDING, glyphAtlasGap(size)); }
    // Raster line height (ascent - descent) at the current oversampling, plus
    // the prefilter margin, capped at the page size: the base of getGlyphGap().
    // Not the face's bounding box -- one outlier glyph makes that several em
    // wide (Noto Sans JP: 3.9 em), which would inflate every glyph's gap.
    int gapBaseRasterSize() const;
    mutable int cachedGap_ = -1;          // getGlyphGap() for cachedGapOversample_
    mutable int cachedGapOversample_ = 0;
    // Align the raster/UV rectangle's top-left, after the leading padding.
    // Cursor steps round trailing padding up too, preserving mip phase to L4.
    static int alignGlyphOffset(int value) { return (value + 15) & ~15; }

    // Queried at runtime from GPU limits (capped to 8192 for sanity)
    int maxAtlasSize_ = 4096;

    // Font data
    std::vector<uint8_t> fontData_;
    std::optional<std::vector<uint8_t>> emptyFontData_;
    std::optional<std::string> emptyFontName_;
    stbtt_fontinfo fontInfo_ = {};
    int glyphLimit_ = 0;         // glyph indices below this are usable
    int fontSize_ = 0;
    float scale_ = 0;
    float ascent_ = 0;
    float descent_ = 0;
    float lineGap_ = 0;
    float spaceAdvance_ = 0;

    // Atlases
    std::vector<std::shared_ptr<AtlasState>> atlases_;
    bool wantMipmaps_ = true;    // mip chain allowed (opt out via Font::setMipmaps)
    bool mipsBuilt_ = false;     // ...and requested by a consuming draw
    int oversample_ = 1;         // NxN supersampling of the rasterized glyph
    std::string fontName_;       // path, for log messages
    OnceGate pageLimitWarned_;   // load-time page-limit warning, once per font

    // Glyph cache
    std::unordered_map<uint32_t, GlyphInfo> glyphs_;

    uint64_t atlasGeneration_ = 0;
    bool compactRequested_ = false;
    static bool uploadCompactedAtlas(AtlasState& atlas, sg_image& scratch);

    bool loaded_ = false;

    // -------------------------------------------------------------------------
    // Atlas management
    // -------------------------------------------------------------------------
    size_t createNewAtlas();

    bool expandAtlas(size_t atlasIndex) {
        AtlasState& atlas = *atlases_[atlasIndex];
        if (atlas.sealed_ || atlas.frozen_) return false;

        int newWidth = atlas.width_ * 2;
        int newHeight = atlas.height_ * 2;

        // Bound (gpu): glyphs from font files must fit the atlas texture limit. Overflow refuses atlas expansion.
        if (newWidth > maxAtlasSize_ || newHeight > maxAtlasSize_) {
            return false;
        }

        logVerbose() << "FontAtlasManager: expanding atlas " << atlasIndex
                       << " from " << atlas.width_ << "x" << atlas.height_
                       << " to " << newWidth << "x" << newHeight;

        // Create new buffer
        std::vector<uint8_t> newPixels((size_t)newWidth * newHeight, 0);

        // Copy old data
        for (int y = 0; y < atlas.height_; y++) {
            memcpy(newPixels.data() + (size_t)y * newWidth,
                   atlas.pixels_.data() + (size_t)y * atlas.width_,
                   atlas.width_);
        }

        // Update UV coordinates (only for glyphs in this atlas)
        float scaleX = (float)atlas.width_ / newWidth;
        float scaleY = (float)atlas.height_ / newHeight;
        for (auto& pair : glyphs_) {
            GlyphInfo& g = pair.second;
            if (g.atlasIndex_ == atlasIndex) {
                g.u0_ *= scaleX;
                g.u1_ *= scaleX;
                g.v0_ *= scaleY;
                g.v1_ *= scaleY;
            }
        }

        atlas.pixels_ = std::move(newPixels);
        atlas.width_ = newWidth;
        atlas.height_ = newHeight;
        atlas.expanded_ = true;

        // Start filling from top-right corner of new space
        // Old content is in top-left quadrant (newWidth/2 x newHeight/2)
        atlas.currentX_ = newWidth / 2 + alignGlyphOffset(GLYPH_PADDING);
        atlas.currentY_ = alignGlyphOffset(GLYPH_PADDING);
        atlas.rowHeight_ = 0;

        atlas.textureDirty_ = true;

        return true;
    }

    bool addGlyphToAtlas(uint32_t codepoint, GlyphInfo& outInfo) {
        // Render glyph
        int glyphIndex = findGlyphIndex(codepoint);

        if (!fontGlyphRangeFits(&fontInfo_, fontData_.size(), glyphIndex)) {
            internal::reportImportError("Font", "invalid glyph structure");
            return false;
        }
        FontScratchScope metricsScratch(fontData_.size());
        // Get glyph metrics
        int advanceWidth, leftSideBearing;
        stbtt_GetGlyphHMetrics(&fontInfo_, glyphIndex, &advanceWidth, &leftSideBearing);

        // Oversampling: rasterize at oversample_ times the target resolution and
        // box-prefilter back down, so the bilinear fetch at draw time has real
        // sub-pixel detail to interpolate instead of one hard-edged coverage
        // sample. Unlike snapping the quad this survives rotation and scale --
        // there is simply more information in the atlas, whatever the transform.
        // Layout below is in OVERSAMPLED texels; the metrics handed back to the
        // draw path are converted to final pixels at the end.
        //
        // `rs` is the raster scale (texels per final pixel) and `os` the
        // prefilter width. Both start at oversample_; for a glyph larger than
        // the largest page they are lowered below (rs below 1 if needed).
        int   os      = oversample_;
        float rs      = (float)os;
        float osScale = scale_ * rs;

        // Bound (abi): stb's prefilter has eight taps; larger internal oversampling cannot be represented. Overflow rejects the whole glyph and is counted.
        if (!fontGlyphScaleFits(&fontInfo_, glyphIndex, osScale, osScale) || metricsScratch.failed() || os > 8) {
            internal::reportImportError("Font", "glyph metrics exceed the raster backend range");
            return false;
        }
        int x0, y0, x1, y1;
        stbtt_GetGlyphBitmapBox(&fontInfo_, glyphIndex, osScale, osScale, &x0, &y0, &x1, &y1);

        // Zero-width glyphs (like space). Tested on the raw box, before the
        // prefilter margin below -- that margin is nonzero for os > 1 and would
        // make an empty glyph look like it had area.
        if ((x1 - x0) <= 0 || (y1 - y0) <= 0) {
            outInfo.atlasIndex_ = 0;
            outInfo.u0_ = outInfo.v0_ = outInfo.u1_ = outInfo.v1_ = 0;
            outInfo.xoff_ = 0;
            outInfo.yoff_ = 0;
            outInfo.width_ = 0;
            outInfo.height_ = 0;
            outInfo.advance_ = advanceWidth * scale_;
            outInfo.valid_ = true;
            return true;
        }

        // The prefilter is a box of width `os`, which needs os-1 texels of extra
        // room to run out into (stb's own packer reserves exactly the same).
        int glyphWidth  = (x1 - x0) + (os - 1);
        int glyphHeight = (y1 - y0) + (os - 1);

        int paddedWidth = glyphWidth + GLYPH_PADDING;
        int paddedHeight = glyphHeight + GLYPH_PADDING;

        // Checked before any page is created or grown: a glyph whose box does
        // not fit the largest page is rasterized at a lower resolution that
        // fits, and drawn scaled up to its size in final pixels. Integer scales
        // keep the box prefilter; below 1 the glyph is rasterized directly.
        // Bound (gpu): the atlas page size limits file glyphs; at most 32 raster-scale retries downsample them. Overflow marks a still-oversized glyph invalid with a log.
        for (int attempt = 0; attempt < 32 && !fitsLargestPage(paddedWidth, paddedHeight); ++attempt) {
            const float fitW = (float)(maxAtlasSize_ / 2 - alignGlyphOffset(GLYPH_PADDING) - GLYPH_PADDING) / (float)glyphWidth;
            const float fitH = (float)(maxAtlasSize_ - alignGlyphOffset(GLYPH_PADDING) - GLYPH_PADDING) / (float)glyphHeight;
            const float next = rs * std::min(fitW, fitH) * 0.99f;
            if (next >= 1.0f) {
                os = (int)next;
                rs = (float)os;
            } else {
                os = 1;
                rs = next;
            }
            if (!(rs > 0.0f)) break;
            osScale = scale_ * rs;
            stbtt_GetGlyphBitmapBox(&fontInfo_, glyphIndex, osScale, osScale, &x0, &y0, &x1, &y1);
            glyphWidth  = std::max(x1 - x0, 1) + (os - 1);
            glyphHeight = std::max(y1 - y0, 1) + (os - 1);
            paddedWidth = glyphWidth + GLYPH_PADDING;
            paddedHeight = glyphHeight + GLYPH_PADDING;
        }
        // Bound (gpu): a downsampled glyph must fit the atlas page. Overflow marks the glyph invalid with a log and returns false.
        if (!fitsLargestPage(paddedWidth, paddedHeight)) {
            logWarning("Font") << "glyph U+" << std::hex << codepoint << std::dec
                               << " does not fit an atlas page of " << maxAtlasSize_
                               << "x" << maxAtlasSize_ << " texels; it is not drawn";
            outInfo.advance_ = advanceWidth * scale_;
            outInfo.valid_ = false;
            return false;
        }
        if (rs < (float)oversample_) {
            logVerbose("Font") << "glyph U+" << std::hex << codepoint << std::dec
                               << " rasterized at " << rs << " texels per pixel"
                               << " (oversampling " << oversample_ << ")";
        }

        const int gap = getGlyphGap();
        paddedWidth = glyphWidth + gap;
        paddedHeight = glyphHeight + gap;
        // Room a glyph wants before a page's right/bottom edge: half a gap, for
        // the padded quad (internal::paddedGlyphQuad). Only a glyph that fits
        // nowhere with it -- a full-size page that cannot grow -- is placed
        // flush, so the gap never rejects a bitmap that fits.
        int edgeWidth = glyphWidth + gap / 2;
        int edgeHeight = glyphHeight + gap / 2;

        // Find atlas that can fit glyph
        size_t targetAtlas = atlases_.size();
        for (size_t i = 0; i < atlases_.size(); i++) {
            if (tryFitGlyph(i, edgeWidth, edgeHeight)) {
                targetAtlas = i;
                break;
            }
        }

        // If no atlas can fit
        if (targetAtlas == atlases_.size()) {
            // Try expanding last atlas
            if (!atlases_.empty() && expandAtlas(atlases_.size() - 1)) {
                targetAtlas = atlases_.size() - 1;
            } else {
                // A spill closes recorded pages permanently. Never append to a
                // merged page or to the frozen input of a future merge.
                for (auto& page : atlases_) if (page->sealed_) page->frozen_ = true;
                // Create new atlas
                targetAtlas = createNewAtlas();
            }

            // Expand until it fits
            while (!tryFitGlyph(targetAtlas, edgeWidth, edgeHeight)) {
                if (!expandAtlas(targetAtlas)) {
                    if (tryFitGlyph(targetAtlas, glyphWidth, glyphHeight)) {
                        edgeWidth = glyphWidth;
                        edgeHeight = glyphHeight;
                        break;
                    }
                    logWarning() << "FontAtlasManager: cannot fit glyph for U+" << std::hex << codepoint << std::dec;
                    outInfo.valid_ = false;
                    return false;
                }
            }
        }

        AtlasState& atlas = *atlases_[targetAtlas];

        // Move to next row if current row overflows
        if (atlas.currentX_ + edgeWidth > atlas.width_) {
            atlas.currentY_ = alignGlyphOffset(atlas.currentY_ + atlas.rowHeight_);
            atlas.rowHeight_ = 0;

            // After expand, old content occupies top-left quadrant (width/2 x height/2).
            // While in that vertical range, start rows from the right half.
            if (atlas.expanded_ && atlas.currentY_ < atlas.height_ / 2) {
                atlas.currentX_ = atlas.width_ / 2 + alignGlyphOffset(GLYPH_PADDING);
            } else {
                atlas.currentX_ = alignGlyphOffset(GLYPH_PADDING);
            }
        }

        int destX = atlas.currentX_;
        int destY = atlas.currentY_;

        // Render glyph (8bit grayscale). Zero-filled because the prefilter runs
        // out past the rasterized box into the os-1 margin and expects to read
        // background there.
        // Bound (gpu): glyph scratch dimensions must fit the admitted atlas page. Overflow rejects the whole glyph and is counted.
        if (glyphWidth <= 0 || glyphHeight <= 0 ||
            size_t(glyphWidth) > SIZE_MAX / size_t(glyphHeight)) {
            internal::reportImportError("Font", "invalid glyph raster dimensions");
            return false;
        }
        const size_t bitmapBytes = size_t(glyphWidth) * size_t(glyphHeight);
        FontScratchScope scratch(fontData_.size());
        std::vector<uint8_t> glyphBitmap;
        try { glyphBitmap.resize(bitmapBytes, 0); }
        catch (const std::bad_alloc&) { internal::reportImportError("Font", "cannot allocate glyph bitmap"); return false; }

        // Box prefiltering shifts the image by (os-1)/2 oversampled texels;
        // stb reports the compensating offset in final pixels via sub*, which
        // has to be folded into the glyph origin below.
        //
        // That leaves the origin at a non-integer position -- 1/(2*os) of a
        // pixel, so a quarter pixel at os = 2 -- which means the atlas texel
        // grid never quite lands on the screen pixel grid, however carefully
        // grid fit places the baseline. Canceling it (rasterize with the
        // opposite shift, snap the box outward to whole pixels, render into the
        // interior of a larger bitmap so the margin does not move the glyph)
        // was built and measured: with the phase pinned and stepped 0.0..0.9 it
        // was worth +0.5% mean concentration and roughly halved the spread
        // across phases. Not enough to justify the code, which went through
        // three separate sign/offset bugs on the way -- two of which no
        // sharpness metric could see, because a glyph rendered crisply in the
        // wrong place still scores as crisp. Left alone deliberately.
        float subX = 0.0f, subY = 0.0f;
        if (os > 1) {
            stbtt_MakeGlyphBitmapSubpixelPrefilter(&fontInfo_,
                                                   glyphBitmap.data(),
                                                   glyphWidth, glyphHeight,
                                                   glyphWidth,  // stride
                                                   osScale, osScale,
                                                   0.0f, 0.0f,  // no subpixel shift
                                                   os, os,
                                                   &subX, &subY,
                                                   glyphIndex);
        } else {
            stbtt_MakeGlyphBitmap(&fontInfo_,
                                  glyphBitmap.data(),
                                  glyphWidth, glyphHeight,
                                  glyphWidth,  // stride
                                  osScale, osScale,
                                  glyphIndex);
        }

        if (scratch.failed()) {
            internal::reportImportError("Font", "glyph raster workspace could not be allocated");
            return false;
        }

        // Copy to atlas (R8 coverage)
        for (int y = 0; y < glyphHeight; y++) {
            memcpy(atlas.pixels_.data() + (size_t)(destY + y) * atlas.width_ + destX,
                   glyphBitmap.data() + (size_t)y * glyphWidth,
                   glyphWidth);
        }

        // Set glyph info
        outInfo.atlasIndex_ = targetAtlas;
        outInfo.u0_ = (float)destX / atlas.width_;
        outInfo.v0_ = (float)destY / atlas.height_;
        outInfo.u1_ = (float)(destX + glyphWidth) / atlas.width_;
        outInfo.v1_ = (float)(destY + glyphHeight) / atlas.height_;
        // UVs above address oversampled TEXELS; everything the draw path uses is
        // in FINAL pixels, so divide out the oversampling here. This is the only
        // place the two spaces meet -- emitPlacedGlyphsToAtlas needs no changes.
        const float inv = 1.0f / rs;
        outInfo.xoff_ = (float)x0 * inv + subX;
        outInfo.yoff_ = (float)y0 * inv + subY;
        outInfo.width_ = (float)glyphWidth * inv;
        outInfo.height_ = (float)glyphHeight * inv;
        outInfo.advance_ = advanceWidth * scale_;
        outInfo.valid_ = true;

        // Advance cursor
        atlas.currentX_ = alignGlyphOffset(atlas.currentX_ + paddedWidth);
        if (paddedHeight > atlas.rowHeight_) {
            atlas.rowHeight_ = paddedHeight;
        }

        atlas.textureDirty_ = true;
        return true;
    }

    bool tryFitGlyph(size_t atlasIndex, int width, int height) {
        const AtlasState& atlas = *atlases_[atlasIndex];
        if (atlas.frozen_) return false;
        // A recorded page can accept more coverage, but its UV dimensions
        // stay fixed. expandAtlas alone is forbidden after recording.

        // Fits in current row?
        if (atlas.currentX_ + width <= atlas.width_) {
            if (atlas.currentY_ + height <= atlas.height_) {
                return true;
            }
        }

        // Fits in next row?
        int nextY = alignGlyphOffset(atlas.currentY_ + atlas.rowHeight_);
        if (nextY + height <= atlas.height_) {
            // Check if the glyph fits horizontally in the next row
            // (right-half rows are narrower)
            int nextX = alignGlyphOffset(GLYPH_PADDING);
            if (atlas.expanded_ && nextY < atlas.height_ / 2) {
                nextX = atlas.width_ / 2 + alignGlyphOffset(GLYPH_PADDING);
            }
            if (nextX + width <= atlas.width_) {
                return true;
            }
        }

        return false;
    }

    static void updateAtlasTexture(AtlasState& atlas) {
        if (atlas.compacted_) return; // Published once, transactionally at the frame boundary.
        // Called once per page at a consuming target flush. Old views remain
        // immutable for retained recordings and earlier passes in this frame.
        // Defer destruction of existing resources
        if (atlas.textureValid_) {
            internal::deferGpuDestroy(atlas.view_);
            internal::deferGpuDestroy(atlas.texture_);
            atlas.view_ = {};
            atlas.texture_ = {};
            atlas.textureValid_ = false;
        }

        // Immutable snapshots keep earlier passes and retained recordings valid.
        sg_image_desc img_desc = {};
        img_desc.width = atlas.width_;
        img_desc.height = atlas.height_;
        img_desc.pixel_format = SG_PIXELFORMAT_R8;   // coverage, drawn by activeCoverage2D()
        // immutable (default) - can set initial data
        img_desc.data.ptr = atlas.pixels_.data();
        img_desc.data.size = atlas.pixels_.size();

        // Optional mip chain: without it, glyphs minified on screen (far/small
        // text, non-HiDPI displays) alias and shimmer under motion — MSAA can't
        // fix in-texture minification. sokol never auto-generates mipmaps, so we
        // build the chain on the CPU here. Texels hold coverage only (the color
        // comes from the vertex color in the coverage shader), so each mip
        // box-averages coverage; there is no color channel to darken at glyph
        // edges. The size-dependent glyph gap protects small text; very heavy
        // minification can still mix neighboring glyphs.
        std::vector<uint8_t> mipBlob;
        // Both text shaders select the level from the screen-space footprint.
        if (atlas.mipmaps_) {
            size_t mipBytes = atlas.pixels_.size();
            int numMips = 1;
            for (int mw = atlas.width_, mh = atlas.height_; mw > 1 || mh > 1; ) {
                mw = std::max(1, mw / 2);
                mh = std::max(1, mh / 2);
                mipBytes += static_cast<size_t>(mw) * mh;
                ++numMips;
            }
            mipBlob.resize(mipBytes);
            memcpy(mipBlob.data(), atlas.pixels_.data(), atlas.pixels_.size());
            size_t offset = atlas.pixels_.size();
            const uint8_t* prev = mipBlob.data();
            int pw = atlas.width_, ph = atlas.height_;
            img_desc.num_mipmaps = numMips;
            for (int level = 1; level < numMips; ++level) {
                int cw = std::max(1, pw / 2), ch = std::max(1, ph / 2);
                uint8_t* dst = mipBlob.data() + offset;
                for (int y = 0; y < ch; ++y) {
                    for (int x = 0; x < cw; ++x) {
                        int x0 = x * 2, y0 = y * 2;
                        int x1 = std::min(x0 + 1, pw - 1), y1 = std::min(y0 + 1, ph - 1);
                        int a = (prev[y0 * pw + x0] + prev[y0 * pw + x1]
                               + prev[y1 * pw + x0] + prev[y1 * pw + x1] + 2) / 4;
                        dst[static_cast<size_t>(y) * cw + x] = static_cast<uint8_t>(a);
                    }
                }
                prev = dst;
                offset += static_cast<size_t>(cw) * ch;
                pw = cw; ph = ch;
            }
        }
        if (!mipBlob.empty()) img_desc.data = {mipBlob.data(), mipBlob.size()};
        atlas.texture_ = sg_make_image(&img_desc);

        sg_view_desc view_desc = {};
        view_desc.texture.image = atlas.texture_;
        if (sg_query_image_state(atlas.texture_) == SG_RESOURCESTATE_VALID) {
            if (atlas.pendingView_.id) {
                atlas.view_ = atlas.pendingView_;
                atlas.pendingView_ = {};
                sg_init_view(atlas.view_, &view_desc);
            } else {
                atlas.view_ = sg_make_view(&view_desc);
            }
        }

        atlas.textureValid_ = sg_query_image_state(atlas.texture_) == SG_RESOURCESTATE_VALID &&
                              sg_query_view_state(atlas.view_) == SG_RESOURCESTATE_VALID;
        atlas.textureDirty_ = !atlas.textureValid_;
        if (!atlas.textureValid_) {
            internal::deferGpuDestroy(atlas.view_);
            internal::deferGpuDestroy(atlas.texture_);
            atlas.view_ = {};
            atlas.texture_ = {};
            internal::reportImportError("Font", "cannot create glyph atlas texture");
        }
    }
};

// ---------------------------------------------------------------------------
// Shared font cache (singleton)
// ---------------------------------------------------------------------------
class SharedFontCache {
public:
    // One cache per process, defined in tcGlobal.cpp. It keeps every atlas it
    // holds until a Font reloads at another key. Header-inline, each hot reload
    // guest generation filled a cache of its own, and the atlases of every old
    // generation stayed resident, since a guest library is never unloaded (#249).
    static SharedFontCache& getInstance();

    // Get cached font (returns nullptr if not cached)
    std::shared_ptr<FontAtlasManager> get(const FontCacheKey& key) {
        auto it = cache_.find(key);
        if (it != cache_.end()) {
            return it->second;
        }
        return nullptr;
    }

    // Get or create font atlas from file
    std::shared_ptr<FontAtlasManager> getOrCreate(const FontCacheKey& key) {
        auto it = cache_.find(key);
        if (it != cache_.end()) {
            return it->second;
        }

        auto manager = std::make_shared<FontAtlasManager>();
        // Oversampling first, so the load-time page check uses it.
        manager->setOversample(key.oversample);
        manager->setMipmaps(key.mipmaps);
        if (!manager->setup(key.fontPath, key.fontSize, key.faceIndex)) {
            return nullptr;
        }

        cache_[key] = manager;
        return manager;
    }

    // Get or create font atlas from memory (for URL fetched fonts)
    std::shared_ptr<FontAtlasManager> getOrCreateFromMemory(
            const FontCacheKey& key, const uint8_t* data, size_t size) {
        auto it = cache_.find(key);
        if (it != cache_.end()) {
            return it->second;
        }

        auto manager = std::make_shared<FontAtlasManager>();
        // Oversampling first, so the load-time page check uses it.
        manager->setOversample(key.oversample);
        manager->setMipmaps(key.mipmaps);
        if (!manager->setupFromMemory(data, size, key.fontSize, key.faceIndex)) {
            return nullptr;
        }

        cache_[key] = manager;
        return manager;
    }

    // Main only: another load may have published the same key during decode.
    std::shared_ptr<FontAtlasManager> publishPrepared(
            const FontCacheKey& key, std::shared_ptr<FontAtlasManager> candidate);

    // Release specific font
    void release(const FontCacheKey& key) {
        cache_.erase(key);
    }

    // Drop a cached atlas, but only when this cache holds the last reference.
    // Called when a Font reloads at a different key: the cache owns a strong
    // ref and nothing else ever evicts, so without this every size a Font
    // visits stays resident for the process lifetime (a size slider walking
    // 16..40 leaves 25 atlases behind). use_count() == 1 means "only the cache
    // is holding it", so a Font still using this atlas is never freed from
    // under it.
    void releaseIfUnused(const FontCacheKey& key) {
        auto it = cache_.find(key);
        if (it != cache_.end() && it->second.use_count() == 1) {
            cache_.erase(it);
        }
    }

    void compactAtlases() {
        // Failure logging can invoke application listeners that load/release
        // fonts. Keep the visited managers stable across cache rehash/erasure.
        std::vector<std::shared_ptr<FontAtlasManager>> managers;
        try {
            managers.reserve(cache_.size());
            for (const auto& entry : cache_) managers.push_back(entry.second);
        } catch (const std::bad_alloc&) {
            return; // Requests remain pending for the next frame boundary.
        }
        for (auto& manager : managers) manager->processCompaction();
    }

    // Release all
    void clear() {
        cache_.clear();
    }

    // Total memory usage
    size_t getTotalMemoryUsage() const {
        size_t total = 0;
        for (const auto& pair : cache_) {
            total += pair.second->getMemoryUsage();
        }
        return total;
    }

private:
    SharedFontCache() = default;
    std::unordered_map<FontCacheKey, std::shared_ptr<FontAtlasManager>, FontCacheKeyHash> cache_;
};

// The samplers every Font draws with (see Font::initResources). One pair per
// process, defined in tcGlobal.cpp, like the cache above: nothing destroys
// them, so a copy per module made a new pair for each hot reload generation.
struct FontSamplers {
    sg_sampler sharp = {};    // max_lod 0 (1:1 and above)
    sg_sampler mipped = {};   // full chain (minified)
    bool initialized = false;
};
FontSamplers& fontSamplers();

} // namespace internal

// ---------------------------------------------------------------------------
// TrueType font class (user-facing)
// Inheritable: Override to implement custom font system
// ---------------------------------------------------------------------------
class Font {
    struct LoadInput {
        std::string name, path;
        int face = 0;
        bool isDataFile = false;
    };
    struct AsyncState : internal::ResourceLoadState {
        LoadInput input;
        internal::FontCacheKey key;
        std::shared_ptr<internal::FontAtlasManager> candidate;
        float dpi = 1;
        int size = 0, limit = 4096;
        bool unsupportedUrl = false, urlTimeout = false;
        bool cached = false;
        struct NamedFile {
            internal::FontCacheKey key;
            std::shared_ptr<internal::FontAtlasManager> candidate;
            bool cached = false;
        };
        std::vector<std::string> namedUrls;
        std::vector<NamedFile> namedFiles;
        size_t retainedBytes() const noexcept override {
            size_t bytes = candidate && !cached ? candidate->preparedResourceBytes() : 0;
            for (const auto& file : namedFiles)
                if (file.candidate && !file.cached) bytes += file.candidate->preparedResourceBytes();
            return bytes;
        }
        void discardPayload() noexcept override {
            // Cancellation can discard payloads on a worker. Cached atlases may
            // own GPU handles, so leave their uncharged references in the
            // mailbox for main-thread retirement.
            if (!cached || isMainThread()) candidate.reset();
            for (auto& file : namedFiles)
                if (!file.cached || isMainThread()) file.candidate.reset();
        }
#ifdef __EMSCRIPTEN__
        internal::BoundedFontFetch* fetch = nullptr;
        bool fetchComplete = false;
        double deadline = 0;
        std::shared_ptr<AsyncState>* fetchHolder = nullptr;
        int timeoutId = 0;
        std::shared_ptr<AsyncState>* timeoutHolder = nullptr;
#endif
    };
public:
    Font() = default;
    virtual ~Font() { cancelAsync(); }

    // Copies share the committed atlas, start idle and have empty listeners.
    // Copying, assigning or moving a loading resource is unsupported; the destination is not loading.
    Font(const Font& other) { copyCommitted(other); }
    Font& operator=(const Font& other) {
        cancelAsync();
        if (this != &other) copyCommitted(other);
        return *this;
    }
    Font(Font&& other) noexcept {
        moveCommitted(other);
    }
    Font& operator=(Font&& other) noexcept {
        cancelAsync();
        if (this != &other) moveCommitted(other);
        return *this;
    }

    // -------------------------------------------------------------------------
    // Load font
    // -------------------------------------------------------------------------
    // Load a font. `nameOrPath` can be one of:
    //   - A URL (Emscripten only, async load)
    //   - A filesystem path
    //   - A system font name (PostScript or family name) — resolved via
    //     the OS font lookup (as trussc::systemFontPath) when the path doesn't
    //     exist on disk. Lets users write `font.load("HiraginoSans-W3", 24)`
    //     cross-platform. The name opens the face the OS resolves it to,
    //     including a later face of a font collection (.ttc).
    // `faceIndex` picks the face inside a font collection (.ttc / .otc) given
    // as a file or URL; a single font has only face 0. It must be below the
    // number of faces in the file, or the load fails with an error. A system
    // font name uses the face the OS resolves it to instead. The order of the
    // faces is part of the file, so a file and a face index load the same
    // face on every OS; system font names depend on the fonts each OS has.
    // -------------------------------------------------------------------------
    // Oversampling (supersampled glyph rasterization)
    // -------------------------------------------------------------------------
    // Rasterize each glyph N times finer than the target size and box-prefilter
    // it back down, so the bilinear fetch at draw time interpolates real detail.
    // Costs N^2 atlas memory. Unlike rounding glyph positions onto the pixel
    // grid, this keeps working under rotation and scale -- the atlas simply
    // holds more information, whatever the transform does with it.
    //
    // Order-independent by design: calling it after load() re-resolves the
    // atlas rather than silently doing nothing.
    static void setDefaultOversampling(int n) {
        defaultOversample_ = clampOversample(n);
    }
    static int getDefaultOversampling() { return defaultOversample_; }

    Font& setOversampling(int n) {
        cancelAsync();
        n = clampOversample(n);
        if (n == oversample_) return *this;      // nothing to rebuild
        oversample_ = n;
        reresolveAtlas([n](internal::FontCacheKey& k) { k.oversample = n; },
                       "setOversampling");
        detachFallbacks();
        for (auto& face : fallbacks_) face->setOversampling(n);
        for (auto& key : fallbackKeys_) key.oversample = n;
        return *this;
    }
    int getOversampling() const { return oversample_; }

    // Round each baseline to a whole pixel at draw time. With the default
    // Direction::Top the baseline lands at y + halfLeading + ascent. A
    // fractional offset drags every glyph bitmap on the line off the pixel grid -- the horizontal
    // strokes then smear no matter how good the atlas is. Snapping the baseline
    // is what lets the atlas's own alignment reach the screen.
    //
    // Costs nothing: no extra memory, no reload, one round() per line. It also
    // cannot misfire under a transform, because it stands down when the
    // transform is not 1:1 (see fitY).
    //
    // The trade is that a line sits up to half a pixel off the baseline the
    // font declares. Nothing else moves: glyph bitmaps, advances, line widths
    // and the reported metrics are all identical to an unfitted font, so the
    // text occupies the same box and drifts no further than that half pixel no
    // matter how many lines it runs to.
    Font& setGridFit(bool enabled) {
        gridFit_ = enabled;
        return *this;
    }
    bool getGridFit() const { return gridFit_; }

    // Build a mip chain when drawn (on by default). Both text paths select
    // mip levels from the screen-space footprint; false keeps base-only filtering.
    Font& setMipmaps(bool enabled) {
        cancelAsync();
        if (enabled == mipmaps_) return *this;
        mipmaps_ = enabled;
        reresolveAtlas([enabled](internal::FontCacheKey& k) { k.mipmaps = enabled; },
                       "setMipmaps");
        detachFallbacks();
        for (auto& face : fallbacks_) face->setMipmaps(enabled);
        for (auto& key : fallbackKeys_) key.mipmaps = enabled;
        return *this;
    }
    bool getMipmaps() const { return mipmaps_; }

private:
    // Apply an atlas-option change to the cache key and swap in the atlas it
    // now names. Called from the option setters so they are order-independent:
    // a setter that only takes effect when it precedes load() is the kind of
    // trap that leaves a feature quietly doing nothing.
    template <class ApplyToKey>
    void reresolveAtlas(ApplyToKey apply, const char* who) {
        if (!atlasManager_) {                    // picked up by the next load()
            apply(cacheKey_);
            return;
        }
        if (isUrl(cacheKey_.fontPath)) {
            // The bytes live in the async-fetch cache entry, not on disk, so we
            // cannot re-rasterize from here. Record it for the next load().
            logWarning("Font") << who << " on a URL-loaded font takes effect on "
                                         "the next load()";
            apply(cacheKey_);
            return;
        }
        const internal::FontCacheKey previousKey = cacheKey_;
        apply(cacheKey_);
        atlasManager_ = internal::SharedFontCache::getInstance().getOrCreate(cacheKey_);
        internal::SharedFontCache::getInstance().releaseIfUnused(previousKey);
    }

    static float loadDpiScale();

public:
    LoadResult load(const fs::path& nameOrPath, int size, int faceIndex = 0) {
        cancelAsync();
        resetFallbacks();
        // Render glyphs at physical pixel size for sharp text on HiDPI displays.
        // All metrics/drawing are scaled back to logical coordinates.
        dpiScale_ = fallbackDpi_ > 0 ? fallbackDpi_ : loadDpiScale();
        int physicalSize = (int)(size * dpiScale_ + 0.5f);
        logicalSize_ = size;

        // Create the shared samplers if not yet
        initResources();

        // Resolve input to a concrete path (file / URL). A font NAME
        // ("HiraginoSans-W3") is a valid relative fs::path, so both spellings
        // arrive here; the UTF-8 string form is what cache keys and the
        // system-font lookup use. A relative file path resolves via
        // getDataPath, like Image::load; when a file in the data folder and a
        // system font share a name, the data file wins.
        auto input = resolveInput(nameOrPath, internal::resolveLoadPath(nameOrPath), faceIndex);
        const auto& nameStr = input.name;
        const auto& actualPath = input.path;
        const int actualFace = input.face;
        const bool isDataFile = input.isDataFile;

        // What this Font was holding before, so a reload at a different key can
        // hand the previous atlas back to the cache. Note this is deliberately
        // NOT done in ~Font(): a Font constructed and destroyed every frame
        // would then re-rasterize its whole atlas every frame, turning a merely
        // wasteful pattern into a stall. Keeping unreferenced atlases cached is
        // what a cache is for; only a *reload* has a known-dead predecessor.
        const internal::FontCacheKey previousKey = cacheKey_;
        const bool hadAtlas = (atlasManager_ != nullptr);

        cacheKey_.fontPath = actualPath;
        cacheKey_.fontSize = physicalSize;
        cacheKey_.faceIndex = actualFace;
        cacheKey_.oversample = oversample_;
        cacheKey_.mipmaps = mipmaps_;

        // Asyncify may run other app code while a named set is in flight.
        struct ReadinessGuard {
            bool& loading;
            ~ReadinessGuard() { loading = false; }
        } readiness{namedLoading_};
#ifdef __EMSCRIPTEN__
        const auto namedUrls = internal::webFontUrls(nameStr);
        namedLoading_ = namedUrls.size() > 1 && actualPath == namedUrls.front();
#endif
        if (isUrl(actualPath)) {
#ifdef __EMSCRIPTEN__
            // Yield via Asyncify until fetching and decoding have completed.
            auto result = loadFromUrl();
            if (!result) {
                cacheKey_.fontPath.clear();
                if (hadAtlas) internal::SharedFontCache::getInstance().releaseIfUnused(previousKey);
                return result;
            }
#else
            logError() << "Font: URL loading only supported in WebAssembly";
            return LoadResult::fail(LoadError::UnsupportedFormat,
                                    "URL loading only supported in WebAssembly: " + actualPath);
#endif
        } else {
            if (isDataFile) {
                auto entry = internal::checkLoadFile(internal::utf8ToPath(actualPath), "Font");
                if (!entry) {
                    atlasManager_.reset();
                    if (hadAtlas) internal::SharedFontCache::getInstance().releaseIfUnused(previousKey);
                    return entry;
                }
            }
            atlasManager_ = internal::SharedFontCache::getInstance().getOrCreate(cacheKey_);
        }

        // The assignment above dropped this Font's reference to its previous
        // atlas. If nothing else holds it, let the cache go too.
        if (hadAtlas && !(previousKey == cacheKey_)) {
            internal::SharedFontCache::getInstance().releaseIfUnused(previousKey);
        }

        auto result = classifyLoad(atlasManager_ != nullptr, nameStr, actualPath, actualFace);
        if (result) loadNamedFallbacks(nameStr);
        return result;
    }

    // Append a face, at the main font's size. First face containing a glyph wins.
    // Files and native names load synchronously. Web URLs (including known
    // names) start a bounded async load; success means the request was accepted.
    LoadResult addFallback(const fs::path& nameOrPath, int faceIndex = 0) {
        if (isLoading()) {
            const auto request = std::make_pair(nameOrPath, faceIndex);
            if (std::find(pendingFallbacks_.begin(), pendingFallbacks_.end(), request) == pendingFallbacks_.end())
                pendingFallbacks_.push_back(request);
            return LoadResult::success();
        }
        return appendFallback(nameOrPath, faceIndex);
    }

private:
    LoadResult appendFallback(const fs::path& nameOrPath, int faceIndex, bool waitForUrl = false) {
        if (!atlasManager_) return LoadResult::fail(LoadError::Unknown, "load the main font before addFallback");
        const auto input = resolveInput(nameOrPath, internal::resolveLoadPath(nameOrPath), faceIndex);
        auto key = cacheKey_;
        key.fontPath = input.path;
        key.faceIndex = input.face;
        // Idempotent, including in-flight/failed URL requests. No warning is
        // needed for a harmless per-frame repeat. Reload permits a new attempt.
        if (key == cacheKey_ || std::find(fallbackKeys_.begin(), fallbackKeys_.end(), key) != fallbackKeys_.end())
            return LoadResult::success();
        auto face = std::make_shared<Font>();
        face->fallbackDpi_ = dpiScale_;
        face->oversample_ = oversample_;
        face->mipmaps_ = mipmaps_;
#ifdef __EMSCRIPTEN__
        if (isUrl(input.path) && !waitForUrl) {
            face->loadAsync(nameOrPath, logicalSize_, faceIndex);
            fallbacks_.push_back(std::move(face));
            fallbackKeys_.push_back(std::move(key));
            return LoadResult::success();
        }
#endif
        auto result = face->load(nameOrPath, logicalSize_, faceIndex);
        if (result) {
            fallbacks_.push_back(std::move(face));
            fallbackKeys_.push_back(std::move(key));
        }
        return result;
    }

    // Copies share pending child owners so they can observe completion. Detach
    // before a setter changes settings or cancels a child's pending load.
    void detachFallbacks() {
        for (auto& face : fallbacks_)
            if (face.use_count() > 1) face = std::make_shared<Font>(*face);
    }

    void resetFallbacks() {
        fallbacks_.clear();
        fallbackKeys_.clear();
        pendingFallbacks_.clear();
    }

public:

    // Prepare owned font bytes/CPU metrics on a worker. GPU/cache work and
    // onLoad run on main in a later frame; glyphs are still loaded lazily.
    // Calls and resource access are serialized on main. Web without pthreads
    // decodes in a later frame, which may stall that preparation frame.
    // App exit waits for loads still decoding; canceling never waits.
    // Completions are delivered during runApp / runHeadlessApp; in a bare main()
    // without an app run, no completion event fires.
    void loadAsync(const fs::path& nameOrPath, int size, int faceIndex = 0);
    Event<LoadResult> onLoad;
    bool isLoading() const { return async_.loading(); }

private:
    internal::ResourceLoadSlot<AsyncState> async_;
#ifdef __EMSCRIPTEN__
    std::weak_ptr<AsyncState> urlState_;
#endif
    void cancelAsync() {
        namedLoading_ = false;
#ifdef __EMSCRIPTEN__
        if (auto state = urlState_.lock()) {
            state->cancelled.store(true);
            if (state->fetch) finishUrlAsync(state->fetch, false);
        }
        urlState_.reset();
#endif
        async_.cancel();
    }
    void copyCommitted(const Font& other) {
        copySettings(other);
        atlasManager_ = other.atlasManager_;
        cacheKey_ = other.cacheKey_;
        fallbacks_.clear();
        // Pending child loads have their own stable Font/slot owner. Sharing
        // that owner lets copies (including GlyphBatch) observe completion even
        // if the source is destroyed or reloaded. No parent is captured.
        for (const auto& face : other.fallbacks_)
            fallbacks_.push_back(face->isLoading() ? face : std::make_shared<Font>(*face));
        fallbackKeys_ = other.fallbackKeys_;
        pendingFallbacks_.clear();
    }
    void moveCommitted(Font& other) {
        copySettings(other);
        atlasManager_ = std::move(other.atlasManager_);
        cacheKey_ = std::move(other.cacheKey_);
        fallbacks_ = std::move(other.fallbacks_);
        fallbackKeys_ = std::move(other.fallbackKeys_);
        pendingFallbacks_.clear();
    }
    void copySettings(const Font& other) {
        alignH_ = other.alignH_;
        alignV_ = other.alignV_;
        lineHeight_ = other.lineHeight_;
        lineHeightEm_ = other.lineHeightEm_;
        writingMode_ = other.writingMode_;
        tcyDigitMax_ = other.tcyDigitMax_;
        tcyDigitInMode_ = other.tcyDigitInMode_;
        tcyDigitOverflowMode_ = other.tcyDigitOverflowMode_;
        tcyLatinMode_ = other.tcyLatinMode_;
        wrapEnabled_ = other.wrapEnabled_;
        maxLineLength_ = other.maxLineLength_;
        latinHyphenation_ = other.latinHyphenation_;
        hangingPunctuation_ = other.hangingPunctuation_;
        kinsokuLevel_ = other.kinsokuLevel_;
        dpiScale_ = other.dpiScale_;
        fallbackDpi_ = other.fallbackDpi_;
        oversample_ = other.oversample_;
        mipmaps_ = other.mipmaps_;
        gridFit_ = other.gridFit_;
        logicalSize_ = other.logicalSize_;
    }
    static LoadInput resolveInput(const fs::path& nameOrPath, const fs::path& resolvedPath, int faceIndex);
    static LoadResult classifyLoad(bool loaded, const std::string& nameStr,
                                   const std::string& actualPath, int actualFace);
    void applyAsync(AsyncState& ready);
    static bool isUrl(const std::string& path) {
        return path.find("http://") == 0 || path.find("https://") == 0;
    }

#ifdef __EMSCRIPTEN__
    // The C callback owns a heap-held shared State, never a Font*. Mark
    // completion before releasing the streaming backend and its callback holder.
    static void finishUrlAsync(internal::BoundedFontFetch* fetch, bool success);
    static void startUrlAsync(const std::shared_ptr<AsyncState>& state);

    // Context for async font loading
    struct FontLoadContext {
        internal::FontCacheKey key;
        double deadline;
        bool complete = false;
        bool timedOut = false;
    };

    static void onFetchSuccess(internal::BoundedFontFetch* fetch) {
        FontLoadContext* ctx = reinterpret_cast<FontLoadContext*>(fetch->userData);

        // The streaming backend admits the complete response before copying.
        auto atlas = internal::SharedFontCache::getInstance().getOrCreateFromMemory(
            ctx->key,
            reinterpret_cast<const uint8_t*>(fetch->data),
            (size_t)fetch->numBytes
        );

        if (atlas) {
            logNotice("Font") << "Loaded from URL: " << ctx->key.fontPath;
        }

        ctx->complete = true;
    }

    static void onFetchError(internal::BoundedFontFetch* fetch) {
        FontLoadContext* ctx = reinterpret_cast<FontLoadContext*>(fetch->userData);
        // The waiting caller owns closing the stream after recording its result.
        if (ctx->complete) return;
        ctx->timedOut = emscripten_get_now() >= ctx->deadline;
        if (!ctx->timedOut && fetch->status != -1) {
            logError() << "Font: failed to fetch " << ctx->key.fontPath
                         << " (status: " << fetch->status << ")";
        }
        ctx->complete = true;
    }

    LoadResult loadFromUrl() {
        // Check cache first (don't try to load from file)
        const auto key = cacheKey_;
        const auto& url = key.fontPath;
        auto cached = internal::SharedFontCache::getInstance().get(key);
        if (cached) {
            atlasManager_ = cached;
            return LoadResult::success();
        }

        // Start async fetch
        atlasManager_.reset();
        FontLoadContext ctx{key, emscripten_get_now() + internal::webLoadTimeoutMSecs};

        auto* fetch = internal::startBoundedFontFetch(url.c_str(), &ctx,
            internal::webLoadTimeoutMSecs, [](internal::BoundedFontFetch* result, bool success) {
                if (success) onFetchSuccess(result); else onFetchError(result);
            });
        if (fetch) {
            while (!ctx.complete) {
                if (emscripten_get_now() >= ctx.deadline) {
                    ctx.timedOut = true;
                    ctx.complete = true;
                    break;
                }
                emscripten_sleep(10);
            }
            // Abort before the stack context goes away; canceled JS callbacks
            // cannot enter C++ after closeBoundedFontFetch returns.
            internal::closeBoundedFontFetch(fetch);
        }
        if (ctx.timedOut) return internal::reportWebLoadTimeout(internal::utf8ToPath(url), "Font");
        atlasManager_ = internal::SharedFontCache::getInstance().get(key);
        // The caller classifies fetch/decode failure from atlasManager_.
        return LoadResult::success();
    }
#endif

public:

    bool isLoaded() const { return atlasManager_ != nullptr && !namedLoading_; }

    // -------------------------------------------------------------------------
    // Legacy stored alignment (unused by layout; retained until v1.0.0)
    // -------------------------------------------------------------------------
    [[deprecated("Use setTextAlign(h, v) or drawString(text, x, y, h, v) instead. Will be removed in v1.0.0")]]
    void setAlign(Direction h, Direction v) {
        alignH_ = h;
        alignV_ = v;
    }

    [[deprecated("Use setTextAlign(h, v) or drawString(text, x, y, h, v) instead. Will be removed in v1.0.0")]]
    void setAlign(Direction h) {
        alignH_ = h;
    }

    [[deprecated("Use setTextAlign(h, v) or drawString(text, x, y, h, v) instead. Will be removed in v1.0.0")]]
    Direction getAlignH() const { return alignH_; }
    [[deprecated("Use setTextAlign(h, v) or drawString(text, x, y, h, v) instead. Will be removed in v1.0.0")]]
    Direction getAlignV() const { return alignV_; }

    // -------------------------------------------------------------------------
    // Line height settings (spacing for newlines)
    // -------------------------------------------------------------------------
    void setLineHeight(float pixels) {
        lineHeight_ = pixels;
        lineHeightEm_ = 0;
    }

    // Set in em units (1.0 = font's default line height, 1.5 = 1.5x)
    void setLineHeightEm(float multiplier) {
        lineHeight_ = 0;
        lineHeightEm_ = multiplier;
    }

    void resetLineHeight() {
        lineHeight_ = lineHeightEm_ = 0;  // Use font's default line height
    }

    // -------------------------------------------------------------------------
    // Draw string (virtual - customizable in subclass)
    // Uses alignment set by global setTextAlign()
    // -------------------------------------------------------------------------
    virtual void drawString(const std::string& text, float x, float y) const {
        Direction h = ::trussc::internal::getDefaultContext().getTextAlignH();
        Direction v = ::trussc::internal::getDefaultContext().getTextAlignV();
        const std::string wrapped = wrapTextIfEnabled(text);
        if (writingMode_ == WritingMode::VerticalRL) {
            drawStringVerticalInternal(wrapped, x, y, h, v);
        } else {
            drawStringInternal(wrapped, x, y, h, v);
        }
    }

    virtual void drawString(const std::string& text, float x, float y,
                            Direction h, Direction v) const {
        const std::string wrapped = wrapTextIfEnabled(text);
        if (writingMode_ == WritingMode::VerticalRL) {
            drawStringVerticalInternal(wrapped, x, y, h, v);
        } else {
            drawStringInternal(wrapped, x, y, h, v);
        }
    }

    // -------------------------------------------------------------------------
    // Vector glyph outlines (rotation / scaling / animation use cases).
    //
    // getGlyphPath returns a single Path with one subpath per contour
    // (em-normalized, 1.0 = em, screen Y-down, baseline at y=0, pen at x=0).
    // Glyphs with holes like 'O' / '日' / 'あ' have multiple subpaths and
    // render correctly with `path.drawFill()`.
    //
    // getStringPath returns a single Path containing every glyph's contours
    // positioned with the same layout pipeline as drawString — writing mode,
    // alignment, wrap, kinsoku, TCY all apply. Coordinates are in logical
    // pixels relative to (x, y).
    // -------------------------------------------------------------------------
    // Logical-pixel outline bounds, excluding advance and raster/filter padding.
    // Empty ink returns an empty Rect. Half-size is (width / 2, height / 2).
    Rect getGlyphInkBox(uint32_t codepoint) const {
        if (!atlasManager_) return {};
        const Rect box = faceFor(codepoint)->getGlyphInkBox(codepoint);
        const float s = 1.0f / dpiScale_;
        return {box.x * s, box.y * s, box.width * s, box.height * s};
    }

    Path getGlyphPath(uint32_t codepoint) const {
        if (!atlasManager_) return {};
        return faceFor(codepoint)->getGlyphPath(codepoint);
    }

    Path getStringPath(const std::string& text, float x, float y,
                       Direction h, Direction v) const {
        // Choose outside the glyph loop; the single-face specialization uses
        // the original direct atlas accesses without fallback tests.
        if (fallbacks_.empty()) return getStringPathImpl<false>(text, x, y, h, v);
        return getStringPathImpl<true>(text, x, y, h, v);
    }

private:
    template<bool UseFallbacks>
    Path getStringPathImpl(const std::string& text, float x, float y,
                       Direction h, Direction v) const {
        Path result;
        if (!atlasManager_ || text.empty()) return result;

        const float em = (float)logicalSize_;

        forEachGlyph(text, x, y, h, v, [&](const PlacedGlyph& pg) {
            Path glyph = selectFace<UseFallbacks>(pg.codepoint)->getGlyphPath(pg.codepoint);
            if (glyph.empty()) return;

            const float c  = std::cos(pg.rotationCw);
            const float si = std::sin(pg.rotationCw);
            const bool  rotated = (pg.rotationCw != 0.f);

            // Transform the glyph's vertices in place and append each subpath
            // to result as its own subpath (moveTo at every contour start so
            // glyph boundaries and holes survive the merge).
            const size_t nSub = glyph.getNumSubpaths();
            for (size_t si2 = 0; si2 < nSub; ++si2) {
                auto [gs, ge] = glyph.getSubpathRange(si2);
                if (ge - gs == 0) continue;
                bool first = true;
                for (size_t k = gs; k < ge; ++k) {
                    Vec3& vert = glyph.getVertices()[k];
                    float fx = vert.x * em * pg.scaleX + pg.drawX;
                    float fy = vert.y * em            + pg.baselineY;
                    if (rotated) {
                        const float dx = fx - pg.pivotX;
                        const float dy = fy - pg.pivotY;
                        fx = pg.pivotX + c * dx - si * dy;
                        fy = pg.pivotY + si * dx + c * dy;
                    }
                    if (first) { result.moveTo(fx, fy); first = false; }
                    else       { result.lineTo(fx, fy); }
                }
                if (glyph.isSubpathClosed(si2)) result.close();
            }
        });

        return result;
    }

public:

    Path getStringPath(const std::string& text, float x, float y) const {
        Direction h = ::trussc::internal::getDefaultContext().getTextAlignH();
        Direction v = ::trussc::internal::getDefaultContext().getTextAlignV();
        return getStringPath(text, x, y, h, v);
    }

    // -------------------------------------------------------------------------
    // Writing mode (default: Horizontal — existing behavior unchanged)
    // -------------------------------------------------------------------------
    void setWritingMode(WritingMode mode) { writingMode_ = mode; }
    WritingMode getWritingMode() const { return writingMode_; }

    // Tate-chu-yoko (縦中横) for runs of consecutive ASCII digits.
    //   maxDigits == 0   → disabled, every run uses overflowMode
    //   N digits ≤ max   → inMode (e.g. Combine to squeeze digits into one cell)
    //   N digits  > max  → overflowMode (typically Rotate)
    void setTcyDigits(int maxDigits, TcyMode inMode, TcyMode overflowMode) {
        tcyDigitMax_ = maxDigits;
        tcyDigitInMode_ = inMode;
        tcyDigitOverflowMode_ = overflowMode;
    }
    // Tate-chu-yoko for runs of Latin letters (single mode, default Rotate).
    void setTcyLatin(TcyMode mode) { tcyLatinMode_ = mode; }

    TcyMode getTcyLatinMode() const { return tcyLatinMode_; }
    int     getTcyDigitMax() const { return tcyDigitMax_; }

    // -------------------------------------------------------------------------
    // Line wrapping (default: off — existing single-line behavior unchanged).
    // Both writing modes use the same API:
    //   horizontal → maxLineLength is the line width before wrapping
    //   vertical   → maxLineLength is the column height before column-break
    // -------------------------------------------------------------------------
    void  enableWrap(bool enabled)       { wrapEnabled_ = enabled; }
    bool  isWrapEnabled() const          { return wrapEnabled_; }
    void  setMaxLineLength(float length) { maxLineLength_ = length; }
    float getMaxLineLength() const       { return maxLineLength_; }

    // When wrapping a Latin run with no break opportunity inside, insert '-'
    // before the forced break instead of cutting silently. Default: off.
    void setLatinHyphenation(bool enabled) { latinHyphenation_ = enabled; }
    bool getLatinHyphenation() const       { return latinHyphenation_; }

    // CJK kinsoku: when a 行頭禁則 character (、。」』）etc.) would otherwise
    // start a new line, let it hang past the edge of the current line instead.
    // Default: off (plain greedy wrap).
    void setHangingPunctuation(bool enabled) { hangingPunctuation_ = enabled; }
    bool getHangingPunctuation() const       { return hangingPunctuation_; }

    // Which subset of the CJK kinsoku tables to consult during wrap.
    //   Off (default)    — every CJK boundary is breakable, no kinsoku at all
    //   PunctuationOnly  — only 、。, . : ; ? ! ， ． ： ； ？ ！ … ‥ block line-start
    //   Standard         — full table (closing brackets + small kana + sound
    //                       marks + iteration marks + punctuation)
    // Affects both break-opportunity decisions and the hanging-punctuation
    // overflow path (see setHangingPunctuation).
    void         setKinsoku(KinsokuLevel level) { kinsokuLevel_ = level; }
    KinsokuLevel getKinsoku() const             { return kinsokuLevel_; }

    // -------------------------------------------------------------------------
    // Layout abstraction: PlacedGlyph + forEachGlyph*
    //
    // forEachGlyph computes glyph positions for the current writingMode/wrap/
    // kinsoku/TCY settings and invokes visitor once per glyph. The visitor is
    // backend-agnostic — atlas-quad emit, vector Path emit, hit testing, etc.
    // share the same layout pass.
    //
    // PlacedGlyph fields:
    //   codepoint  — final codepoint after vertical-form mapping (e.g. FE10-FE4F)
    //   drawX/Y    — pen position; glyph xoff/yoff are added on top
    //   rotationCw — 0 (upright) or TAU/4 (90° CW) in radians
    //   pivotX/Y   — rotation center (used only when rotationCw != 0)
    //   scaleX     — horizontal scale (1.0 normally, <1 for TCY Combine)
    // -------------------------------------------------------------------------
public:
    struct PlacedGlyph {
        uint32_t codepoint;
        float    drawX;
        float    baselineY;
        float    rotationCw;
        float    pivotX;
        float    pivotY;
        float    scaleX;
    };
    using GlyphVisitor = std::function<void(const PlacedGlyph&)>;

    // Dispatches to horizontal/vertical layout based on writingMode_.
    // Applies wrap preprocessing internally.
    void forEachGlyph(const std::string& text, float x, float y,
                      Direction h, Direction v,
                      const GlyphVisitor& visitor) const {
        forEachGlyphWithMatrix(text, x, y, h, v, visitor, getMatrix());
    }

    // Convenience overload using current alignment settings.
    void forEachGlyph(const std::string& text, float x, float y,
                      const GlyphVisitor& visitor) const {
        Direction h = ::trussc::internal::getDefaultContext().getTextAlignH();
        Direction v = ::trussc::internal::getDefaultContext().getTextAlignV();
        forEachGlyph(text, x, y, h, v, visitor);
    }

    // -------------------------------------------------------------------------
    // Internal drawing implementation
    // -------------------------------------------------------------------------
protected:
    // GlyphBatch supplies its final model without changing the global matrix.
    void forEachGlyphWithMatrix(const std::string& text, float x, float y,
                                Direction h, Direction v, const GlyphVisitor& visitor,
                                const Mat4& matrix) const {
        const std::string wrapped = wrapTextIfEnabled(text);
        if (writingMode_ == WritingMode::VerticalRL) {
            forEachGlyphVertical(wrapped, x, y, h, v, visitor, &matrix);
        } else {
            forEachGlyphHorizontal(wrapped, x, y, h, v, visitor, &matrix);
        }
    }

    // Layout pass for horizontal writing mode. Text is assumed pre-wrapped.
    void forEachGlyphHorizontal(const std::string& text, float x, float y,
                                Direction h, Direction v,
                                const GlyphVisitor& visitor, const Mat4* matrix = nullptr) const {
        // Choose outside the glyph loop; the single-face specialization uses
        // the original direct atlas accesses without fallback tests.
        if (fallbacks_.empty()) return forEachGlyphHorizontalImpl<false>(text, x, y, h, v, visitor, matrix);
        return forEachGlyphHorizontalImpl<true>(text, x, y, h, v, visitor, matrix);
    }

private:
    template<bool UseFallbacks>
    void forEachGlyphHorizontalImpl(const std::string& text, float x, float y,
                                Direction h, Direction v,
                                const GlyphVisitor& visitor, const Mat4* matrix) const {
        if (!atlasManager_ || text.empty()) return;

        // Preload required glyphs (atlas-side); cheap if already cached.
        for (size_t i = 0; i < text.size(); ) {
            uint32_t cp = decodeUTF8(text, i);
            if (cp != '\n' && cp != '\t') {
                selectFace<UseFallbacks>(cp)->getOrLoadGlyph(cp);
            }
        }

        const float s = 1.0f / dpiScale_;

        // Pre-compute per-line widths for horizontal alignment.
        std::vector<float> lineWidths;
        {
            float w = 0;
            for (size_t i = 0; i < text.size(); ) {
                uint32_t cp = decodeUTF8(text, i);
                if (cp == '\n') {
                    lineWidths.push_back(w);
                    w = 0;
                } else if (cp == '\t') {
                    w += atlasManager_->getSpaceAdvance() * s * 4;
                } else {
                    const internal::GlyphInfo* g = selectFace<UseFallbacks>(cp)->getOrLoadGlyph(cp);
                    if (g && g->isValid()) w += g->getAdvance() * s;
                }
            }
            lineWidths.push_back(w);
        }

        auto lineOffsetX = [&](int lineIdx) -> float {
            float lw = (lineIdx < (int)lineWidths.size()) ? lineWidths[lineIdx] : 0;
            switch (h) {
                case Direction::Center: return -lw / 2;
                case Direction::Right:  return -lw;
                default: return 0;
            }
        };

        const float lineH = getLineHeight();
        const float baselineOffset = firstBaselineOffset(lineH * lineWidths.size(), v);

        // Baseline of line n. Accumulated from the anchor, then snapped once --
        // see fitY() for why stepping by a snapped line height is wrong.
        auto baselineOf = [&](int lineIdx) -> float {
            return y + fitY(baselineOffset + lineH * (float)lineIdx, matrix);
        };

        int currentLine = 0;
        float cursorX = x + lineOffsetX(0);
        float cursorY = baselineOf(0);

        for (size_t i = 0; i < text.size(); ) {
            uint32_t cp = decodeUTF8(text, i);
            if (cp == '\n') {
                currentLine++;
                cursorX = x + lineOffsetX(currentLine);
                cursorY = baselineOf(currentLine);
                continue;
            }
            if (cp == '\t') {
                cursorX += atlasManager_->getSpaceAdvance() * s * 4;
                continue;
            }
            const internal::GlyphInfo* g = selectFace<UseFallbacks>(cp)->getOrLoadGlyph(cp);
            if (!g || !g->isValid()) continue;

            visitor(PlacedGlyph{cp, cursorX, cursorY, 0.f, 0.f, 0.f, 1.f});

            cursorX += g->getAdvance() * s;
        }
    }
    // Resolved only for this draw call, after layout has preloaded the glyphs.
    // No selected glyph survives an add/draw or an atlas invalidation.
    struct AtlasPlacedGlyph {
        PlacedGlyph placed;
        internal::FontAtlasManager* face;
        const internal::GlyphInfo* glyph;
    };
    AtlasPlacedGlyph resolvePlacedGlyph(const PlacedGlyph& placed) const {
        auto* face = faceFor(placed.codepoint);
        return {placed, face, face->getOrLoadGlyph(placed.codepoint)};
    }
protected:

    // Unified atlas-quad emit for both horizontal and vertical layouts.
    // Consumes PlacedGlyph stream produced by forEachGlyph*.
    void emitPlacedGlyphsToAtlas(const std::vector<PlacedGlyph>& placed) const {
        if (!atlasManager_ || placed.empty()) return;
        std::vector<AtlasPlacedGlyph> resolved;
        resolved.reserve(placed.size());
        for (const auto& pg : placed) resolved.push_back(resolvePlacedGlyph(pg));
        emitResolvedGlyphsToAtlas(resolved);
    }

private:
    void emitResolvedGlyphsToAtlas(const std::vector<AtlasPlacedGlyph>& placed) const {
        if (!atlasManager_ || placed.empty()) return;

        // Publish all new coverage and enabled mips at the consuming flush.
        for (auto* manager : loadedFaces()) {
            manager->requestMipmaps();
            const sg_sampler sampler = internal::fontSamplers().mipped;

            const float s = 1.0f / dpiScale_;
            const int glyphGap = manager->getGlyphGap();
            const size_t atlasCount = manager->getAtlasCount();

            for (size_t atlasIdx = 0; atlasIdx < atlasCount; ++atlasIdx) {
                const sg_view view = manager->recordAtlas(atlasIdx);
                if (!view.id) continue;

                // Coverage pipeline for the active target (swapchain or FBO): the
                // current blend mode with a shader that reads the R8 atlas's R
                // channel as coverage, including premultiplication when needed.
                internal::loadTemporaryPipeline(internal::activeCoverage2D());
                sgl_enable_texture();
                sgl_texture(view, sampler);

                Color col = getColor();
                sgl_c4f(col.r, col.g, col.b, col.a);

                sgl_begin_quads();

                for (const auto& entry : placed) {
                    if (entry.face != manager) continue;
                    const auto& pg = entry.placed;
                    const auto* g = entry.glyph;
                    if (!g || !g->isValid() || g->getAtlasIndex() != atlasIdx) continue;
                    if (g->getWidth() <= 0 || g->getHeight() <= 0) continue;

                    // Padded quad (see internal::paddedGlyphQuad), UVs back to normalized.
                    const auto& page = manager->getAtlas(atlasIdx);
                    const float aw = (float)page.getWidth(), ah = (float)page.getHeight();
                    const internal::GlyphQuad q = internal::paddedGlyphQuad(*g,
                        pg.drawX + g->getXoff() * s * pg.scaleX, pg.baselineY + g->getYoff() * s,
                        g->getWidth() * s * pg.scaleX, g->getHeight() * s, aw, ah, glyphGap);
                    const float gx = q.x, gy = q.y, gw = q.w, gh = q.h;
                    const float u0 = q.u0 / aw, u1 = q.u1 / aw, v0 = q.v0 / ah, v1 = q.v1 / ah;

                    if (pg.rotationCw == 0.f) {
                        sgl_v2f_t2f(gx,      gy,      u0, v0);
                        sgl_v2f_t2f(gx + gw, gy,      u1, v0);
                        sgl_v2f_t2f(gx + gw, gy + gh, u1, v1);
                        sgl_v2f_t2f(gx,      gy + gh, u0, v1);
                    } else {
                        // Rotate around pivot. Screen Y-down: positive rotationCw
                        // rotates clockwise visually. Specialized for θ=π/2 this
                        // is (px,py) → (cx-(py-cy), cy+(px-cx)) — matches the
                        // original vertical-text emitRotated path.
                        const float c = std::cos(pg.rotationCw);
                        const float si = std::sin(pg.rotationCw);
                        auto rot = [&](float px, float py, float& ox, float& oy) {
                            float dx = px - pg.pivotX;
                            float dy = py - pg.pivotY;
                            ox = pg.pivotX + c * dx - si * dy;
                            oy = pg.pivotY + si * dx + c * dy;
                        };
                        float v0x, v0y, v1x, v1y, v2x, v2y, v3x, v3y;
                        rot(gx,      gy,      v0x, v0y);
                        rot(gx + gw, gy,      v1x, v1y);
                        rot(gx + gw, gy + gh, v2x, v2y);
                        rot(gx,      gy + gh, v3x, v3y);
                        sgl_v2f_t2f(v0x, v0y, u0, v0);
                        sgl_v2f_t2f(v1x, v1y, u1, v0);
                        sgl_v2f_t2f(v2x, v2y, u1, v1);
                        sgl_v2f_t2f(v3x, v3y, u0, v1);
                    }
                }

                sgl_end();
                sgl_disable_texture();
                internal::restoreCurrentPipeline();
            }
        }
    }
protected:


    void drawStringInternal(const std::string& text, float x, float y,
                            Direction h, Direction v) const {
        if (!atlasManager_ || text.empty()) return;

        std::vector<AtlasPlacedGlyph> placed;
        placed.reserve(text.size());
        forEachGlyphHorizontal(text, x, y, h, v,
            [&](const PlacedGlyph& pg) { placed.push_back(resolvePlacedGlyph(pg)); });

        emitResolvedGlyphsToAtlas(placed);
    }

    // -------------------------------------------------------------------------
    // Vertical text drawing (writingMode_ == VerticalRL).
    //
    // Coordinate convention with default alignment (Right, Top):
    //   (x, y) = right-top corner of the first column.
    // Columns flow right→left (Japanese books). Newlines start a new column.
    // ---------------------------------------------------------------------
    enum class VTokKind_ { Single, LatinRun, DigitRun, Newline };
    struct VTok_ {
        VTokKind_ kind;
        std::vector<uint32_t> cps;  // for LatinRun / DigitRun
        uint32_t cp = 0;            // for Single
    };

    // Layout pass for vertical writing mode. Text is assumed pre-wrapped.
    void forEachGlyphVertical(const std::string& text, float x, float y,
                              Direction h, Direction v,
                              const GlyphVisitor& visitor, const Mat4* matrix = nullptr) const {
        layoutVertical(text, x, y, h, v, visitor, matrix, nullptr);
    }

private:
    Rect verticalMetrics(const std::string& text) const {
        Rect bounds(0, 0, 0, 0);
        layoutVertical(wrapTextIfEnabled(text), 0, 0, Direction::Right, Direction::Top,
                       {}, nullptr, &bounds);
        return bounds;
    }

    void layoutVertical(const std::string& text, float x, float y,
                        Direction h, Direction v, const GlyphVisitor& visitor,
                        const Mat4* matrix, Rect* bounds) const {
        // Choose outside the glyph loop; the single-face specialization uses
        // the original direct atlas accesses without fallback tests.
        if (fallbacks_.empty()) return layoutVerticalImpl<false>(text, x, y, h, v, visitor, matrix, bounds);
        return layoutVerticalImpl<true>(text, x, y, h, v, visitor, matrix, bounds);
    }

    template<bool UseFallbacks>
    void layoutVerticalImpl(const std::string& text, float x, float y,
                        Direction h, Direction v, const GlyphVisitor& visitor,
                        const Mat4* matrix, Rect* bounds) const {
        if (!atlasManager_ || text.empty()) return;

        const float s   = 1.0f / dpiScale_;
        const float em  = (float)logicalSize_;

        const float singleAscent = UseFallbacks ? 0.f : getAscent();
        auto ascentFor = [&](uint32_t cp) {
            if constexpr (UseFallbacks) return faceFor(cp)->getAscent() / dpiScale_;
            else return singleAscent;
        };
        const float colSpacing = getLineHeight();
        const float cellH = em;  // CJK vertical advance per cell

        // -------- Tokenize --------
        std::vector<VTok_> toks;
        toks.reserve(text.size());
        for (size_t i = 0; i < text.size(); ) {
            uint32_t cp = decodeUTF8(text, i);
            if (cp == '\n') { toks.push_back({VTokKind_::Newline, {}, 0}); continue; }
            if (cp == '\t') continue;  // ignored in vertical for now
            if (internal::isAsciiDigit(cp)) {
                if (toks.empty() || toks.back().kind != VTokKind_::DigitRun)
                    toks.push_back({VTokKind_::DigitRun, {}, 0});
                toks.back().cps.push_back(cp);
            } else if (internal::isAsciiLetter(cp)) {
                if (toks.empty() || toks.back().kind != VTokKind_::LatinRun)
                    toks.push_back({VTokKind_::LatinRun, {}, 0});
                toks.back().cps.push_back(cp);
            } else {
                toks.push_back({VTokKind_::Single, {}, cp});
            }
        }

        // -------- Preload glyphs (incl. vertical-form variants) --------
        for (auto& t : toks) {
            if (t.kind == VTokKind_::Single) {
                selectFace<UseFallbacks>(t.cp)->getOrLoadGlyph(t.cp);
                uint32_t vcp = internal::getVerticalCodepoint(t.cp);
                if (vcp != 0 && selectFace<UseFallbacks>(vcp)->fontHasGlyph(vcp)) {
                    selectFace<UseFallbacks>(vcp)->getOrLoadGlyph(vcp);
                }
            } else if (t.kind == VTokKind_::LatinRun || t.kind == VTokKind_::DigitRun) {
                for (uint32_t cp : t.cps) selectFace<UseFallbacks>(cp)->getOrLoadGlyph(cp);
            }
        }

        // -------- TCY mode selection per token --------
        auto pickTcy = [&](const VTok_& t) -> TcyMode {
            if (t.kind == VTokKind_::DigitRun) {
                return ((int)t.cps.size() <= tcyDigitMax_) ? tcyDigitInMode_
                                                           : tcyDigitOverflowMode_;
            }
            return tcyLatinMode_;
        };

        // Horizontal layout width of a run (sum of advances).
        auto runHorizWidth = [&](const VTok_& t) -> float {
            float w = 0;
            for (uint32_t cp : t.cps) {
                const internal::GlyphInfo* g = selectFace<UseFallbacks>(cp)->getOrLoadGlyph(cp);
                if (g && g->isValid()) w += g->getAdvance() * s;
            }
            return w;
        };

        // Token vertical advance in its column.
        auto tokAdvance = [&](const VTok_& t) -> float {
            if (t.kind == VTokKind_::Single)   return cellH;
            if (t.kind == VTokKind_::Newline)  return 0;
            const TcyMode m = pickTcy(t);
            switch (m) {
                case TcyMode::Rotate:  return runHorizWidth(t);
                case TcyMode::Upright: return cellH * (float)t.cps.size();
                case TcyMode::Combine: return cellH;
            }
            return cellH;
        };

        // -------- Column-height pass (for vertical alignment) --------
        std::vector<float> colHeights;
        {
            float ch = 0;
            for (const auto& t : toks) {
                if (t.kind == VTokKind_::Newline) {
                    colHeights.push_back(ch);
                    ch = 0;
                } else {
                    ch += tokAdvance(t);
                }
            }
            colHeights.push_back(ch);
        }
        const size_t numCols = colHeights.size();
        if (bounds) {
            // Logical column boxes include the full pitch, just as horizontal
            // line boxes include the full line height, rather than ink bounds.
            const float width = (float)numCols * colSpacing;
            const float height = *std::max_element(colHeights.begin(), colHeights.end());
            *bounds = Rect(-width, 0, width, height);
            return;
        }

        // -------- Horizontal alignment of column block --------
        // Columns are placed right→left; column 0 has its right edge at colX0
        // and each column is one em wide (glyphs center at colX - em/2), with
        // colSpacing between neighboring columns. The block's ink extent is
        // therefore (numCols - 1) * colSpacing + em, from the right edge of
        // column 0 to the left edge of the last column.
        const float totalW = (float)(numCols - 1) * colSpacing + em;
        float colX0;  // right edge x of column 0
        switch (h) {
            case Direction::Right:  colX0 = x; break;
            case Direction::Center: colX0 = x + totalW / 2.f; break;
            case Direction::Left:   colX0 = x + totalW; break;
            default:                colX0 = x; break;
        }

        // Vertical text uses em cells along a column, not horizontal line
        // boxes: getLineHeight() spaces columns across x. Horizontal hhea
        // lineGap/half-leading therefore does not alter these cell anchors.
        auto colYStart = [&](size_t i) -> float {
            const float ch = (i < colHeights.size()) ? colHeights[i] : 0.f;
            switch (v) {
                case Direction::Top:      return y;
                case Direction::Center:   return y - ch / 2.f;
                case Direction::Bottom:   return y - ch;
                case Direction::Baseline: return y;  // treat like Top
                default:                  return y;
            }
        };

        // -------- Layout pass: emit PlacedGlyph per glyph via visitor --------
        size_t colIdx = 0;
        float  colX        = colX0;
        float  colCenterX  = colX - em / 2.f;
        float  colY        = colYStart(0);
        float  colTop      = colY;   // anchor fitY() accumulates from

        // Baseline for an upright glyph whose cell starts at cellTop. Snapped
        // once, from the top of the column -- see fitY().
        //
        // Rotated glyphs are left alone: their baseline runs vertically after
        // the rotation, so moving baselineY moves them ACROSS the column rather
        // than along it, and grid fit has nothing to say about that axis.
        auto uprightBaseline = [&](float cellTop, uint32_t cp) -> float {
            return colTop + fitY(cellTop - colTop + ascentFor(cp), matrix);
        };

        for (const auto& t : toks) {
            if (t.kind == VTokKind_::Newline) {
                colIdx++;
                colX       -= colSpacing;
                colCenterX  = colX - em / 2.f;
                colY        = colYStart(colIdx);
                colTop      = colY;
                continue;
            }

            if (t.kind == VTokKind_::Single) {
                const uint32_t cp = t.cp;
                const internal::VertOrient vo = internal::getVerticalOrientation(cp);
                const uint32_t vcp = internal::getVerticalCodepoint(cp);
                const bool hasVert = (vcp != 0 && selectFace<UseFallbacks>(vcp)->fontHasGlyph(vcp));

                if (vo == internal::VertOrient::U
                    || (vo == internal::VertOrient::Tu)
                    || (vo == internal::VertOrient::Tr && hasVert)) {
                    // Upright path.
                    const uint32_t useCp = hasVert ? vcp : cp;
                    const internal::GlyphInfo* g = selectFace<UseFallbacks>(useCp)->getOrLoadGlyph(useCp);
                    if (g && g->isValid()) {
                        float drawX = colCenterX - g->getAdvance() * s / 2.f;
                        float baselineY = uprightBaseline(colY, useCp);
                        // Fallback offset for Tu without vertical form.
                        if (vo == internal::VertOrient::Tu && !hasVert) {
                            internal::VertOffset off = internal::getVerticalPunctOffset(cp);
                            drawX     += off.dx * em;
                            baselineY += off.dy * em;
                        }
                        visitor(PlacedGlyph{useCp, drawX, baselineY, 0.f, 0.f, 0.f, 1.f});
                    }
                } else {
                    // Rotate 90° CW around cell center.
                    const internal::GlyphInfo* g = selectFace<UseFallbacks>(cp)->getOrLoadGlyph(cp);
                    if (g && g->isValid()) {
                        float cx = colCenterX;
                        float cy = colY + cellH / 2.f;
                        float drawX = cx - g->getAdvance() * s / 2.f;
                        float baselineY = cy - em / 2.f + ascentFor(cp);
                        visitor(PlacedGlyph{cp, drawX, baselineY, QUARTER_TAU, cx, cy, 1.f});
                    }
                }
                colY += cellH;
                continue;
            }

            // ---- LatinRun / DigitRun ----
            const TcyMode m = pickTcy(t);
            const float rw = runHorizWidth(t);
            switch (m) {
                case TcyMode::Rotate: {
                    float cx = colCenterX;
                    float cy = colY + rw / 2.f;
                    float cursorX   = cx - rw / 2.f;
                    for (uint32_t cp : t.cps) {
                        float baselineY = cy - em / 2.f + ascentFor(cp);
                        const internal::GlyphInfo* g = selectFace<UseFallbacks>(cp)->getOrLoadGlyph(cp);
                        if (!g || !g->isValid()) continue;
                        visitor(PlacedGlyph{cp, cursorX, baselineY, QUARTER_TAU, cx, cy, 1.f});
                        cursorX += g->getAdvance() * s;
                    }
                    colY += rw;
                    break;
                }
                case TcyMode::Upright: {
                    for (uint32_t cp : t.cps) {
                        const internal::GlyphInfo* g = selectFace<UseFallbacks>(cp)->getOrLoadGlyph(cp);
                        if (g && g->isValid()) {
                            float drawX = colCenterX - g->getAdvance() * s / 2.f;
                            float baselineY = uprightBaseline(colY, cp);
                            visitor(PlacedGlyph{cp, drawX, baselineY, 0.f, 0.f, 0.f, 1.f});
                        }
                        colY += cellH;
                    }
                    break;
                }
                case TcyMode::Combine: {
                    // Fit run horizontally into one em cell with x-scale only.
                    const float xscale = (rw > em) ? em / rw : 1.f;
                    const float scaledW = rw * xscale;
                    const float cellLeft = colCenterX - em / 2.f;
                    float cursorX = cellLeft + (em - scaledW) / 2.f;
                    for (uint32_t cp : t.cps) {
                        float baselineY = uprightBaseline(colY, cp);
                        const internal::GlyphInfo* g = selectFace<UseFallbacks>(cp)->getOrLoadGlyph(cp);
                        if (!g || !g->isValid()) continue;
                        visitor(PlacedGlyph{cp, cursorX, baselineY, 0.f, 0.f, 0.f, xscale});
                        cursorX += g->getAdvance() * s * xscale;
                    }
                    colY += cellH;
                    break;
                }
            }
        }
    }

protected:
    void drawStringVerticalInternal(const std::string& text, float x, float y,
                                    Direction h, Direction v) const {
        if (!atlasManager_ || text.empty()) return;

        std::vector<AtlasPlacedGlyph> placed;
        placed.reserve(text.size());
        forEachGlyphVertical(text, x, y, h, v,
            [&](const PlacedGlyph& pg) { placed.push_back(resolvePlacedGlyph(pg)); });

        emitResolvedGlyphsToAtlas(placed);
    }

    // -------------------------------------------------------------------------
    // Kinsoku-level-gated table lookups. When kinsokuLevel_ == Off, both return
    // false unconditionally (Latin word integrity in isBreakable still applies,
    // because that's a separate Latin-wrap rule, not kinsoku).
    // -------------------------------------------------------------------------
    bool kinsokuLineStart(uint32_t cp) const {
        switch (kinsokuLevel_) {
            case KinsokuLevel::Off:             return false;
            case KinsokuLevel::PunctuationOnly: return internal::isPunctuationOnlyLineStart(cp);
            case KinsokuLevel::Standard:        return internal::isLineStartProhibited(cp);
        }
        return false;
    }
    bool kinsokuLineEnd(uint32_t cp) const {
        switch (kinsokuLevel_) {
            case KinsokuLevel::Off:             return false;
            case KinsokuLevel::PunctuationOnly: return false;  // no opening bracket subset for puncts-only
            case KinsokuLevel::Standard:        return internal::isLineEndProhibited(cp);
        }
        return false;
    }

    // -------------------------------------------------------------------------
    // Line wrap preprocessing — inserts '\n' (and '-' for hyphenation) into the
    // input string so the rest of the pipeline keeps using the simple hard-newline
    // logic it already has. Returns the input unchanged when wrap is disabled
    // or maxLineLength <= 0.
    // -------------------------------------------------------------------------
    std::string wrapTextHorizontal(const std::string& text) const {
        // Choose outside the glyph loop; the single-face specialization uses
        // the original direct atlas accesses without fallback tests.
        if (fallbacks_.empty()) return wrapTextHorizontalImpl<false>(text);
        return wrapTextHorizontalImpl<true>(text);
    }

private:
    template<bool UseFallbacks>
    std::string wrapTextHorizontalImpl(const std::string& text) const {
        if (!wrapEnabled_ || maxLineLength_ <= 0 || !atlasManager_) return text;

        const float s = 1.0f / dpiScale_;
        const float spaceAdv = atlasManager_->getSpaceAdvance() * s;

        // Decode all codepoints with byte ranges and per-glyph advances.
        struct Cp { uint32_t cp; size_t byteStart; size_t byteEnd; float advance; };
        std::vector<Cp> cps;
        cps.reserve(text.size());
        for (size_t i = 0; i < text.size(); ) {
            size_t before = i;
            uint32_t cp = decodeUTF8(text, i);
            float adv = 0;
            if (cp != '\n') {
                if (cp == '\t') adv = spaceAdv * 4;
                else {
                    const internal::GlyphInfo* g = selectFace<UseFallbacks>(cp)->getOrLoadGlyph(cp);
                    adv = (g && g->isValid()) ? g->getAdvance() * s : 0;
                }
            }
            cps.push_back({cp, before, i, adv});
        }

        auto emitRange = [&](size_t from, size_t to, std::string& out) {
            if (from >= to || from >= cps.size()) return;
            size_t lastIdx = (to <= cps.size()) ? to - 1 : cps.size() - 1;
            size_t bs = cps[from].byteStart;
            size_t be = cps[lastIdx].byteEnd;
            out.append(text, bs, be - bs);
        };

        // "Can we break the line immediately AFTER cps[i]?"
        auto isBreakable = [&](size_t i) -> bool {
            if (i + 1 >= cps.size()) return false;
            uint32_t a = cps[i].cp;
            uint32_t b = cps[i + 1].cp;
            if (b == '\n') return false;            // hard newline handled separately
            if (a == ' ' || a == '\t') return true; // after whitespace
            if (a == '-') return true;              // after hyphen
            const bool aCjk = internal::isCjkChar(a);
            const bool bCjk = internal::isCjkChar(b);
            if (aCjk || bCjk) {
                if (kinsokuLineEnd(a)) return false;   // can't end on opener (when kinsoku active)
                if (kinsokuLineStart(b)) return false; // can't start on kinsoku
                return true;
            }
            return false;
        };

        std::string out;
        out.reserve(text.size() + text.size() / 8);
        size_t lineStart = 0;
        while (lineStart < cps.size()) {
            // Pass-through leading hard newline
            if (cps[lineStart].cp == '\n') {
                out += '\n';
                ++lineStart;
                continue;
            }

            float  width = 0;
            size_t lastBreak = std::string::npos;
            size_t i = lineStart;
            bool   wrapped = false;

            while (i < cps.size()) {
                if (cps[i].cp == '\n') {
                    emitRange(lineStart, i, out);
                    out += '\n';
                    lineStart = i + 1;
                    wrapped = true;
                    break;
                }
                const float nextW = width + cps[i].advance;
                if (nextW > maxLineLength_ && i > lineStart) {
                    // Kinsoku hanging: 行頭禁則 chars at the break point ride on
                    // the current line even though they overflow. Sweep across
                    // runs (e.g. ）。 or 」」) so consecutive prohibited chars
                    // hang together — otherwise the second one wraps alone.
                    if (hangingPunctuation_ && kinsokuLineStart(cps[i].cp)) {
                        size_t hangEnd = i + 1;
                        while (hangEnd < cps.size()
                               && cps[hangEnd].cp != '\n'
                               && kinsokuLineStart(cps[hangEnd].cp)) {
                            ++hangEnd;
                        }
                        emitRange(lineStart, hangEnd, out);
                        if (hangEnd < cps.size()) out += '\n';
                        lineStart = hangEnd;
                        wrapped = true;
                        break;
                    }
                    if (lastBreak != std::string::npos) {
                        const size_t breakAt = lastBreak + 1;
                        emitRange(lineStart, breakAt, out);
                        out += '\n';
                        lineStart = breakAt;
                    } else {
                        // No break opportunity — forced break before cps[i].
                        emitRange(lineStart, i, out);
                        if (latinHyphenation_) out += '-';
                        out += '\n';
                        lineStart = i;
                    }
                    wrapped = true;
                    break;
                }
                width = nextW;
                if (isBreakable(i)) lastBreak = i;
                ++i;
            }

            if (!wrapped) {
                emitRange(lineStart, cps.size(), out);
                lineStart = cps.size();
            }
        }
        return out;
    }
protected:


    // Vertical wrap: maxLineLength is the column-height budget. Tokenize the
    // same way drawStringVerticalInternal does (so per-token vertical advance
    // matches the actual layout: CJK = em, Latin/Digit runs depend on TcyMode),
    // then greedy-wrap by inserting '\n' between tokens.
    std::string wrapTextVertical(const std::string& text) const {
        // Choose outside the glyph loop; the single-face specialization uses
        // the original direct atlas accesses without fallback tests.
        if (fallbacks_.empty()) return wrapTextVerticalImpl<false>(text);
        return wrapTextVerticalImpl<true>(text);
    }

private:
    template<bool UseFallbacks>
    std::string wrapTextVerticalImpl(const std::string& text) const {
        if (!wrapEnabled_ || maxLineLength_ <= 0 || !atlasManager_) return text;

        const float s = 1.0f / dpiScale_;
        const float em = (float)logicalSize_;
        const float cellH = em;

        enum class TK { Single, Latin, Digit, NL };
        struct Tok { TK kind; size_t byteStart; size_t byteEnd; float advance; };
        std::vector<Tok> toks;
        toks.reserve(text.size());

        // ---- Tokenize ----
        for (size_t i = 0; i < text.size(); ) {
            size_t before = i;
            uint32_t cp = decodeUTF8(text, i);
            if (cp == '\n') { toks.push_back({TK::NL, before, i, 0}); continue; }
            if (cp == '\t') continue;
            if (internal::isAsciiDigit(cp)) {
                if (!toks.empty() && toks.back().kind == TK::Digit)
                    toks.back().byteEnd = i;
                else
                    toks.push_back({TK::Digit, before, i, 0});
                continue;
            }
            if (internal::isAsciiLetter(cp)) {
                if (!toks.empty() && toks.back().kind == TK::Latin)
                    toks.back().byteEnd = i;
                else
                    toks.push_back({TK::Latin, before, i, 0});
                continue;
            }
            toks.push_back({TK::Single, before, i, 0});
        }

        auto runHorizWidth = [&](const Tok& t) -> float {
            float w = 0;
            for (size_t bi = t.byteStart; bi < t.byteEnd; ) {
                uint32_t cp = decodeUTF8(text, bi);
                const internal::GlyphInfo* g = selectFace<UseFallbacks>(cp)->getOrLoadGlyph(cp);
                if (g && g->isValid()) w += g->getAdvance() * s;
            }
            return w;
        };
        auto runCount = [&](const Tok& t) -> int {
            int n = 0;
            for (size_t bi = t.byteStart; bi < t.byteEnd; ) {
                decodeUTF8(text, bi);
                ++n;
            }
            return n;
        };
        auto firstCp = [&](const Tok& t) -> uint32_t {
            size_t bi = t.byteStart;
            if (bi >= text.size()) return 0;
            return decodeUTF8(text, bi);
        };

        // ---- Per-token vertical advance ----
        for (auto& t : toks) {
            switch (t.kind) {
                case TK::NL:     t.advance = 0;     break;
                case TK::Single: t.advance = cellH; break;
                case TK::Latin: {
                    const int n = runCount(t);
                    switch (tcyLatinMode_) {
                        case TcyMode::Rotate:  t.advance = runHorizWidth(t); break;
                        case TcyMode::Upright: t.advance = cellH * (float)n; break;
                        case TcyMode::Combine: t.advance = cellH;            break;
                    }
                    break;
                }
                case TK::Digit: {
                    const int n = runCount(t);
                    const TcyMode m = (n <= tcyDigitMax_) ? tcyDigitInMode_
                                                         : tcyDigitOverflowMode_;
                    switch (m) {
                        case TcyMode::Rotate:  t.advance = runHorizWidth(t); break;
                        case TcyMode::Upright: t.advance = cellH * (float)n; break;
                        case TcyMode::Combine: t.advance = cellH;            break;
                    }
                    break;
                }
            }
        }

        auto isBreakableAfter = [&](size_t i) -> bool {
            if (i + 1 >= toks.size()) return false;
            const Tok& a = toks[i];
            const Tok& b = toks[i + 1];
            if (a.kind == TK::NL || b.kind == TK::NL) return false;
            if (a.kind == TK::Single && kinsokuLineEnd(firstCp(a))) return false;
            if (b.kind == TK::Single && kinsokuLineStart(firstCp(b))) return false;
            return true;
        };

        auto emitTokRange = [&](size_t from, size_t to, std::string& out) {
            if (from >= to || from >= toks.size()) return;
            if (to > toks.size()) to = toks.size();
            size_t bs = toks[from].byteStart;
            size_t be = toks[to - 1].byteEnd;
            if (bs < be) out.append(text, bs, be - bs);
        };

        // ---- Greedy column wrap ----
        std::string out;
        out.reserve(text.size() + text.size() / 8);
        size_t colStart = 0;
        while (colStart < toks.size()) {
            if (toks[colStart].kind == TK::NL) {
                out += '\n';
                ++colStart;
                continue;
            }
            float  height = 0;
            size_t lastBreak = std::string::npos;
            size_t i = colStart;
            bool   wrapped = false;
            while (i < toks.size()) {
                if (toks[i].kind == TK::NL) {
                    emitTokRange(colStart, i, out);
                    out += '\n';
                    colStart = i + 1;
                    wrapped = true;
                    break;
                }
                const float nextH = height + toks[i].advance;
                if (nextH > maxLineLength_ && i > colStart) {
                    if (hangingPunctuation_
                        && toks[i].kind == TK::Single
                        && kinsokuLineStart(firstCp(toks[i]))) {
                        // Sweep over consecutive 行頭禁則 chars so e.g. ）。
                        // stays together at the column edge.
                        size_t hangEnd = i + 1;
                        while (hangEnd < toks.size()
                               && toks[hangEnd].kind == TK::Single
                               && kinsokuLineStart(firstCp(toks[hangEnd]))) {
                            ++hangEnd;
                        }
                        emitTokRange(colStart, hangEnd, out);
                        if (hangEnd < toks.size()) out += '\n';
                        colStart = hangEnd;
                        wrapped = true;
                        break;
                    }
                    if (lastBreak != std::string::npos) {
                        const size_t breakAt = lastBreak + 1;
                        emitTokRange(colStart, breakAt, out);
                        out += '\n';
                        colStart = breakAt;
                    } else {
                        emitTokRange(colStart, i, out);
                        out += '\n';
                        colStart = i;
                    }
                    wrapped = true;
                    break;
                }
                height = nextH;
                if (isBreakableAfter(i)) lastBreak = i;
                ++i;
            }
            if (!wrapped) {
                emitTokRange(colStart, toks.size(), out);
                colStart = toks.size();
            }
        }
        return out;
    }
protected:


    std::string wrapTextIfEnabled(const std::string& text) const {
        if (!wrapEnabled_) return text;
        return (writingMode_ == WritingMode::VerticalRL)
            ? wrapTextVertical(text)
            : wrapTextHorizontal(text);
    }

public:
    // -------------------------------------------------------------------------
    // Metrics (virtual - customizable in subclass)
    // -------------------------------------------------------------------------
    virtual float getWidth(const std::string& text) const {
        if (fallbacks_.empty()) return getWidthImpl<false>(text);
        return getWidthImpl<true>(text);
    }

private:
    template<bool UseFallbacks>
    float getWidthImpl(const std::string& text) const {
        if (writingMode_ == WritingMode::VerticalRL) return verticalMetrics(text).width;
        if (!atlasManager_) return 0;

        const std::string src = wrapTextIfEnabled(text);

        float width = 0;
        float maxWidth = 0;
        const float s = 1.0f / dpiScale_;

        for (size_t i = 0; i < src.size(); ) {
            uint32_t codepoint = decodeUTF8(src, i);

            if (codepoint == '\n') {
                if (width > maxWidth) maxWidth = width;
                width = 0;
                continue;
            }
            if (codepoint == '\t') {
                width += atlasManager_->getSpaceAdvance() * s * 4;
                continue;
            }

            const internal::GlyphInfo* g = selectFace<UseFallbacks>(codepoint)->getOrLoadGlyph(codepoint);
            if (g && g->isValid()) {
                width += g->getAdvance() * s;
            }
        }

        return (width > maxWidth) ? width : maxWidth;
    }

public:

    // Kept for backward compatibility
    [[deprecated("Use getWidth() instead. Will be removed in v1.0.0")]]
    float stringWidth(const std::string& text) const { return getWidth(text); }

    virtual float getHeight(const std::string& text) const {
        if (writingMode_ == WritingMode::VerticalRL) return verticalMetrics(text).height;
        if (!atlasManager_) return 0;

        const std::string src = wrapTextIfEnabled(text);
        int lines = 1;
        for (char c : src) {
            if (c == '\n') lines++;
        }
        return getLineHeight() * lines;
    }

    // Logical text box; vertical columns extend left of a Right/Top anchor.
    virtual Rect getBBox(const std::string& text) const {
        if (writingMode_ == WritingMode::VerticalRL) return verticalMetrics(text);
        return Rect(0, 0, getWidth(text), getHeight(text));
    }

    virtual float getLineHeight() const {
        if (lineHeight_ > 0) return lineHeight_;
        return getDefaultLineHeight() * (lineHeightEm_ > 0 ? lineHeightEm_ : 1.f);
    }

    // Get font's default line height (unaffected by setLineHeight)
    float getDefaultLineHeight() const {
        return fallbackMetrics().height;
    }

    virtual float getAscent() const {
        return fallbackMetrics().ascent;
    }

    virtual float getDescent() const {
        return fallbackMetrics().descent;
    }

    int getSize() const {
        return logicalSize_;
    }

protected:
    // ---- Grid fit (draw path) -----------------------------------------------
    // Whether snapping a baseline to a whole model unit actually puts it on the
    // pixel grid. Rounding happens in MODEL space, so it only lands while one
    // model unit is one device pixel. Under any other scale it does the
    // opposite of its job: a snapped baseline at, say, y = 13 sits at 6.5
    // device pixels when drawn at scale 0.5 -- the worst possible phase, on
    // every line, in every frame, instead of the uniformly distributed phase an
    // unsnapped baseline gives. That is not a rounding-error-level effect;
    // measured on Helvetica at scale 0.5 it costs up to 13% of the energy
    // concentration it wins back at 1:1. So grid fit stands down off 1:1.
    bool gridFitLands() const {
        if (!gridFit_) return false;
        return std::fabs(::trussc::internal::getDefaultContext().getScale() * internal::targetPixelScale() - 1.0f) < 0.01f;
    }

    bool gridFitLands(const Mat4& matrix) const {
        const auto& m = matrix.m;
        const float sx = std::sqrt(m[0]*m[0] + m[4]*m[4] + m[8]*m[8]);
        const float sy = std::sqrt(m[1]*m[1] + m[5]*m[5] + m[9]*m[9]);
        const float scale = std::max(sx, sy);
        return gridFit_ && std::fabs((scale > 0 ? scale : 1) * internal::targetPixelScale() - 1) < 0.01f;
    }

    // Snap a baseline offset to the pixel grid.
    //
    // Callers must pass the offset ACCUMULATED from the anchor (first baseline
    // offset + n * lineHeight), not a per-line delta, and must round once. Rounding the
    // line height instead and stepping by it would compound: at lineHeight
    // 11.66 the block would run 0, 12, 24, 36 and end a whole pixel below where
    // the text is supposed to be. Accumulating first gives 0, 12, 23, 35 --
    // every baseline on the grid AND the block never more than half a pixel
    // from its true height, however many lines it runs to.
    //
    // The offset is snapped rather than the final position so that a caller
    // animating y still gets smooth sub-pixel motion instead of whole-pixel
    // judder; what is fixed is the spacing within the block.
    float fitY(float offsetFromAnchor, const Mat4* matrix = nullptr) const {
        return (matrix ? gridFitLands(*matrix) : gridFitLands()) ? std::round(offsetFromAnchor) : offsetFromAnchor;
    }

    // -------------------------------------------------------------------------
    // Alignment offset calculation (available to subclasses)
    // -------------------------------------------------------------------------
    Vec2 calcAlignOffset(const std::string& text, Direction h, Direction v) const {
        float offsetX = 0;
        float offsetY = 0;

        // Horizontal offset
        float w = getWidth(text);
        switch (h) {
            case Direction::Left:   offsetX = 0; break;
            case Direction::Center: offsetX = -w / 2; break;
            case Direction::Right:  offsetX = -w; break;
            default: break;
        }

        // Offset of the glyph metric box's top; subclasses add ascent to
        // obtain the first baseline, as in the horizontal draw path.
        offsetY = firstBaselineOffset(getHeight(text), v) - getAscent();

        return Vec2(offsetX, offsetY);
    }

    // Settings (protected - accessible to subclasses)
    Direction alignH_ = Direction::Left;
    Direction alignV_ = Direction::Top;
    float lineHeight_ = 0;    // Positive logical-pixel override
    float lineHeightEm_ = 0;  // Positive multiplier of current default line height

    // Vertical writing settings (default = horizontal, no behavior change)
    WritingMode writingMode_         = WritingMode::Horizontal;
    int         tcyDigitMax_         = 0;                // 0 → disabled
    TcyMode     tcyDigitInMode_      = TcyMode::Combine; // digit count ≤ max
    TcyMode     tcyDigitOverflowMode_= TcyMode::Rotate;  // digit count >  max
    TcyMode     tcyLatinMode_        = TcyMode::Rotate;  // Latin letter runs

    // Line wrap settings (default = off, no behavior change)
    bool         wrapEnabled_        = false;            // master toggle
    float        maxLineLength_      = 0;                // pixels; horizontal: line width, vertical: column height
    bool         latinHyphenation_   = false;            // insert '-' on forced Latin mid-word break
    bool         hangingPunctuation_ = false;            // CJK kinsoku — let prohibited line-start chars hang past edge
    KinsokuLevel kinsokuLevel_       = KinsokuLevel::Off;// which subset of kinsoku tables to consult

public:
    // -------------------------------------------------------------------------
    // Memory info
    // -------------------------------------------------------------------------
    size_t getMemoryUsage() const {
        size_t bytes = 0;
        for (auto* face : loadedFaces()) bytes += face->getMemoryUsage();
        return bytes;
    }

    // Alias for clarity
    size_t getAtlasMemoryUsage() const { return getMemoryUsage(); }

    // Schedule frozen-page merging after all rendering targets have flushed.
    void compactAtlas() {
        for (auto* face : loadedFaces()) face->scheduleCompaction();
    }

    // Clear atlas pages (glyphs re-rasterized on next draw)
    void clearAtlas() {
        cancelAsync();
        pendingFallbacks_.clear();
        for (auto* face : loadedFaces()) face->clearAtlas();
    }

    // Atlas page access (for debug visualization)
    size_t getAtlasCount() const {
        size_t count = 0;
        for (auto* face : loadedFaces()) count += face->getAtlasCount();
        return count;
    }

    const internal::AtlasState* getAtlas(size_t index) const {
        for (auto* face : loadedFaces()) {
            if (index < face->getAtlasCount()) return &face->getAtlas(index);
            index -= face->getAtlasCount();
        }
        return nullptr;
    }

    // Get shared sampler (for debug atlas rendering). Returns the mip-0-pinned
    // one: a debug view of the atlas wants to show the texels as stored.
    sg_sampler getSampler() { initResources(); return internal::fontSamplers().sharp; }

    size_t getLoadedGlyphCount() const {
        size_t count = 0;
        for (auto* face : loadedFaces()) count += face->getLoadedGlyphCount();
        return count;
    }

    static size_t getTotalCacheMemoryUsage() {
        return internal::SharedFontCache::getInstance().getTotalMemoryUsage();
    }

private:
    // CSS half-leading: distribute the space outside ascent/descent equally
    // above and below each horizontal line's metric box. Baseline alignment
    // continues to anchor the first baseline directly.
    float firstBaselineOffset(float blockHeight, Direction v) const {
        if (v == Direction::Baseline) return 0;
        const float halfLeading = (getLineHeight() - (getAscent() - getDescent())) / 2;
        float baseline = halfLeading + getAscent();
        if (v == Direction::Center) baseline -= blockHeight / 2;
        if (v == Direction::Bottom) baseline -= blockHeight;
        return baseline;
    }

    friend struct internal::FontFallbackTestAccess;
    // Each face keeps its normal shared path/size cache. No range declarations,
    // missing-glyph cache or arbitrary fallback-count limit is needed.
    std::vector<std::shared_ptr<Font>> fallbacks_;
    std::vector<internal::FontCacheKey> fallbackKeys_;
    std::vector<std::pair<fs::path, int>> pendingFallbacks_;
    std::vector<internal::FontAtlasManager*> loadedFaces() const {
        std::vector<internal::FontAtlasManager*> result;
        auto append = [&](auto&& self, const Font& font) -> void {
            if (font.atlasManager_ && std::find(result.begin(), result.end(), font.atlasManager_.get()) == result.end())
                result.push_back(font.atlasManager_.get());
            for (const auto& face : font.fallbacks_) self(self, *face);
        };
        append(append, *this);
        return result;
    }
    internal::FontAtlasManager* faceFor(uint32_t cp) const {
        if (fallbacks_.empty() || (atlasManager_ && atlasManager_->fontHasGlyph(cp))) return atlasManager_.get();
        for (const auto& face : fallbacks_) {
            auto* manager = face->faceFor(cp);
            if (manager && manager->fontHasGlyph(cp)) return manager;
        }
        return atlasManager_.get(); // Preserve main .notdef when every face misses.
    }
    template<bool UseFallbacks>
    internal::FontAtlasManager* selectFace(uint32_t cp) const {
        if constexpr (UseFallbacks) return faceFor(cp);
        else return atlasManager_.get();
    }
    struct LineMetrics { float height = 0, ascent = 0, descent = 0; };
    // Default line height and ascent are the largest values over all loaded
    // faces; descent is the deepest value. These metrics do not depend on text.
    LineMetrics fallbackMetrics() const {
        if (!atlasManager_) return {};
        LineMetrics result{atlasManager_->getLineHeight(), atlasManager_->getAscent(), atlasManager_->getDescent()};
        // Repeated managers do not change these extrema; no face list is needed.
        auto append = [&](auto&& self, const Font& font) -> void {
            if (auto* face = font.atlasManager_.get()) {
                result.height = std::max(result.height, face->getLineHeight());
                result.ascent = std::max(result.ascent, face->getAscent());
                result.descent = std::min(result.descent, face->getDescent());
            }
            for (const auto& face : font.fallbacks_) self(self, *face);
        };
        if (!fallbacks_.empty()) append(append, *this);
        return {result.height / dpiScale_, result.ascent / dpiScale_, result.descent / dpiScale_};
    }
    // A named set uses one completion slot. Keep the main candidate private
    // until every member has completed; only failure of the first is fatal.
    static bool advanceNamedUrl(AsyncState& state) {
        if (state.namedUrls.size() < 2 || (state.namedFiles.empty() && !state.result)) return false;
        state.namedFiles.push_back({state.key, std::move(state.candidate), state.cached});
        if (state.namedFiles.size() < state.namedUrls.size()) {
            state.key.fontPath = state.namedUrls[state.namedFiles.size()];
            state.key.faceIndex = 0;
            state.input.path = state.key.fontPath;
            state.input.face = 0;
            state.cached = false;
            state.urlTimeout = false;
            state.result = LoadResult::success();
            return true;
        }
        auto main = std::move(state.namedFiles.front());
        state.namedFiles.erase(state.namedFiles.begin());
        state.key = std::move(main.key);
        state.input.path = state.key.fontPath;
        state.input.face = state.key.faceIndex;
        state.candidate = std::move(main.candidate);
        state.cached = main.cached;
        state.urlTimeout = false;
        state.result = LoadResult::success();
        return false;
    }
    bool namedLoading_ = false;
    void loadNamedFallbacks(const std::string& name) {
#ifdef __EMSCRIPTEN__
        const auto urls = internal::webFontUrls(name);
        if (!urls.empty() && cacheKey_.fontPath == urls.front())
            for (size_t i = 1; i < urls.size(); ++i)
                appendFallback(internal::utf8ToPath(urls[i]), 0, true);
#else
        (void)name;
#endif
        loadPendingFallbacks();
    }
    void loadPendingFallbacks() {
        auto pending = std::move(pendingFallbacks_);
        pendingFallbacks_.clear();
        for (const auto& request : pending) appendFallback(request.first, request.second);
    }

    friend class GlyphBatch;
    std::shared_ptr<internal::FontAtlasManager> atlasManager_;
    internal::FontCacheKey cacheKey_;
    float fallbackDpi_ = 0; // A fallback captures the main face DPI, even in another Window.
    float dpiScale_ = 1.0f;    // DPI scale at load time (physical/logical ratio)
    int oversample_ = defaultOversample_;   // desired; stamped into cacheKey_ on load
    bool mipmaps_ = true;                   // desired; stamped into cacheKey_ on load
    // On by default: it costs no memory and one round() per line, is positive
    // at 1:1 on every face and size measured, and stands down automatically
    // under any other transform (see gridFitLands()). Not part of cacheKey_ --
    // it is a placement decision and never reaches the atlas.
    bool gridFit_ = true;

    // 4x4 already costs 16x the atlas; beyond that the prefilter gains nothing
    // a bigger font size would not give more cheaply.
    static int clampOversample(int n) { return (n < 1) ? 1 : (n > 4 ? 4 : n); }
    // Set and read by the code that loads fonts (app code): harmless per module.
    static inline int defaultOversample_ = 1;
    int logicalSize_ = 0;      // User-requested font size (logical pixels)

    // Shared GPU resources. The TTF draw path loads the active per-target
    // coverage pipeline (internal::activeCoverage2D()) at draw time, so the font class
    // only needs its own samplers: internal::fontSamplers(), one pair per
    // process, lazily created by initResources().

    void initResources() {
        if (!sg_isvalid()) return;
        internal::FontSamplers& samplers = internal::fontSamplers();
        if (samplers.initialized) return;

        // Draws use trilinear filtering with screen-space selection in the shader.
        // The sharp sampler remains available for debug atlas rendering.
        sg_sampler_desc smp_desc = {};
        smp_desc.min_filter = SG_FILTER_LINEAR;
        smp_desc.mag_filter = SG_FILTER_LINEAR;
        smp_desc.mipmap_filter = SG_FILTER_LINEAR;
        smp_desc.wrap_u = SG_WRAP_CLAMP_TO_EDGE;
        smp_desc.wrap_v = SG_WRAP_CLAMP_TO_EDGE;
        // Stop at mip 4. Glyph rects are aligned to 16 texels (alignGlyphOffset),
        // so mip phase is only shared by every glyph down to L4; deeper levels
        // merge each glyph with its neighbors and the gap, and their content
        // depends on where the glyph was packed. Past ~48x minification that
        // made neighbors bleed in (half of the ink at 8 px from a 384-texel
        // line) and the shimmer worse; capped, both are gone at 6-8 px.
        smp_desc.max_lod = 4.0f;
        samplers.mipped = sg_make_sampler(&smp_desc);

        // Pinned to mip 0. An NxN atlas is N times denser than the screen, so
        // even a 1:1 draw computes LOD log2(N) and would read a mip that throws
        // the oversampling away. Clamping the LOD is how the denser atlas gets
        // to be denser. Harmless on a mip-less atlas -- there is only level 0.
        //
        // NOT 0.0f: sokol treats a zero max_lod as "unset" and substitutes
        // FLT_MAX (_sg_sampler_desc_defaults), so asking for exactly mip 0
        // silently asks for the whole chain. A small epsilon reads as an
        // explicit value and still floors to level 0 under trilinear.
        smp_desc.max_lod = 0.01f;
        samplers.sharp = sg_make_sampler(&smp_desc);

        samplers.initialized = true;
    }

    // UTF-8 decode (simple version)
    static uint32_t decodeUTF8(const std::string& str, size_t& i) {
        uint8_t c = str[i++];
        if ((c & 0x80) == 0) {
            return c;
        } else if ((c & 0xE0) == 0xC0) {
            uint32_t cp = (c & 0x1F) << 6;
            if (i < str.size()) cp |= (str[i++] & 0x3F);
            return cp;
        } else if ((c & 0xF0) == 0xE0) {
            uint32_t cp = (c & 0x0F) << 12;
            if (i < str.size()) cp |= (str[i++] & 0x3F) << 6;
            if (i < str.size()) cp |= (str[i++] & 0x3F);
            return cp;
        } else if ((c & 0xF8) == 0xF0) {
            uint32_t cp = (c & 0x07) << 18;
            if (i < str.size()) cp |= (str[i++] & 0x3F) << 12;
            if (i < str.size()) cp |= (str[i++] & 0x3F) << 6;
            if (i < str.size()) cp |= (str[i++] & 0x3F);
            return cp;
        }
        return '?';
    }
};

} // namespace trussc

namespace tc = trussc;
