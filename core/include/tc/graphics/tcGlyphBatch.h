#pragma once

#include "tcFont.h"
#include "../gpu/tcShaderStream.h"
#include <limits>

namespace trussc {
namespace internal {
sg_shader glyphBatchShader();
sg_buffer glyphBatchIndices(size_t quads);
struct FontAtlasCompactionTestAccess;
}

// Retained glyph quads. Record model transforms; draw applies the active camera
// view/projection once. The current model is not applied again. Consecutive
// glyphs sharing an atlas page form one draw, preserving add order.
class GlyphBatch {
public:
    GlyphBatch() = default;
    GlyphBatch(const GlyphBatch&) = delete;
    GlyphBatch& operator=(const GlyphBatch&) = delete;
    GlyphBatch(GlyphBatch&&) = default;
    GlyphBatch& operator=(GlyphBatch&&) = default;

    // Copy settings and share the current atlas, as Font copies do. Later source
    // option changes replace its atlas; call setFont again to adopt them.
    void setFont(const Font& font) {
        clear();
        font_ = font;
        updateBaseline();
    }
    void setAlign(Direction h, Direction v) {
        alignH_ = h; alignV_ = v;
        updateBaseline();
    }
    void setAlignToInk(bool enabled) { alignToInk_ = enabled; }
    void setWritingMode(WritingMode mode) { font_.setWritingMode(mode); }

    void setTransform(const Mat4& transform) { transform_ = transform; }
    const Mat4& getTransform() const { return transform_; }
    void resetTransform() { transform_ = Mat4::identity(); }
    void setColor(const Color& color) { color_ = color; }
    const Color& getColor() const { return color_; }
    void resetColor() { color_ = Color(1, 1, 1, 1); }

    void add(uint32_t codepoint) { add(codepoint, color_); }
    void add(uint32_t codepoint, const Mat4& matrix) { add(codepoint, matrix, color_); }
    void add(uint32_t codepoint, const Color& color) {
        if (font_.atlasManager_) add(codepoint, getMatrix() * transform_, color);
    }
    void add(uint32_t codepoint, const Mat4& matrix, const Color& color) {
        refreshAtlas();
        if (!font_.fallbacks_.empty()) rememberInput({}, codepoint, 0, 0, matrix, color, true);
        if (font_.fallbacks_.empty()) appendCodepoint<false>(codepoint, matrix, color);
        else appendCodepoint<true>(codepoint, matrix, color);
    }
    // String layout follows Font; ink pivot selection applies to independent glyphs.
    void add(const std::string& text) { add(text, color_); }
    void add(const std::string& text, const Color& color) {
        add(text, 0, 0, color);
    }
    // Like drawString: lay out at (x, y), then apply current × batch transform.
    void add(const std::string& text, float x, float y) { add(text, x, y, color_); }
    void add(const std::string& text, float x, float y, const Color& color) {
        if (!font_.atlasManager_) return;
        appendString(text, x, y, getMatrix() * transform_, color);
    }
    // An explicit matrix replaces both the current and batch transforms.
    void add(const std::string& text, const Mat4& matrix, const Color& color) {
        appendString(text, 0, 0, matrix, color);
    }

