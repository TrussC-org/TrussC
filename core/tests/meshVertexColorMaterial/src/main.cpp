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
// #1934: unused normals remain valid; a Material warns and draws unlit.
void missingNormalChecks() {
    Mesh mesh = panel(0, true);
    mesh.clearNormals();
    check("no normals remains valid", mesh.isValid());
    Image image;
    image.allocate(1,1);
    image.setColor(0,0,Color(1.0f,1.0f,1.0f,1.0f));
    image.update();
    int warnings = 0;
    bool helpful = false;
    auto listener = getLogger().onLog.listen([&](LogEventArgs& event) {
        if (event.level == LogLevel::Warning &&
            event.message.find("Material needs normals") != std::string::npos) {
            ++warnings;
            helpful = event.message.find("drawing unlit") != std::string::npos &&
                event.message.find("addNormal() / addNormals()") != std::string::npos;
        }
    });
    Material material;
    material.setBaseColor(Color(0.1f,0.2f,0.3f,1.0f));
    auto capture = [&](bool withMaterial, bool textured) {
        sg_commit();
        internal::drainPendingGpuDestroys();
        Fbo target;
        target.allocate(96,32);
        target.begin();
        clear();
        setBlendMode(BlendMode::Disabled);
        setColor(Color(1.0f,1.0f,1.0f,1.0f));
        if (withMaterial) setMaterial(material);
        if (textured) mesh.draw(image);
        else mesh.draw();
        check("no normals selects unlit path", internal::currentTarget().deferredPbrDraws.empty());
        clearMaterial();
        target.end();
        std::array<unsigned char, 96*32*4> pixels{};
        check("no normals RGBA readback", target.readPixels(pixels.data()));
        return pixels;
    };
    const auto plain = capture(false, false);
    const auto textured = capture(false, true);
    check("no Material needs no normals warning", warnings == 0);
    check("Material without normals matches unlit pixels", capture(true, false) == plain);
    check("missing normals warning explains how to add normals", warnings == 1 && helpful);
    check("textured Material without normals matches unlit pixels", capture(true, true) == textured);
    check("missing normals warning is interval gated", warnings == 1);
    check("unlit reference is visible", plain[(16*96+16)*4+3] != 0);
    check("Material without normals stays valid", mesh.isValid());
    resetBlendMode();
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
// #1822: explicit Texture/Image overrides only this draw's base color map.
void texturedChecks() {
    Image image;
    image.allocate(1,1);
    image.setColor(0,0,Color(0.3f,0.7f,0.5f,0.6f));
    image.update();
    Image original;
    original.allocate(1,1);
    original.setColor(0,0,Color(0.8f,0.2f,0.4f,1.0f));
    original.update();
    Light light;
    light.setDirectional(0,0,-1);
    addLight(light);
    for (bool colored : {false,true}) {
        Mesh mesh = panel(0,colored);
        for (int i = 0; i < 6; ++i) mesh.addTexCoord(0.5f,0.5f);
        for (bool lit : {false,true}) for (bool mapped : {false,true}) {
            Material material;
            material.setBaseColor(materialColor);
            material.setMetallic(0.0f);
            material.setBaseColorTexture(mapped ? &original.getTexture() : nullptr);
            auto renderTexture = [&](int route) {
                // Finish the preceding frame before recycling its Fbo resources.
                sg_commit();
                internal::drainPendingGpuDestroys();
                Fbo target;
                target.allocate(96,32);
                target.begin();
                clear();
                setBlendMode(BlendMode::Disabled);
                setColor(0.9f,0.1f,0.2f,0.7f);
                if (lit) setMaterial(material);
                else clearMaterial();
                if (route == 0) mesh.draw(image.getTexture());
                if (route == 1) mesh.draw(image);
                if (route == 2) {
                    if (lit) {
                        Material reference = material;
                        reference.setBaseColorTexture(&image.getTexture());
                        setMaterial(reference);
                        mesh.draw();
                        setMaterial(material);
                    } else mesh.drawNoLightingWithTexture(image.getTexture());
                }
                if (route == 3) mesh.draw();
                if (route < 2) {
                    check("texture overload selects PBR only with material",
                          internal::currentTarget().deferredPbrDraws.empty() == !lit);
                    check("explicit texture leaves material map unchanged",
                          material.getBaseColorTexture() == (mapped ? &original.getTexture() : nullptr));
                }
                clearMaterial();
                target.end();
                std::array<unsigned char, 96*32*4> pixels{};
                check("textured RGBA readback",target.readPixels(pixels.data()));
                return pixels;
            };
            const auto before = renderTexture(3);
            const auto expected = renderTexture(2);
            for (int route : {0,1}) {
                const auto actual = renderTexture(route);
                bool matches = true;
                for (int y = 8; y < 24; ++y) for (int x = 8; x < 24; ++x)
                    for (int c = 0; c < 4; ++c) {
                        const auto i = (y*96+x)*4+c;
                        matches &= std::abs(int(actual[i])-int(expected[i])) <= 2;
                    }
                check(lit ? "explicit texture matches lit material map times vertex color"
                          : "unlit explicit texture preserves drawing/vertex color",matches);
                check("textured reference rendered",expected[(16*96+16)*4+3] != 0);
            }
            check("later ordinary draw retains original material texture",before == renderTexture(3));
        }
    }
    clearLights();
    setColor(1.0f);
    resetBlendMode();
}
// Review regressions: topology, rejected primitives, unavailable resources.
void texturedEdgeChecks() {
    Image image;
    image.allocate(1,1);
    image.setColor(0,0,Color(0.3f,0.7f,0.5f,0.6f));
    image.update();
    Material material;
    material.setBaseColor(materialColor);
    material.setMetallic(0);
    // An unavailable explicit texture must suppress this existing map too.
    material.setBaseColorTexture(&image.getTexture());
    Light light;
    light.setDirectional(0,0,-1);
    addLight(light);
    auto renderEdge = [&](Mesh& mesh, const Texture& texture, int route, const Image* inputImage = nullptr) {
        sg_commit();
        internal::drainPendingGpuDestroys();
        Fbo target;
        target.allocate(96,32);
        target.begin();
        clear();
        setBlendMode(BlendMode::Disabled);
        setColor(0.9f,0.1f,0.2f,0.7f);
        setMaterial(material);
        if (route == 1) mesh.drawNoLightingWithTexture(texture);
        else if (route == 2) {
            Material reference = material;
            reference.setBaseColorTexture(nullptr);
            setMaterial(reference);
            mesh.draw();
        } else if (route == 3) {
            // Independently form the CPU-lit vertex colors before texturing.
            Mesh reference(mesh);
            reference.clearColors();
            for (size_t i = 0; i < mesh.getVertices().size(); ++i) {
                Material m = material;
                const auto& colors = mesh.getColors();
                m.setBaseColor(i < colors.size() ? product(materialColor,colors[i]) : materialColor);
                reference.addColor(calculateLighting(mesh.getVertices()[i],mesh.getNormals()[i],m));
            }
            reference.drawNoLightingWithTexture(texture);
        } else {
            std::vector<sg_buffer> held;
            if (route == 4 || route == 5) {
                // Reserve all remaining slots to exercise allocation fallback.
                for (;;) {
                    const sg_buffer buffer = sg_alloc_buffer();
                    if (!buffer.id) break;
                    held.push_back(buffer);
                }
            }
            if (route == 5 && !held.empty()) {
                // Leave exactly one slot: vertex allocation succeeds, index fails.
                sg_dealloc_buffer(held.back());
                held.pop_back();
            }
            if (inputImage) mesh.draw(*inputImage);
            else mesh.draw(texture);
            auto& commands = internal::currentTarget().deferredPbrDraws;
            if (route == 4 || route == 5) {
                check("buffer exhaustion uses lit CPU fallback",commands.empty());
                // Broken builds may queue an unusable index buffer.
                commands.clear();
            }
            if (mesh.getMode() == PrimitiveMode::Points)
                check("textured points never use triangle PBR",commands.empty());
            if (!texture.isAllocated() && mesh.getMode() != PrimitiveMode::Points) {
                check("unavailable texture still records material draw",!commands.empty());
                if (!commands.empty()) {
                    const auto& cmd = commands.back().cmd;
                    check("unavailable texture uses valid fallback view",
                          sg_query_view_state(cmd.bind.views[VIEW_tc_pbr_baseColorTex]) == SG_RESOURCESTATE_VALID);
                    check("unavailable texture uses valid fallback sampler",
                          sg_query_sampler_state(cmd.bind.samplers[SMP_tc_pbr_baseColorTexSmp]) == SG_RESOURCESTATE_VALID);
                    check("unavailable texture disables sampling",cmd.fsp.texFlags[0] == 0);
                    // Report invalid bindings without submitting them to the
                    // driver when running this test against a broken build.
                    if (sg_query_view_state(cmd.bind.views[VIEW_tc_pbr_baseColorTex]) != SG_RESOURCESTATE_VALID ||
                        sg_query_sampler_state(cmd.bind.samplers[SMP_tc_pbr_baseColorTexSmp]) != SG_RESOURCESTATE_VALID)
                        commands.clear();
                }
            }
            for (auto buffer : held) sg_dealloc_buffer(buffer);
        }
        clearMaterial();
        target.end();
        std::array<unsigned char,96*32*4> pixels{};
        check("edge-case RGBA readback",target.readPixels(pixels.data()));
        return pixels;
    };
    for (int count : {1,2,6}) {
        Mesh points;
        points.setMode(PrimitiveMode::Points);
        for (int i = 0; i < count; ++i) {
            points.addVertex(8+(i%3)*8,8+(i/3)*8,0);
            points.addNormal(0,0,1);
            points.addTexCoord(0.5f,0.5f);
        }
        const auto expected = renderEdge(points,image.getTexture(),1);
        const auto actual = renderEdge(points,image.getTexture(),0);
        check("one/two/six textured points retain exact topology",actual == expected);
        int covered = 0;
        for (size_t i = 3; i < actual.size(); i += 4) covered += actual[i] != 0;
        check("each textured point renders one pixel",covered == count);
    }
    for (bool colored : {false,true}) {
        Mesh mesh = panel(0,colored);
        for (int i = 0; i < 6; ++i) { mesh.addTexCoord(0.5f,0.5f); mesh.addIndex(i); }
        const auto expected = renderEdge(mesh,image.getTexture(),0);
        Mesh rejected(mesh);
        for (unsigned int i : {999u,999u,999u}) rejected.addIndex(i);
        check("rejected primitive preserves surviving textured PBR pixels",
              renderEdge(rejected,image.getTexture(),0) == expected);
        Texture empty;
        Image pending;
        Image failed;
        check("missing image load fails",!failed.load("/nonexistent/trussc-review-image.png"));
        const auto identity = renderEdge(mesh,empty,2);
        for (const Texture* texture : {&empty,&pending.getTexture(),&failed.getTexture()})
            check("missing/pending image preserves material with identity texture",
                  renderEdge(mesh,*texture,0) == identity);
        check("pending Image overload uses identity texture",
              renderEdge(mesh,pending.getTexture(),0,&pending) == identity);
        check("failed Image overload uses identity texture",
              renderEdge(mesh,failed.getTexture(),0,&failed) == identity);
        Mesh fresh = panel(0,colored);
        for (int i = 0; i < 6; ++i) fresh.addTexCoord(0.5f,0.5f);
        const auto cpuExpected = renderEdge(fresh,image.getTexture(),3);
        for (int route : {4,5}) {
            // Each case must begin without cached buffers.
            Mesh allocationMesh(fresh);
            check("allocation fallback retains material texture and vertex RGBA",
                  renderEdge(allocationMesh,image.getTexture(),route) == cpuExpected);
        }
    }
    clearLights();
    setColor(1.0f);
    resetBlendMode();
}
// #1934: each short array must render exactly like explicit default padding.
void partialAttributeChecks() {
    Image image;
    image.allocate(2,2);
    image.setColor(0,0,Color(1,0.2f,0.3f));
    image.setColor(1,0,Color(0.2f,1,0.3f));
    image.setColor(0,1,Color(0.2f,0.3f,1));
    image.setColor(1,1,Color(1,1,1));
    image.update();
    Image normalMap;
    normalMap.allocate(1,1);
    normalMap.setColor(0,0,Color(0.6f,0.4f,1));
    normalMap.update();
    Material material;
    material.setBaseColor(materialColor);
    material.setMetallic(0);
    material.setNormalMap(&normalMap.getTexture());
    Light light;
    light.setDirectional(0,0,-1);
    addLight(light);
    const char* attributeNames[] = {"normals", "colors", "texcoords", "tangents"};
    const char* routeNames[] = {"unlit", "textured", "PBR", "CPU", "wireframe", "Points",
        "textured-PBR", "fallback", "textured-fallback", "fan", "textured-fan",
        "loop", "textured-loop", "upload", "textured-Points"};
    for (int attribute = 0; attribute < 4; ++attribute) {
        Mesh partial = panel(0,true);
        partial.addTexCoord(0.8f,0.8f);
        for (int i = 1; i < 6; ++i) partial.addTexCoord(0.7f,0.6f);
        for (int i = 0; i < 6; ++i) partial.addTangent(1,0,0,1);
        if (attribute == 0) partial.getNormals().pop_back();
        if (attribute == 1) partial.getColors().pop_back();
        if (attribute == 2) partial.getTexCoords().pop_back();
        if (attribute == 3) partial.getTangents().pop_back();
        Mesh padded(partial);
        if (attribute == 0) padded.addNormal(0,0,1);
        if (attribute == 1) padded.addColor(1,1,1,1);
        if (attribute == 2) padded.addTexCoord(0,0);
        if (attribute == 3) padded.addTangent(0,0,0,0);
        check("short attribute is invalid", !partial.isValid());
        check("explicitly padded attribute is valid", padded.isValid());
        // Ordinary, textured, PBR, explicit CPU, wireframe, Points, lit texture,
        // invalid-index fallback (with/without texture), fan and loop helpers.
        for (int route = 0; route < 15; ++route) {
            auto capture = [&](const Mesh& source) {
                sg_commit();
                internal::drainPendingGpuDestroys();
                Mesh mesh(source);
                if (route == 5 || route == 14) {
                    mesh.setMode(PrimitiveMode::Points);
                    // Keep every point, including the missing last attribute,
                    // inside the target rather than on its clipped boundary.
                    auto& positions = mesh.getVertices();
                    for (size_t i = 0; i < positions.size(); ++i)
                        positions[i] = Vec3(8 + 10 * float(i), 16, 0);
                }
                if (route == 9 || route == 10) mesh.setMode(PrimitiveMode::TriangleFan);
                if (route == 11 || route == 12) mesh.setMode(PrimitiveMode::LineLoop);
                if (route == 7 || route == 8) mesh.addIndices({0,1,2,3,4,5,0,1,999});
                Fbo target;
                target.allocate(96,32);
                target.begin();
                clear();
                setBlendMode(BlendMode::Disabled);
                setColor(0.3f,0.6f,0.9f,0.7f);
                if (route == 2 || route == 3 || route == 6 || route == 7 || route == 8)
                    setMaterial(material);
                else clearMaterial();
                if (route == 4) mesh.drawWireframe();
                else if (route == 3) mesh.drawWithLighting();
                else if (route == 13) { mesh.uploadToGpu(); mesh.drawNoLighting(); }
                else if (route == 1 || route == 6 || route == 8 || route == 10 || route == 12 || route == 14)
                    mesh.draw(image.getTexture());
                else mesh.draw();
                if (route == 2 || route == 6)
                    check("short normals still select PBR", !internal::currentTarget().deferredPbrDraws.empty());
                clearMaterial();
                target.end();
                std::array<unsigned char,96*32*4> pixels{};
                check("partial attribute RGBA readback",target.readPixels(pixels.data()));
                return pixels;
            };
            const auto expected = capture(padded);
            const auto actual = capture(partial);
            int differences = 0;
            int covered = 0;
            for (size_t i = 0; i < actual.size(); ++i) differences += actual[i] != expected[i];
            for (size_t i = 3; i < expected.size(); i += 4) covered += expected[i] != 0;
            std::printf("PARTIAL attribute=%s route=%s differingChannels=%d covered=%d\n",
                        attributeNames[attribute],routeNames[route],differences,covered);
            check("short array equals explicit defaults on this path",differences == 0);
            check("padded reference renders pixels",covered != 0);
        }
    }
    clearLights();
    setColor(1.0f);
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
        missingNormalChecks();
        partialAttributeChecks();
        pixelChecks();
        texturedChecks();
        texturedEdgeChecks();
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
