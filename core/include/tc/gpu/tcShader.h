#pragma once

// =============================================================================
// tcShader.h - Shader system with draw integration
// =============================================================================
//
// Shader class that integrates with TrussC drawing system.
// Uses sokol-shdc compiled shaders for cross-platform support.
//
// Usage:
//   trussc::Shader shader;
//   shader.load(my_shader_desc);  // sokol-shdc generated function
//
//   // Drawing with shader
//   pushShader(shader);
//   drawTriangle(100, 100, 200, 100, 150, 200);  // Uses shader!
//   drawRect(300, 100, 200, 150);
//   popShader();
//
//   drawCircle(400, 400, 50);  // Normal sokol_gl drawing
//
// Fullscreen effect (include TrussC.h, then generated shaders/effect.glsl.h):
//   FullscreenShader effect;
//   effect.load(effect_shader_desc);
//   effect_params_t params = {};  // generated from the uniform block
//   effect.setParams(params);
//   effect.setTexture(0, source.getTexture()); // source: Fbo
//   effect.draw();  // fills the current render target
// Fbo sampling is top-first on Metal/D3D11/WebGPU, Mesa GL/GLES (Linux/Pi),
// and GL/GLES with clip control. Only unsupported native GL needs #1419's V flip.
// See docs/guides/FOR_AI_ASSISTANT.md, "Running an Fbo through your own shader".
//
// =============================================================================

// Note: This file is included from TrussC.h after tcMath.h, tcLog.h, etc.
// Required types: Vec2, Vec3, Vec4, Color, sg_* are already available

#include <string>
#include <vector>
#include <unordered_map>
#include <cstring>
#include "../utils/tcAnnotations.h"
#include "../utils/tcOnceGate.h"

namespace trussc {

class ShaderScope;

namespace internal {
int vertexStorageBufferLimit();
}

// ---------------------------------------------------------------------------
// Shader class
// ---------------------------------------------------------------------------
class Shader {
public:
    Shader() = default;
    virtual ~Shader() { clear(); }

    // Copy prohibited
    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;

    // Move support
    Shader(Shader&& other) noexcept { moveFrom(std::move(other)); }
    Shader& operator=(Shader&& other) noexcept {
        if (this != &other) {
            clear();
            moveFrom(std::move(other));
        }
        return *this;
    }

    // -------------------------------------------------------------------------
    // Loading
    // -------------------------------------------------------------------------

    // Load from sokol-shdc generated descriptor function
    bool load(const sg_shader_desc* (*descFn)(sg_backend)) {
        clear();

        sg_backend backend = sg_query_backend();
        const sg_shader_desc* desc = descFn(backend);
        if (!desc) {
            logError("Shader") << "Failed to get shader desc";
            return false;
        }

        int vertexStorageBuffers = 0;
        for (const auto& view : desc->views) {
            if (view.storage_buffer.stage == SG_SHADERSTAGE_VERTEX) ++vertexStorageBuffers;
        }
        const int vertexStorageLimit = internal::vertexStorageBufferLimit();
        if (vertexStorageBuffers > vertexStorageLimit) {
            logWarning("Shader") << "this GPU can't read storage buffers in vertex shaders (requested: " << vertexStorageBuffers
                << ", supported: " << vertexStorageLimit << ")";
            return false;
        }

        shader = sg_make_shader(desc);
        if (sg_query_shader_state(shader) != SG_RESOURCESTATE_VALID) {
            logError("Shader") << "Failed to create shader";
            internal::deferGpuDestroy(shader); shader = {};
            return false;
        }

        for (const auto& view : desc->views) {
            if (view.storage_buffer.stage != SG_SHADERSTAGE_NONE) hasStorageBuffers_ = true;
        }

        // Keep only the attribute requirement: sg_query_shader_desc omits attrs.
        for (const auto& attr : desc->attrs) {
            if (attr.base_type != SG_SHADERATTRBASETYPE_UNDEFINED || attr.glsl_name || attr.hlsl_sem_name) {
                hasVertexAttributes_ = true;
            }
        }

        // Capture the subclass recipe; attachment compatibility is resolved at draw.
        sg_pipeline_desc pipDesc = createPipelineDesc();
        if (usesTargetBlendMode_()) {
            const auto baseline = defaultBlendState_();
            const auto& blend = pipDesc.colors[0].blend;
            if (blend.enabled != baseline.enabled ||
                blend.src_factor_rgb != baseline.src_factor_rgb || blend.dst_factor_rgb != baseline.dst_factor_rgb ||
                blend.op_rgb != baseline.op_rgb || blend.src_factor_alpha != baseline.src_factor_alpha ||
                blend.dst_factor_alpha != baseline.dst_factor_alpha || blend.op_alpha != baseline.op_alpha) {
                warnIgnoredBlend_(desc->label, blend);
            }
        }
        pipDesc.shader = shader;

        recipe_ = pipDesc;
        recipe_.label = nullptr; // subclass-owned label need not outlive load()
        pipelineRecipe_.reset(internal::PipelineKey::raw(internal::PipelineRole::Shader, recipe_));
        resetVertexRecipes_();
        std::memcpy(&cachedRecipe_, &recipe_, sizeof(recipe_));

        // Create dynamic vertex buffer
        createVertexBuffer();
        if (sg_query_buffer_state(vertexBuffer) != SG_RESOURCESTATE_VALID ||
            (recipe_.index_type != SG_INDEXTYPE_NONE && recipe_.index_type != _SG_INDEXTYPE_DEFAULT &&
             sg_query_buffer_state(indexBuffer) != SG_RESOURCESTATE_VALID)) {
            if (!stream_) {
                internal::deferGpuDestroy(vertexBuffer); internal::deferGpuDestroy(indexBuffer);
            }
            internal::deferGpuDestroy(shader);
            shader = {}; vertexBuffer = {}; indexBuffer = {}; stream_.reset();
            logError("Shader") << "Failed to create draw buffers";
            return false;
        }

        loaded = true;
        return true;
    }

