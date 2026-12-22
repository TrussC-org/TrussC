#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include "uv.glsl.h"
#include <array>
#include <cstdio>
#include <cstring>

namespace {
using namespace tc;
int failures = 0;
bool completed = false;
FILE* capture = nullptr;
void check(const char* label, bool ok) {
    if (!ok) { std::printf("FAIL: %s\n", label); ++failures; }
}
Mesh fixture(PrimitiveMode mode, int indexing, int colorCount, int uvCount) {
    Mesh mesh;
    mesh.setMode(mode);
    const std::array<Vec3, 6> positions{{{8,8,0}, {56,8,0}, {8,56,0},
                                      {8,56,0}, {56,8,0}, {56,56,0}}};
    for (int i = 0; i < 6; ++i) {
        mesh.addVertex(positions[i]);
        if (i < colorCount) mesh.addColor(Color(float(i+1)/6, 0.4f, 0.7f, 1));
        if (i < uvCount) mesh.addTexCoord(float(i+1)/6, float(6-i)/6);
    }
    if (indexing) mesh.addIndices({5,4,3,2,1,0});
    if (indexing == 2) mesh.addIndices({999,1,2});
    return mesh;
}
class MeshApp : public App {
    Fbo fbo;
    Shader shader;
    Image image;
    using Readback = std::array<unsigned char, 64*64*4>;
    Readback render(const Mesh& mesh, bool custom, bool textured, bool wireframe, bool boundTexture = false, bool primeUv = false) {
        sg_commit();
        internal::drainPendingGpuDestroys();
        fbo.begin(0,0,0,1);
        setupScreenOrtho();
        setBlendMode(BlendMode::Disabled);
        setColor(0.8f,0.3f,0.6f,1);
        if (primeUv) {
            Mesh seed = fixture(PrimitiveMode::Triangles,0,0,0);
            for (int i = 0; i < 6; ++i) seed.addTexCoord(0.75f,0.75f);
            // Draw offscreen in this same pass so the previous current UV is nonzero.
            pushMatrix();
            translate(128,128);
            image.getTexture().bind();
            seed.draw();
            image.getTexture().unbind();
            popMatrix();
        }
        if (boundTexture) image.getTexture().bind();
        if (custom) shader.begin();
        if (wireframe) mesh.drawWireframe();
        else if (textured) mesh.draw(image);
        else if (boundTexture) mesh.draw();
        else mesh.drawNoLighting();
        if (custom && !textured && !wireframe && !(boundTexture && mesh.getMode() == PrimitiveMode::Points)) {
            // Lines are currently dropped by Shader::submitVertices. Probe the
            // writer as well, so UV delivery is checked even without pixels.
            const size_t lastIndex = mesh.getMode() == PrimitiveMode::LineLoop
                ? (mesh.hasIndices() ? mesh.getIndices().front() : 0)
                : (mesh.hasIndices() ? mesh.getIndices().back() : 5);
            const auto& uv = mesh.getTexCoords();
            const Vec2 expected = lastIndex < uv.size() ? uv[lastIndex] : Vec2(0,0);
            auto& writer = internal::shaderWriter;
            writer.vertex(0,0,0);
            check("custom writer receives final UV including loop closure",
                  writer.vertices.back().u == expected.x && writer.vertices.back().v == expected.y);
            writer.vertices.clear();
        }
        if (custom) shader.end();
        if (boundTexture) image.getTexture().unbind();
        fbo.end();
        Readback pixels{};
        check("RGBA readback", fbo.readPixels(pixels.data()));
        return pixels;
    }
public:
    void setup() override {
        fbo.allocate(64,64);
        check("UV shader loads", shader.load(mesh_cpu_shader_desc));
        shader.setBlendMode(BlendMode::Disabled);
        image.allocate(2,2);
        image.setColor(0,0,Color(1,0,0)); image.setColor(1,0,Color(0,1,0));
        image.setColor(0,1,Color(0,0,1)); image.setColor(1,1,Color(1,1,0));
        image.update();
    }
    void draw() override {
        if (completed) return;
        int cases = 0;
        for (auto mode : {PrimitiveMode::Triangles, PrimitiveMode::TriangleStrip,
                         PrimitiveMode::TriangleFan, PrimitiveMode::Lines,
                         PrimitiveMode::LineStrip, PrimitiveMode::LineLoop, PrimitiveMode::Points}) {
            for (int indexing : {0,1,2}) for (int colorCount : {0,2,6})
                for (int uvCount : {0,2,6}) for (bool custom : {false,true})
                    for (int route : {0,1,2,3}) {
                        const Mesh mesh = fixture(mode,indexing,colorCount,uvCount);
                        const auto actual = render(mesh,custom,route == 1,route == 2,route == 3);
                        if (capture) check("write raw RGBA", std::fwrite(actual.data(),1,actual.size(),capture) == actual.size());
                        // Supplying explicit fallback attributes must preserve the image.
                        Mesh padded(mesh);
                        if (colorCount) for (int i = colorCount; i < 6; ++i) padded.addColor(Color(1));
                        for (int i = uvCount; i < 6; ++i) padded.addTexCoord(0,0);
                        check("partial attributes equal explicit fallback", actual == render(padded,custom,route == 1,route == 2,route == 3));
                        ++cases;
                    }
            const auto withUv = render(fixture(mode,0,6,6),true,false,false);
            const auto withoutUv = render(fixture(mode,0,6,0),true,false,false);
            if (mode == PrimitiveMode::Triangles || mode == PrimitiveMode::TriangleStrip || mode == PrimitiveMode::TriangleFan)
                check("custom triangle shader consumes UVs", withUv != withoutUv);
        }
        // A prior textured draw must not leak its last UV into a mesh without UVs.
        for (auto mode : {PrimitiveMode::Triangles, PrimitiveMode::TriangleStrip,
                         PrimitiveMode::TriangleFan, PrimitiveMode::Lines,
                         PrimitiveMode::LineStrip, PrimitiveMode::LineLoop, PrimitiveMode::Points}) {
            for (bool custom : {false,true}) {
                Mesh missing = fixture(mode,0,0,0);
                Mesh zero(missing);
                for (int i = 0; i < 6; ++i) zero.addTexCoord(0,0);
                const auto actual = render(missing,custom,false,false,true,true);
                check("bound texture after nonzero UV draw samples zero",
                      actual == render(zero,custom,false,false,true,true));
                if (mode == PrimitiveMode::Triangles) {
                    Mesh stale(missing);
                    for (int i = 0; i < 6; ++i) stale.addTexCoord(0.75f,0.75f);
                    check("zero UV result differs from stale coordinate",
                          actual != render(stale,custom,false,false,true,true));
                }
            }
        }
        // StrokeMesh uses the optimized unlit path as well.
        StrokeMesh stroke;
        stroke.setWidth(5);
        stroke.addVertex(8,8); stroke.addVertex(56,32); stroke.addVertex(8,56);
        stroke.update();
        const auto pixels = render(stroke.getMesh(),false,false,false);
        if (capture) check("write stroke RGBA", std::fwrite(pixels.data(),1,pixels.size(),capture) == pixels.size());
        std::printf("%s: %d mesh cases plus StrokeMesh; all RGBA fallback comparisons\n", failures ? "FAIL" : "PASS", cases);
        completed = true;
        exitApp();
    }
};
} // namespace
TC_CORE_TEST_MAIN(int argc, char** argv) {
    if (argc == 3 && std::strcmp(argv[1],"--capture") == 0) {
        capture = std::fopen(argv[2],"wb");
        if (!capture) return 1;
    } else if (argc != 2 || std::strcmp(argv[1],"--gpu-check") != 0) {
        std::puts("SKIP: meshDrawCpu needs --gpu-check or --capture FILE and a display");
        return 0;
    }
    WindowSettings settings;
    settings.setSize(64,64);
    settings.setHighDpi(false);
    settings.sampleCount = 1;
    return tcCoreTest::runDisplayTest<MeshApp>(settings,failures,[] {
        check("matrix completed",completed);
        if (capture) { check("close raw capture",std::fclose(capture) == 0); capture = nullptr; }
    });
}
