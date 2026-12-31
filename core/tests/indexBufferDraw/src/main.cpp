#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include "grid.glsl.h"
#include <cstdio>
#include <string>
#include <type_traits>
#include <vector>

using namespace std;
using namespace tc;

namespace {
static_assert(!is_copy_constructible_v<IndexBuffer> && !is_copy_assignable_v<IndexBuffer>);
static_assert(is_nothrow_move_constructible_v<IndexBuffer> && is_nothrow_move_assignable_v<IndexBuffer>);

int failures = 0;
void check(const string& label, bool ok) {
    printf("%s: %s\n", ok ? "PASS" : "FAIL", label.c_str());
    if (!ok) ++failures;
}

// Row-major 8x6 quads over 9x7 points, matching expanded_vs's corner order.
constexpr int columns = 8, rows = 6, indexCount = columns * rows * 6;
vector<uint16_t> gridIndices16() {
    vector<uint16_t> indices;
    for (int y = 0; y < rows; ++y) for (int x = 0; x < columns; ++x) {
        const auto p = uint16_t(y * (columns + 1) + x);
        indices.insert(indices.end(), {p, uint16_t(p + 1), uint16_t(p + columns + 2),
                                       p, uint16_t(p + columns + 2), uint16_t(p + columns + 1)});
    }
    return indices;
}
vector<uint32_t> gridIndices32() {
    // Values above 65535 prove 32-bit fetches; the shader wraps them back.
    vector<uint32_t> indices;
    for (auto index : gridIndices16()) indices.push_back(uint32_t(index) + 65536u);
    return indices;
}

int countWarnings(const char* text, const function<void()>& body) {
    int count = 0;
    auto listener = getLogger().onLog.listen([&](LogEventArgs& event) {
        if (event.level == LogLevel::Warning && event.message.find(text) != string::npos) ++count;
    });
    body();
    return count;
}

#if !defined(__EMSCRIPTEN__) && !defined(SOKOL_WGPU)
constexpr int targetWidth = 64, targetHeight = 48;

class IndexedDrawApp : public App {
    Shader indexed_, expanded_, ownBlend_;
    FullscreenShader fullscreen_;
    IndexBuffer indices16_, indices32_;
    Fbo target_;
    bool done_ = false;

    vector<unsigned char> readTarget() {
        vector<unsigned char> pixels(size_t(targetWidth) * targetHeight * 4);
        if (!target_.readPixels(pixels.data())) pixels.clear();
        return pixels;
    }
    // Records one draw into the cleared target; returns the recorded pipeline's index type.
    sg_index_type record(const function<void()>& body, bool& recorded) {
        target_.begin(0, 0, 0, 1);
        auto& draws = internal::currentTarget().deferredShaderDraws;
        const auto before = draws.size();
        body();
        recorded = draws.size() == before + 1;
        sg_index_type type = _SG_INDEXTYPE_DEFAULT;
        if (recorded) type = sg_query_pipeline_desc(draws.back().pipeline).index_type;
        target_.end();
        return type;
    }