    void clear() {
        // Defer all destroys to end-of-frame (tcGpuDestroyQueue.h): a deferred
        // shader draw recorded this frame may still reference these handles.
        // This is what makes scope-local Shaders safe — the captured pipeline
        // and buffers outlive the object until the flush.
        if (loaded) {
            if (!stream_) {
                internal::deferGpuDestroy(indexBuffer);
                internal::deferGpuDestroy(vertexBuffer);
            }
            internal::retirePipelineProgram(shader);
            internal::deferGpuDestroy(shader);
        }
        for (auto& [slot, cached] : imageViews_) {
            internal::deferGpuDestroy(cached.view);
        }
        imageViews_.clear();
        shader = {};

        vertexBuffer = {};
        indexBuffer = {};
        stream_.reset();
        loaded = false;
        hasStorageBuffers_ = false;
        hasVertexAttributes_ = false;
    }

    bool isLoaded() const { return loaded; }

    // Fixed per-shader blending; never changes the drawing target's global state.
    // Custom selects this shader's stored descriptor (initially straight Alpha).
    void setBlendMode(BlendMode mode) { ownBlendMode_ = mode; hasOwnBlend_ = true; }

    void setBlendDesc(const BlendDesc& desc) {
        if (!internal::validBlendDesc(desc)) {
            logWarning("Shader") << "invalid custom blend descriptor; previous state retained";
            return;
        }
        ownBlendDesc_ = desc;
        setBlendMode(BlendMode::Custom);
    }

    // Shader follows the global blend again; FullscreenShader returns to its
    // createPipelineDesc() blend (normally no-blend overwrite).
    void clearBlendMode() { hasOwnBlend_ = false; }

    // -------------------------------------------------------------------------
    // Begin / End
    // -------------------------------------------------------------------------

    void begin() {
        if (!loaded) return;

        // Push to stack (per-window)
        auto& wctx = internal::currentWindowContext();
        // Bind the scope to an activation, including while its target is parked.
        auto& target = internal::currentTarget();
        wctx.shaderScopeTargets.push_back({&target, target.activation});
        try { wctx.shaderStack.push_back(this); }
        catch (...) { wctx.shaderScopeTargets.pop_back(); throw; }
        ++target.openShaderScopes;

        // Increment layer for post-shader sokol_gl draws
        // (shader draws will be deferred and executed between layers).
        // Inside an FBO pass the layering is handled per-submission instead
        // (target layer bump in submitVertices, like the deferred PBR path),
        // so only the swapchain layer counter is advanced here.
        if (!wctx.currentTarget->isFbo) {
            wctx.currentTarget->advanceLayer();
        }

        // Call virtual hook
        onBegin();
    }

    void end() {
        if (!loaded) return;
        auto& stack = internal::currentWindowContext().shaderStack;
        if (stack.empty()) return;
        if (stack.back() != this) {
            logWarning("Shader") << "end() called on wrong shader";
            return;
        }

        auto& wctx = internal::currentWindowContext();
        const auto scope = wctx.shaderScopeTargets.back();
        if (scope.target != &internal::currentTarget() || scope.token != scope.target->activation) {
            logWarning("Shader") << "end() rejected on a different target activation";
            return;
        }
        // Call virtual hook
        onEnd();

        // Pop from stack
        stack.pop_back();
        wctx.shaderScopeTargets.pop_back();
        --scope.target->openShaderScopes;

        // Restore sokol_gl state if no more shaders
        if (stack.empty()) {
            // Reset sokol_gfx state cache so sokol_gl can apply its pipeline
            sg_reset_state_cache();
        }
    }

    TC_LUA_SKIP [[nodiscard]] ShaderScope scoped();

    // -------------------------------------------------------------------------
    // Uniform setters
    // -------------------------------------------------------------------------

    void setUniform(int slot, float value) {
        float data[4] = { value, 0, 0, 0 };
        storeUniform(slot, data, sizeof(data));
    }

    void setUniform(int slot, const Vec2& v) {
        float data[4] = { v.x, v.y, 0, 0 };
        storeUniform(slot, data, sizeof(data));
    }

    void setUniform(int slot, const Vec3& v) {
        float data[4] = { v.x, v.y, v.z, 0 };
        storeUniform(slot, data, sizeof(data));
    }

    void setUniform(int slot, const Vec4& v) {
        float data[4] = { v.x, v.y, v.z, v.w };
        storeUniform(slot, data, sizeof(data));
    }

    void setUniform(int slot, const Color& c) {
        float data[4] = { c.r, c.g, c.b, c.a };
        storeUniform(slot, data, sizeof(data));
    }

    void setUniform(int slot, const std::vector<float>& v) {
        storeUniform(slot, v.data(), v.size() * sizeof(float));
    }

    void setUniform(int slot, const std::vector<Vec2>& v) {
        storeUniform(slot, v.data(), v.size() * sizeof(Vec2));
    }

    // NOTE: unlike Vec2/Vec4 overloads this one is NOT zero-copy. std140
    // uniform block layout aligns each vec3[] element to 16B, so we pad
    // every Vec3 to a Vec4 (w=0) before sending. GLSL side can still
    // declare the array as `uniform vec3 arr[N];` — the alignment is
    // handled under the hood.
    void setUniform(int slot, const std::vector<Vec3>& v) {
        std::vector<Vec4> padded;
        padded.reserve(v.size());
        for (const auto& e : v) padded.emplace_back(e.x, e.y, e.z, 0.0f);
        storeUniform(slot, padded.data(), padded.size() * sizeof(Vec4));
    }

