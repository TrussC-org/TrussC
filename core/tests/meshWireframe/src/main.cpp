#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <string>

using namespace tc;

namespace {
int failures = 0;
bool completed = false;
std::string capturePath;
void check(const char* name, bool ok) {
    std::printf("%s: %s\n", name, ok ? "PASS" : "FAIL");
    if (!ok) ++failures;
}

// Independent, explicit triangle references (not meshListIndices).
std::vector<unsigned int> triangles(PrimitiveMode mode) {
    if (mode == PrimitiveMode::TriangleStrip) return {0, 1, 2, 2, 1, 3};
    if (mode == PrimitiveMode::TriangleFan) return {0, 1, 2, 0, 2, 3};
    return {0, 1, 2};
}
Mesh fixture(PrimitiveMode mode, bool indexed, int colorCount) {
    Mesh mesh;
    mesh.setMode(mode);
    // The indexed fixture stores vertices in reverse order, so colors and
    // positions must both follow vertex indices rather than list offsets.
    const std::array<Vec3, 4> positions{{{16, 16, 0}, {80, 16, 0}, {16, 80, 0}, {80, 80, 0}}};
    const std::array<Color, 4> colors{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 1, 0}}};
    for (int i = 0; i < 4; ++i) {
        const int source = indexed ? 3 - i : i;
        mesh.addVertex(positions[source]);
        if (i < colorCount) mesh.addColor(colors[source]);
    }
    if (indexed) mesh.addIndices({3, 2, 1, 0});
    return mesh;
}
Mesh edgeReference(const Mesh& source, bool indexed) {
    Mesh edges;
    edges.setMode(PrimitiveMode::Lines);
    const auto list = triangles(source.getMode());
    auto emit = [&](unsigned int offset) {
        const unsigned int index = indexed ? 3 - offset : offset;
        edges.addVertex(source.getVertices()[index]);
        if (source.hasColors()) {
            const auto& colors = source.getColors();
            edges.addColor(index < colors.size() ? colors[index] : Color(1));
        }
    };
    for (size_t i = 0; i + 2 < list.size(); i += 3) {
        emit(list[i]); emit(list[i + 1]);
        emit(list[i + 1]); emit(list[i + 2]);
        emit(list[i + 2]); emit(list[i]);
    }
    return edges;
}
bool samePixels(const Pixels& a, const Pixels& b) {
    return std::memcmp(a.getData(), b.getData(), 96 * 96 * 4) == 0;
}
class WireframeApp : public App {
public:
    void setup() override { fbo.allocate(96, 96); }
    void draw() override {
        if (completed) return;
        Pixels montage;
        montage.allocate(96 * 3, 96, 4);
        int panel = 0;
        for (auto mode : {PrimitiveMode::Triangles, PrimitiveMode::TriangleStrip, PrimitiveMode::TriangleFan}) {
            for (bool indexed : {false, true}) {
                for (int colorCount : {0, 2, 4}) {
                    const Mesh mesh = fixture(mode, indexed, colorCount);
                    const auto actual = render(mesh, true);
                    const auto expected = render(edgeReference(mesh, indexed), false);
                    check("wireframe edge set and endpoint colors match explicit lines", samePixels(actual, expected));
                    if (!indexed && colorCount == 4) {
                        // Top edge interpolates red to green; test a small
                        // neighborhood to accommodate line rasterization rules.
                        bool gradient = false;
                        for (int y = 14; y <= 17; ++y) {
                            const Color color = actual.getColor(48, y);
                            gradient |= color.r > 0.35f && color.r < 0.65f &&
                                        color.g > 0.35f && color.g < 0.65f && color.b < 0.05f;
                        }
                        check("edge interpolates per-vertex red/green", gradient);
                        for (int y = 0; y < 96; ++y)
                            for (int x = 0; x < 96; ++x)
                                montage.setColor(panel * 96 + x, y, actual.getColor(x, y));
                    }
                }
            }
            ++panel;
        }
        Mesh invalid = fixture(PrimitiveMode::Triangles, true, 4);
        invalid.clearIndices().addIndices({3, 2, 1, 0, 1, 9999, 0}); // invalid triangle, incomplete tail
        check("invalid triangle and incomplete tail are skipped",
              samePixels(render(invalid, true), render(fixture(PrimitiveMode::Triangles, true, 4), true)));
        Mesh line = fixture(PrimitiveMode::Lines, false, 4);
        check("non-triangle mode delegates to draw", samePixels(render(line, true), render(line, false)));
        Mesh empty;
        Mesh blank;
        blank.setMode(PrimitiveMode::Lines);
        check("empty wireframe draws nothing", samePixels(render(empty, true), render(blank, false)));
        if (!capturePath.empty()) check("save wireframe capture", bool(montage.save(capturePath)));
        completed = true;
        exitApp();
    }
private:
    Pixels render(const Mesh& mesh, bool wireframe) {
        fbo.begin(0, 0, 0, 1);
        setColor(1, 0, 1); // Deliberately different from vertex colors.
        if (wireframe) mesh.drawWireframe();
        else mesh.drawNoLighting();
        fbo.end();
        Pixels pixels;
        pixels.allocate(96, 96, 4);
        check("wireframe FBO readback", fbo.readPixels(pixels.getData()));
        return pixels;
    }
    Fbo fbo;
};
} // namespace

TC_CORE_TEST_MAIN(int argc, char** argv) {
    if (argc == 3 && std::string(argv[1]) == "--capture") capturePath = argv[2];
    else if (argc != 2 || std::string(argv[1]) != "--gpu-check") {
        std::puts("SKIP: meshWireframe needs --gpu-check (or --capture DIR) and a display");
        return 0;
    }
    WindowSettings settings;
    settings.setSize(96, 96);
    settings.setHighDpi(false);
    settings.sampleCount = 1;
    return tcCoreTest::runDisplayTest<WireframeApp>(settings, failures, [] {
        check("wireframe checks completed", completed);
    });
}
