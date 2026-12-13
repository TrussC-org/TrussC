// #1814: material base color times vertex color, missing colors are white.
#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include <array>
#include <cstdio>
#if defined(TC_MESH_COLOR_EGL) && defined(SOKOL_GLCORE)
#include <EGL/egl.h>
#include <EGL/eglext.h>
#endif
using namespace tc;
namespace {
#if defined(TC_MESH_COLOR_EGL) && defined(SOKOL_GLCORE)
int failures = 0;
void check(const char* label, bool passed) {
    std::printf("%s: %s\n", passed ? "PASS" : "FAIL", label);
    if (!passed) ++failures;
}
const Color materialColor(0.6f, 0.4f, 0.8f, 0.8f);
const Color vertexColor(0.25f, 0.75f, 0.5f, 0.75f);
Color product(const Color& a, const Color& b) {
    return Color(a.r*b.r, a.g*b.g, a.b*b.b, a.a*b.a);
}
Mesh panel(int region, bool colored) {
    Mesh mesh;
    const float x = float(region * 32);
    for (const Vec3& v : {Vec3(x,0,0), Vec3(x+32,0,0), Vec3(x,32,0),
                          Vec3(x,32,0), Vec3(x+32,0,0), Vec3(x+32,32,0)}) {
        mesh.addVertex(v);
        mesh.addNormal(0,0,1);
        if (colored) mesh.addColor(vertexColor);
    }
    return mesh;
}
std::array<unsigned char, 96*32*4> render(Mesh& mesh, bool cpu, const Color& base, bool fallback = false) {
    Fbo target;
    target.allocate(96,32);
    Material material;
    material.setBaseColor(base);
    material.setMetallic(0.0f);
    target.begin();
    clear();
    setBlendMode(BlendMode::Disabled);
    setMaterial(material);
    if (cpu) mesh.drawWithLighting();
    else {
        mesh.draw();
        check("draw selects requested lighting path",
              internal::currentTarget().deferredPbrDraws.empty() == fallback);
    }
    clearMaterial();
    target.end();
    std::array<unsigned char, 96*32*4> pixels{};
    check("RGBA readback", target.readPixels(pixels.data()));
    return pixels;
}
void pixelChecks() {
    Light light;
    light.setDirectional(0,0,-1);
    addLight(light);
    setCameraPos(Vec3(48,16,100));
    for (bool cpu : {false,true}) {
        for (int scenario = 0; scenario < 8; ++scenario) {
            // Full color; no color; colored + uncolored append; a later colored
            // append; addVertex without addColor; uncolored + colored; indexed.
            // The last scene forces draw() to fall back to CPU lighting.
            Mesh mesh = panel(0, scenario != 1 && scenario != 5);
            if (scenario == 2 || scenario == 3) mesh.append(panel(1,false));
            if (scenario == 3) mesh.append(panel(2,true));
            if (scenario == 5) mesh.append(panel(1,true));
            if (scenario == 6) {
                // Indexed upload must fetch color by vertex, too.
                for (unsigned int i : {2u,1u,0u,5u,4u,3u}) mesh.addIndex(i);
            }
            if (scenario == 4) {
                const auto extra = panel(1,false);
                for (const auto& v : extra.getVertices()) {
                    mesh.addVertex(v);
                    mesh.addNormal(0,0,1);
                }
            }
            if (scenario == 7) {
                for (unsigned int i : {0u,1u,2u,3u,4u,5u,0u,1u,999u}) mesh.addIndex(i);
            }
            const bool fallback = scenario == 7 && !cpu;
            const auto actual = render(mesh,cpu,materialColor, fallback);
            const int regions = scenario == 3 ? 3 : (scenario >= 2 && scenario <= 5) ? 2 : 1;
            for (int region = 0; region < regions; ++region) {
                const bool colored = scenario == 5 ? region == 1 : scenario != 1 && region != 1;
                Mesh reference = panel(region,false);
                const auto expected = render(reference,cpu || fallback,colored ? product(materialColor,vertexColor) : materialColor);
                bool matches = true;
                // Compare interior pixels, avoiding triangle and panel boundaries.
                for (int y = 8; y < 24; ++y) for (int x = region*32+8; x < region*32+24; ++x)
                    for (int c = 0; c < 4; ++c) {
                        const auto i = (y*96+x)*4+c;
                        matches &= std::abs(int(actual[i])-int(expected[i])) <= 2;
                    }
                const auto i = (16*96+region*32+16)*4;
                std::printf("PIXEL path=%s scene=%d region=%d actual=%u,%u,%u,%u expected=%u,%u,%u,%u\n",
                    cpu ? "CPU" : "GPU",scenario,region,actual[i],actual[i+1],actual[i+2],actual[i+3],
                    expected[i],expected[i+1],expected[i+2],expected[i+3]);
                check("material times vertex RGBA (missing = white)",matches);
                check("reference panel rendered",expected[i+3] != 0);
            }
        }
    }
    clearLights();
    resetBlendMode();
}
int runSurfaceless() {
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLContext context = EGL_NO_CONTEXT;
    bool initialized = false;
    // Other combined fixtures wrap the linked eglMakeCurrent (--wrap); resolve
    // this fixture's entry directly from the EGL implementation.
    const auto makeCurrent = reinterpret_cast<PFNEGLMAKECURRENTPROC>(eglGetProcAddress("eglMakeCurrent"));
    auto cleanup = [&] {
        if (context != EGL_NO_CONTEXT && makeCurrent) {
            makeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            eglDestroyContext(display, context);
        }
        if (initialized) eglTerminate(display);
        eglReleaseThread();
    };
    auto unavailable = [&](const char* reason) {
        cleanup();
        std::printf("SKIP: surfaceless EGL unavailable: %s\n", reason);
        return failures ? 1 : 77;
    };
    auto getPlatform = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
    if (!getPlatform) return unavailable("platform display extension missing");
    display = getPlatform(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
    if (display == EGL_NO_DISPLAY) return unavailable("no display");
    EGLint major, minor;
    if (!eglInitialize(display, &major, &minor)) return unavailable("display initialization failed");
    initialized = true;
    if (!eglBindAPI(EGL_OPENGL_API)) return unavailable("OpenGL API binding failed");
    const EGLint attributes[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE};
    EGLConfig config; EGLint count;
    if (!eglChooseConfig(display, attributes, &config, 1, &count) || count != 1)
        return unavailable("no usable config");
    const EGLint contextAttributes[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 3,
        EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttributes);
    if (context == EGL_NO_CONTEXT) return unavailable("context creation failed");
    if (!makeCurrent) return unavailable("eglMakeCurrent not found");
    if (!makeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context))
        return unavailable("make-current failed");
    sg_desc desc = {};
    desc.environment.defaults.color_format = SG_PIXELFORMAT_RGBA8;
    desc.environment.defaults.depth_format = SG_PIXELFORMAT_DEPTH_STENCIL;
    desc.environment.defaults.sample_count = 1;
    sg_setup(&desc);
    sgl_desc_t gl = {}; sgl_setup(&gl);
    {
        // Fbo commands use a real recording context, but never a swapchain.
        internal::RenderContext render;
        internal::WindowContext owner;
        owner.render = &render;
        auto* previous = internal::currentWindowCtx();
        internal::currentWindowCtx() = &owner;
        pixelChecks();
        sg_commit();
        internal::drainPendingGpuDestroys();
        internal::currentWindowCtx() = previous;
    }
    sgl_shutdown();
    sg_shutdown();
    cleanup();

    return failures ? 1 : 0;
}
#endif
} // namespace
TC_CORE_TEST_MAIN() {
#if defined(TC_MESH_COLOR_EGL) && defined(SOKOL_GLCORE)
    return runSurfaceless();
#else
    std::puts("SKIP: pixel checks require surfaceless EGL with desktop OpenGL on Linux");
    return 77;
#endif
}