    void bufferChecks() {
        const auto data16 = gridIndices16();
        const auto data32 = gridIndices32();
        check("uint16 allocate", indices16_.allocate(data16));
        check("uint16 count and state", indices16_.isAllocated() && indices16_.getCount() == indexCount);
        check("uint32 allocate", indices32_.allocate(data32));
        check("uint32 count and state", indices32_.isAllocated() && indices32_.getCount() == indexCount);

        IndexBuffer scratch;
        check("scratch allocate", scratch.allocate(vector<uint16_t>{0, 1, 2}) && scratch.getCount() == 3);
        scratch.clear();
        check("clear empties", !scratch.isAllocated() && scratch.getCount() == 0);
        scratch.clear();
        check("second clear is harmless", !scratch.isAllocated());
        check("re-allocate after clear", scratch.allocate(vector<uint32_t>{0, 1, 2, 2, 1, 3}) &&
            scratch.isAllocated() && scratch.getCount() == 6);
        check("re-allocate replaces count and type", scratch.allocate(vector<uint16_t>{4, 5, 6}) && scratch.getCount() == 3);
        check("empty vector is refused and leaves it empty",
            !scratch.allocate(vector<uint16_t>{}) && !scratch.isAllocated() && scratch.getCount() == 0);

        IndexBuffer source;
        source.allocate(vector<uint16_t>{0, 1, 2});
        IndexBuffer moved(std::move(source));
        check("move construction transfers", moved.isAllocated() && moved.getCount() == 3 &&
            !source.isAllocated() && source.getCount() == 0);
        IndexBuffer assigned;
        assigned.allocate(vector<uint32_t>{7, 8, 9, 10, 11, 12});
        assigned = std::move(moved);
        check("move assignment releases and transfers", assigned.isAllocated() && assigned.getCount() == 3 &&
            !moved.isAllocated() && moved.getCount() == 0);
    }

    void drawChecks() {
        bool recorded = false;
        record([&] { expanded_.drawVertices(indexCount, 2); }, recorded);
        check("non-indexed reference draw recorded", recorded);
        const auto reference = readTarget();
        bool covered = !reference.empty();
        for (size_t i = 3; i < reference.size(); i += 4) covered &= reference[i] == 255;
        check("reference grid covers the target", covered);
        check("reference grid has both instances",
            !reference.empty() && reference[2] != reference[(targetWidth - 1) * 4 + 2]);

        auto compare = [&](const string& label, sg_index_type expectedType, const function<void()>& body) {
            bool drawn = false;
            const auto type = record(body, drawn);
            check(label + " recorded", drawn);
            check(label + " pipeline index type", type == expectedType);
            const auto pixels = readTarget();
            check(label + " pixels match the non-indexed draw", !pixels.empty() && pixels == reference);
        };
        compare("uint16 indexed", SG_INDEXTYPE_UINT16, [&] { indexed_.drawVertices(indices16_, 2); });
        compare("uint32 indexed", SG_INDEXTYPE_UINT32, [&] { indexed_.drawVertices(indices32_, 2); });
        // Own blend and FullscreenShader take the other two pipeline selection paths.
        compare("own blend uint16", SG_INDEXTYPE_UINT16, [&] { ownBlend_.drawVertices(indices16_, 2); });
        compare("own blend uint32", SG_INDEXTYPE_UINT32, [&] { ownBlend_.drawVertices(indices32_, 2); });
        compare("FullscreenShader uint16", SG_INDEXTYPE_UINT16, [&] { fullscreen_.drawVertices(indices16_, 2); });
        compare("scoped uint32", SG_INDEXTYPE_UINT32, [&] {
            indexed_.begin(); indexed_.drawVertices(indices32_, 2); indexed_.end();
        });
        {
            // One shader alternates between the indexed and non-indexed variants.
            target_.begin(0, 0, 0, 1);
            auto& draws = internal::currentTarget().deferredShaderDraws;
            const auto first = draws.size();
            indexed_.drawVertices(indices16_, 2);
            indexed_.drawVertices(3);
            const bool both = draws.size() == first + 2;
            check("indexed then non-indexed on one shader", both &&
                draws[first].bindings.index_buffer.id != 0 &&
                sg_query_pipeline_desc(draws[first].pipeline).index_type == SG_INDEXTYPE_UINT16 &&
                draws[first + 1].bindings.index_buffer.id == 0 &&
                sg_query_pipeline_desc(draws[first + 1].pipeline).index_type == SG_INDEXTYPE_NONE);
            target_.end();
        }

        // A recorded draw keeps its buffer until the flush, even after clear().
        {
            IndexBuffer transient;
            transient.allocate(gridIndices16());
            target_.begin(0, 0, 0, 1);
            indexed_.drawVertices(transient, 2);
            transient.clear();
            target_.end();
            check("clear() after recording keeps the recorded draw", readTarget() == reference);
        }

        IndexBuffer empty;
        target_.begin(0, 0, 0, 1);
        auto& draws = internal::currentTarget().deferredShaderDraws;
        const auto queued = draws.size();
        const int warnings = countWarnings("drawVertices requires an allocated IndexBuffer", [&] {
            indexed_.drawVertices(empty, 2); indexed_.drawVertices(empty); indexed_.drawVertices(empty, 0);
        });
        check("unallocated buffer records nothing", draws.size() == queued);
        check("unallocated buffer warns once per second", warnings == 1);
        const int negative = countWarnings("drawVertices requires nonnegative", [&] {
            indexed_.drawVertices(indices16_, -1);
        });
        check("negative instance count is refused", draws.size() == queued && negative == 1);
        indexed_.drawVertices(indices16_, 0);
        check("zero instances record nothing", draws.size() == queued);
        target_.end();
    }

public:
    void setup() override {
        check("indexed shader loads", indexed_.load(indexgrid_indexed_shader_desc));
        check("expanded shader loads", expanded_.load(indexgrid_expanded_shader_desc));
        check("own-blend shader loads", ownBlend_.load(indexgrid_indexed_shader_desc));
        check("FullscreenShader loads", fullscreen_.load(indexgrid_indexed_shader_desc));
        // Add onto the cleared black target leaves the grid colors unchanged.
        ownBlend_.setBlendMode(BlendMode::Add);
        target_.allocate(targetWidth, targetHeight);
        bufferChecks();
    }
    void draw() override {
        if (done_) return;
        done_ = true;
        drawChecks();
        exitApp();
    }
};
#endif
} // namespace

