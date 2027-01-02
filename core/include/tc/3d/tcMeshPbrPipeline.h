#pragma once

// =============================================================================
// tcMeshPbrPipeline.h - Internal GPU pipeline for PBR mesh rendering
// =============================================================================
//
// Singleton sg_shader + sg_pipeline used by Mesh::drawGpuPbr() to evaluate
// Cook-Torrance PBR in the fragment shader. Not part of the public API.
//
// Include order (enforced by TrussC.h):
//   1. tcLightingState.h          (currentMaterial)
//   2. tcMaterial.h               (Material class)
//   3. tcLight.h                  (Light class)
//   4. tcMesh.h                   (Mesh class with drawGpuPbr() declaration)
//   5. tc/gpu/shaders/meshPbr.glsl.h (generated sokol-shdc output)
//   6. tcMeshPbrPipeline.h        (this file; defines Mesh::drawGpuPbr())
//
// Draw submission:
//   - Pipelines are cached per (color format, sample count, primitive kind), so both the
//     swapchain and Fbo passes are supported render targets.
//   - ALL PBR draws are deferred: swapchain draws into the per-layer flush
//     (RenderTarget::flushLayers), Fbo draws into their target queue (flushed at
//     Fbo::end()), so they composite with sokol_gl 2D in submission order.
//     Captured sg_buffer handles stay valid because Mesh defers buffer
//     destruction to end of frame (internal::deferGpuDestroy,
//     tcGpuDestroyQueue.h).
//
// =============================================================================

#include <array>
#include <cstring>
#include <map>
#include <tuple>
#include <vector>

#include "tc/gpu/shaders/meshPbr.glsl.h"
#include "tc/gpu/shaders/shadowDepth.glsl.h"
#include "tc/graphics/tcClipSpace.h"

namespace trussc {
namespace internal {

// A fully-resolved PBR mesh draw, captured at submission time (pipeline +
// bindings + packed uniforms) so it can be replayed later. Used to defer
// swapchain PBR draws into the same per-layer flush as sokol_gl 2D and deferred
// shaders, so everything composites in submission order. See PbrPipeline::drawMesh.
struct PbrDrawCommand {
    sg_pipeline        pip;
    std::shared_ptr<PipelineGeneration> generation;
    std::shared_ptr<ShadowStorage> shadowGeneration;
    sg_bindings        bind;
    tc_pbr_vs_params_t vsp;
    tc_pbr_fs_params_t fsp;
    tc_pbr_fs_shared_t shared;
    int                indexCount;
    int                vertexCount;
    uint32_t           stencilDescKey = 0;
};

// Resolve the GPU light list once per draw; all texture and shadow indices use
// this same compact order. Registration itself is unchanged by disable().
struct PbrLightList {
    std::array<Light*, maxLights> lights{};
    size_t count = 0;
    size_t size() const { return count; }
    bool empty() const { return count == 0; }
    Light* operator[](size_t i) const { return lights[i]; }
    Light* front() const { return lights[0]; }
    Light* back() const { return lights[count - 1]; }
};

inline PbrLightList enabledPbrLights(const std::vector<Light*>& lights) {
    PbrLightList result;
    // Bound (shader): packed lights must fit the shader's MAX_LIGHTS uniform arrays.
    for (auto* light : lights) {
        if (light && light->isEnabled()) result.lights[result.count++] = light;
        if (result.size() == maxLights) break;
    }
    return result;
}

inline int pbrShadowLightIndex(const PbrLightList& enabled, const Light* light) {
    if (!light || !light->isShadowEnabled()) return -1;
    for (int i = 0; i < static_cast<int>(enabled.size()); ++i) {
        if (enabled[i] == light) return i;
    }
    return -1;
}

inline void packPbrLightColors(tc_pbr_fs_shared_t& fsp, int i, const Light& light) {
    const Color& c = light.getDiffuse();
    fsp.lightColorIntensity[i][0] = c.r;
    fsp.lightColorIntensity[i][1] = c.g;
    fsp.lightColorIntensity[i][2] = c.b;
    fsp.lightColorIntensity[i][3] = light.getIntensity();
    const Color& ambient = light.getAmbient();
    const Color& specular = light.getSpecular();
    fsp.lightAmbientSum[0] += ambient.r;
    fsp.lightAmbientSum[1] += ambient.g;
    fsp.lightAmbientSum[2] += ambient.b;
    fsp.lightSpecular[i][0] = specular.r;
    fsp.lightSpecular[i][1] = specular.g;
    fsp.lightSpecular[i][2] = specular.b;
}

// Which registered lights get the PBR shader's single projector slot and
// single IES slot. The projector slot goes to the first Spot light with a
// projection texture, the IES slot to the first light with an IES profile,
// both among the first maxLights entries (the ones the shader sees). The
// overflow flags are set when a further light of that kind gets no slot.
// Pure (no GPU access), so it is testable headless.
struct PbrSpecialLightSlots {
    int projectorIndex = -1;          // index into the light list, -1 = none
    int iesIndex = -1;                // index into the light list, -1 = none
    bool projectorOverflow = false;   // another projector light got no slot
    bool iesOverflow = false;         // another IES light got no slot
};

template<class LightList>
inline PbrSpecialLightSlots selectPbrSpecialLightSlots(const LightList& lights) {
    PbrSpecialLightSlots r;
    int n = static_cast<int>(lights.size());
    if (n > maxLights) n = maxLights;
    for (int i = 0; i < n; ++i) {
        const Light& L = *lights[i];
        if (L.getType() == LightType::Spot && L.hasProjectionTexture()) {
            if (r.projectorIndex < 0) r.projectorIndex = i;
            else r.projectorOverflow = true;
        }
        if (L.hasIesProfile()) {
            if (r.iesIndex < 0) r.iesIndex = i;
            else r.iesOverflow = true;
        }
    }
    return r;
}
struct DeferredPbrDraw {
    int layerId;
    PbrDrawCommand cmd;
    int sglCommandCount = -1;
};

// Each target owns its PBR queue and the layer counter shared with shaders,
// points and sokol_gl. Fbo::end()/clearColor() and present() retain their
// existing per-layer replay paths.

class PbrPipeline {
public:
    bool ensureProgram(bool cutout, bool vertexColors) {
        const int color = vertexColors ? 1 : 0;
        const int variant = cutout ? 1 : 0;
        if (programAttempted_[variant][color]) return programReady_[variant][color];
        programAttempted_[variant][color] = true; // failed programs are not retried
        auto& shader = cutout ? cutoutShader_[color] : shader_[color];
        const auto backend = sg_query_backend();
        shader = sg_make_shader(cutout
            ? (vertexColors ? tc_pbr_pbr_mesh_cutout_shader_desc(backend)
                            : tc_pbr_pbr_mesh_cutout_no_color_shader_desc(backend))
            : (vertexColors ? tc_pbr_pbr_mesh_shader_desc(backend)
                            : tc_pbr_pbr_mesh_no_color_shader_desc(backend)));
        programReady_[variant][color] = internal::internalShaderReady(shader, cutout ? "PBR cutout" : "PBR");
        if (!programReady_[variant][color]) return false;
        sg_pipeline_desc pd = {};

        pd.layout.attrs[ATTR_tc_pbr_pbr_mesh_position].format  = SG_VERTEXFORMAT_FLOAT3;
        pd.layout.attrs[ATTR_tc_pbr_pbr_mesh_normal].format    = SG_VERTEXFORMAT_FLOAT3;
        pd.layout.attrs[ATTR_tc_pbr_pbr_mesh_texcoord0].format = SG_VERTEXFORMAT_FLOAT2;
        pd.layout.attrs[ATTR_tc_pbr_pbr_mesh_tangent].format   = SG_VERTEXFORMAT_FLOAT4;
        // Mesh uploads retain color storage even when the shader omits it.
        pd.layout.buffers[0].stride = 64;

        pd.depth.compare = SG_COMPAREFUNC_LESS_EQUAL;
        pd.depth.write_enabled = true;
        pd.depth.pixel_format = SG_PIXELFORMAT_DEPTH_STENCIL;
        pd.cull_mode = SG_CULLMODE_NONE;

        pd.colors[0].blend.enabled = false;

        pd.index_type = SG_INDEXTYPE_UINT32;
        pd.primitive_type = SG_PRIMITIVETYPE_TRIANGLES;
        pd.label = "tc_mesh_pbr_pipeline";

        pd.shader = shader;
        pd.layout.attrs[ATTR_tc_pbr_pbr_mesh_color0].format =
            vertexColors ? SG_VERTEXFORMAT_FLOAT4 : SG_VERTEXFORMAT_INVALID;
        for (int mode = 0; mode < 3; ++mode) {
            if ((mode == static_cast<int>(AlphaMode::Cutout)) != cutout) continue;
            const bool blending = mode == static_cast<int>(AlphaMode::Blend);
            pd.depth.write_enabled = !blending;
            pd.colors[0].blend.enabled = blending;
            if (blending) {
                pd.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
                pd.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
                pd.colors[0].blend.src_factor_alpha = SG_BLENDFACTOR_ONE;
                pd.colors[0].blend.dst_factor_alpha = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
            }
            pd.primitive_type = SG_PRIMITIVETYPE_TRIANGLES;
            pbrRecipes_[mode][0][color].reset(PipelineKey::raw(PipelineRole::Pbr, pd));
            pd.primitive_type = SG_PRIMITIVETYPE_LINES;
            pbrRecipes_[mode][1][color].reset(PipelineKey::raw(PipelineRole::Pbr, pd));
            if (blending) {
                pd.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_ONE;
                pd.primitive_type = SG_PRIMITIVETYPE_TRIANGLES;
                premultRecipes_[0][color].reset(PipelineKey::raw(PipelineRole::Pbr, pd));
                pd.primitive_type = SG_PRIMITIVETYPE_LINES;
                premultRecipes_[1][color].reset(PipelineKey::raw(PipelineRole::Pbr, pd));
            }
        }
        return true;
    }