    void setUniform(int slot, const std::vector<Vec4>& v) {
        storeUniform(slot, v.data(), v.size() * sizeof(Vec4));
    }

    void setUniform(int slot, const void* data, size_t size) {
        storeUniform(slot, data, size);
    }

protected:
    // Internal uniform plumbing — protected so Shader subclasses can reuse it.
    // Store uniform data for later application
    void storeUniform(int slot, const void* data, size_t size) {
        if (slot < 0 || slot >= SG_MAX_UNIFORMBLOCK_BINDSLOTS) {
            static OnceGate warned;
            if (warned.isFirstTime()) {
                logWarning("Shader") << "Uniform slot " << slot << " is outside [0, "
                    << SG_MAX_UNIFORMBLOCK_BINDSLOTS << "); ignored";
            }
            return;
        }
        auto& bytes = pendingUniforms[slot];
        if (size == 0) {
            bytes.clear();
            return;
        }
        bytes.assign((const uint8_t*)data, (const uint8_t*)data + size);
    }

    // Apply all stored uniforms
    void applyUniforms() {
        for (auto& [slot, data] : pendingUniforms) {
            sg_range range = { data.data(), data.size() };
            sg_apply_uniforms(slot, &range);
        }
    }
public:

    // -------------------------------------------------------------------------
    // Texture binding
    // -------------------------------------------------------------------------

    // All overloads accept view slots [0, SG_MAX_VIEW_BINDSLOTS). A sampler
    // is bound at the same slot only below SG_MAX_SAMPLER_BINDSLOTS (14).
    // Higher texture slots (14-31) ignore a supplied sampler with a warning;
    // for sampled reads, use a sampler at binding 0-13, set by
    // another setTexture() call or an overridden setupBindings().

    // Convenience overload taking a raw sg_image. sokol's binding model needs
    // an sg_view, so one is created here and cached per slot (recreated only
    // when the image changes; the old view goes through the deferred-destroy
    // queue since a recorded draw may still reference it). Prefer the sg_view
    // overload when a view is already available (e.g. Texture::getView()).
    void setTexture(int slot, sg_image image, sg_sampler sampler) {
        if (!validateTextureSlot(slot, sampler)) return;
        auto& cached = imageViews_[slot];
        if (cached.image.id != image.id) {
            internal::deferGpuDestroy(cached.view);
            sg_view_desc vd = {};
            vd.texture.image = image;
            cached.view = sg_make_view(&vd);
            cached.image = image;
        }
        pendingViews[slot] = { cached.view, sampler };
    }

    void setTexture(int slot, const Texture& texture) {
        setTexture(slot, texture.getView(), texture.getSampler());
    }

    void setTexture(int slot, sg_view view, sg_sampler sampler) {
        if (!validateTextureSlot(slot, sampler)) return;
        pendingViews[slot] = { view, sampler };
    }

    TC_LUA_SKIP bool setStorageBuffer(int slot, const StorageBuffer& buffer) {
        if (!sg_isvalid() || !sg_query_features().compute || !loaded ||
            slot < 0 || slot >= SG_MAX_VIEW_BINDSLOTS || !buffer.isAllocated()) {
            warnStorageBuffer("setStorageBuffer requires GPU support, a loaded shader, a valid slot and allocated storage");
            return false;
        }
        const auto required = sg_query_shader_desc(shader).views[slot].storage_buffer;
        if ((required.stage != SG_SHADERSTAGE_VERTEX && required.stage != SG_SHADERSTAGE_FRAGMENT) || !required.readonly) {
            warnStorageBuffer("Graphics storage buffer slots must declare read-only access"); return false;
        }
        pendingViews[slot] = {buffer.getView(), {}};
        return true;
    }

    // -------------------------------------------------------------------------
    // Drawing (called by ShaderWriter) - defers draw to present()
    // -------------------------------------------------------------------------

    // Draw triangles generated by gl_VertexIndex/gl_InstanceIndex, without uploads.
    // Reuse this shader's current scope, or bracket the call with begin()/end().
    // Matrices and color must be supplied explicitly through uniforms.
    void drawVertices(int vertexCount, int instanceCount = 1) {
        drawGenerated_(vertexCount, instanceCount, {}, SG_INDEXTYPE_NONE);
    }