TC_CORE_TEST_MAIN(int argc, char** argv) {
#if !defined(__EMSCRIPTEN__) && !defined(SOKOL_WGPU)
    if (argc > 1 && string(argv[1]) == "--gpu-check") {
        WindowSettings settings;
        settings.setSize(64, 64).setHighDpi(false).setSampleCount(1);
        return tcCoreTest::runDisplayTest<IndexedDrawApp>(settings, failures);
    }
#else
    (void)argc;
    (void)argv;
#endif
    // Headless: no GPU, so allocation is refused and drawing is a no-op.
    IndexBuffer buffer;
    check("starts unallocated", !buffer.isAllocated() && buffer.getCount() == 0);
    int warnings = countWarnings("without an initialized GPU", [&] {
        check("uint16 allocate refused headless", !buffer.allocate(gridIndices16()));
        check("uint32 allocate refused headless", !buffer.allocate(gridIndices32()));
    });
    check("refused allocate leaves it empty", !buffer.isAllocated() && buffer.getCount() == 0);
    check("headless refusal warns once per buffer interval", warnings == 1);
    check("empty uint16 vector refused", !buffer.allocate(vector<uint16_t>{}) && buffer.getCount() == 0);
    check("empty uint32 vector refused", !buffer.allocate(vector<uint32_t>{}) && buffer.getCount() == 0);
    buffer.clear();
    check("clear on empty is harmless", !buffer.isAllocated() && buffer.getCount() == 0);

    IndexBuffer moved(std::move(buffer));
    IndexBuffer assigned;
    assigned = std::move(moved);
    check("moves keep empty buffers empty", !moved.isAllocated() && !assigned.isAllocated() &&
        moved.getCount() == 0 && assigned.getCount() == 0);

    Shader shader;
    warnings = countWarnings("drawVertices requires an allocated IndexBuffer", [&] {
        shader.drawVertices(assigned, 4);
        shader.drawVertices(assigned);
    });
    check("drawVertices with an unallocated buffer is a no-op that warns once", warnings == 1 && !shader.isLoaded());
    return failures ? 1 : 0;
}