    // Internal test observation; shadow depth programs are excluded.
    int programCount() const {
        int count = 0;
        for (const auto& variants : programReady_)
            for (bool ready : variants) count += ready;
        return count;
    }

    PipelineSelection getPipeline(bool lines = false, AlphaMode mode = AlphaMode::Opaque,
                                  bool premultiplied = false, bool vertexColors = true) {
        if (!ensureProgram(mode == AlphaMode::Cutout, vertexColors)) return {};
        if (premultiplied && mode == AlphaMode::Blend)
            return premultRecipes_[lines ? 1 : 0][vertexColors ? 1 : 0].select(currentTarget());
        return pbrRecipes_[static_cast<int>(mode)][lines ? 1 : 0][vertexColors ? 1 : 0].select(currentTarget());
    }

    // Draw a single Mesh with the current PBR state.
    // Assumes mesh has uploaded GPU buffers and currentMaterial is set.
    void drawMesh(const Mesh& mesh, const Texture* baseColorTextureOverride = nullptr) {
        // Lighting / material / environment / shadow state is all per-window.
        auto& wctx = internal::currentWindowContext();
        const auto activeLights = enabledPbrLights(wctx.activeLights);
        auto& sh = wctx.shadow;
        const auto shadowGeneration = sh.storage;

        const Texture* baseColorTexture = baseColorTextureOverride
            ? baseColorTextureOverride : wctx.currentMaterial->getBaseColorTexture();
        // A missing/pending explicit image overrides the material map with
        // identity, just as an unbound texture does. Never capture zero handles.
        if (baseColorTexture && (!baseColorTexture->isAllocated() ||
            sg_query_view_state(baseColorTexture->getView()) != SG_RESOURCESTATE_VALID ||
            sg_query_sampler_state(baseColorTexture->getSampler()) != SG_RESOURCESTATE_VALID)) {
            baseColorTexture = nullptr;
        }
        const bool premultiplied = baseColorTexture && baseColorTexture->isPremultipliedAlpha() &&
            currentTarget().currentBlendMode == BlendMode::Alpha;
        const auto selection = getPipeline(isLineMesh(mesh.getMode()), wctx.currentMaterial->getAlphaMode(), premultiplied, mesh.hasColors());
        sg_pipeline pip = selection.raw;
        if (!pip.id) return;

        // --- Bindings -------------------------------------------------------
        sg_bindings bind = {};
        bind.vertex_buffers[0] = mesh.getGpuVertexBuffer();
        if (mesh.getGpuIndexCount() > 0) {
            bind.index_buffer = mesh.getGpuIndexBuffer();
        }

        // IBL resources. When no environment is bound we still have to supply
        // valid view/sampler handles because sokol-gfx validates bindings;
        // fall back to whatever the environment-less defaults are on the GPU
        // (a 1x1 black cubemap / 2D texture held by the pipeline singleton).
        Environment* env = wctx.currentEnvironment;
        bool hasIbl = (env != nullptr && env->isLoaded());
        ensureFallbacks();
        if (hasIbl) {
            bind.views[VIEW_tc_pbr_irradianceMap] = env->getIrradianceMap().getView();
            bind.views[VIEW_tc_pbr_prefilterMap]  = env->getPrefilterMap().getView();
            bind.views[VIEW_tc_pbr_brdfLut]       = env->getBrdfLut().getView();
            bind.samplers[SMP_tc_pbr_irradianceSmp] = env->getIrradianceMap().getSampler();
            bind.samplers[SMP_tc_pbr_prefilterSmp]  = env->getPrefilterMap().getSampler();
            bind.samplers[SMP_tc_pbr_brdfLutSmp]    = env->getBrdfLut().getSampler();
        } else {
            bind.views[VIEW_tc_pbr_irradianceMap] = fallbackCubeView_;
            bind.views[VIEW_tc_pbr_prefilterMap]  = fallbackCubeView_;
            bind.views[VIEW_tc_pbr_brdfLut]       = fallback2dView_;
            bind.samplers[SMP_tc_pbr_irradianceSmp] = fallbackSampler_;
            bind.samplers[SMP_tc_pbr_prefilterSmp]  = fallbackSampler_;
            bind.samplers[SMP_tc_pbr_brdfLutSmp]    = fallbackSampler_;
        }

        // Material reference (used for both normal map binding and uniform packing)
        const Material& pbrMat = *wctx.currentMaterial;

        // The shader has one projector slot and one IES slot: the first
        // projector light and the first IES light get them.
        const PbrSpecialLightSlots slots = selectPbrSpecialLightSlots(activeLights);
        const int projectorLightIdx = slots.projectorIndex;
        const int iesLightIdx = slots.iesIndex;
        if (slots.projectorOverflow && projectorSlotWarned_.isFirstTime()) {
            logWarning("TrussC") << "PBR: more than one projector light (Spot "
                << "light with setProjectionTexture()); only the first gets the "
                << "projector slot, the others light as plain spot lights";
        }
        if (slots.iesOverflow && iesSlotWarned_.isFirstTime()) {
            logWarning("TrussC") << "PBR: more than one light with an IES "
                << "profile; only the first gets the IES slot, the others light "
                << "without their profile";
        }

        // Normal map from Material (or fallback flat normal)
        bool hasNormalMap = pbrMat.hasNormalMap();
        if (hasNormalMap) {
            bind.views[VIEW_tc_pbr_normalMap]      = pbrMat.getNormalMap()->getView();
            bind.samplers[SMP_tc_pbr_normalMapSmp] = pbrMat.getNormalMap()->getSampler();
        } else {
            bind.views[VIEW_tc_pbr_normalMap]      = fallbackNormalView_;
            bind.samplers[SMP_tc_pbr_normalMapSmp] = fallbackSampler_;
        }

        // Projector texture (or fallback)
        if (projectorLightIdx >= 0) {
            const Texture* pTex = activeLights[projectorLightIdx]->getProjectionTexture();
            bind.views[VIEW_tc_pbr_projectorTex]       = pTex->getView();
            bind.samplers[SMP_tc_pbr_projectorTexSmp]  = pTex->getSampler();
        } else {
            bind.views[VIEW_tc_pbr_projectorTex]       = fallbackNormalView_;  // reuse 1x1 fallback
            bind.samplers[SMP_tc_pbr_projectorTexSmp]  = fallbackSampler_;
        }

        // IES profile texture (or fallback white = no angular modulation)
        if (iesLightIdx >= 0) {
            const IesProfile* ies = activeLights[iesLightIdx]->getIesProfile();
            bind.views[VIEW_tc_pbr_iesProfileTex]       = ies->getView();
            bind.samplers[SMP_tc_pbr_iesProfileTexSmp]  = ies->getSampler();
        } else {
            bind.views[VIEW_tc_pbr_iesProfileTex]       = fallbackIesView_;
            bind.samplers[SMP_tc_pbr_iesProfileTexSmp]  = fallbackSampler_;
        }

        // PBR material texture maps (or fallback white = identity multiplication)
        auto bindMatTex = [&](int viewSlot, int smpSlot, const Texture* tex) {
            if (tex) {
                bind.views[viewSlot]    = tex->getView();
                bind.samplers[smpSlot]  = tex->getSampler();
            } else {
                bind.views[viewSlot]    = fallbackWhiteView_;
                bind.samplers[smpSlot]  = fallbackSampler_;
            }
        };
        bindMatTex(VIEW_tc_pbr_baseColorTex,          SMP_tc_pbr_baseColorTexSmp,          baseColorTexture);
        bindMatTex(VIEW_tc_pbr_metallicRoughnessTex,  SMP_tc_pbr_metallicRoughnessTexSmp,  pbrMat.getMetallicRoughnessTexture());
        bindMatTex(VIEW_tc_pbr_emissiveTex,           SMP_tc_pbr_emissiveTexSmp,           pbrMat.getEmissiveTexture());
        bindMatTex(VIEW_tc_pbr_occlusionTex,          SMP_tc_pbr_occlusionTexSmp,          pbrMat.getOcclusionTexture());

        // Shadow map texture array (or fallback array = never sampled because
        // the shader sees numShadowSlots == 0)
        if (sh.count > 0 && shadowGeneration) {
            bind.views[VIEW_tc_pbr_shadowMap]      = shadowGeneration->colorTexture;
            bind.samplers[SMP_tc_pbr_shadowMapSmp] = shadowGeneration->sampler;
        } else {
            bind.views[VIEW_tc_pbr_shadowMap]      = fallbackShadowArrayView_;
            bind.samplers[SMP_tc_pbr_shadowMapSmp] = fallbackShadowSampler_;
        }

        // (bindings applied later, in executePbrDraw)

        // --- vs_params ------------------------------------------------------
        tc_pbr_vs_params_t vsp = {};
        // TrussC Mat4 is row-major; GLSL mat4 is column-major. Transpose the
        // storage before upload so shader can use the conventional `model * v`.
        Mat4 modelT = ::trussc::internal::getDefaultContext().getMatrix().transposed();
        Mat4 viewProj = wctx.currentTarget->camera.currentProjectionMatrix * wctx.currentTarget->camera.currentViewMatrix;
        Mat4 viewProjT = viewProj.transposed();
        Mat4 normalMatT = meshNormalMatrix(::trussc::internal::getDefaultContext().getMatrix()).transposed();

        std::memcpy(vsp.model,     modelT.m,     sizeof(vsp.model));
        std::memcpy(vsp.viewProj,  viewProjT.m,  sizeof(vsp.viewProj));
        std::memcpy(vsp.normalMat, normalMatT.m, sizeof(vsp.normalMat));

        // --- fs_params ------------------------------------------------------
        tc_pbr_fs_params_t fsp = {};
        tc_pbr_fs_shared_t shared = {};
        const Color& bc = pbrMat.getBaseColor();
        fsp.alphaParams[0] = hasNormalMap ? 1.0f : 0.0f;
        fsp.alphaParams[1] = pbrMat.getAlphaCutoff();
        fsp.alphaParams[2] = premultiplied ? 1.0f : 0.0f;
        fsp.alphaParams[3] = premultiplied && pbrMat.getAlphaMode() == AlphaMode::Blend ? 1.0f : 0.0f;
        fsp.baseColor[0] = bc.r;
        fsp.baseColor[1] = bc.g;
        fsp.baseColor[2] = bc.b;
        fsp.baseColor[3] = bc.a;
        fsp.pbrParams[0] = pbrMat.getMetallic();
        fsp.pbrParams[1] = pbrMat.getRoughness();
        fsp.pbrParams[2] = pbrMat.getAo();
        fsp.pbrParams[3] = pbrMat.getEmissiveStrength();
        const Color& em = pbrMat.getEmissive();
        fsp.emissive[0] = em.r;
        fsp.emissive[1] = em.g;
        fsp.emissive[2] = em.b;
        fsp.emissive[3] = 0.0f;

        const Vec3& cam = wctx.currentTarget->camera.cameraPosition;
        int numLights = static_cast<int>(activeLights.size());
        if (numLights > internal::maxLights) numLights = internal::maxLights;
        shared.cameraPos[0] = cam.x;
        shared.cameraPos[1] = cam.y;
        shared.cameraPos[2] = cam.z;
        shared.cameraPos[3] = static_cast<float>(numLights);

        // iblParams: x=hasIbl, y=prefilterMaxLod, z=exposure, w=unused
        shared.iblParams[0] = hasIbl ? 1.0f : 0.0f;
        shared.iblParams[1] = hasIbl ? static_cast<float>(env->getPrefilterMipLevels() - 1) : 0.0f;
        shared.iblParams[2] = wctx.pbrExposure;

        for (int i = 0; i < numLights; i++) {
            const Light& L = *activeLights[i];
            if (L.getType() == LightType::Directional) {
                const Vec3& d = L.getDirection();
                shared.lightPosType[i][0] = d.x;
                shared.lightPosType[i][1] = d.y;
                shared.lightPosType[i][2] = d.z;
                shared.lightPosType[i][3] = 0.0f;
            } else {
                // Point and Spot both use position
                const Vec3& p = L.getPos();
                shared.lightPosType[i][0] = p.x;
                shared.lightPosType[i][1] = p.y;
                shared.lightPosType[i][2] = p.z;
                shared.lightPosType[i][3] = (L.getType() == LightType::Spot) ? 2.0f : 1.0f;
            }

            // Light colors and attenuation (common to all types)
            packPbrLightColors(shared, i, L);
            shared.lightAttenuation[i][0] = L.getConstantAttenuation();
            shared.lightAttenuation[i][1] = L.getLinearAttenuation();
            shared.lightAttenuation[i][2] = L.getQuadraticAttenuation();
            shared.lightAttenuation[i][3] = 0.0f;

            // Spot direction + cone angles
            if (L.getType() == LightType::Spot) {
                const Vec3& sd = L.getDirection();
                shared.lightSpotDir[i][0] = sd.x;
                shared.lightSpotDir[i][1] = sd.y;
                shared.lightSpotDir[i][2] = sd.z;
                shared.lightSpotDir[i][3] = L.getSpotInnerCos();
                shared.lightAttenuation[i][3] = L.getSpotOuterCos();
            }
            // For point lights with IES, pack direction into spotDir so the
            // shader can compute the vertical angle. Default direction (0,-1,0)
            // corresponds to a downlight mounting.
            else if (L.getType() == LightType::Point && L.hasIesProfile()) {
                const Vec3& sd = L.getDirection();
                shared.lightSpotDir[i][0] = sd.x;
                shared.lightSpotDir[i][1] = sd.y;
                shared.lightSpotDir[i][2] = sd.z;
            }
        }

        // Projector VP matrix (single projector, first spot with texture)
        shared.projectorParams[0] = static_cast<float>(projectorLightIdx);
        // Captured with the draw, including deferred replay in this public Fbo.
        shared.projectorParams[1] = currentTarget().rectangleOriginTopLeft() ? 0.0f : 1.0f;
        if (projectorLightIdx >= 0) {
            Mat4 pvp = activeLights[projectorLightIdx]->computeProjectorViewProj();
            Mat4 pvpT = pvp.transposed();
            std::memcpy(shared.projectorViewProj, pvpT.m, sizeof(shared.projectorViewProj));
        }

        // IES profile params
        shared.iesParams[0] = static_cast<float>(iesLightIdx);
        if (iesLightIdx >= 0) {
            shared.iesParams[1] = activeLights[iesLightIdx]->getIesProfile()->getMaxVerticalAngle();
            shared.iesParams[2] = 0.0f;
            shared.iesParams[3] = 0.0f;
        }

        // PBR texture map flags
        fsp.texFlags[0] = (baseColorTexture != nullptr)          ? 1.0f : 0.0f;
        fsp.texFlags[1] = pbrMat.hasMetallicRoughnessTexture()  ? 1.0f : 0.0f;
        fsp.texFlags[2] = pbrMat.hasEmissiveTexture()           ? 1.0f : 0.0f;
        fsp.texFlags[3] = pbrMat.hasOcclusionTexture()          ? 1.0f : 0.0f;

        // Shadow slots: per-slot light VP matrices and params, packed by VALUE
        // so deferred draws replay with the shadow state that was current at
        // submission time (issue #192). Each window owns its mutable array;
        // the command pins its generation. The target stack consumes earlier
        // consumers before a same-owner shadow pass rewrites a sampled slot.
        // Slot data refreshes every frame that runs a shadow pass. Draws
        // submitted before the first shadow pass of a frame may still use the
        // previous frame's slots (intentional, one frame old at most). If the
        // slots are older than that, the app stopped calling beginShadowPass()
        // entirely -- expose zero slots instead of ghost shadows from a stale
        // map (the per-frame slot reset only runs inside beginShadowPass()).
        // Per-window shadow key (Fix 3/5): internal::resourceFrameKey() is the CURRENT
        // window's base-equivalent resource key, and sh is this window's slot state.
        int liveSlotCount = (shadowGeneration && sh.frame + 1 >= internal::resourceFrameKey()) ? sh.count : 0;
        shared.shadowMapParams[0] = shadowGeneration ? static_cast<float>(shadowGeneration->resolution) : 0.0f;
        shared.shadowMapParams[1] = static_cast<float>(liveSlotCount);
        // z flags a top-left-origin backend (Metal / D3D11 / WebGPU): the
        // shader must v-flip its shadow UV to sample the offscreen map
        // correctly (GL convention otherwise).
        shared.shadowMapParams[2] = sg_query_features().origin_top_left ? 1.0f : 0.0f;
        for (int s = 0; s < liveSlotCount; s++) {
            Mat4 svpT = sh.viewProj[s].transposed();
            std::memcpy(shared.shadowViewProj[s], svpT.m, sizeof(shared.shadowViewProj[s]));
            shared.shadowSlotParams[s][0] = static_cast<float>(pbrShadowLightIndex(activeLights,
                !sh.automatic[s] || sh.frame == internal::resourceFrameKey() ? sh.lightOwner[s] : nullptr));
            shared.shadowSlotParams[s][1] = sh.bias[s];
            shared.shadowSlotParams[s][2] = 1.0f;    // shadow strength
            shared.shadowSlotParams[s][3] = sh.softness[s];  // emitter size (world units, 0 = hard/PCSS off)
            // x = PCSS variable-PCF tap count (clamped [1,36] at the Light API).
            // y = depth-storage mode (0=perspective/spot, 1=ortho/directional).
            // z = rendered resolution (preserved on growth), w reserved (zero).
            shared.shadowSlotParams2[s][0] = static_cast<float>(sh.samples[s]);
            shared.shadowSlotParams2[s][1] = sh.mode[s];
            shared.shadowSlotParams2[s][2] = static_cast<float>(sh.resolution[s]);
            shared.shadowSlotParams2[s][3] = 0.0f;
            // xyz = light direction (normalized), w = refDot (ortho depth ref).
            shared.shadowSlotLightDir[s][0] = sh.lightDirX[s];
            shared.shadowSlotLightDir[s][1] = sh.lightDirY[s];
            shared.shadowSlotLightDir[s][2] = sh.lightDirZ[s];
            shared.shadowSlotLightDir[s][3] = sh.refDot[s];
        }

        // Defer on the active target and advance its layer so later 2D
        // composites on top. Both pass types keep the same submission order.
        PbrDrawCommand cmd{ pip, selection.generation, shadowGeneration, bind, vsp, fsp, shared,
                            mesh.getGpuIndexCount(), mesh.getGpuVertexCount(), currentTarget().stencilDescKey };
        if (!internal::appendTargetRecording(*wctx.currentTarget, wctx.currentTarget->deferredPbrDraws,
                DeferredPbrDraw{wctx.currentTarget->sglLayerNext, cmd,
                    sgl_get_context().id == wctx.currentTarget->resources().context.id ? sgl_num_commands() : -1})) return;
        wctx.currentTarget->advanceLayer();
    }