    // Indexed variant: draws every index of `indices` per instance. gl_VertexIndex is the
    // fetched index value (base vertex 0), so a vertex shared by several triangles is
    // shaded once and reused through the post-transform cache (order indices row by row
    // for grids). An unallocated buffer draws nothing and warns at most once per second.
    TC_LUA_SKIP void drawVertices(const IndexBuffer& indices, int instanceCount = 1) {
        if (!indices.isAllocated()) {
            static OnceGate unallocated{1.0};
            if (unallocated.isFirstTime()) logWarning("Shader") << "drawVertices requires an allocated IndexBuffer";
            return;
        }
        drawGenerated_(indices.count_, instanceCount, indices.buffer_, indices.type_);
    }

private:
    void drawGenerated_(int vertexCount, int instanceCount, sg_buffer indices, sg_index_type indexType) {
        if (internal::isAutomaticShadowReplay()) return;
        if (vertexCount < 0 || instanceCount < 0) {
            static OnceGate negativeCount{1.0};
            if (negativeCount.isFirstTime()) {
                logWarning("Shader") << "drawVertices requires nonnegative vertex and instance counts";
            }
            return;
        }
        if (!vertexCount || !instanceCount || !loaded) return;
        if (hasVertexAttributes_) {
            static OnceGate vertexAttributes{1.0};
            if (vertexAttributes.isFirstTime()) {
                logWarning("Shader") << "drawVertices requires a shader without vertex attributes";
            }
            return;
        }
        auto& wctx = internal::currentWindowContext();
        const bool scoped = !wctx.shaderStack.empty() && wctx.shaderStack.back() == this;
        if (scoped) {
            const auto scope = wctx.shaderScopeTargets.back();
            if (scope.target != &internal::currentTarget() || scope.token != scope.target->activation) {
                logWarning("Shader") << "drawVertices rejected on a different target activation";
                return;
            }
        }
        if (!scoped) begin();
        try {
            const auto selection = selectDrawPipeline_(true, indexType);
            if (selection.raw.id) {
                internal::DeferredShaderDraw draw;
                draw.stencilDescKey = internal::currentTarget().stencilDescKey;
                draw.pipeline = selection.raw;
                draw.pipelineGeneration = selection.generation;
                draw.vertexCount = vertexCount;
                draw.instanceCount = instanceCount;
                snapshotUniforms_(draw);
                fillTextureBindings(draw.bindings);
                setupBindings(draw.bindings);
                // The empty-layout variants never bind vertex buffers; only the
                // indexed variants bind the caller's index buffer.
                for (int i = 0; i < SG_MAX_VERTEXBUFFER_BINDSLOTS; ++i) {
                    draw.bindings.vertex_buffers[i] = {};
                    draw.bindings.vertex_buffer_offsets[i] = 0;
                }
                draw.bindings.index_buffer = indices;
                draw.bindings.index_buffer_offset = 0;
                if (validateStorageBindings(draw.bindings)) enqueueDraw_(std::move(draw));
            }
        } catch (const std::bad_alloc&) {
            internal::reportImportError("Shader", "shader snapshot allocation failed");
        } catch (const std::length_error&) {
            internal::reportImportError("Shader", "shader snapshot size cannot be represented");
        }
        if (!scoped) end();
    }

public:
    void submitVertices(const ShaderVertex* data, int count, PrimitiveType type) {
        if (count == 0 || !loaded) return;
        if (count < 0 || !data || (size_t)count > SIZE_MAX / sizeof(ShaderVertex)) {
            internal::reportImportError("Shader", "shader vertex count cannot be represented");
            return;
        }
        try {

        // Capture contract: snapshot EVERYTHING the replay needs NOW, so the
        // flush never touches this Shader object (it may be scope-local and
        // destroyed before present()) and later setUniform()/setTexture()
        // calls cannot retroactively change this draw. Same pattern as
        // PbrDrawCommand; executed by internal::executeDeferredShaderDraw().
        // Protected handles are aliases; replay owns and can replace the stream.
        if (stream_) {
            vertexBuffer = stream_->vertices;
            indexBuffer = stream_->indices;
        }
        internal::DeferredShaderDraw draw;
        draw.stencilDescKey = internal::currentTarget().stencilDescKey;
        draw.stream = stream_;
        const auto selection = selectDrawPipeline_(false, SG_INDEXTYPE_NONE, type);
        draw.pipeline = selection.raw;
        draw.pipelineGeneration = selection.generation;
        if (!draw.pipeline.id) return;
        draw.vertices.assign(data, data + count);
        draw.type = type;

        // Snapshot uniform block bytes (the same bytes applyUniforms() would
        // upload, but frozen per draw instead of last-write-wins).
        snapshotUniforms_(draw);

        // Snapshot bindings: stream buffers + texture view/sampler pairs.
        sg_bindings bind = {};
        bind.vertex_buffers[0] = vertexBuffer;
        fillTextureBindings(bind);
        setupBindings(bind);  // subclass hook (runs at submission, object is alive)
        if (!validateStorageBindings(bind)) return;
        bind.index_buffer = indexBuffer;
        draw.bindings = bind;

        enqueueDraw_(std::move(draw));
        } catch (const std::bad_alloc&) {
            internal::reportImportError("Shader", "shader snapshot allocation failed");
        } catch (const std::length_error&) {
            internal::reportImportError("Shader", "shader snapshot size cannot be represented");
        }
    }

protected:
    bool validateStorageBindings(const sg_bindings& bind) const {
        if (hasStorageBuffers_) {
            if (const auto* error = internal::storageBufferBindingsError(sg_query_shader_desc(shader), bind, false)) {
                warnStorageBuffer(error); return false;
            }
        }
        return true;
    }

    // Slots have been checked by setTexture(); views and samplers have
    // different sokol limits, so high view slots must not write a sampler.
    void fillTextureBindings(sg_bindings& bind) const {
        for (const auto& [slot, tex] : pendingViews) {
            bind.views[slot] = tex.view;
            if (slot < SG_MAX_SAMPLER_BINDSLOTS) {
                bind.samplers[slot] = tex.sampler;
            }
        }
    }