    void draw() { draw(Mat4::identity()); }
    void draw(const Mat4& transform) {
        if (!sg_isvalid()) return;
        auto* target = internal::drawingApiTarget();
        if (!target || !font_.atlasManager_) return;
        refreshAtlas();
        if (placements_.empty()) return;
        font_.initResources();
        // Request mips before recording; dirty pages are published once at the
        // target flush, before any recorded draw replays.
        for (auto* face : font_.loadedFaces()) face->requestMipmaps();
        const auto blend = target->currentBlendMode;
        auto selection = internal::fillSelection(blend, target->depthTestEnabled, target->customBlendId);
        selection.role = internal::PipelineRole::GlyphBatch;
        const auto pipeline = target->selectPipeline(internal::PipelineSelectionId::immediate(selection), [&] {
            auto recipe = internal::pipeDesc2D(blend, target->depthTestEnabled, target->customBlendDesc);
            recipe.shader = internal::glyphBatchShader();
            recipe.layout = {};
            recipe.layout.buffers[0].stride = sizeof(Vertex);
            recipe.layout.attrs[0].format = SG_VERTEXFORMAT_FLOAT4;
            recipe.layout.attrs[1].format = SG_VERTEXFORMAT_FLOAT2;
            recipe.layout.attrs[2].format = SG_VERTEXFORMAT_FLOAT4;
            recipe.index_type = SG_INDEXTYPE_UINT32;
            auto key = internal::PipelineKey::raw(internal::PipelineRole::GlyphBatch, recipe);
            key.selection = selection;
            return key;
        });
        if (!pipeline.raw.id) return;
        const Mat4 mvp = (target->camera.currentProjectionMatrix * target->camera.currentViewMatrix * transform).transposed();
        // Upload every dirty run before queuing any of this batch's draws.
        // Buffer copies suspend/flush the existing target prefix, like StorageBuffer.
        size_t quads = 0;
        for (size_t i = 0; i < activeRuns_; ++i) {
            if (runs_[i].upload()) quads = std::max(quads, runs_[i].vertices.size() / 4);
        }
        if (!quads) return;
        const auto indices = internal::glyphBatchIndices(quads);
        if (sg_query_buffer_state(indices) != SG_RESOURCESTATE_VALID) return;
        for (size_t i = 0; i < activeRuns_; ++i) {
            auto& page = runs_[i];
            if (page.dirty || !page.gpu) continue;
            if (page.atlasIndex >= page.face->getAtlasCount()) continue;
            const sg_view view = page.face->recordAtlas(page.atlasIndex);
            if (!view.id) continue;
            const auto& atlas = page.face->getAtlas(page.atlasIndex);
            struct Params { float mvp[16]; float atlas[4]; } params{};
            std::memcpy(params.mvp, mvp.m, sizeof(params.mvp));
            params.atlas[0] = 1.0f / atlas.getWidth();
            params.atlas[1] = 1.0f / atlas.getHeight();
            params.atlas[2] = (blend == BlendMode::Screen || blend == BlendMode::Multiply ||
                (blend == BlendMode::Custom && target->customBlendDesc.premultiplySource)) ? 1.0f : 0.0f;
            internal::DeferredShaderDraw command;
            const auto& clip = target->currentScissor;
            command.scissor = {clip.active ? clip.x : 0, clip.active ? clip.y : 0,
                               clip.active ? clip.w : float(target->width),
                               clip.active ? clip.h : float(target->height)};
            command.stencilDescKey = target->stencilDescKey;
            command.pipeline = pipeline.raw;
            command.pipelineGeneration = target->resources().rawCache;
            command.vertexCount = static_cast<int>(page.vertices.size() / 4 * 6); // indexed sg_draw count
            command.bindings.vertex_buffers[0] = page.gpu->vertices;
            command.bindings.index_buffer = indices;
            command.bindings.views[0] = view;
            command.bindings.samplers[0] = internal::fontSamplers().mipped;
            command.uniforms.emplace_back(0, std::vector<uint8_t>(sizeof(params)));
            std::memcpy(command.uniforms.back().second.data(), &params, sizeof(params));
            command.layerId = target->sglLayerNext;
            if (internal::appendTargetRecording(*target, target->deferredShaderDraws, std::move(command)))
                target->advanceLayer();
        }
    }
    void clear() {
        inputs_.clear();
        placements_.clear();
        activeRuns_ = 0;
        for (auto& run : runs_) { run.vertices.clear(); run.dirty = true; }
    }

private:
    // Retain source layout only for fallback fonts: an arriving face changes
    // advances, wrapping, line metrics, and even formerly empty glyphs.
    struct Input {
        std::string text;
        uint32_t codepoint;
        float x, y;
        Mat4 matrix;
        Color color;
        Direction h, v;
        bool ink;
        WritingMode mode;
        bool single;
    };
    std::vector<Input> inputs_;
    void rememberInput(const std::string& text, uint32_t cp, float x, float y,
                       const Mat4& matrix, const Color& color, bool single = false) {
        inputs_.push_back({text, cp, x, y, matrix, color, alignH_, alignV_, alignToInk_, font_.getWritingMode(), single});
    }
    template<bool UseFallbacks>
    void appendCodepoint(uint32_t codepoint, const Mat4& matrix, const Color& color) {
        if (!font_.atlasManager_ || codepoint == '\n' || codepoint == '\t') return;
        auto* face = font_.selectFace<UseFallbacks>(codepoint);
        const auto* glyph = face->getOrLoadGlyph(codepoint);
        if (!glyph || !glyph->isValid()) return;
        const float s = 1.0f / font_.dpiScale_;
        float x = 0, baseline = 0;
        if (alignToInk_) {
            const auto box = face->getGlyphInkBox(codepoint);
            const auto center = Rect(box.x * s, box.y * s, box.width * s, box.height * s).getCenter();
            x = -center.x;
            baseline = -center.y;
        } else {
            if (alignH_ == Direction::Center) x = -glyph->getAdvance() * s / 2;
            if (alignH_ == Direction::Right) x = -glyph->getAdvance() * s;
            baseline = baseline_;
            // Grid fit uses the final model, including the batch transform.
            if (font_.gridFitLands(matrix)) baseline = std::round(baseline);
        }
        append<UseFallbacks>({codepoint, x, baseline, 0, 0, 0, 1}, face, glyph, matrix, color);
    }
    void appendString(const std::string& text, float x, float y,
                      const Mat4& matrix, const Color& color) {
        refreshAtlas();
        if (!font_.fallbacks_.empty()) rememberInput(text, 0, x, y, matrix, color);
        if (font_.fallbacks_.empty()) appendStringImpl<false>(text, x, y, matrix, color);
        else appendStringImpl<true>(text, x, y, matrix, color);
    }
    template<bool UseFallbacks>
    void appendStringImpl(const std::string& text, float x, float y,
                          const Mat4& matrix, const Color& color) {
        if (!font_.atlasManager_) return;
        font_.forEachGlyphWithMatrix(text, x, y, alignH_, alignV_, [&](const Font::PlacedGlyph& placed) {
            auto* face = font_.selectFace<UseFallbacks>(placed.codepoint);
            append<UseFallbacks>(placed, face, face->getOrLoadGlyph(placed.codepoint), matrix, color);
        }, matrix);
    }
    friend struct internal::FontAtlasCompactionTestAccess;
    struct Vertex { Vec4 position; Vec2 texcoord; Color color; };
    struct Buffers {
        sg_buffer vertices{}, staging{};
        uint32_t frame = 0;
        ~Buffers() {
            internal::deferGpuDestroy(vertices);
            internal::deferGpuDestroy(staging);
        }
    };
    struct Run {
        internal::FontAtlasManager* face = nullptr;
        size_t atlasIndex = 0;
        std::vector<Vertex> vertices;
        std::vector<std::unique_ptr<Buffers>> uploads;
        Buffers* gpu = nullptr;
        bool dirty = true;
        internal::TransientUploadState uploadState;
        bool upload() {
            if (!dirty) return gpu != nullptr;
            // Bound (abi): sg_draw counts and buffer byte sizes use signed int.
            const size_t limit = static_cast<size_t>((std::numeric_limits<int>::max)());
            if (vertices.size() > limit / sizeof(Vertex) || vertices.size() / 4 > limit / (6 * sizeof(uint32_t))) {
                internal::reportImportError("GlyphBatch", "glyph buffer size cannot be represented");
                return false;
            }
            const auto frame = internal::shaderStreamFrame();
            size_t slot = 0;
            // A changed batch drawn again in this frame uses another snapshot.
            // Keep these slots for reuse next frame; never overwrite a queued draw.
            while (slot < uploads.size() && uploads[slot]->frame == frame) ++slot;
            if (slot == uploads.size()) uploads.push_back(std::make_unique<Buffers>());
            auto& buffers = uploads[slot];
            const size_t bytes = vertices.size() * sizeof(Vertex);
            if (!internal::shaderStreamFits(buffers->vertices, bytes)) {
                const size_t capacity = internal::ShaderStreamState::capacityFor(buffers->vertices, bytes);
                auto replacement = std::make_unique<Buffers>();
                sg_buffer_desc desc{};
                desc.size = capacity;
                desc.usage.vertex_buffer = true;
                desc.usage.copy_dst = true;
                desc.label = "tc_glyph_batch_vertices";
                replacement->vertices = sg_make_buffer(&desc);
                // This sokol revision replaces sg_update_buffer with transient
                // writes + copies. The destination persists on clean frames.
                // A GPU copy source preserves WebGPU command-encoder ordering.
                desc.usage.copy_dst = false;
                desc.usage.copy_src = true;
                desc.usage.write_transient = true;
                desc.label = "tc_glyph_batch_upload";
                replacement->staging = sg_make_buffer(&desc);
                if (sg_query_buffer_state(replacement->vertices) != SG_RESOURCESTATE_VALID ||
                    sg_query_buffer_state(replacement->staging) != SG_RESOURCESTATE_VALID) return false;
                buffers = std::move(replacement);
            }
            internal::suspendForImageUpload();
            sg_write_buffer_desc write{};
            write.src.data = {vertices.data(), bytes};
            write.dst.buffer = buffers->staging;
            if (!uploadState.write(write, "GlyphBatch")) return false;
            sg_copy_buffer_to_buffer_desc copy{};
            copy.src.buffer = buffers->staging;
            copy.dst.buffer = buffers->vertices;
            copy.size = bytes;
            sg_copy_buffer_to_buffer(&copy);
            buffers->frame = frame;
            gpu = buffers.get();
            dirty = false;
            return true;
        }
    };
    struct Placement { Font::PlacedGlyph placed; Mat4 matrix; Color color; };
    std::vector<Placement> placements_;
    uint64_t atlasGeneration_ = 0;
    std::vector<std::pair<internal::FontAtlasManager*, uint64_t>> atlasGenerations_;
    std::vector<std::pair<internal::FontAtlasManager*, uint64_t>> atlasGenerationScratch_;
    void refreshAtlas() {
        if (!font_.atlasManager_) return;
        // Keep the original scalar check for a single face. In particular,
        // add(codepoint) must not allocate face/generation lists per glyph.
        if (font_.fallbacks_.empty()) {
            const auto generation = font_.atlasManager_->getAtlasGeneration();
            if (generation == atlasGeneration_) return;
            activeRuns_ = 0;
            for (auto& run : runs_) { run.vertices.clear(); run.dirty = true; }
            for (const auto& placement : placements_)
                appendVertices<false>(placement.placed, placement.matrix, placement.color);
            atlasGeneration_ = generation;
            return;
        }
        // Match loadedFaces() order and deduplication while reusing capacity.
        auto& generations = atlasGenerationScratch_;
        generations.clear();
        auto append = [&](auto&& self, const Font& font) -> void {
            auto* manager = font.atlasManager_.get();
            if (manager && std::find_if(generations.begin(), generations.end(),
                [manager](const auto& entry) { return entry.first == manager; }) == generations.end())
                generations.emplace_back(manager, manager->getAtlasGeneration());
            for (const auto& face : font.fallbacks_) self(self, *face);
        };
        append(append, font_);
        if (generations == atlasGenerations_) return;
        bool facesChanged = generations.size() != atlasGenerations_.size();
        if (!facesChanged) for (size_t i = 0; i < generations.size(); ++i)
            facesChanged = facesChanged || generations[i].first != atlasGenerations_[i].first;
        activeRuns_ = 0;
        for (auto& run : runs_) { run.vertices.clear(); run.dirty = true; }
        if (facesChanged) updateBaseline();
        if (facesChanged && !inputs_.empty()) {
            placements_.clear();
            const auto h = alignH_, v = alignV_;
            const bool ink = alignToInk_;
            const auto mode = font_.getWritingMode();
            for (const auto& input : inputs_) {
                alignH_ = input.h;
                alignV_ = input.v;
                updateBaseline();
                alignToInk_ = input.ink;
                font_.setWritingMode(input.mode);
                if (input.single) appendCodepoint<true>(input.codepoint, input.matrix, input.color);
                else appendStringImpl<true>(input.text, input.x, input.y, input.matrix, input.color);
            }
            alignH_ = h;
            alignV_ = v;
            updateBaseline();
            alignToInk_ = ink;
            font_.setWritingMode(mode);
        } else {
            for (const auto& placement : placements_) appendVertices<true>(placement.placed, placement.matrix, placement.color);
        }
        atlasGenerations_.swap(generations);
    }
    template<bool UseFallbacks>
    void append(const Font::PlacedGlyph& placed, internal::FontAtlasManager* face,
                const internal::GlyphInfo* glyph, const Mat4& matrix, const Color& color) {
        if (!glyph || !glyph->isValid() || glyph->getWidth() <= 0 || glyph->getHeight() <= 0) return;
        placements_.push_back({placed, matrix, color});
        appendVertices<UseFallbacks>(placed, face, glyph, matrix, color);
    }
    template<bool UseFallbacks>
    void appendVertices(const Font::PlacedGlyph& placed, const Mat4& matrix, const Color& color) {
        auto* face = font_.selectFace<UseFallbacks>(placed.codepoint);
        const auto* glyph = face->getOrLoadGlyph(placed.codepoint);
        appendVertices<UseFallbacks>(placed, face, glyph, matrix, color);
    }
    template<bool UseFallbacks>
    void appendVertices(const Font::PlacedGlyph& placed, internal::FontAtlasManager* face,
                        const internal::GlyphInfo* glyph, const Mat4& matrix, const Color& color) {
        if (!glyph || !glyph->isValid() || glyph->getWidth() <= 0 || glyph->getHeight() <= 0) return;
        const size_t index = glyph->getAtlasIndex();
        bool newRun = !activeRuns_ || runs_[activeRuns_ - 1].atlasIndex != index;
        if constexpr (UseFallbacks) {
            if (!newRun) newRun = runs_[activeRuns_ - 1].face != face;
        }
        if (newRun) {
            if (activeRuns_ == runs_.size()) runs_.emplace_back();
            runs_[activeRuns_].face = face;
            runs_[activeRuns_++].atlasIndex = index;
        }
        appendQuad(runs_[activeRuns_ - 1], *face, *glyph, placed, matrix, color);
    }
    // Geometry is identical for both face-selection specializations. Keeping
    // one copy also lets the compiler inline the padded-quad calculation.
    void appendQuad(Run& page, const internal::FontAtlasManager& face,
                    const internal::GlyphInfo& glyph, const Font::PlacedGlyph& placed,
                    const Mat4& matrix, const Color& color) {
        const auto& atlas = face.getAtlas(glyph.getAtlasIndex());
        const float s = 1.0f / font_.dpiScale_;
        // Padded quad shared with Font::drawString (internal::paddedGlyphQuad).
        // Texel coordinates survive atlas expansion; normalize in the shader
        // using the current page dimensions at draw time.
        const internal::GlyphQuad q = internal::paddedGlyphQuad(glyph,
            placed.drawX + glyph.getXoff() * s * placed.scaleX, placed.baselineY + glyph.getYoff() * s,
            glyph.getWidth() * s * placed.scaleX, glyph.getHeight() * s,
            (float)atlas.getWidth(), (float)atlas.getHeight(), face.getGlyphGap());
        const Vec2 corners[] = {{q.x,q.y}, {q.x+q.w,q.y}, {q.x+q.w,q.y+q.h}, {q.x,q.y+q.h}};
        const Vec2 uv[] = {{q.u0,q.v0}, {q.u1,q.v0}, {q.u1,q.v1}, {q.u0,q.v1}};
        const float c = std::cos(placed.rotationCw), si = std::sin(placed.rotationCw);
        for (int i = 0; i < 4; ++i) {
            const float dx = corners[i].x - placed.pivotX, dy = corners[i].y - placed.pivotY;
            const Vec4 pos(placed.pivotX + c*dx - si*dy, placed.pivotY + si*dx + c*dy, 0, 1);
            page.vertices.push_back({matrix * pos, uv[i], color});
        }
        page.dirty = true;
    }
    void updateBaseline() {
        // This batch owns a committed Font copy. Recompute on setFont/setAlign
        // and when refreshAtlas detects arriving faces, including input replay.
        // Keep it unrounded: grid fitting depends on each add's final matrix.
        baseline_ = font_.firstBaselineOffset(font_.getLineHeight(), alignV_);
    }
    float baseline_ = 0;
    Mat4 transform_ = Mat4::identity();
    Color color_{1, 1, 1, 1};
    Font font_;
    std::vector<Run> runs_;
    size_t activeRuns_ = 0;
    Direction alignH_ = Direction::Left;
    Direction alignV_ = Direction::Top;
    bool alignToInk_ = false;
};
} // namespace trussc