    // All targets replay here from flushLayers(). Its local previous draw is
    // supplied only when no other renderer ran between the two PBR draws.
    void executePbrDraw(const PbrDrawCommand& c, const PbrDrawCommand* previous = nullptr) {
        const bool samePipeline = previous && previous->pip.id == c.pip.id &&
            previous->stencilDescKey == c.stencilDescKey;
        if (!samePipeline) {
            sg_apply_pipeline(c.pip);
            applyDrawStencilRef(c.stencilDescKey);
        }
        sg_apply_bindings(&c.bind);
        sg_range vr{ &c.vsp, sizeof(c.vsp) };
        sg_apply_uniforms(UB_tc_pbr_vs_params, &vr);
        sg_range fr{ &c.fsp, sizeof(c.fsp) };
        sg_apply_uniforms(UB_tc_pbr_fs_params, &fr);
        if (!samePipeline || std::memcmp(&previous->shared, &c.shared, sizeof(c.shared)) != 0) {
            sg_range sharedRange{ &c.shared, sizeof(c.shared) };
            sg_apply_uniforms(UB_tc_pbr_fs_shared, &sharedRange);
        }
        sg_draw(0, c.indexCount > 0 ? c.indexCount : c.vertexCount, 1);
    }

private:
    // Create dummy 1x1 cube and 2D textures used when no Environment is
    // bound. sokol-gfx requires the bound views/samplers to be valid; we
    // supply black for samples and 0 for iblParams.x so the shader branches
    // away from IBL evaluation.
    void ensureFallbacks() {
        if (fallbackInitialized_) return;

        // 1x1x6 RGBA8 cubemap, all zeros
        // D3D11はdynamic cubemapを作れない（ArraySize=1制限）のでimmutableで作成
        uint8_t zero[4 * 6] = {0};
        sg_image_desc cube_desc = {};
        cube_desc.type = SG_IMAGETYPE_CUBE;
        cube_desc.width = 1;
        cube_desc.height = 1;
        cube_desc.pixel_format = SG_PIXELFORMAT_RGBA8;
        cube_desc.data.ptr = zero;
        cube_desc.data.size = sizeof(zero);
        cube_desc.label = "tc_pbr_fallback_cube";
        fallbackCube_ = sg_make_image(&cube_desc);
        sg_view_desc cube_view_desc = {};
        cube_view_desc.texture.image = fallbackCube_;
        fallbackCubeView_ = sg_make_view(&cube_view_desc);

        // 1x1 RG16F 2D texture
        uint16_t zero2d[2] = {0, 0};
        sg_image_desc tex_desc = {};
        tex_desc.type = SG_IMAGETYPE_2D;
        tex_desc.width = 1;
        tex_desc.height = 1;
        tex_desc.pixel_format = SG_PIXELFORMAT_RG16F;
        tex_desc.data.ptr = zero2d;
        tex_desc.data.size = sizeof(zero2d);
        tex_desc.label = "tc_pbr_fallback_2d";
        fallback2d_ = sg_make_image(&tex_desc);
        sg_view_desc tex_view_desc = {};
        tex_view_desc.texture.image = fallback2d_;
        fallback2dView_ = sg_make_view(&tex_view_desc);

        sg_sampler_desc smp_desc = {};
        smp_desc.min_filter = SG_FILTER_LINEAR;
        smp_desc.mag_filter = SG_FILTER_LINEAR;
        smp_desc.wrap_u = SG_WRAP_CLAMP_TO_EDGE;
        smp_desc.wrap_v = SG_WRAP_CLAMP_TO_EDGE;
        smp_desc.wrap_w = SG_WRAP_CLAMP_TO_EDGE;
        smp_desc.label = "tc_pbr_fallback_smp";
        fallbackSampler_ = sg_make_sampler(&smp_desc);

        // The shadow shader's unfilterable-float view requires a nonfiltering
        // sampler even when the fallback image itself is filterable.
        smp_desc.min_filter = smp_desc.mag_filter = smp_desc.mipmap_filter = SG_FILTER_NEAREST;
        smp_desc.label = "tc_pbr_fallback_shadow_smp";
        fallbackShadowSampler_ = sg_make_sampler(&smp_desc);

        // 1x1 flat normal map: (0.5, 0.5, 1.0, 1.0) = tangent-space "no bump"
        sg_image_desc nm_desc = {};
        nm_desc.type = SG_IMAGETYPE_2D;
        nm_desc.width = 1;
        nm_desc.height = 1;
        nm_desc.pixel_format = SG_PIXELFORMAT_RGBA8;
        uint8_t flat_normal[4] = { 128, 128, 255, 255 };
        nm_desc.data.ptr = flat_normal;
        nm_desc.data.size = sizeof(flat_normal);
        nm_desc.label = "tc_pbr_fallback_normal";
        fallbackNormal_ = sg_make_image(&nm_desc);
        sg_view_desc nm_view_desc = {};
        nm_view_desc.texture.image = fallbackNormal_;
        fallbackNormalView_ = sg_make_view(&nm_view_desc);

        // 1x1 white texture (shared by IES fallback and material texture fallbacks)
        sg_image_desc white_desc = {};
        white_desc.type = SG_IMAGETYPE_2D;
        white_desc.width = 1;
        white_desc.height = 1;
        white_desc.pixel_format = SG_PIXELFORMAT_RGBA8;
        uint8_t white_pixel[4] = { 255, 255, 255, 255 };
        white_desc.data.ptr = white_pixel;
        white_desc.data.size = sizeof(white_pixel);
        white_desc.label = "tc_pbr_fallback_white";
        fallbackWhite_ = sg_make_image(&white_desc);
        sg_view_desc white_view_desc = {};
        white_view_desc.texture.image = fallbackWhite_;
        fallbackWhiteView_ = sg_make_view(&white_view_desc);

        // IES uses the same white fallback
        fallbackIes_ = fallbackWhite_;
        fallbackIesView_ = fallbackWhiteView_;

        // 1x1x1 white ARRAY texture for the shadow map binding when no shadow
        // pass has run (the shader never samples it — numShadowSlots is 0 —
        // but sokol-gfx validates that the bound image type matches the
        // shader's texture2DArray).
        sg_image_desc sa_desc = {};
        sa_desc.type = SG_IMAGETYPE_ARRAY;
        sa_desc.num_slices = 1;
        sa_desc.width = 1;
        sa_desc.height = 1;
        sa_desc.pixel_format = SG_PIXELFORMAT_RGBA8;
        sa_desc.data.ptr = white_pixel;
        sa_desc.data.size = sizeof(white_pixel);
        sa_desc.label = "tc_pbr_fallback_shadow_array";
        fallbackShadowArray_ = sg_make_image(&sa_desc);
        sg_view_desc sa_view_desc = {};
        sa_view_desc.texture.image = fallbackShadowArray_;
        fallbackShadowArrayView_ = sg_make_view(&sa_view_desc);

        fallbackInitialized_ = true;
    }