    // Sokol resources
    sg_shader shader = {};
    sg_pipeline_desc recipe_ = {};
    internal::PipelineRecipe pipelineRecipe_, vertexPipelineRecipe_;
    internal::PipelineRecipe linePipelineRecipe_, pointPipelineRecipe_;
    // Generated-vertex variants that read an index buffer (UInt16 / UInt32).
    internal::PipelineRecipe indexedPipelineRecipe16_, indexedPipelineRecipe32_;
    // The generated-vertex variants: no vertex layout; none / UInt16 / UInt32 indices.
    void resetVertexRecipes_() {
        // Only recipes are initialized here; GPU pipelines are created lazily by
        // the same target/blend/stencil cache as the triangle pipeline.
        auto primitiveRecipe = recipe_;
        primitiveRecipe.primitive_type = SG_PRIMITIVETYPE_LINES;
        linePipelineRecipe_.reset(internal::PipelineKey::raw(internal::PipelineRole::Shader, primitiveRecipe));
        primitiveRecipe.primitive_type = SG_PRIMITIVETYPE_POINTS;
        pointPipelineRecipe_.reset(internal::PipelineKey::raw(internal::PipelineRole::Shader, primitiveRecipe));
        auto vertexRecipe = recipe_;
        vertexRecipe.layout = {};
        vertexRecipe.index_type = SG_INDEXTYPE_NONE;
        vertexPipelineRecipe_.reset(internal::PipelineKey::raw(internal::PipelineRole::Shader, vertexRecipe));
        vertexRecipe.index_type = SG_INDEXTYPE_UINT16;
        indexedPipelineRecipe16_.reset(internal::PipelineKey::raw(internal::PipelineRole::Shader, vertexRecipe));
        vertexRecipe.index_type = SG_INDEXTYPE_UINT32;
        indexedPipelineRecipe32_.reset(internal::PipelineKey::raw(internal::PipelineRole::Shader, vertexRecipe));
    }
    sg_buffer vertexBuffer = {};
    sg_buffer indexBuffer = {};
    bool loaded = false;

    // Pending texture bindings
    struct ViewBinding {
        sg_view view;
        sg_sampler sampler;
    };
    std::unordered_map<int, ViewBinding> pendingViews;

    // Views created by the setTexture(slot, sg_image, sampler) convenience
    // overload, cached per slot and released (deferred) in clear().
    struct CachedImageView {
        sg_image image = {};
        sg_view view = {};
    };
    std::unordered_map<int, CachedImageView> imageViews_;

    // Pending uniform data (stored for reapplication after pipeline switch)
    std::unordered_map<int, std::vector<uint8_t>> pendingUniforms;

    // -------------------------------------------------------------------------
    // Virtual hooks for derived classes
    // -------------------------------------------------------------------------

    virtual sg_pipeline_desc createPipelineDesc() {
        sg_pipeline_desc desc = {};

        // Standard vertex layout: position(3) + texcoord(2) + color(4)
        desc.layout.attrs[0].format = SG_VERTEXFORMAT_FLOAT3;  // position
        desc.layout.attrs[1].format = SG_VERTEXFORMAT_FLOAT2;  // texcoord
        desc.layout.attrs[2].format = SG_VERTEXFORMAT_FLOAT4;  // color

        // Explicitly disable depth test and face culling
        desc.depth.compare = SG_COMPAREFUNC_ALWAYS;
        desc.depth.write_enabled = false;
        desc.cull_mode = SG_CULLMODE_NONE;

        // Base default for load-time diagnostics; draws use the target blend state.
        desc.colors[0].blend.enabled = true;
        desc.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
        desc.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        desc.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
        desc.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;

        // Index buffer for quad support
        desc.index_type = SG_INDEXTYPE_UINT32;

        desc.label = "tc_shader_pipeline";
        return desc;
    }

    virtual void createVertexBuffer() {
        stream_ = std::make_shared<internal::ShaderStreamState>();
        vertexBuffer = stream_->vertices = internal::makeShaderStreamBuffer(65536 * sizeof(ShaderVertex), false);
        indexBuffer = stream_->indices = internal::makeShaderStreamBuffer(65536 * sizeof(uint32_t), true);
    }

    virtual void onBegin() {}
    virtual void onEnd() {}
    virtual void setupBindings(sg_bindings& bind) {}

    internal::PipelineSelection selectPipelineForCurrentTarget_() {
        return selectDrawPipeline_(false);
    }
    sg_pipeline pipelineForCurrentTarget() { return selectPipelineForCurrentTarget_().raw; }

private:
    virtual bool usesTargetBlendMode_() const { return true; }
    virtual sg_blend_state defaultBlendState_() const {
        return internal::blendState2D(BlendMode::Alpha);
    }

    bool hasOwnBlend_ = false;
    BlendMode ownBlendMode_ = BlendMode::Alpha;
    BlendDesc ownBlendDesc_;

    static bool sameBlend_(sg_blend_state a, sg_blend_state b) {
        if (a.enabled != b.enabled) return false;
        if (!a.enabled) return true;
        // Sokol's zero op is Add; zero factors are One/Zero respectively.
        auto normalize = [](sg_blend_state& v) {
            if (!v.op_rgb) v.op_rgb = SG_BLENDOP_ADD;
            if (!v.op_alpha) v.op_alpha = SG_BLENDOP_ADD;
            if (!v.src_factor_rgb) v.src_factor_rgb = SG_BLENDFACTOR_ONE;
            if (!v.dst_factor_rgb) v.dst_factor_rgb = SG_BLENDFACTOR_ZERO;
            if (!v.src_factor_alpha) v.src_factor_alpha = SG_BLENDFACTOR_ONE;
            if (!v.dst_factor_alpha) v.dst_factor_alpha = SG_BLENDFACTOR_ZERO;
        };
        normalize(a); normalize(b);
        return a.src_factor_rgb == b.src_factor_rgb && a.dst_factor_rgb == b.dst_factor_rgb &&
            a.op_rgb == b.op_rgb && a.src_factor_alpha == b.src_factor_alpha &&
            a.dst_factor_alpha == b.dst_factor_alpha && a.op_alpha == b.op_alpha;
    }

