#pragma once
#include <TrussC.h>
#include "tc/video/internal/tcVideoRotation.h"
#include "tc/gpu/shaders/videoNV12.glsl.h"


namespace trussc::internal {
// NV12 immediate-draw shader (immutable unit-quad, uniform-based positioning)
class NV12VideoShader : public Shader {
public:
    explicit NV12VideoShader(VideoRotation rotation = {}) : transformed_(rotation.active()) {
        // Same source horizontal reflection, then clockwise turn as the CPU path.
        if (rotation.degrees == 90)
            orientation_ = Mat4(0,-1,0,1, 1,0,0,0, 0,0,1,0, 0,0,0,1);
        else if (rotation.degrees == 180)
            orientation_ = Mat4(-1,0,0,1, 0,-1,0,1, 0,0,1,0, 0,0,0,1);
        else if (rotation.degrees == 270)
            orientation_ = Mat4(0,1,0,0, -1,0,0,1, 0,0,1,0, 0,0,0,1);
        if (rotation.mirrored)
            orientation_ = orientation_ * Mat4(-1,0,0,1, 0,1,0,0, 0,0,1,0, 0,0,0,1);
    }

    ~NV12VideoShader() override { if (cropBuffer_.id) sg_destroy_buffer(cropBuffer_); }

    void loadShader() { load(tc_video_nv12_nv12_shader_desc); }

    void draw(float x, float y, float w, float h,
              const Texture& texY, const Texture& texUV) {
        drawSubsection(x, y, w, h, texY, texUV, 0, 0, 1, 1);
    }

    // Source rectangle is normalized in displayed (already oriented) space.
    void drawSubsection(float x, float y, float w, float h,
                        const Texture& texY, const Texture& texUV,
                        float sx, float sy, float sw, float sh) {
        if (!loaded) return;
        const bool cropped = sx != 0 || sy != 0 || sw != 1 || sh != 1;
        if (cropped && (!cropBuffer_.id || (crop_.x != sx || crop_.y != sy || crop_.width != sw || crop_.height != sh))) {
            if (cropBuffer_.id) sg_destroy_buffer(cropBuffer_);
            const Mat4 inverse = orientation_.inverted();
            const Vec3 corners[] = {inverse * Vec3(sx, sy, 0), inverse * Vec3(sx + sw, sy, 0),
                                    inverse * Vec3(sx + sw, sy + sh, 0), inverse * Vec3(sx, sy + sh, 0)};
            float vertices[8];
            for (int i = 0; i < 4; ++i) { vertices[i*2] = corners[i].x; vertices[i*2+1] = corners[i].y; }
            sg_buffer_desc desc = {};
            desc.data = SG_RANGE(vertices);
            desc.label = "tc_nv12_crop";
            cropBuffer_ = sg_make_buffer(&desc);
            crop_ = Rect(sx, sy, sw, sh);
        }

        internal::ensureCurrentPass();
        internal::currentTarget().flushLayers();
        internal::applyTargetDrawingState();

        const auto selected = selectPipelineForCurrentTarget_();
        if (!selected.raw.id) return;
        sg_apply_pipeline(selected.raw);
        internal::applyDrawStencilRef(internal::currentTarget().stencilDescKey);
        tc_video_nv12_vs_params_t params = {};
        const auto& target = internal::currentTarget();
        auto mvp = target.camera.currentProjectionMatrix * target.camera.currentViewMatrix * target.currentMatrix;
        if (transformed_ || cropped) {
            // UVs remain encoded; map the unit quad into the display rectangle.
            mvp = mvp * Mat4::translate(x, y, 0) * Mat4::scale(w / sw, h / sh, 1) *
                  Mat4::translate(-sx, -sy, 0) * orientation_;
            params.rect[2] = params.rect[3] = 1;
        } else {
            params.rect[0] = x; params.rect[1] = y; params.rect[2] = w; params.rect[3] = h;
        }
        mvp = mvp.transposed();
        std::memcpy(params.mvp, mvp.m, sizeof(params.mvp));
        sg_range range = {&params, sizeof(params)};
        sg_apply_uniforms(UB_tc_video_nv12_vs_params, &range);
        const Color color = getColor();
        const tc_video_nv12_fs_params_t fragmentParams = {{color.r, color.g, color.b, color.a}};
        const sg_range fragmentRange = {&fragmentParams, sizeof(fragmentParams)};
        sg_apply_uniforms(UB_tc_video_nv12_fs_params, &fragmentRange);

        sg_bindings bind = {};
        bind.vertex_buffers[0] = cropped ? cropBuffer_ : vertexBuffer;
        bind.index_buffer      = indexBuffer;
        bind.views[0]    = texY.getView();
        bind.samplers[0] = texY.getSampler();
        bind.views[1]    = texUV.getView();
        bind.samplers[1] = texUV.getSampler();
        sg_apply_bindings(&bind);

        sg_draw(0, 6, 1);

        sg_reset_state_cache();
        internal::applyTargetDrawingState();
    }

private:
    sg_buffer cropBuffer_ = {};
    Rect crop_;
    Mat4 orientation_;
    bool transformed_ = false;

protected:
    sg_pipeline_desc createPipelineDesc() override {
        sg_pipeline_desc desc = Shader::createPipelineDesc();
        desc.layout = {};
        desc.layout.attrs[0].format = SG_VERTEXFORMAT_FLOAT2;
        desc.index_type = SG_INDEXTYPE_UINT16;
        desc.label = "tc_nv12_pipeline";
        return desc;
    }

    void createVertexBuffer() override {
        float verts[] = { 0.f,0.f, 1.f,0.f, 1.f,1.f, 0.f,1.f };
        sg_buffer_desc vd = {};
        vd.data  = SG_RANGE(verts);
        vd.label = "tc_nv12_verts";
        vertexBuffer = sg_make_buffer(&vd);

        uint16_t idx[] = { 0, 1, 2, 0, 2, 3 };
        sg_buffer_desc id = {};
        id.usage.index_buffer = true;
        id.data  = SG_RANGE(idx);
        id.label = "tc_nv12_idx";
        indexBuffer = sg_make_buffer(&id);
    }
};

} // namespace trussc::internal