    // -------------------------------------------------------------------------
    // Shadow pass methods
    // -------------------------------------------------------------------------
public:
    void beginShadowPass(int lightIndex) {
        auto& registered = internal::currentWindowContext().activeLights;
        if (lightIndex < 0 || lightIndex >= static_cast<int>(registered.size())) return;
        const Light& light = *registered[lightIndex];
        if (!light.isEnabled()) return;
        if (!light.isShadowEnabled()) {
            auto& ctx = internal::currentWindowContext();
            const uint64_t frame = internal::resourceFrameKey();
            if (ctx.shadowDisabledWarningFrame != frame) {
                ctx.shadowDisabledWarningFrame = frame;
                logWarning("Shadow") << "beginShadowPass: call light.enableShadow() before beginning a shadow pass";
            }
            return;
        }
        ensureShadowInit();
        // No shadow shader (warned once): no pass; sh.inPass stays false, so
        // shadowDraw()/endShadowPass() are no-ops.
        if (!shadowReady_) return;
        auto& wctx = internal::currentWindowContext();
        auto& sh = wctx.shadow;
        if (sh.target.activation) {
            logWarning("Shadow") << "recursive beginShadowPass rejected";
            return;
        }

        // Point lights are not supported yet: they need a cube/omni shadow map,
        // which this single-2D-layer pipeline can't express. Warn once and no-op
        // cleanly — do NOT claim a slot or begin a pass. sh.inPass stays false
        // so shadowDraw()/endShadowPass() no-op, and no stale slot is exposed.
        if (light.getType() == LightType::Point) {
            if (!shadowPointWarned_) {
                logWarning("TrussC") << "beginShadowPass: point light shadows not "
                    << "supported yet; this light casts no shadow";
                shadowPointWarned_ = true;
            }
            // sh.inPass stays false -> shadowDraw()/endShadowPass() no-op
            return;
        }

        // Per-frame slot assignment: the slot counter resets on the first
        // beginShadowPass() of each frame (keyed on internal::resourceFrameKey()), and each
        // pass claims the next array layer in call order. Slot data persists
        // across frames so draws submitted before the first shadow pass of a
        // frame keep the previous frame's shadow state (same semantics as the
        // old single-map design).
        uint64_t frame = internal::resourceFrameKey();   // base-equivalent per-window key
        if (frame != sh.frame) {
            sh.frame = frame;
            sh.count = 0;
        }
        if (sh.count >= internal::maxShadowLights) {
            if (!shadowOverflowWarned_) {
                logWarning("TrussC") << "beginShadowPass: more than "
                    << internal::maxShadowLights << " shadow passes in one "
                    << "frame; lights beyond the limit cast no shadow";
                shadowOverflowWarned_ = true;
            }
            // sh.inPass stays false -> shadowDraw()/endShadowPass() no-op
            return;
        }
        const Mat4 viewProj = light.computeShadowViewProj();
        if (!std::all_of(std::begin(viewProj.m), std::end(viewProj.m), [](float value) { return std::isfinite(value); })) return;
        if (!ensureShadowStorage(wctx, light.getShadowResolution())) return;
        const auto& storage = *sh.storage;
        try { consumeShadowSlot(sh.count); }
        catch (const std::bad_alloc&) {
            logError("Shadow") << "shadow consumer replay allocation failed; request rejected";
            return;
        } catch (const std::length_error&) {
            logError("Shadow") << "shadow consumer replay size cannot be represented; request rejected";
            return;
        }

        // Claim the next shadow slot for this light. computeShadowViewProj()
        // returns the perspective projector VP for Spot lights and an ortho box
        // VP for Directional lights.
        int slot = sh.count;
        const int previousCurrent = sh.current;
        sh.current = slot;
        sh.viewProj[slot]   = viewProj;
        sh.lightOwner[slot] = registered[lightIndex];
        sh.lightLifetimeOwner[slot] = registered[lightIndex];
        sh.automatic[slot] = false;
        sh.resolution[slot] = storage.resolution;
        sh.bias[slot]       = light.getShadowBias();
        sh.softness[slot]   = light.getShadowSoftness();
        sh.samples[slot]    = light.getShadowSamples();

        // Depth-storage mode + ortho depth reference. For Directional lights the
        // shadow depth is stored as dot(worldPos, lightDir) - refDot (linear world
        // units); refDot = dot(eye, lightDir) with eye = center - dir*radius, i.e.
        // dot(center, dir) - radius. Spot keeps clip.w (mode 0), refDot unused.
        if (light.getType() == LightType::Directional) {
            Vec3 dir = light.getDirection().normalized();
            const Vec3& center = light.getShadowAreaCenter();
            float radius = light.getShadowAreaRadius();
            sh.mode[slot]     = 1.0f;
            sh.lightDirX[slot] = dir.x;
            sh.lightDirY[slot] = dir.y;
            sh.lightDirZ[slot] = dir.z;
            sh.refDot[slot]   = center.dot(dir) - radius;
        } else {
            sh.mode[slot]     = 0.0f;
            sh.lightDirX[slot] = 0.0f;
            sh.lightDirY[slot] = 0.0f;
            sh.lightDirZ[slot] = 0.0f;
            sh.refDot[slot]   = 0.0f;
        }

        // Begin shadow depth pass into this slot's array layer
        sg_pass pass = {};
        pass.attachments.colors[0] = storage.colorAttachments[slot];
        pass.attachments.depth_stencil = storage.depthAttachment;
        pass.action.colors[0].load_action = SG_LOADACTION_CLEAR;
        pass.action.colors[0].clear_value = { 10000.0f, 0.0f, 0.0f, 1.0f };  // R32F: far distance
        pass.action.depth.load_action = SG_LOADACTION_CLEAR;
        pass.action.depth.clear_value = 1.0f;
        pass.label = "tc_shadow_pass";
        auto& target = sh.target;
        target.passKind = internal::TargetPassKind::Fixed;
        target.isFbo = true;
        target.binding = pass;
        target.fixedPipeline = shadowRecipe_.key();
        target.fixedPipelineRevision = shadowRecipe_.revision();
        target.hasFixedPipeline = true;
        target.clearAction = pass.action;
        target.width = target.height = storage.resolution;
        target.colorFormat = SG_PIXELFORMAT_R32F;
        target.sampleCount = 1;
        target.hasDepth = true;
        target.depthFormat = SG_PIXELFORMAT_DEPTH;
        target.currentMatrix = internal::currentTarget().currentMatrix;
        target.matrixStack.clear();
        target.cameraStack.clear();
        target.scissorStack.clear();
        target.sglLayerNext = 0;
        target.camera = {};
        target.camera.currentProjectionMatrix = internal::toBackendClip(sh.viewProj[slot]);
        target.viewport = {0, 0, float(target.width), float(target.height), true};
        target.currentScissor = {0, 0, 0, 0, false};
        auto discard = [&] {
            sh.lightOwner[slot] = nullptr;
            sh.lightLifetimeOwner[slot] = nullptr;
            sh.current = previousCurrent;
            logError("Shadow") << "could not begin this window's shadow pass; request rejected";
        };
        target.pooledResources = internal::leaseTargetResources(target.colorFormat, 1, target.depthFormat);
        if (!target.pooledResources) { discard(); return; }
        auto* lease = target.pooledResources;
        try { sh.scope.emplace(target); }
        catch (const std::bad_alloc&) {
            lease->leased = false;
            target.pooledResources = nullptr;
            discard();
            return;
        } catch (const std::length_error&) {
            lease->leased = false;
            target.pooledResources = nullptr;
            discard();
            return;
        } catch (...) {
            lease->leased = false;
            target.pooledResources = nullptr;
            throw;
        }
        if (!sh.scope->active()) {
            lease->leased = false;
            target.pooledResources = nullptr;
            sh.scope.reset();
            discard();
            return;
        }
        target.owner = &sh;
        target.finalize = [](void* owner) { static_cast<internal::ShadowSlotState*>(owner)->inPass = false; };

        // Render at this owner's array resolution (max of its requested sizes)
        sg_apply_viewport(0, 0, storage.resolution, storage.resolution, true);
        const auto selected = shadowRecipe_.select(internal::currentTarget());
        if (!selected.raw.id) { sh.scope.reset(); discard(); return; }
        // TargetPassScope already applied this fixed pipeline in beginPass().
        ++sh.count;
        sh.inPass = true;
    }