    void warnIgnoredBlend_(const char* label, sg_blend_state blend) const {
        auto factorName = [](sg_blend_factor factor, bool source) -> std::string {
            if (!factor) factor = source ? SG_BLENDFACTOR_ONE : SG_BLENDFACTOR_ZERO;
            for (int i = 0; i <= int(BlendFactor::OneMinusDstAlpha); ++i)
                if (internal::blendFactor(BlendFactor(i)) == factor) return enumLabel(BlendFactor(i));
            return "Unsupported";
        };
        auto opName = [](sg_blend_op op) -> std::string {
            if (!op) op = SG_BLENDOP_ADD;
            for (int i = 0; i <= int(BlendOp::Maximum); ++i)
                if (internal::blendOp(BlendOp(i)) == op) return enumLabel(BlendOp(i));
            return "Unsupported";
        };
        const auto rgbSrc = factorName(blend.src_factor_rgb, true);
        const auto rgbDst = factorName(blend.dst_factor_rgb, false);
        const auto alphaSrc = factorName(blend.src_factor_alpha, true);
        const auto alphaDst = factorName(blend.dst_factor_alpha, false);
        const auto rgbOp = opName(blend.op_rgb), alphaOp = opName(blend.op_alpha);
        std::string suggestion;
        for (auto mode : {BlendMode::Alpha, BlendMode::Add, BlendMode::Multiply,
                          BlendMode::Screen, BlendMode::Subtract, BlendMode::Disabled}) {
            if (sameBlend_(blend, internal::blendState2D(mode))) {
                suggestion = std::string("shader.setBlendMode(BlendMode::") + enumLabel(mode) + ");";
                break;
            }
        }
        if (suggestion.empty()) {
            const BlendDesc presets[] = {BlendDesc::premultipliedAdd(), BlendDesc::addKeepAlpha(), BlendDesc::screenKeepAlpha()};
            const char* names[] = {"premultipliedAdd", "addKeepAlpha", "screenKeepAlpha"};
            for (int i = 0; i < 3; ++i) {
                if (sameBlend_(blend, internal::blendState2D(BlendMode::Custom, presets[i]))) {
                    suggestion = std::string("shader.setBlendDesc(BlendDesc::") + names[i] + "());";
                    break;
                }
            }
        }
        if (suggestion.empty()) {
            if (rgbSrc == "Unsupported" || rgbDst == "Unsupported" || alphaSrc == "Unsupported" ||
                alphaDst == "Unsupported" || rgbOp == "Unsupported" || alphaOp == "Unsupported") {
                suggestion = "No BlendDesc API exists for these backend-only blend values.";
            } else {
                suggestion = "shader.setBlendDesc(BlendDesc{{BlendFactor::" + rgbSrc + ", BlendFactor::" + rgbDst +
                    ", BlendOp::" + rgbOp + "}, {BlendFactor::" + alphaSrc + ", BlendFactor::" + alphaDst +
                    ", BlendOp::" + alphaOp + "}});";
            }
        }
        logWarning("Shader") << (label && *label ? std::string(label) + ": " : "")
            << "the blend in createPipelineDesc() (rgb " << rgbSrc << "/" << rgbDst
            << (rgbOp == "Add" ? "" : " " + rgbOp) << ", alpha " << alphaSrc << "/" << alphaDst
            << (alphaOp == "Add" ? "" : " " + alphaOp)
            << ") is ignored since v0.9.1 (#1757).\n"
            << (hasOwnBlend_ ? "Draws use this shader's own blend." : usesTargetBlendMode_()
                ? "Draws use the current global blend mode (Alpha unless you call tc::setBlendMode())."
                : "Draws use no-blend overwrite.")
            << " To keep this blend for this shader:\n    " << suggestion;
    }

    internal::PipelineSelection selectDrawPipeline_(bool generated, sg_index_type generatedIndex = SG_INDEXTYPE_NONE,
                                                     PrimitiveType type = PrimitiveType::Triangles) {
        refreshPipelineRecipes_();
        auto& target = internal::currentTarget();
        auto& recipe = !generated ? (type == PrimitiveType::Points ? pointPipelineRecipe_
            : type == PrimitiveType::Lines || type == PrimitiveType::LineStrip ? linePipelineRecipe_ : pipelineRecipe_)
            : generatedIndex == SG_INDEXTYPE_UINT16 ? indexedPipelineRecipe16_
            : generatedIndex == SG_INDEXTYPE_UINT32 ? indexedPipelineRecipe32_ : vertexPipelineRecipe_;
        if (!hasOwnBlend_ && !usesTargetBlendMode_()) {
            return recipe.select(target);
        }
        const auto mode = hasOwnBlend_ ? ownBlendMode_ : target.currentBlendMode;
        const auto& custom = hasOwnBlend_ ? ownBlendDesc_ : target.customBlendDesc;
        const auto customId = hasOwnBlend_ ? internal::blendDescId(custom) : target.customBlendId;
        // Keep blend overrides distinct from recipe.select(), including Alpha (0).
        const uint64_t variant = uint64_t(internal::PipelineRole::Shader) | (uint64_t(1) << 16) | (uint64_t(mode) << 8) |
            (uint64_t(mode == BlendMode::Custom ? customId : 0) << 32);
        const auto selected = target.selectPipeline({recipe.revision(), variant}, [&] {
            auto desc = recipe.key().desc;
            desc.colors[0].blend = internal::blendState2D(mode, custom);
            desc.depth.write_enabled = desc.depth.write_enabled && internal::blendModeWritesDepth(mode);
            return internal::PipelineKey::raw(internal::PipelineRole::Shader, desc);
        });
        return {selected.immediate, selected.raw, target.resources().rawCache};
    }

