// Exercise the real drawing loops without a display. Only the GPU backend is
// replaced; inspect Sokol's recorded vertices after the public draw calls.
#undef SOKOL_GLCORE
#define SOKOL_DUMMY_BACKEND
#define SOKOL_GFX_IMPL
#include "sokol/sokol_gfx.h"
#undef SOKOL_GFX_IMPL
#define SOKOL_GL_IMPL
#include "sokol/util/sokol_gl_tc.h"
#undef SOKOL_GL_IMPL
#include <TrussC.h>
#include <cstdio>
#include <cmath>


namespace trussc::internal {
sg_shader sglPremultShader() { return {}; }
sg_shader sglCoverageShader() { return {}; }
sg_shader sglCoveragePremultShader() { return {}; }
}
using namespace tc;
namespace {
int failures = 0;
void check(const char* label, bool ok) {
    if (!ok) { std::printf("FAIL: %s\n", label); ++failures; }
}
bool equal(float a, float b) { return std::abs(a - b) < .001f; }
const char* modes[] = {"fixed", "transformed", "scaled", "direction-fixed",
                       "direction-transformed", "billboard-fixed", "billboard-world",
                       "billboard-scaled", "billboard-direction", "highlight"};

// Inspect the real emitted cell coordinates before Sokol applies the MVP.
// All six context loops emit block-relative cells; the highlight emits cells
// in screen coordinates. Neither expectation calls the alignment helper.
Vec2 emittedVertex(int index) {
    const auto& p = _sgl.cur_ctx->vertices.ptr[index].pos;
    return {p[0], p[1]};
}

void verify(int mode, const std::string& text, const std::vector<int>& lengths,
            Direction h, Direction v) {
    sgl_tc_context_reset(sgl_default_context());
    auto& target = internal::currentTarget();
    target.camera.currentViewW = 400;
    target.camera.currentViewH = 300;
    // A real camera context makes Vec3 overloads take the billboard loop.
    auto camera = std::make_shared<CameraContext>();
    camera->viewW = 400; camera->viewH = 300;
    camera->projection = internal::screen2DProjection(400, 300);
    target.camera.currentCameraContext = camera;
    target.camera.currentProjectionMatrix = camera->projection;
    target.camera.currentViewMatrix = Mat4::identity();
    target.automaticScreenProjection = false;
    sgl_matrix_mode_projection();
    internal::sglLoadProjection(camera->projection);
    sgl_matrix_mode_modelview(); sgl_load_identity();
    setTextAlign(h, v);
    // Explicit-alignment calls must ignore the ambient alignment.
    if (mode == 3 || mode == 4 || mode == 8)
        setTextAlign(Direction::Left, Direction::Baseline);
    setBitmapLineHeight(24);
    // Translation exercises transforms without introducing pixel rounding.
    internal::getDefaultContext().resetMatrix();
    translate(10, 6);
    switch (mode) {
        case 0: drawBitmapString(text, 190, 94, true); break;
        case 1: drawBitmapString(text, 190, 94, false); break;
        case 2: drawBitmapString(text, 190, 94, 2.f); break;
        case 3: internal::getDefaultContext().drawBitmapString(text, 190, 94, h, v, true); break;
        case 4: internal::getDefaultContext().drawBitmapString(text, 190, 94, h, v, false); break;
        case 5: drawBitmapString(text, Vec3(190, 94, 0), true); break;
        case 6: drawBitmapString(text, Vec3(190, 94, 0), false); break;
        case 7: drawBitmapString(text, Vec3(190, 94, 0), 2.f); break;
        case 8: drawBitmapString(text, Vec3(190, 94, 0), h, v); break;
        case 9: drawBitmapStringHighlight(text, 190, 94, Color(1,0,0), Color(1,1,1)); break;
    }
    int glyphs = 0, widest = 0;
    for (int n : lengths) { glyphs += n; widest = std::max(widest, n); }
    const int background = mode == 9 ? 6 : 0;
    check("emitted glyph count", sgl_num_vertices() == background + glyphs*6);
    if (sgl_num_vertices() != background + glyphs*6) return;
    const float factor = h == Direction::Center ? -.5f : h == Direction::Right ? -1.f : 0.f;
    const float height = 16 + 24*(lengths.size()-1);
    const float yOffset = v == Direction::Center ? -height/2 : v == Direction::Bottom ? -height :
                          v == Direction::Baseline ? -13 : 0;
    int glyph = 0;
    for (size_t line = 0; line < lengths.size(); ++line) {
        for (int col = 0; col < lengths[line]; ++col, ++glyph) {
            Vec2 p = emittedVertex(background + glyph*6);
            const float x = mode == 9 ? 200 + factor*lengths[line]*8 + col*8 :
                            factor*(lengths[line]-widest)*8 + col*8;
            const float y = (mode == 9 ? 100 + yOffset : 0) + line*24;
            check("glyph cell x", equal(p.x, x));
            check("glyph cell y", equal(p.y, y));
            Vec2 corner = emittedVertex(background + glyph*6 + 2);
            check("glyph cell size", equal(corner.x, x + 8) && equal(corner.y, y + 16));
            if (col == 0) std::printf("%s,%s,%d,%d,%zu,%.3f,%.3f,%.3f,%.3f\n", modes[mode],
                text.front() == '\n' ? "empty-lines" : lengths.front() == 1 ? "short-first" : "long-first",
                int(h), int(v), line, p.x, p.y, x, y);
        }
    }
    if (mode == 9) {
        const Vec2 a = emittedVertex(0), b = emittedVertex(2);
        check("single block highlight rectangle", equal(a.x, 200 + factor*widest*8 - 4) &&
            equal(a.y, 100 + yOffset) && equal(b.x-a.x, widest*8 + 8) && equal(b.y-a.y, height));
    }
    check("Sokol recorder has no errors", !sgl_error().any);
}
}
int main() {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    sg_desc desc = {};
    desc.environment.defaults.color_format = SG_PIXELFORMAT_RGBA8;
    desc.environment.defaults.depth_format = SG_PIXELFORMAT_DEPTH_STENCIL;
    desc.environment.defaults.sample_count = 1;
    sg_setup(&desc);
    sgl_desc_t gl = {}; sgl_setup(&gl);
    {
        Window owner;
        auto& window = internal::WindowRequestAccess::context(owner);
        auto app = internal::makeConstructedAppAt<App>(&window);
        internal::AppOwnerScope scope{internal::appOwner(*app)};
        internal::WindowRequestAccess::bindForTests(owner, 600);
        auto* previous = internal::currentWindowCtx();
        internal::currentWindowCtx() = &window;
        window.fbWidth = 400; window.fbHeight = 300;
        window.swapchainTarget.width = 400; window.swapchainTarget.height = 300;
        window.swapchainTarget.resources().context = sgl_default_context();
        // Real atlas creation on the dummy GPU. No glyph emission is mocked.
        auto& atlas = internal::bitmapFontAtlas();
        atlas.initialized = true;
        sg_sampler_desc sampler = {}; atlas.sampler = sg_make_sampler(&sampler);
        std::puts("mode,fixture,h,v,line,actualX,actualY,expectedX,expectedY");
        for (int mode = 0; mode < 10; ++mode)
            for (Direction h : {Direction::Left, Direction::Center, Direction::Right})
                for (Direction v : {Direction::Top, Direction::Center, Direction::Bottom, Direction::Baseline}) {
                    verify(mode, "A\nAAAA", {1,4}, h, v);
                    verify(mode, "AAAA\nA", {4,1}, h, v);
                    verify(mode, "\nA\n\nAAAA\n", {0,1,0,4,0}, h, v);
                }
        internal::currentWindowCtx() = previous;
    }
    sgl_shutdown(); sg_shutdown();
    std::printf("bitmapLineAlign vertices: %d failures\n", failures);
    return failures ? 1 : 0;
}