    void shadowDrawMesh(const Mesh& mesh, const Texture* textureOverride = nullptr) {
        auto& sh = internal::currentWindowContext().shadow;
        if (!sh.inPass || isLineMesh(mesh.getMode())) return;
        if (internal::currentWindowContext().currentTarget != &sh.target) {
            logWarning("Shadow") << "shadowDraw rejected while a child target is active";
            return;
        }
        internal::ensureCurrentPass();
        if (!sh.target.inPass) return;
        mesh.uploadToGpu();
        if (mesh.getGpuVertexBuffer().id == 0) return;

        sg_bindings bind = {};
        bind.vertex_buffers[0] = mesh.getGpuVertexBuffer();
        if (mesh.getGpuIndexCount() > 0) {
            bind.index_buffer = mesh.getGpuIndexBuffer();
        }
        const Material* material = internal::currentWindowContext().currentMaterial;
        const bool cutout = material && material->getAlphaMode() == AlphaMode::Cutout;
        const auto fixedShader = sh.target.fixedPipeline.desc.shader;
        if (fixedShader.id == shadowShader_.id || fixedShader.id == shadowCutoutShader_.id) {
            auto& recipe = cutout ? shadowCutoutRecipe_ : shadowRecipe_;
            if (sh.target.fixedPipeline.desc.shader.id != recipe.key().desc.shader.id) {
                const auto selected = recipe.select(sh.target);
                if (!selected.raw.id) return;
                sh.target.fixedPipeline = recipe.key();
                sh.target.fixedPipelineRevision = recipe.revision();
                sg_apply_pipeline(selected.raw);
                applyDrawStencilRef(currentTarget().stencilDescKey);
            }
        }
        // Fixed targets can supply a depth-only shader. Bind alpha resources
        // and uniforms only when the active shader declares that interface.
        const auto shaderDesc = sg_query_shader_desc(sh.target.fixedPipeline.desc.shader);
        const bool hasAlphaParams = shaderDesc.uniform_blocks[UB_tc_shadow_shadow_fs_params].stage
            == SG_SHADERSTAGE_FRAGMENT;
        tc_shadow_shadow_fs_params_t sfp = {};
        if (hasAlphaParams) {
            // shadowDraw(mesh) reads the current Material. Blend deliberately
            // casts an opaque shadow; only Cutout consumes alpha here.
            ensureFallbacks();
            const Texture* texture = cutout ? (textureOverride ? textureOverride : material->getBaseColorTexture()) : nullptr;
            if (texture && (!texture->isAllocated() ||
                sg_query_view_state(texture->getView()) != SG_RESOURCESTATE_VALID ||
                sg_query_sampler_state(texture->getSampler()) != SG_RESOURCESTATE_VALID)) texture = nullptr;
            bind.views[VIEW_tc_shadow_shadowBaseColorTex] = texture ? texture->getView() : fallbackWhiteView_;
            bind.samplers[SMP_tc_shadow_shadowBaseColorSmp] = texture ? texture->getSampler() : fallbackSampler_;
            sfp.alphaParams[1] = cutout ? material->getAlphaCutoff() : 0.5f;
            sfp.alphaParams[2] = cutout ? material->getBaseColor().a : 1.0f;
        }
        sg_apply_bindings(&bind);
        if (hasAlphaParams) {
            sg_range fr = { &sfp, sizeof(sfp) };
            sg_apply_uniforms(UB_tc_shadow_shadow_fs_params, &fr);
        }

        // Shadow VS uniforms: model + lightViewProj + depth-storage params.
        tc_shadow_shadow_vs_params_t svp = {};
        Mat4 modelT = ::trussc::internal::getDefaultContext().getMatrix().transposed();
        // sh.viewProj stays in the GL clip convention because the
        // sampling shader's ndc.z frustum check assumes [-1, 1] on every
        // backend (the depth COMPARE never touches ndc.z). Only the matrix
        // actually rasterizing the shadow pass must match the backend's clip
        // range — without this remap, [0,1] backends clip away the near half
        // of a directional light's ortho volume and those casters vanish.
        Mat4 lightVPT = internal::toBackendClip(
            sh.viewProj[sh.current]).transposed();
        std::memcpy(svp.model, modelT.m, sizeof(svp.model));
        std::memcpy(svp.lightViewProj, lightVPT.m, sizeof(svp.lightViewProj));
        // depthParams: xyz = light direction, w = mode (0=persp, 1=ortho)
        int cs = sh.current;
        svp.depthParams[0] = sh.lightDirX[cs];
        svp.depthParams[1] = sh.lightDirY[cs];
        svp.depthParams[2] = sh.lightDirZ[cs];
        svp.depthParams[3] = sh.mode[cs];
        // depthParams2.x = refDot (ortho depth reference)
        svp.depthParams2[0] = sh.refDot[cs];
        svp.depthParams2[1] = 0.0f;
        svp.depthParams2[2] = 0.0f;
        svp.depthParams2[3] = 0.0f;
        sg_range r = { &svp, sizeof(svp) };
        sg_apply_uniforms(UB_tc_shadow_shadow_vs_params, &r);

        int count = mesh.getGpuIndexCount() > 0 ? mesh.getGpuIndexCount() : mesh.getGpuVertexCount();
        sg_draw(0, count, 1);
    }