    // Subclasses can write recipe_ directly. Compare its snapshot before the
    // last-selection fast path; rebuild the variants only after a change.
    void refreshPipelineRecipes_() {
        if (std::memcmp(&recipe_, &cachedRecipe_, sizeof(recipe_)) == 0) return;
        pipelineRecipe_.reset(internal::PipelineKey::raw(internal::PipelineRole::Shader, recipe_));
        resetVertexRecipes_();
        std::memcpy(&cachedRecipe_, &recipe_, sizeof(recipe_));
    }
    sg_pipeline_desc cachedRecipe_ = {};

    void snapshotUniforms_(internal::DeferredShaderDraw& draw) const {
        draw.uniforms.reserve(pendingUniforms.size());
        for (const auto& [slot, bytes] : pendingUniforms) draw.uniforms.emplace_back(slot, bytes);
    }

    void enqueueDraw_(internal::DeferredShaderDraw draw) {
        auto& wctx = internal::currentWindowContext();
        // Replay may precede this layer's scissor commands. Capture the clip
        // now, including the full attachment when clipping is inactive.
        const auto& target = *wctx.currentTarget;
        const auto& clip = target.currentScissor;
        draw.scissor = {clip.active ? clip.x : 0, clip.active ? clip.y : 0,
                        clip.active ? clip.w : float(target.width),
                        clip.active ? clip.h : float(target.height)};
        if (wctx.currentTarget->isFbo) {
            // Defer into the per-FBO list; flushed per-layer by
            // RenderTarget::flushLayers() at Fbo::end()/clearColor(). Bump the FBO
            // layer so 2D drawn after this composites on top of it, matching
            // the deferred PBR/point pattern (tcMeshPbrPipeline.h).
            draw.layerId = wctx.currentTarget->sglLayerNext;
            if (!internal::appendTargetRecording(*wctx.currentTarget, wctx.currentTarget->deferredShaderDraws, std::move(draw))) return;
            wctx.currentTarget->advanceLayer();
        } else {
            // Swapchain: executed in present() between sokol_gl layers.
            draw.layerId = wctx.currentTarget->sglLayerNext - 1;  // Layer before this shader
            if (!internal::appendTargetRecording(*wctx.currentTarget, wctx.currentTarget->deferredShaderDraws, std::move(draw))) return;
        }
    }

    bool hasStorageBuffers_ = false;
    bool hasVertexAttributes_ = false;
    static void warnStorageBuffer(const char* message) {
        static OnceGate warned;
        if (warned.isFirstTime()) logWarning("Shader") << message;
    }
    static bool validateTextureSlot(int slot, sg_sampler sampler) {
        if (slot < 0 || slot >= SG_MAX_VIEW_BINDSLOTS) {
            static OnceGate warned;
            if (warned.isFirstTime()) {
                logWarning("Shader") << "Texture slot " << slot << " is outside [0, "
                    << SG_MAX_VIEW_BINDSLOTS << "); ignored";
            }
            return false;
        }
        if (slot >= SG_MAX_SAMPLER_BINDSLOTS && sampler.id != SG_INVALID_ID) {
            static OnceGate warned;
            if (warned.isFirstTime()) {
                logWarning("Shader") << "Sampler for texture slot " << slot
                    << " is ignored; use a sampler at binding [0, "
                    << SG_MAX_SAMPLER_BINDSLOTS << ")";
            }
        }
        return true;
    }

    std::shared_ptr<internal::ShaderStreamState> stream_;

    void moveFrom(Shader&& other) {
        hasOwnBlend_ = std::exchange(other.hasOwnBlend_, false);
        ownBlendMode_ = other.ownBlendMode_;
        ownBlendDesc_ = other.ownBlendDesc_;
        shader = other.shader;
        recipe_ = other.recipe_;
        std::memcpy(&cachedRecipe_, &other.cachedRecipe_, sizeof(cachedRecipe_));
        pipelineRecipe_ = std::move(other.pipelineRecipe_);
        linePipelineRecipe_ = std::move(other.linePipelineRecipe_);
        pointPipelineRecipe_ = std::move(other.pointPipelineRecipe_);
        vertexPipelineRecipe_ = std::move(other.vertexPipelineRecipe_);
        indexedPipelineRecipe16_ = std::move(other.indexedPipelineRecipe16_);
        indexedPipelineRecipe32_ = std::move(other.indexedPipelineRecipe32_);
        vertexBuffer = other.vertexBuffer;
        indexBuffer = other.indexBuffer;
        loaded = other.loaded;
        hasStorageBuffers_ = std::exchange(other.hasStorageBuffers_, false);
        hasVertexAttributes_ = std::exchange(other.hasVertexAttributes_, false);
        stream_ = std::move(other.stream_);
        pendingViews = std::move(other.pendingViews);
        pendingUniforms = std::move(other.pendingUniforms);
        imageViews_ = std::move(other.imageViews_);

        other.shader = {};
        other.vertexBuffer = {};
        other.indexBuffer = {};
        other.loaded = false;
    }
};

// Scope-bound form of begin()/end(); the explicit pair remains the main form.
class [[nodiscard]] TC_LUA_SKIP ShaderScope {
public:
    ~ShaderScope() { if (!internal::frameworkShutdown()) owner_.end(); }
    ShaderScope(const ShaderScope&) = delete;
    ShaderScope& operator=(const ShaderScope&) = delete;
    ShaderScope(ShaderScope&&) = delete;
    ShaderScope& operator=(ShaderScope&&) = delete;

private:
    explicit ShaderScope(Shader& owner) : owner_(owner) { owner_.begin(); }
    friend ShaderScope Shader::scoped();
    Shader& owner_;
};

TC_LUA_SKIP [[nodiscard]] inline ShaderScope Shader::scoped() { return ShaderScope(*this); }

// ---------------------------------------------------------------------------
// ShaderWriter::end() implementation (needs Shader class)
// ---------------------------------------------------------------------------
inline void internal::ShaderWriter::end() {
    Shader* shader = internal::getCurrentShader();
    if (shader && !failed && !vertices.empty()) {
        // Apply current transformation matrix to vertices
        Mat4 mat = getMatrix();
        for (auto& v : vertices) {
            Vec3 transformed = mat * Vec3(v.x, v.y, v.z);
            v.x = transformed.x;
            v.y = transformed.y;
            v.z = transformed.z;
        }
        if (vertices.size() > (size_t)INT_MAX) internal::reportImportError("Shader", "shader vertex count cannot be represented");
        else shader->submitVertices(vertices.data(), (int)vertices.size(), currentType);
    }
    vertices.clear();
}

// ---------------------------------------------------------------------------
// Global functions
// ---------------------------------------------------------------------------

inline void pushShader(Shader& shader) {
    shader.begin();
}

inline void popShader() {
    Shader* current = internal::getCurrentShader();
    if (current) {
        current->end();
    }
}

// NOTE: the frame-end shader-stack reset is internal::resetShaderStack()
// (defined in tcVertexWriter.h, called from present()). A second public
// resetShaderStack() that drained the stack via popShader() used to live
// here but had no callers — removed during the internal:: consolidation.

// ---------------------------------------------------------------------------
// FullscreenShader - Fullscreen effect shader (position + texcoord layout)
// ---------------------------------------------------------------------------
class FullscreenShader : public Shader {
    bool usesTargetBlendMode_() const override { return false; }
    sg_blend_state defaultBlendState_() const override { return {}; }

public:
    FullscreenShader() = default;