    void endShadowPass() {
        auto& sh = internal::currentWindowContext().shadow;
        if (!sh.inPass) return;
        if (internal::currentWindowContext().currentTarget != &sh.target) {
            logWarning("Shadow") << "endShadowPass rejected while a child target is active";
            return;
        }
        sh.scope.reset();
        sh.inPass = false;
    }

private:
    void ensureShadowInit() {
        if (shadowInitialized_) return;

        shadowShader_ = sg_make_shader(tc_shadow_shadow_depth_shader_desc(sg_query_backend()));
        shadowCutoutShader_ = sg_make_shader(tc_shadow_shadow_depth_cutout_shader_desc(sg_query_backend()));
        shadowReady_ = internal::internalShaderReady(shadowShader_, "shadow depth") &&
            internal::internalShaderReady(shadowCutoutShader_, "shadow depth cutout");
        if (!shadowReady_) {
            shadowInitialized_ = true;   // not retried
            return;
        }

        sg_pipeline_desc pd = {};
        pd.shader = shadowShader_;

        // Match the PBR vertex layout (64 bytes), including UV and vertex alpha.
        pd.layout.attrs[ATTR_tc_shadow_shadow_depth_position].format = SG_VERTEXFORMAT_FLOAT3;
        pd.layout.buffers[0].stride = 64;

        pd.depth.compare = SG_COMPAREFUNC_LESS_EQUAL;
        pd.depth.write_enabled = true;
        pd.depth.pixel_format = SG_PIXELFORMAT_DEPTH;
        pd.depth.bias = 2;
        pd.depth.bias_slope_scale = 2.0f;
        pd.cull_mode = SG_CULLMODE_NONE;  // no cull: thin planes need front face in shadow map

        pd.colors[0].pixel_format = SG_PIXELFORMAT_R32F;
        pd.index_type = SG_INDEXTYPE_UINT32;
        // Shadow map is single-sampled; pin the pipeline to match. Leaving this
        // at 0 makes sokol inherit the swapchain MSAA count (e.g. 4), which GL/
        // Metal tolerate but WebGPU rejects ("attachment state not compatible"
        // → shadow pass fails → black screen).
        pd.sample_count = 1;
        pd.label = "tc_shadow_depth_pipeline";

        shadowRecipe_.reset(PipelineKey::raw(PipelineRole::Shadow, pd));
        pd.shader = shadowCutoutShader_;
        pd.layout.attrs[ATTR_tc_shadow_shadow_depth_cutout_texcoord0].format = SG_VERTEXFORMAT_FLOAT2;
        pd.layout.attrs[ATTR_tc_shadow_shadow_depth_cutout_texcoord0].offset = 24;
        pd.layout.attrs[ATTR_tc_shadow_shadow_depth_cutout_color0].format = SG_VERTEXFORMAT_FLOAT4;
        pd.layout.attrs[ATTR_tc_shadow_shadow_depth_cutout_color0].offset = 48;
        shadowCutoutRecipe_.reset(PipelineKey::raw(PipelineRole::Shadow, pd));
        shadowInitialized_ = true;
    }

    // --- PBR pipeline state ---
    sg_shader shader_[2]{};
    sg_shader cutoutShader_[2]{};
    PipelineRecipe pbrRecipes_[3][2][2];
    PipelineRecipe premultRecipes_[2][2];
    bool programAttempted_[2][2]{};
    bool programReady_[2][2]{};

    // --- Shadow pipeline state ---
    sg_shader shadowShader_{};
    sg_shader shadowCutoutShader_{};
    PipelineRecipe shadowRecipe_;
    PipelineRecipe shadowCutoutRecipe_;
    bool shadowReady_{false};
    bool shadowInitialized_{false};

    bool shadowOverflowWarned_{false};
    OnceGate projectorSlotWarned_;   // a projector light got no slot
    OnceGate iesSlotWarned_;         // an IES light got no slot
    bool shadowPointWarned_{false};

    // --- Fallback resources ---
    sg_image fallbackCube_{};
    sg_view fallbackCubeView_{};
    sg_image fallback2d_{};
    sg_view fallback2dView_{};
    sg_image fallbackNormal_{};
    sg_view fallbackNormalView_{};
    sg_image fallbackWhite_{};
    sg_view fallbackWhiteView_{};
    sg_image fallbackIes_{};       // alias of fallbackWhite_
    sg_view fallbackIesView_{};
    sg_image fallbackShadowArray_{};
    sg_view fallbackShadowArrayView_{};
    sg_sampler fallbackShadowSampler_{};
    sg_sampler fallbackSampler_{};
    bool fallbackInitialized_{false};
};

// Singleton accessor, defined in tcGlobal.cpp: one PBR pipeline (shaders,
// fallback textures) per process. Mutable shadow maps live with each window.
// Previously, a header-inline accessor let a hot reload guest on Windows build
// its own copy, whose GPU objects the host's flush never saw (#249).
PbrPipeline& getPbrPipeline();

inline void drawAutomaticShadowMesh(const Mesh& mesh, const Texture* texture) {
    const auto mode = mesh.getMode();
    if (mode != PrimitiveMode::Triangles && mode != PrimitiveMode::TriangleStrip && mode != PrimitiveMode::TriangleFan) return;
    getPbrPipeline().shadowDrawMesh(mesh, texture);
}

} // namespace internal

// Out-of-class definition of Mesh::drawGpuPbr(). Must live here (after
// PbrPipeline is complete) rather than in tcMesh.h which sees only the
// forward declaration.
inline void Mesh::drawGpuPbr() const {
    drawGpuPbrWithBaseColorTexture(nullptr);
}

inline void Mesh::drawGpuPbrWithBaseColorTexture(const Texture* texture) const {
    if (texture && std::any_of(indices_.begin(), indices_.end(),
                              [&](unsigned int i) { return i >= vertices_.size(); })) {
        // Normalize first, then reject whole primitives. Retain the same PBR
        // shading for surviving geometry without changing the source mesh.
        Mesh valid(*this);
        valid.mode_ = internal::isLineMesh(mode_) ? PrimitiveMode::Lines : PrimitiveMode::Triangles;
        valid.indices_.clear();
        const auto list = internal::meshListIndices(mode_, vertices_.size(), indices_);
        const size_t stride = internal::isLineMesh(mode_) ? 2 : 3;
        for (size_t i = 0; i + stride <= list.size(); i += stride) {
            bool ok = true;
            for (size_t j = 0; j < stride; ++j) ok &= list[i+j] < vertices_.size();
            if (ok) valid.indices_.insert(valid.indices_.end(), list.begin()+i, list.begin()+i+stride);
        }
        if (!valid.indices_.empty()) valid.drawGpuPbrWithBaseColorTexture(texture);
        return;
    }
    uploadToGpu();
    if (sg_query_buffer_state(vbuf_) != SG_RESOURCESTATE_VALID ||
        sg_query_buffer_state(ibuf_) != SG_RESOURCESTATE_VALID) {
        if (!vertices_.empty()) {
            if (texture) drawWithLightingTexture(texture);
            else drawWithLighting();
        }
        return;
    }
    internal::getPbrPipeline().drawMesh(*this, texture);
}

} // namespace trussc