    // Set fragment uniform block 0 (call before draw). Copies raw bytes.
    // T must match the sokol-shdc <block>_t layout, including padding;
    // prefer the generated type (GLSL vec4 maps to float[4] by default).
    template<typename T>
    void setParams(const T& params) {
        paramsData_.resize(sizeof(T));
        std::memcpy(paramsData_.data(), &params, sizeof(T));
    }

    // Draw fullscreen quad with shader
    void draw() {
        if (internal::isAutomaticShadowReplay()) return;
        if (!loaded) return;

        // Ensure render pass is active (swapchain or FBO)
        if (!internal::ensureCurrentPass()) return;

        // Submit all preceding layers, including deferred user shaders, meshes
        // and points. Advance the command base so end()/present() cannot blend
        // that content a second time after this fullscreen draw.
        internal::currentTarget().flushLayers();

        // Match the pipeline to the current target (swapchain vs FBO format).
        const auto selected = selectPipelineForCurrentTarget_();
        if (!selected.raw.id) return;

        sg_bindings bind = {};
        bind.vertex_buffers[0] = vertexBuffer;
        bind.index_buffer = indexBuffer;
        // Apply inputs set via setTexture(slot, view, sampler), so a plain
        // FullscreenShader can sample a source without a setupBindings() override.
        fillTextureBindings(bind);
        setupBindings(bind);
        if (!validateStorageBindings(bind)) return;
        sg_apply_pipeline(selected.raw);
        internal::applyDrawStencilRef(internal::currentTarget().stencilDescKey);
        sg_apply_bindings(&bind);

        // Apply uniform params
        if (!paramsData_.empty()) {
            sg_range range = { paramsData_.data(), paramsData_.size() };
            sg_apply_uniforms(0, &range);
        }

        sg_draw(0, 6, 1);

        sg_reset_state_cache();
        internal::applyTargetDrawingState();
    }

protected:
    sg_pipeline_desc createPipelineDesc() override {
        sg_pipeline_desc desc = {};

        // Fullscreen shader layout: position(2) + texcoord(2)
        desc.layout.attrs[0].format = SG_VERTEXFORMAT_FLOAT2;  // position
        desc.layout.attrs[1].format = SG_VERTEXFORMAT_FLOAT2;  // texcoord

        // A fullscreen pass covers the whole target, so OVERWRITE by default (no
        // blend). Blending would composite over existing content — and for a
        // premultiplied-alpha source (e.g. blurring an FBO) it re-premultiplies
        // every pass, darkening/desaturating the result. Subclasses may override
        // this to enable blending, or use setBlendMode() / setBlendDesc()
        // to composite this shader over existing content.
        desc.colors[0].blend.enabled = false;

        // Index buffer for quad
        desc.index_type = SG_INDEXTYPE_UINT16;

        desc.label = "tc_fullscreen_pipeline";
        return desc;
    }

    void createVertexBuffer() override {
        // Immutable fullscreen quad
        float vertices[] = {
            // position    texcoord
            -1.0f, -1.0f,  0.0f, 1.0f,
             1.0f, -1.0f,  1.0f, 1.0f,
             1.0f,  1.0f,  1.0f, 0.0f,
            -1.0f,  1.0f,  0.0f, 0.0f,
        };

        sg_buffer_desc vbufDesc = {};
        vbufDesc.data = SG_RANGE(vertices);
        vbufDesc.label = "tc_fullscreen_vertices";
        vertexBuffer = sg_make_buffer(&vbufDesc);

        uint16_t indices[] = { 0, 1, 2, 0, 2, 3 };
        sg_buffer_desc ibufDesc = {};
        ibufDesc.usage.index_buffer = true;
        ibufDesc.data = SG_RANGE(indices);
        ibufDesc.label = "tc_fullscreen_indices";
        indexBuffer = sg_make_buffer(&ibufDesc);
    }

private:
    std::vector<uint8_t> paramsData_;
};

} // namespace trussc
