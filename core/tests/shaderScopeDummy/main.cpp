#include "../common/tcTestFailure.h"
// Regression from #821 PR 3 Review round 1. No window, real Shader/Fbo APIs.
#if defined(__linux__) && !defined(__ANDROID__)
#undef SOKOL_GLCORE
#undef SOKOL_GLES3
#define SOKOL_DUMMY_BACKEND
#define SOKOL_TRACE_HOOKS
#define SOKOL_GFX_IMPL
#include "sokol/sokol_gfx.h"
#undef SOKOL_GFX_IMPL
#define SOKOL_GL_IMPL
#include "sokol/util/sokol_gl_tc.h"
#undef SOKOL_GL_IMPL
#include <TrussC.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
using namespace tc;
// Generated native shaders have no dummy-backend descriptor. The dummy sgl
// shader is sufficient for descriptor/lifetime probes; GPU suites test pixels.
namespace trussc::internal {
sg_shader sglPremultShader() { return {}; }
sg_shader sglCoverageShader() { return {}; }
sg_shader sglCoveragePremultShader() { return {}; }
}
#include "bitmapLineVertices.h"

// One-shot failure at the real deferred replay allocation, as in the review.
static bool failAllocation = false;
// Unlike the older one-shot probes, reject every allocation until explicitly
// restored, including allocations attempted during cleanup and error delivery.
static int allocationsUntilFailure = -1;
static int rejectedAllocations = 0;
void* operator new(std::size_t size) {
    if (allocationsUntilFailure == 0) { ++rejectedAllocations; throw std::bad_alloc(); }
    if (allocationsUntilFailure > 0) --allocationsUntilFailure;
    if (failAllocation) { failAllocation = false; throw std::bad_alloc(); }
    if (void* result = std::malloc(size ? size : 1)) return result;
    throw std::bad_alloc();
}
void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    try { return ::operator new(size); }
    catch (...) { return nullptr; }
}
void operator delete(void* ptr, const std::nothrow_t&) noexcept { std::free(ptr); }
void operator delete(void* ptr) noexcept { std::free(ptr); }
void operator delete(void* ptr, std::size_t) noexcept { std::free(ptr); }
namespace {
internal::WindowContext* renderFixture = nullptr;
struct LateShader : Shader {
    sg_pipeline selection() { return pipelineForCurrentTarget(); }
};
// Constructed before the host registries, destroyed after them and sg_shutdown.
LateShader lateShader;
int submittedDraws = 0;
std::vector<int>* drawOrder = nullptr;
struct RasterAtDraw {
    internal::ScissorRect viewport, scissor;
};
RasterAtDraw appliedRaster;
std::vector<RasterAtDraw>* rasterAtDraw = nullptr;
void viewportApplied(int x, int y, int w, int h, bool topLeft, void*) {
    appliedRaster.viewport = {float(x), float(y), float(w), float(h), topLeft};
}
void scissorApplied(int x, int y, int w, int h, bool topLeft, void*) {
    appliedRaster.scissor = {float(x), float(y), float(w), float(h), topLeft};
}
void drawn(int, int count, int, void*) {
    ++submittedDraws;
    if (drawOrder) drawOrder->push_back(count);
    if (rasterAtDraw) rasterAtDraw->push_back(appliedRaster);
}
std::vector<sg_pass> passes;
int commits = 0;
sg_pipeline_desc appliedPipeline = {};
void applied(sg_pipeline pipeline, void*) { appliedPipeline = sg_query_pipeline_desc(pipeline); }
void began(const sg_pass* pass, void*) { passes.push_back(*pass); }
void committed(void*) { ++commits; }
const sg_shader_desc* descriptor(sg_backend) { static sg_shader_desc desc = {}; return &desc; }
const sg_shader_desc* sampledDescriptor(sg_backend) {
    static const sg_shader_desc desc = [] {
        sg_shader_desc value = {};
        value.views[0].texture.stage = SG_SHADERSTAGE_FRAGMENT;
        value.views[0].texture.image_type = SG_IMAGETYPE_2D;
        value.views[0].texture.sample_type = SG_IMAGESAMPLETYPE_FLOAT;
        value.samplers[0].stage = SG_SHADERSTAGE_FRAGMENT;
        value.samplers[0].sampler_type = SG_SAMPLERTYPE_FILTERING;
        value.texture_sampler_pairs[0].stage = SG_SHADERSTAGE_FRAGMENT;
        return value;
    }();
    return &desc;
}
void submit(Shader& shader) {
    ShaderVertex vertices[3] = {};
    shader.submitVertices(vertices, 3, PrimitiveType::Triangles);
}
// Swapchain probes select an explicit Window. Bare contexts are reserved for
// explicit offscreen/teardown probes, matching the production process contract.
static uint32_t nextDrawingWindowId = 600;
struct DrawingWindowState {
    Window owner;
    internal::WindowContext& context = trussc::internal::WindowRequestAccess::context(owner);
    std::shared_ptr<App> queryCandidate = internal::makeConstructedAppAt<App>(&context);
    internal::AppOwnerScope queryScope{internal::appOwner(*queryCandidate)};
    DrawingWindowState() { internal::WindowRequestAccess::bindForTests(owner, ++nextDrawingWindowId); }
};
sg_swapchain dummySwapchain(void*) {
    sg_swapchain result = {};
    const auto& context = internal::currentWindowContext();
    if (context.hostWindow)
        internal::WindowRequestAccess::binding(*context.hostWindow).metadata.dpi_scale = context.dpiScale;
    result.width = context.fbWidth > 0 ? context.fbWidth : 256;
    result.height = context.fbHeight > 0 ? context.fbHeight : 192;
    result.color_format = SG_PIXELFORMAT_RGBA8;
    result.depth_format = SG_PIXELFORMAT_DEPTH_STENCIL;
    result.sample_count = 1;
    return result;
}
// #1825: exercise real public draw paths without a window or GPU pixels.
bool shaderTextureDrawProbe() {
    DrawingWindowState state;
    auto* previous = internal::currentWindowCtx();
    auto& window = state.context;
    internal::currentWindowCtx() = &window;
    window.swapchainTarget.resources().context = sgl_default_context();
    window.acquireSwapchain = dummySwapchain;
    internal::ensureCurrentPass();
    Shader shader;
    bool ok = shader.load(descriptor);
    Texture texture; texture.allocate(4, 4, 4, TextureUsage::Dynamic);
    auto& draws = internal::currentTarget().deferredShaderDraws;
    shader.setTexture(0, texture.getView(), texture.getSampler());
    pushShader(shader);
    const auto first = draws.size();
    texture.drawSubsection(2, 3, 8, 10, 1, 1, 2, 2);
    const bool routed = draws.size() == first + 1;
    ok &= routed;
    if (routed) {
        const auto& vertices = draws.back().vertices;
        ok &= vertices.size() == 4 && vertices[0].u == 0.25f && vertices[0].v == 0.25f &&
              vertices[2].u == 0.75f && vertices[2].v == 0.75f &&
              draws.back().bindings.views[0].id == texture.getView().id;
    }
    std::printf("SHADER TEXTURE routed=%d ok=%d\n", routed, ok);
    // #1918: immediate lines, strips and points retain separate lazy cached
    // pipelines while using the same captured stream as triangle draws.
    const auto triangles = draws.back().pipeline;
    const auto queuedPrimitives = draws.size();
    drawLine(0,0,8,8);
    const auto lines = draws.back().pipeline;
    drawPoint(4,4);
    const auto points = draws.back().pipeline;
    noFill(); drawRect(0,0,8,8); fill();
    bool primitives = draws.size() == queuedPrimitives + 3 &&
        draws.back().type == PrimitiveType::LineStrip && draws.back().pipeline.id == lines.id &&
        lines.id != points.id && lines.id != triangles.id && points.id != triangles.id &&
        sg_query_pipeline_desc(lines).primitive_type == SG_PRIMITIVETYPE_LINES &&
        sg_query_pipeline_desc(points).primitive_type == SG_PRIMITIVETYPE_POINTS;
    const auto cachedPrimitives = internal::currentTarget().resources().rawCache->cache.size();
    drawLine(0,0,8,8);
    primitives &= draws.back().pipeline.id == lines.id;
    drawPoint(4,4);
    primitives &= draws.back().pipeline.id == points.id &&
        internal::currentTarget().resources().rawCache->cache.size() == cachedPrimitives;
    ok &= primitives;
    std::printf("SHADER PRIMITIVES cached=%d\n", primitives);
    for (auto mode : {PrimitiveMode::Triangles, PrimitiveMode::TriangleStrip, PrimitiveMode::TriangleFan}) {
        for (bool indexed : {false, true}) for (bool textured : {false, true}) {
            Mesh mesh; mesh.setMode(mode);
            mesh.addVertex(0,0,0).addVertex(8,0,0).addVertex(0,8,0);
            mesh.addTexCoord(0.25f,0.75f).addTexCoord(0.5f,0.25f).addTexCoord(0.75f,0.5f);
            if (indexed) mesh.addIndex(2).addIndex(0).addIndex(1);
            const auto before = draws.size();
            if (textured) mesh.draw(texture); else mesh.draw();
            bool uv = draws.size() == before + 1;
            if (uv) {
                const auto& vertices = draws.back().vertices;
                const auto expected = mesh.getTexCoords()[indexed ? 2 : 0];
                uv = !vertices.empty() && vertices[0].u == expected.x && vertices[0].v == expected.y;
            }
            std::printf("SHADER MESH mode=%d indexed=%d textured=%d uv=%d\n", int(mode), indexed, textured, uv);
            ok &= uv;
        }
    }
    // Unsupported shader topologies keep the pre-existing textured sgl fallback.
    for (auto mode : {PrimitiveMode::Lines, PrimitiveMode::LineStrip, PrimitiveMode::LineLoop, PrimitiveMode::Points}) {
        for (bool indexed : {false, true}) {
            Mesh mesh; mesh.setMode(mode);
            mesh.addVertex(0,0,0).addVertex(8,0,0).addVertex(0,8,0);
            mesh.addTexCoord(0,0).addTexCoord(1,0).addTexCoord(0,1);
            if (indexed) mesh.addIndex(2).addIndex(0).addIndex(1);
            const auto queued = draws.size();
            const int start = sgl_num_vertices();
            mesh.draw(texture);
            const int expected = mode == PrimitiveMode::LineLoop ? 4 : 3;
            const bool retained = draws.size() == queued && sgl_num_vertices() - start == expected;
            std::printf("TEXTURED FALLBACK mode=%d indexed=%d retained=%d\n", int(mode), indexed, retained);
            ok &= retained;
        }
    }
    // A draw argument does not replace an explicitly selected shader binding.
    Texture otherTexture; otherTexture.allocate(2, 2, 4, TextureUsage::Dynamic);
    Mesh bounded; bounded.addVertex(0,0,0).addVertex(8,0,0).addVertex(0,8,0);
    bounded.draw(otherTexture);
    ok &= draws.back().bindings.views[0].id == texture.getView().id;
    // Exercise preflight without allocating a large input, including fan expansion.
    auto& staging = internal::shaderWriter;
    const auto capacity = staging.vertices.capacity();
    const size_t limit = size_t(INT_MAX) / sizeof(ShaderVertex);
    bool boundedCounts = !staging.prepare(limit + 1) && !staging.prepare(limit / 3 + 1, 3) &&
        !staging.prepare((std::numeric_limits<size_t>::max)(), 3) && staging.vertices.capacity() == capacity;
    ok &= boundedCounts;
    std::printf("SHADER STAGING bounds=%d\n", boundedCounts);
    // Fail the first staging allocation through each new public draw boundary.
    for (int kind = 0; kind < 3; ++kind) {
        bounded.setMode(kind == 2 ? PrimitiveMode::TriangleFan : PrimitiveMode::Triangles);
        std::vector<ShaderVertex>().swap(staging.vertices);
        const auto queued = draws.size();
        bool escaped = false;
        allocationsUntilFailure = 0;
        try {
            if (kind == 0) texture.draw(0,0); else bounded.draw(texture);
        } catch (...) { escaped = true; }
        allocationsUntilFailure = -1;
        const bool contained = !escaped && draws.size() == queued;
        ok &= contained;
        std::printf("SHADER STAGING allocation kind=%d contained=%d\n", kind, contained);
        const auto recovery = draws.size();
        if (kind == 0) texture.draw(0,0); else bounded.draw(texture);
        ok &= draws.size() == recovery + 1;
    }
    // An incremental writer failure drops the whole draw and resets at begin().
    std::vector<ShaderVertex>().swap(staging.vertices);
    const auto queued = draws.size();
    staging.begin(PrimitiveType::Triangles);
    allocationsUntilFailure = 0;
    bool escaped = false;
    try { staging.vertex(0,0,0); staging.vertex(1,0,0); staging.vertex(0,1,0); staging.end(); }
    catch (...) { escaped = true; }
    allocationsUntilFailure = -1;
    ok &= !escaped && draws.size() == queued;
    bounded.draw(texture);
    ok &= draws.size() == queued + 1;
    Mesh missing;
    missing.addVertex(0,0,0).addVertex(8,0,0).addVertex(0,8,0);
    missing.addTexCoord(0.9f,0.9f); // Incomplete UV arrays keep their prefix; missing UVs are (0, 0) (#1934).
    const auto beforeMissing = draws.size();
    missing.draw();
    bool zeroUv = draws.size() == beforeMissing + 1 && draws.back().vertices.size() == 3;
    if (zeroUv) {
        const auto& vertices = draws.back().vertices;
        zeroUv &= vertices[0].u == 0.9f && vertices[0].v == 0.9f;
        zeroUv &= vertices[1].u == 0 && vertices[1].v == 0 && vertices[2].u == 0 && vertices[2].v == 0;
    }
    ok &= zeroUv;
    std::printf("SHADER MESH incomplete UV prefix=%d\n", zeroUv);
    Image image; image.allocate(2,2);
    const auto beforeImage = draws.size(); image.draw(0,0);
    const bool imageRouted = draws.size() == beforeImage + 1;
    ok &= imageRouted;
    popShader();
    Fbo source; source.allocate(4,4); source.begin(1,1,1,1); source.end();
    pushShader(shader);
    const auto beforeFbo = draws.size(); source.draw(0,0);
    const bool fboRouted = draws.size() == beforeFbo + 1;
    ok &= fboRouted;
    popShader();
    const auto afterPop = draws.size(); texture.draw(0,0);
    ok &= draws.size() == afterPop;
    std::printf("SHADER IMAGE routed=%d FBO routed=%d final_ok=%d\n", imageRouted, fboRouted, ok);
    window.swapchainTarget.endPass();
    internal::currentWindowCtx() = previous;
    sg_commit(); sgl_tc_context_reset(sgl_default_context());
    return ok;
}
bool probe(bool parentFlush) {
    submittedDraws = 0;
    DrawingWindowState windowState; internal::WindowContext& window = windowState.context;
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &window;
    window.swapchainTarget.resources().context = sgl_default_context();
    // Both modes use exactly the same dummy pass in place of a native drawable.
    window.acquireSwapchain = dummySwapchain;
    Shader shader;
    if (!shader.load(descriptor)) return false;
    Fbo fbo;
    fbo.allocate(16, 16);
    internal::ensureCurrentPass();
    shader.begin(); submit(shader);
    if (parentFlush) internal::currentTarget().flushLayers();
    fbo.begin(0, 0, 0, 1); fbo.end();
    submit(shader);
    const auto& target = internal::currentTarget();
    const bool layers = target.sglLayerNext > 0 && target.deferredShaderDraws.back().layerId >= 0;
    std::printf("POST_RESUME layerNext=%d layerId=%d\n", target.sglLayerNext,
                target.deferredShaderDraws.back().layerId);
    shader.end(); internal::currentTarget().flushLayers();
    const bool reset = internal::currentTarget().sglLayerNext == 0;
    std::printf("RESULT parentFlush=%d draws=%d expected=2\n", parentFlush, submittedDraws);
    window.swapchainTarget.endPass();
    internal::currentWindowCtx() = previous;
    sg_commit();
    sgl_tc_context_reset(sgl_default_context());
    return layers && reset && submittedDraws == 2;
}
bool leaseFailureProbe() {
    DrawingWindowState windowState; internal::WindowContext& window = windowState.context;
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &window;
    window.swapchainTarget.resources().context = sgl_default_context();
    window.acquireSwapchain = dummySwapchain;
    internal::ensureCurrentPass();
    Fbo parent, child;
    parent.allocate(16,16);
    child.allocate(8,8,1,TextureFormat::RGBA16F);
    parent.begin(0,0,0);
    auto* selected = &internal::currentTarget();
    const auto token = selected->activation;
    const auto context = sgl_get_context();
    // Force the vendor's documented allocation-failure return, without a
    // production-only test hook or exhausting the machine's memory.
    const auto allocator = _sgl.desc.allocator;
    const int slots = _sgl.context_pool.pool.queue_top;
    _sgl.context_pool.pool.queue_top = 0;
    _sgl.desc.allocator.alloc_fn = [](size_t,void*) -> void* { return nullptr; };
    child.begin(0,0,0);
    _sgl.desc.allocator = allocator;
    _sgl.context_pool.pool.queue_top = slots;
    const bool intact = !child.isActive() && &internal::currentTarget() == selected &&
        selected->activation == token && selected->inPass && sgl_get_context().id == context.id &&
        window.targetStack.size() == 2;
    std::printf("LEASE FAILURE parent intact=%d expected=1\n",intact);
    parent.end(); window.swapchainTarget.endPass();
    internal::currentWindowCtx() = previous;
    sg_commit(); sgl_tc_context_reset(sgl_default_context());
    return intact;
}

bool storePolicyProbe() {
    DrawingWindowState windowState; internal::WindowContext& window = windowState.context;
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &window;
    window.swapchainTarget.resources().context = sgl_default_context();
    window.acquireSwapchain = dummySwapchain;
    passes.clear(); const int before = commits;
    present();
    const bool finalTail = passes.size() == 1 && passes[0].action.depth.store_action == SG_STOREACTION_DONTCARE && commits == before+1;
    Fbo child; child.allocate(8,8,4);
    auto callback = window.coreEvents->onRender.listen([&] { child.begin(0,0,0); child.end(); });
    passes.clear();
    present();
    const bool resumable = passes.size() == 3 && passes[0].action.depth.store_action == SG_STOREACTION_STORE &&
        passes[1].action.colors[0].store_action == SG_STOREACTION_STORE &&
        passes[2].action.colors[0].load_action == SG_LOADACTION_LOAD &&
        passes[2].action.depth.load_action == SG_LOADACTION_LOAD && commits == before+2;
    std::printf("STORE POLICY finalTail=%d callbackResume=%d commits=%d expected=2\n", finalTail,resumable,commits-before);
    internal::currentWindowCtx() = previous;
    return finalTail && resumable;
}

bool inheritedPipelineProbe() {
    DrawingWindowState windowState; internal::WindowContext& window = windowState.context;
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &window;
    window.swapchainTarget.resources().context = sgl_default_context();
    window.acquireSwapchain = dummySwapchain;
    Fbo fbo; fbo.allocate(16,16);
    bool ok = true;
    for (bool depth : {false,true}) {
        for (int selection = 0; selection < 3; ++selection) {
            setBlendMode(BlendMode::Add);
            if (depth) enableDepthTest(); else disableDepthTest();
            fbo.begin(0,0,0);
            // Fbo screen setup starts depth-tested, independently of the inherited
            // logical depth flag. Explicit setters select a blend pipeline again.
            if (selection == 1) {
                if (depth) enableDepthTest(); else disableDepthTest();
            } else if (selection == 2) {
                setBlendMode(BlendMode::Add);
            }
            const bool pipelineDepth = selection == 0 || depth;
            auto expected = internal::fillSelection(BlendMode::Add, pipelineDepth);
            if (selection == 0) expected.role = internal::PipelineRole::Geometry3D;
            const bool inheritedDepth = internal::currentTarget().depthTestEnabled == depth;
            const auto role = internal::currentTarget().selectedPipeline;
            setColor(1,0,0,0.5f); drawRect(0,0,16,16);
            setColor(0,1,0,0.5f); drawRect(0,0,16,16);
            fbo.end();
            const bool correct = inheritedDepth && role == expected &&
                !appliedPipeline.depth.write_enabled &&
                appliedPipeline.depth.compare == (pipelineDepth ? SG_COMPAREFUNC_LESS_EQUAL : SG_COMPAREFUNC_ALWAYS) &&
                appliedPipeline.colors[0].blend.src_factor_rgb == SG_BLENDFACTOR_SRC_ALPHA &&
                appliedPipeline.colors[0].blend.dst_factor_rgb == SG_BLENDFACTOR_ONE;
            const char* selections[] = {"begin", "depth", "blend"};
            std::printf("INHERITED PIPELINE depth=%d selection=%s role=0x%x descriptor=%d expected=1\n",depth,selections[selection],unsigned(role.role),correct);
            ok &= correct;
        }
    }
    window.teardownTargets();
    internal::currentWindowCtx() = previous;
    sg_commit();
    return ok;
}

bool replayFailureProbe(bool destructor) {
    DrawingWindowState windowState; internal::WindowContext& window = windowState.context;
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &window;
    window.swapchainTarget.resources().context = sgl_default_context();
    window.acquireSwapchain = dummySwapchain;
    Fbo fbo; fbo.allocate(16,16);
    internal::ensureCurrentPass();
    internal::RenderTarget target;
    target.passKind = internal::TargetPassKind::Fixed;
    target.isFbo = true; target.width = target.height = 16;
    target.sampleCount = 1; target.colorFormat = SG_PIXELFORMAT_RGBA8;
    target.binding.attachments.colors[0] = fbo.getTexture().getAttachmentView();
    target.hasDepth = false; target.depthFormat = SG_PIXELFORMAT_NONE;
    auto* lease = internal::leaseTargetResources(SG_PIXELFORMAT_RGBA8,1,SG_PIXELFORMAT_NONE);
    target.pooledResources = lease;
    Shader shader; shader.load(descriptor);
    const int beforeReplay = submittedDraws;
    bool caught = false;
    {
        internal::TargetPassScope scope(target);
        shader.begin(); submit(shader); shader.end();
        failAllocation = true;
        if (!destructor) {
            try { internal::popTarget(target,target.activation); }
            catch (const std::bad_alloc&) { caught = true; }
        }
    }
    // Stream allocation failure skips this draw without escaping into the
    // target coordinator; explicit pop and RAII destruction both restore it.
    const bool ok = !failAllocation && !caught && submittedDraws == beforeReplay && window.targetStack.size() == 1 &&
        window.currentTarget == &window.swapchainTarget && !target.activation && !target.activeWindow &&
        !target.inPass && window.swapchainTarget.inPass && !lease->leased && !target.pooledResources &&
        target.deferredShaderDraws.empty() && sgl_get_context().id == sgl_default_context().id;
    std::printf("REPLAY ALLOCATION SKIP destructor=%d restored=%d expected=1\n",destructor,ok);
    // A following activation must reuse the released lease, with no stale draw.
    const int before = submittedDraws;
    fbo.begin(0,0,0); fbo.end();
    const bool reusable = !lease->leased && submittedDraws == before;
    window.teardownTargets();
    internal::currentWindowCtx() = previous;
    sg_commit();
    return ok && reusable;
}

bool teardownProbe(bool explicitTeardown, bool otherCurrent) {
    auto* previous = internal::currentWindowCtx();
    DrawingWindowState otherState; internal::WindowContext& other = otherState.context;
    auto* window = new internal::WindowContext;
    internal::currentWindowCtx() = window;
    window->swapchainTarget.resources().context = sgl_default_context();
    window->acquireSwapchain = dummySwapchain;
    Fbo fbo; fbo.allocate(16,16);
    // This probe deletes a bare WindowContext directly. Give its root an
    // explicit offscreen attachment rather than claiming a window swapchain.
    auto& root = window->swapchainTarget;
    root.passKind = internal::TargetPassKind::Fixed;
    root.isFbo = true; root.width = root.height = 16;
    root.sampleCount = 1; root.colorFormat = SG_PIXELFORMAT_RGBA8;
    root.hasDepth = false; root.depthFormat = SG_PIXELFORMAT_NONE;
    root.binding.attachments.colors[0] = fbo.getTexture().getAttachmentView();
    internal::ensureCurrentPass();
    Shader shader; shader.load(descriptor); shader.begin();
    auto& target = window->shadow.target;
    target.passKind = internal::TargetPassKind::Fixed;
    target.isFbo = true; target.width = target.height = 16;
    target.sampleCount = 1; target.colorFormat = SG_PIXELFORMAT_RGBA8;
    target.binding.attachments.colors[0] = fbo.getTexture().getAttachmentView();
    target.hasDepth = false; target.depthFormat = SG_PIXELFORMAT_NONE;
    auto* lease = internal::leaseTargetResources(SG_PIXELFORMAT_RGBA8,1,SG_PIXELFORMAT_NONE);
    target.pooledResources = lease;
    window->shadow.scope = std::make_unique<internal::TargetPassScope>(target);
    window->shadow.inPass = true;
    // Include unmatched child bookkeeping as well as the parked screen scope.
    shader.begin();
    if (otherCurrent) internal::currentWindowCtx() = &other;
    bool clean = true;
    if (explicitTeardown) {
        window->teardownTargets();
        window->teardownTargets();
        clean = !window->shadow.scope && !window->shadow.inPass && !target.activation &&
            window->targetStack.size() == 1 && window->shaderScopeTargets.empty() &&
            window->shaderStack.empty() && !window->swapchainTarget.inPass;
    }
    delete window; // The original review regression: members must still be alive.
    const bool restored = internal::currentWindowCtx() == (otherCurrent ? &other : nullptr);
    clean &= restored && !lease->leased;
    std::printf("WINDOW TEARDOWN explicit=%d otherCurrent=%d restored=%d expected=1\n",
                explicitTeardown,otherCurrent,clean);
    internal::currentWindowCtx() = previous;
    sg_commit();
    return clean;
}

bool pipelineGenerationProbe() {
    auto& window = (*renderFixture);
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &window;
    auto& target = window.swapchainTarget;
    target.resources().context = sgl_default_context();
    target.width=256; target.height=192; target.colorFormat=SG_PIXELFORMAT_RGBA8; target.sampleCount=1;
    window.acquireSwapchain=dummySwapchain;
    sg_shader shader = sg_make_shader(descriptor(SG_BACKEND_DUMMY));
    sg_pipeline_desc desc = {}; desc.shader=shader;
    desc.layout.attrs[0].format=SG_VERTEXFORMAT_FLOAT3;
    auto request = internal::PipelineKey::raw(internal::PipelineRole::Shader,desc);
    const auto first=target.pipeline(request);
    const bool lateSelected=lateShader.selection().id!=0;
    bool ok=lateSelected &&first.raw.id && first.raw.id==target.pipeline(request).raw.id;
    // Exhaust the real dummy pool, rather than fabricating an invalid recipe.
    std::vector<sg_pipeline> held;
    for (;;) { auto pipeline=sg_alloc_pipeline(); if(!pipeline.id) break; held.push_back(pipeline); }
    desc.colors[0].blend.enabled=true;
    auto failedRequest=internal::PipelineKey::raw(internal::PipelineRole::Shader,desc);
    const auto failed=target.pipeline(failedRequest);
    const auto failedImmediate=internal::active3D();
    sgl_set_context(target.resources().context);
    internal::loadPipeline(failedImmediate);
    ok &= failedImmediate.id && target.selectedPipeline == internal::ImmediateSelection{internal::PipelineRole::Geometry3D,BlendMode::Alpha,true};
    // The SGL recipe survives exhaustion; only its first primitive draw fails.
    auto* recording = _sgl_lookup_context(target.resources().context.id);
    const int commandsBefore = recording->commands.next;
    const int verticesBefore = recording->vertices.next;
    auto triangle = [] {
        sgl_begin_triangles(); sgl_v2f(0,0); sgl_v2f(1,0); sgl_v2f(0,1); sgl_end();
    };
    triangle();
    ok &= recording->commands.next == commandsBefore && recording->vertices.next == verticesBefore;
    const auto entries=target.resources().rawCache->cache.size();
    for(auto pipeline:held) sg_destroy_pipeline(pipeline);
    ok &= !failed.raw.id && !target.pipeline(failedRequest).raw.id && target.resources().rawCache->cache.size()==entries && internal::active3D().id==failedImmediate.id;
    triangle();
    ok &= recording->commands.next == commandsBefore + 1 && recording->vertices.next == verticesBefore + 3 &&
        sg_query_pipeline_state(recording->commands.ptr[commandsBefore].args.draw.pip) == SG_RESOURCESTATE_VALID;
    internal::retirePipelineProgram(shader); internal::deferGpuDestroy(shader);
    internal::endGpuFrame();
    internal::currentWindowCtx()=previous;
    std::printf("PIPELINE raw failure cached / immediate child retries=%d expected=1\n",ok);
    return ok;
}

template<class Base>
struct MutableRecipeShader : Base {
    void setBlend(bool enabled) { this->recipe_.colors[0].blend.enabled = enabled; }
    void enableDepth() { this->recipe_.depth.compare = SG_COMPAREFUNC_LESS_EQUAL; this->recipe_.depth.write_enabled = true; }
    const sg_pipeline_desc& recipe() const { return this->recipe_; }
};
bool recipeSelectionProbe() {
    auto* previous = internal::currentWindowCtx();
    DrawingWindowState windowState;
    auto& window = windowState.context;
    window.fbWidth = 256; window.fbHeight = 192;
    window.acquireSwapchain = dummySwapchain;
    internal::currentWindowCtx() = &window;
    internal::prepareWindowTarget();
    MutableRecipeShader<Shader> shader, generated;
    MutableRecipeShader<FullscreenShader> fullscreen;
    bool ok = shader.load(descriptor) && generated.load(sampledDescriptor) && fullscreen.load(descriptor);
    // Sokol requires nonempty bindings even for an attribute-free shader.
    Texture source; source.allocate(1,1,TextureFormat::RGBA8,TextureUsage::Dynamic);
    generated.setTexture(0,source.getView(),source.getSampler());
    Fbo first, second;
    first.allocate(16,16); second.allocate(16,16);
    first.begin(0,0,0);
    auto& target = internal::currentTarget();
    for (bool blend : {true, false, true}) {
        setBlendMode(blend ? BlendMode::Alpha : BlendMode::Disabled);
        shader.setBlend(!blend);
        shader.begin(); drawRect(0,0,8,8); shader.end();
        ok &= sg_query_pipeline_desc(target.deferredShaderDraws.back().pipeline).colors[0].blend.enabled == blend;
        generated.setBlend(!blend); generated.drawVertices(3);
        const auto selected = sg_query_pipeline_desc(target.deferredShaderDraws.back().pipeline);
        ok &= selected.colors[0].blend.enabled == blend && selected.layout.attrs[0].format == SG_VERTEXFORMAT_INVALID &&
            selected.index_type == SG_INDEXTYPE_NONE;
        fullscreen.setBlend(blend); fullscreen.draw();
        ok &= appliedPipeline.colors[0].blend.enabled == blend;
    }
    shader.enableDepth();
    auto custom = BlendDesc::premultipliedAdd();
    custom.premultiplySource = true;
    setCustomBlendDesc(custom);
    for (auto mode : {BlendMode::Alpha, BlendMode::Add, BlendMode::Multiply, BlendMode::Screen,
                      BlendMode::Subtract, BlendMode::Disabled, BlendMode::Custom}) {
        setBlendMode(mode);
        shader.begin(); drawRect(0,0,8,8); shader.end();
        const auto selected = sg_query_pipeline_desc(target.deferredShaderDraws.back().pipeline);
        sg_pipeline_desc expectedDesc = {};
        expectedDesc.colors[0].blend = internal::blendState2D(mode, target.customBlendDesc);
        const auto expected = sg_query_pipeline_defaults(&expectedDesc).colors[0].blend;
        const auto& actual = selected.colors[0].blend;
        ok &= actual.enabled == expected.enabled && actual.src_factor_rgb == expected.src_factor_rgb &&
            actual.dst_factor_rgb == expected.dst_factor_rgb && actual.op_rgb == expected.op_rgb &&
            actual.src_factor_alpha == expected.src_factor_alpha && actual.dst_factor_alpha == expected.dst_factor_alpha &&
            actual.op_alpha == expected.op_alpha && selected.depth.compare == SG_COMPAREFUNC_LESS_EQUAL &&
            selected.depth.write_enabled == internal::blendModeWritesDepth(mode);
        // Blend variants retain the user's program, even for premultiplied modes.
        ok &= selected.shader.id == shader.recipe().shader.id;
    }
    std::printf("SHADER target blend draw/drawVertices and fullscreen recipe mutation=%d expected=1\n",ok);
    resetBlendMode();
    second.begin(0,0,0); internal::activeFill2D(); second.end();
    internal::activeFill2D();
    auto& selections = *target.resources().selectionCache;
    const auto before = selections.size();
    std::shared_ptr<internal::PipelineSelectionCache> otherSelections;
    size_t otherBefore = 0;
    bool bounded = true;
    {
        internal::PipelineRecipe live[2], changing;
        auto desc = shader.recipe();
        for (int i=0; i<2; ++i) {
            desc.colors[0].blend.enabled = i != 0;
            live[i].reset(internal::PipelineKey::raw(internal::PipelineRole::Shader, desc));
            live[i].select(target);
        }
        // Two simultaneously live target maps must both lose obsolete ids.
        second.begin(0,0,0);
        live[0].select(internal::currentTarget());
        otherSelections = internal::currentTarget().resources().selectionCache;
        otherBefore = otherSelections->size() - 1;
        second.end();
        const auto pipelines = target.resources().rawCache->cache.size();
        for (int i=0; i<300; ++i) {
            changing.reset(live[i%2].key());
            bounded &= changing.select(target).raw.id == live[i%2].select(target).raw.id;
            second.begin(0,0,0); changing.select(internal::currentTarget()); second.end();
            bounded &= selections.size() == before + 3 && otherSelections->size() == otherBefore + 2;
        }
        internal::PipelineRecipe moved;
        { internal::PipelineRecipe source = std::move(changing); moved = std::move(source); }
        bounded &= moved.select(target).raw.id == live[1].select(target).raw.id &&
            selections.size() == before + 3 && target.resources().rawCache->cache.size() == pipelines;
    }
    bounded &= selections.size() == before && otherSelections->size() == otherBefore;
    std::printf("RECIPE reset/destruction/move retires obsolete selections on both targets=%d expected=1\n",bounded);
    first.end();
    window.swapchainTarget.endPass();
    internal::restoreWindowContext(previous);
    return ok && bounded;
}

// Recording on a lazy bottom target must survive
// dimension changes, and memory release must follow the rebuilt window context.
bool lazyResizeProbe() {
    auto& window = (*renderFixture);
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &window;
    auto& target = window.swapchainTarget;
    window.fbWidth = 256; window.fbHeight = 192;
    window.acquireSwapchain = dummySwapchain;
    internal::prepareWindowTarget();
    const auto before = target.resources().context.id;
    const auto generationBefore = target.resources().generation;
    internal::loadPipeline(internal::activeFill2D());
    sgl_begin_triangles(); sgl_v2f(0,0); sgl_v2f(1,0); sgl_v2f(0,1); sgl_end();
    const bool lazy = !target.inPass && sgl_num_commands() == 1;
    window.fbWidth = 320; window.fbHeight = 240;
    internal::prepareWindowTarget();
    const bool deferred = target.resources().context.id == before && sgl_num_commands() == 1;
    submittedDraws = 0;
    present();
    bool ok = lazy && deferred && submittedDraws == 1;
    std::printf("LAZY RESIZE deferred=%d draws=%d expected=1\n",deferred,submittedDraws);
    // beginFrame retries the dimension change.
    beginFrame();
    auto* actual = _sgl_lookup_context(target.resources().context.id);
    ok &= target.resources().generation != generationBefore && target.resources().context.id != sgl_default_context().id;
    // Force real CPU and GPU growth beyond the rebuilt capacities.
    const int initialVertices = actual->vertices.cap;
    internal::loadPipeline(internal::activeFill2D());
    sgl_begin_triangles();
    for (int i=0; i<initialVertices+6; ++i) sgl_v2f(0,0);
    sgl_end();
    present();
    const int grownVertices = actual->vertices.cap;
    const bool grew = grownVertices > initialVertices && actual->vbuf.id &&
        sg_query_buffer_desc(actual->vbuf).size > size_t(initialVertices)*sizeof(_sgl_vertex_t);
    releaseSglBuffers();
    const bool released = actual->vertices.cap == 0 && actual->commands.cap == 0 &&
        actual->uniforms.cap == 0 && actual->vbuf.id == 0;
    std::printf("REBUILT RELEASE grew=%d vertices=%d->%d capacities=%d/%d/%d vbuf=%u expected=0\n",
        grew,initialVertices,grownVertices,actual->vertices.cap,actual->commands.cap,actual->uniforms.cap,actual->vbuf.id);
    ok &= grew && released;
    internal::currentWindowCtx() = previous;
    return ok;
}

// Register a secondary coordinator with a dummy drawable so the production
// coordinator sees both windows, without creating a native window.
struct DummyWindowPair {
    Window secondary;
    internal::WindowContext& main = (*renderFixture);
    internal::WindowContext* previous = internal::currentWindowCtx();
    DummyWindowPair() {
        secondary.native_ = this; internal::WindowRequestAccess::bindForTests(secondary, 202); // isOpen() only; never passed to native APIs.
        for (auto* window : {&main, &trussc::internal::WindowRequestAccess::context(secondary)}) {
            window->fbWidth = 256; window->fbHeight = 192;
            window->acquireSwapchain = dummySwapchain;
            internal::currentWindowCtx() = window;
            internal::prepareWindowTarget();
        }
        internal::restoreWindowContext(previous);
    }
    ~DummyWindowPair() {
        secondary.native_ = nullptr; internal::WindowRequestAccess::unbind(secondary);
        trussc::internal::WindowRequestAccess::context(secondary).teardownTargets();
        trussc::internal::WindowRequestAccess::context(secondary).swapchainTarget.resources().release();
        internal::restoreWindowContext(previous);
    }
};

void recordTriangle() {
    internal::loadPipeline(internal::activeFill2D());
    sgl_begin_triangles(); sgl_v2f(0,0); sgl_v2f(1,0); sgl_v2f(0,1); sgl_end();
}

bool windowTickRestoreProbe() {
    DummyWindowPair windows;
    internal::restoreWindowContext(&(*renderFixture));
    windows.main.fbWidth = 320; windows.main.fbHeight = 240;
    internal::prepareWindowTarget();
    const auto mainContext = internal::currentTarget().resources().context;
    bool ok = mainContext.id && mainContext.id != sgl_default_context().id;
    // Mirror a secondary tick, including the exact helper used by all native
    // adapters. The main recording happens AFTER that tick's global commit.
    auto* previous = internal::currentWindowCtx();
    internal::restoreWindowContext(&trussc::internal::WindowRequestAccess::context(windows.secondary));
    sgl_defaults(); beginFrame(); present();
    internal::restoreWindowContext(previous);
    const bool restored = sgl_get_context().id == mainContext.id;
    recordTriangle();
    beginFrame();
    submittedDraws = 0;
    present();
    ok &= restored && submittedDraws == 1;
    std::printf("WINDOW TICK RESTORE actual=%u selected=%u restored=%d draws=%d expected=1\n",
        mainContext.id,sgl_get_context().id,restored,submittedDraws);
    // A boundary may also return to a parked Fbo, rather than a bottom target.
    Fbo fbo; fbo.allocate(8,8); fbo.begin(0,0,0);
    const auto fboContext = internal::currentTarget().resources().context;
    internal::restoreWindowContext(&trussc::internal::WindowRequestAccess::context(windows.secondary));
    internal::restoreWindowContext(previous);
    ok &= sgl_get_context().id == fboContext.id;
    fbo.end(); present();
    return ok;
}

// Foreign commits preserve every unconsumed recording.
bool interleavedRewindProbe(bool raw) {
    DummyWindowPair windows;
    internal::restoreWindowContext(&(*renderFixture));
    auto& target = windows.main.swapchainTarget;
    const auto before = target.resources().context;
    recordTriangle();
    Shader shader;
    bool ok = !target.inPass && sgl_tc_context_has_pending_draws(before);
    if (raw) {
        ok &= shader.load(descriptor);
        shader.begin(); submit(shader); shader.end();
        ok &= !target.deferredShaderDraws.empty();
    }
    internal::restoreWindowContext(&trussc::internal::WindowRequestAccess::context(windows.secondary));
    present(); // B completes only B.
    const bool rewound = !sgl_tc_context_has_pending_draws(before);
    ok &= !rewound;
    internal::restoreWindowContext(&(*renderFixture));
    submittedDraws = 0;
    present();
    const int draws = submittedDraws;
    ok &= draws == (raw ? 2 : 1);
    std::printf("CROSS WINDOW REWIND raw=%d rewound=%d draws=%d expected=%d ok=%d\n",
        raw,rewound,draws,raw ? 2 : 1,ok);
    return ok;
}

// Exercise the production no-draw predicate and endGpuFrame, with an actual
// unrelated buffer update. No replacement scheduler/reset helper is involved.
bool noDrawParityProbe(bool upload, bool raw) {
    DummyWindowPair windows;
    internal::restoreWindowContext(&(*renderFixture));
    present();
    Shader shader;
    bool ok = shader.load(descriptor);
    recordTriangle();
    if (raw) { shader.begin(); submit(shader); shader.end(); }
    auto& target = windows.main.swapchainTarget;
    sg_buffer buffer = {};
    if (upload) {
        sg_buffer_desc desc = {}; desc.size = 16; desc.usage.vertex_buffer = true; desc.usage.write_transient = true;
        buffer = sg_make_buffer(desc);
        uint32_t bytes[4] = {}; sg_write_buffer_desc write = {}; write.src.data = SG_RANGE(bytes); write.dst.buffer = buffer; sg_write_buffer_transient(&write);
    }
    const bool work = tc_internal_gpu_frame_has_work();
    ok &= work == upload;
    if (work) internal::endGpuFrame(); // TrussC's conditional no-draw boundary
    ok &= !target.inPass && target.deferredShaderDraws.size() == (raw ? 1u : 0u);
    ok &= sgl_tc_context_has_pending_draws(target.resources().context) == !upload;
    submittedDraws = 0;
    present();
    const int expected = (raw ? 1 : 0) + (upload ? 0 : 1);
    ok &= submittedDraws == expected && target.deferredShaderDraws.empty();
    std::printf("NO DRAW PARITY upload=%d raw=%d gpu_work=%d draws=%d expected=%d ok=%d\n",
        upload, raw, work, submittedDraws, expected, ok);
    if (buffer.id) sg_destroy_buffer(buffer);
    return ok;
}

// The generated native PBR/point shaders have no dummy descriptors. Supply
// valid dummy pipelines to their real captured-command replay paths instead.
bool rawKindsLifetimeProbe() {
    DummyWindowPair windows;
    internal::restoreWindowContext(&(*renderFixture));
    present();
    auto& target = windows.main.swapchainTarget;
    sg_shader_desc pbrDesc = {}, pointDesc = {};
    pbrDesc.uniform_blocks[UB_tc_pbr_vs_params].stage = SG_SHADERSTAGE_VERTEX;
    pbrDesc.uniform_blocks[UB_tc_pbr_vs_params].size = sizeof(tc_pbr_vs_params_t);
    pbrDesc.uniform_blocks[UB_tc_pbr_fs_params].stage = SG_SHADERSTAGE_FRAGMENT;
    pbrDesc.uniform_blocks[UB_tc_pbr_fs_params].size = sizeof(tc_pbr_fs_params_t);
    pbrDesc.uniform_blocks[UB_tc_pbr_fs_shared].stage = SG_SHADERSTAGE_FRAGMENT;
    pbrDesc.uniform_blocks[UB_tc_pbr_fs_shared].size = sizeof(tc_pbr_fs_shared_t);
    pointDesc.uniform_blocks[UB_tc_pointcloud_vs_params].stage = SG_SHADERSTAGE_VERTEX;
    pointDesc.uniform_blocks[UB_tc_pointcloud_vs_params].size = sizeof(tc_pointcloud_vs_params_t);
    const sg_shader pbrShader = sg_make_shader(&pbrDesc), pointShader = sg_make_shader(&pointDesc);
    sg_pipeline_desc pd = {}; pd.shader = pbrShader;
    pd.layout.attrs[0].format = SG_VERTEXFORMAT_FLOAT3;
    const sg_pipeline pbrPipeline = sg_make_pipeline(&pd);
    pd.shader = pointShader;
    const sg_pipeline pointPipeline = sg_make_pipeline(&pd);
    auto generation = std::make_shared<internal::PipelineGeneration>();
    std::weak_ptr<internal::PipelineGeneration> lifetime = generation;
    const float vertices[9] = {};
    sg_buffer_desc bd = {}; bd.data = SG_RANGE(vertices);
    const sg_buffer buffer = sg_make_buffer(&bd);
    internal::PbrDrawCommand pbr = {}; pbr.pip = pbrPipeline; pbr.generation = generation;
    pbr.bind.vertex_buffers[0] = buffer;
    pbr.vertexCount = 3;
    std::memset(&pbr.vsp, 0x21, sizeof(pbr.vsp));
    std::memset(&pbr.fsp, 0x32, sizeof(pbr.fsp));
    std::memset(&pbr.shared, 0x54, sizeof(pbr.shared));
    internal::PointDrawCommand point = {}; point.pip = pointPipeline; point.generation = generation;
    point.bind.vertex_buffers[0] = buffer;
    point.numElements = 3; point.numInstances = 1;
    std::memset(&point.vsp, 0x43, sizeof(point.vsp));
    bool ok = internal::appendTargetRecording(target, target.deferredPbrDraws,
        internal::DeferredPbrDraw{target.sglLayerNext, pbr});
    target.advanceLayer();
    ok &= internal::appendTargetRecording(target, target.deferredPointDraws,
        internal::DeferredPointDraw{target.sglLayerNext, point});
    target.advanceLayer();
    pbr.generation.reset(); point.generation.reset(); generation.reset();
    internal::deferGpuDestroy(buffer);
    internal::endGpuFrame(); // an own upload/completion does not consume raw draws
    internal::restoreWindowContext(&trussc::internal::WindowRequestAccess::context(windows.secondary));
    for (int i = 0; i < 3; ++i) present();
    internal::restoreWindowContext(&(*renderFixture));
    ok &= !lifetime.expired() && target.deferredPbrDraws.size() == 1 && target.deferredPointDraws.size() == 1 &&
        sg_query_buffer_state(buffer) == SG_RESOURCESTATE_VALID;
    if (ok) {
        const auto& savedPbr = target.deferredPbrDraws.front();
        const auto& savedPoint = target.deferredPointDraws.front();
        ok &= savedPbr.layerId < savedPoint.layerId &&
            !std::memcmp(&savedPbr.cmd.vsp, &pbr.vsp, sizeof(pbr.vsp)) &&
            !std::memcmp(&savedPbr.cmd.fsp, &pbr.fsp, sizeof(pbr.fsp)) &&
            !std::memcmp(&savedPbr.cmd.shared, &pbr.shared, sizeof(pbr.shared)) &&
            !std::memcmp(&savedPoint.cmd.vsp, &point.vsp, sizeof(point.vsp));
    }
    submittedDraws = 0; present();
    ok &= submittedDraws == 2 && target.deferredPbrDraws.empty() && target.deferredPointDraws.empty() && lifetime.expired() &&
        sg_query_buffer_state(buffer) == SG_RESOURCESTATE_INVALID;
    present(); ok &= submittedDraws == 2;
    std::printf("RAW KINDS PBR_and_point copied_uniforms_pins_consume_once=%d draws=%d expected=2\n", ok, submittedDraws);
    sg_destroy_pipeline(pbrPipeline); sg_destroy_pipeline(pointPipeline);
    sg_destroy_shader(pbrShader); sg_destroy_shader(pointShader);
    return ok;
}

bool parkedWindowProbe(bool fboTop) {
    DummyWindowPair windows;
    internal::restoreWindowContext(&(*renderFixture));
    Fbo fbo;
    if (fboTop) { fbo.allocate(16,16,4); fbo.begin(0,0,0); }
    internal::ensureCurrentPass();
    auto& target = internal::currentTarget();
    const auto token = target.activation;
    const auto context = target.resources().context;
    const auto binding = target.binding;
    Shader shader;
    bool ok = shader.load(descriptor);
    shader.begin(); submit(shader); recordTriangle();
    const auto stackSize = windows.main.targetStack.size();
    const auto startDraws = submittedDraws;
    internal::restoreWindowContext(&trussc::internal::WindowRequestAccess::context(windows.secondary));
    ok &= !target.inPass && target.activation == token && target.openShaderScopes == 1 &&
        windows.main.targetStack.size() == stackSize && submittedDraws == startDraws + 2;
    for (int i = 0; i < 3; ++i) present();
    internal::restoreWindowContext(&(*renderFixture));
    ok &= !target.inPass && sgl_get_context().id == context.id;
    const auto beforePrefix = commits;
    internal::submitCapturePrefix();
    ok &= commits == beforePrefix && target.openShaderScopes == 1;
    internal::ensureCurrentPass();
    ok &= target.inPass && target.activation == token &&
        passes.back().action.colors[0].load_action == SG_LOADACTION_LOAD &&
        target.binding.attachments.colors[0].id == binding.attachments.colors[0].id;
    submit(shader); shader.end();
    if (fboTop) fbo.end();
    present();
    ok &= submittedDraws == startDraws + 3;
    std::printf("PARK WINDOW fbo=%d LOAD=1 prefix_commits=0 draws=%d expected=3 ok=%d\n",
        fboTop, submittedDraws - startDraws, ok);
    return ok;
}

// Raw PBR precedes newly recorded SGL state, so native state must already
// match the parked target when shadow-slot replay begins.
bool shadowReplayDrawingStateProbe() {
    DummyWindowPair windows;
    internal::restoreWindowContext(&(*renderFixture));
    auto& target = internal::currentTarget();
    bool ok = internal::ensureShadowStorage(windows.main,64);
    sg_shader_desc sd = {};
    sd.uniform_blocks[UB_tc_pbr_vs_params].stage = SG_SHADERSTAGE_VERTEX;
    sd.uniform_blocks[UB_tc_pbr_vs_params].size = sizeof(tc_pbr_vs_params_t);
    sd.uniform_blocks[UB_tc_pbr_fs_params].stage = SG_SHADERSTAGE_FRAGMENT;
    sd.uniform_blocks[UB_tc_pbr_fs_params].size = sizeof(tc_pbr_fs_params_t);
    sd.uniform_blocks[UB_tc_pbr_fs_shared].stage = SG_SHADERSTAGE_FRAGMENT;
    sd.uniform_blocks[UB_tc_pbr_fs_shared].size = sizeof(tc_pbr_fs_shared_t);
    const auto shader = sg_make_shader(sd);
    sg_pipeline_desc pd = {}; pd.shader = shader; pd.layout.attrs[0].format = SG_VERTEXFORMAT_FLOAT3;
    internal::PbrDrawCommand cmd = {}; cmd.pip = sg_make_pipeline(pd); cmd.vertexCount = 3;
    float vertices[9] = {}; sg_buffer_desc bd = {}; bd.data = {vertices,sizeof(vertices)};
    cmd.bind.vertex_buffers[0] = sg_make_buffer(bd);
    cmd.shadowGeneration = windows.main.shadow.storage; cmd.shared.shadowMapParams[1] = 1;
    internal::ensureCurrentPass();
    setScissor(5,6,7,8); target.viewport = {9,10,11,12,true};
    internal::applyTargetDrawingState(); internal::parkWindowPass();
    struct Trace { int sx=0,sy=0,sw=0,sh=0,vx=0,vy=0,vw=0,vh=0,draws=0; bool ok=true; } trace;
    auto saved = _sg.hooks;
    sg_trace_hooks hooks = {}; hooks.user_data = &trace;
    hooks.begin_pass = [](const sg_pass*,void* u) {
        auto& t = *static_cast<Trace*>(u); t.sx=t.sy=t.vx=t.vy=0; t.sw=t.vw=256; t.sh=t.vh=192;
    };
    hooks.apply_scissor_rect = [](int x,int y,int w,int h,bool,void* u) {
        auto& t = *static_cast<Trace*>(u); t.sx=x;t.sy=y;t.sw=w;t.sh=h;
    };
    hooks.apply_viewport = [](int x,int y,int w,int h,bool,void* u) {
        auto& t = *static_cast<Trace*>(u); t.vx=x;t.vy=y;t.vw=w;t.vh=h;
    };
    hooks.draw = [](int,int,int,void* u) {
        auto& t = *static_cast<Trace*>(u); ++t.draws;
        t.ok &= t.sx==5 && t.sy==6 && t.sw==7 && t.sh==8 && t.vx==9 && t.vy==10 && t.vw==11 && t.vh==12;
    };
    sg_install_trace_hooks(&hooks);
    target.deferredPbrDraws.push_back({0,cmd}); target.advanceLayer();
    internal::consumeShadowSlot(0);
    target.deferredPbrDraws.push_back({0,cmd}); target.advanceLayer();
    internal::ensureCurrentPass(); target.flushLayers(); target.endPass();
    sg_install_trace_hooks(&saved);
    ok &= trace.ok && trace.draws == 2;
    sg_destroy_pipeline(cmd.pip); sg_destroy_buffer(cmd.bind.vertex_buffers[0]); sg_destroy_shader(shader);
    std::printf("SHADOW REPLAY scissor=5,6,7,8 viewport=9,10,11,12 draws=%d ok=%d\n",trace.draws,ok);
    return ok;
}

// #942: a retired image that a recording still references survives cleanup()'s
// drain. It must not outlive sg_shutdown(): after a graphics restart a new image
// can get the same id, and the next drain would destroy it.
bool retirementRestartProbe() {
    internal::restoreWindowContext(&(*renderFixture));
    sg_image_desc imageDesc = {}; imageDesc.width = imageDesc.height = 2;
    imageDesc.pixel_format = SG_PIXELFORMAT_RGBA8;
    imageDesc.usage.copy_dst = true;
    const auto image = sg_make_image(imageDesc);
    sg_view_desc viewDesc = {}; viewDesc.texture.image = image;
    const auto view = sg_make_view(viewDesc);
    const auto sampler = sg_make_sampler(sg_sampler_desc{});
    sgl_enable_texture(); sgl_texture(view, sampler); recordTriangle(); sgl_disable_texture();
    internal::deferGpuDestroy(view); internal::deferGpuDestroy(image); internal::deferGpuDestroy(sampler);
    internal::drainPendingGpuDestroys();
    bool ok = sg_query_image_state(image) == SG_RESOURCESTATE_VALID; // pinned by the recording
    cleanup();
    internal::beginFrameworkLifetime();
    sg_desc desc = {}; sg_setup(&desc); sgl_desc_t sd = {}; sgl_setup(&sd);
    // Pools start over; counting a slot's generation up finds the old image's id.
    sg_image fresh = {};
    for (int i = 0; i < 4096 && !fresh.id; ++i) {
        const auto candidate = sg_make_image(imageDesc);
        if (candidate.id == image.id) fresh = candidate;
        else if ((candidate.id & 0xffff) == (image.id & 0xffff)) sg_destroy_image(candidate);
    }
    ok &= fresh.id == image.id && sg_query_image_state(fresh) == SG_RESOURCESTATE_VALID;
    internal::drainPendingGpuDestroys();
    const bool survived = sg_query_image_state(fresh) == SG_RESOURCESTATE_VALID;
    ok &= survived;
    std::printf("RETIREMENT RESTART pinned_before=1 new_image_survives_drain=%d ok=%d\n", survived, ok);
    return ok;
}

// Run after all drawing tests; deliberately start two fresh devices so native
// IDs recycle exactly, then exercise the real cleanup and retirement collector.
bool shadowDeviceRestartProbe() {
    cleanup();
    // This fixture bypasses setup(): begin the new framework lifetime before
    // each manual device setup, just as setup() does in the real runner.
    internal::beginFrameworkLifetime();
    sg_desc desc = {}; sg_setup(&desc); sgl_desc_t sd = {}; sgl_setup(&sd);
    DrawingWindowState firstOwner;
    auto& owner = firstOwner.context;
    internal::restoreWindowContext(&owner);
    bool ok = internal::ensureShadowStorage(owner,64);
    if (!owner.shadow.storage) return false;
    const auto old = owner.shadow.storage->colorImage;
    cleanup();
    internal::beginFrameworkLifetime();
    sg_setup(&desc); sgl_setup(&sd);
    DrawingWindowState nextOwner;
    auto& freshOwner = nextOwner.context;
    internal::restoreWindowContext(&freshOwner);
    ok &= internal::ensureShadowStorage(freshOwner,64);
    if (!freshOwner.shadow.storage) return false;
    const auto fresh = freshOwner.shadow.storage->colorImage;
    internal::drainPendingGpuDestroys();
    ok &= old.id == fresh.id && sg_query_image_state(fresh) == SG_RESOURCESTATE_VALID;
    std::printf("SHADOW RESTART old=%x fresh=%x live=%d ok=%d\n",old.id,fresh.id,sg_query_image_state(fresh),ok);
    cleanup();
    return ok;
}

// Exercise host allocation/retirement without allocating native image memory.
bool shadowOwnershipProbe() {
    DummyWindowPair windows;
    auto& a = windows.main;
    auto& b = trussc::internal::WindowRequestAccess::context(windows.secondary);
    internal::restoreWindowContext(&a);
    bool ok = !a.shadow.storage && !b.shadow.storage;
    ok &= internal::ensureShadowStorage(a,64) && internal::ensureShadowStorage(b,128);
    const auto foreign = b.shadow.storage;
    const auto oldImage = a.shadow.storage->colorImage;
    const auto oldView = a.shadow.storage->colorTexture;
    std::weak_ptr<internal::ShadowStorage> old = a.shadow.storage;
    internal::PbrDrawCommand cmd = {};
    cmd.shadowGeneration = a.shadow.storage;
    cmd.bind.views[VIEW_tc_pbr_shadowMap] = oldView;
    cmd.bind.samplers[SMP_tc_pbr_shadowMapSmp] = a.shadow.storage->sampler;
    a.swapchainTarget.deferredPbrDraws.push_back({0,std::move(cmd)});
    ok &= internal::ensureShadowStorage(a,128) && a.shadow.count == 0;
    internal::restoreWindowContext(&b);
    internal::endGpuFrame();
    ok &= !old.expired() && sg_query_image_state(oldImage) == SG_RESOURCESTATE_VALID &&
        sg_query_view_state(oldView) == SG_RESOURCESTATE_VALID;
    a.swapchainTarget.deferredPbrDraws.clear();
    internal::endGpuFrame();
    ok &= old.expired() && sg_query_image_state(oldImage) == SG_RESOURCESTATE_INVALID &&
        sg_query_view_state(oldView) == SG_RESOURCESTATE_INVALID;
    internal::restoreWindowContext(&a);
    int failures = 0;
    auto listener = getLogger().onLog.listen([&](LogEventArgs& e) {
        if (e.level == LogLevel::Error && e.message.find("could not create shadow resource") != std::string::npos) ++failures;
    });
    // Image, view and sampler pool exhaustion fail at different construction
    // stages. Restore the pool before retiring partial generations.
    for (auto* pool : {&_sg.pools.image_pool,&_sg.pools.view_pool,&_sg.pools.sampler_pool}) {
        ok &= internal::ensureShadowStorage(a,64);
        a.shadow.count = 2;
        const int available = pool->queue_top;
        pool->queue_top = 0;
        const bool rejected = !internal::ensureShadowStorage(a,256);
        pool->queue_top = available;
        ok &= rejected && a.shadow.storage && !a.shadow.inPass &&
            b.shadow.storage == foreign && sg_query_image_state(foreign->colorImage) == SG_RESOURCESTATE_VALID;
        internal::endGpuFrame();
    }
    ok &= internal::ensureShadowStorage(a,64);
    const auto previous = a.shadow.storage;
    allocationsUntilFailure = 0;
    ok &= !internal::ensureShadowStorage(a,256) && a.shadow.storage == previous;
    allocationsUntilFailure = -1;
    for (int extent : {0,-1,INT_MAX})
        ok &= !internal::ensureShadowStorage(a,extent);
    ok &= failures == 3 && b.shadow.storage == foreign;
    size_t color,depth,total;
    ok &= internal::shadowImageLayout(1024,color,depth,total) && total == 20971520 &&
        !internal::shadowImageLayout(INT_MAX,color,depth,total);
    std::printf("SHADOW OWNERSHIP lazy/generation/pins/failure/foreign=%d errors=%d expected=3\n",ok,failures);
    return ok;
}

bool parkedShadowProbe() {
    DummyWindowPair windows;
    internal::restoreWindowContext(&(*renderFixture));
    auto& sh = windows.main.shadow;
    auto& target = sh.target;
    sg_image_desc im = {}; im.width = im.height = 16;
    im.pixel_format = SG_PIXELFORMAT_RGBA8; im.usage.color_attachment = true;
    const auto image = sg_make_image(im);
    sg_view_desc vd = {}; vd.color_attachment.image = image;
    const auto view = sg_make_view(vd);
    sg_shader_desc sd = {};
    sd.uniform_blocks[UB_tc_shadow_shadow_vs_params].stage = SG_SHADERSTAGE_VERTEX;
    sd.uniform_blocks[UB_tc_shadow_shadow_vs_params].size = sizeof(tc_shadow_shadow_vs_params_t);
    const auto shader = sg_make_shader(sd);
    sg_pipeline_desc pd = {}; pd.shader = shader;
    pd.layout.attrs[0].format = SG_VERTEXFORMAT_FLOAT3;
    pd.index_type = SG_INDEXTYPE_UINT32;
    pd.depth.pixel_format = SG_PIXELFORMAT_NONE;
    target.passKind = internal::TargetPassKind::Fixed; target.isFbo = true;
    target.width = target.height = 16; target.colorFormat = SG_PIXELFORMAT_RGBA8;
    target.sampleCount = 1; target.hasDepth = false; target.depthFormat = SG_PIXELFORMAT_NONE;
    target.binding.attachments.colors[0] = view;
    target.hasFixedPipeline = true;
    target.fixedPipeline = internal::PipelineKey::raw(internal::PipelineRole::Shader,pd);
    target.pooledResources = internal::leaseTargetResources(SG_PIXELFORMAT_RGBA8,1,SG_PIXELFORMAT_NONE);
    Mesh mesh; mesh.addVertex(0,0,0).addVertex(1,0,0).addVertex(0,1,0);
    int prefix = 0, suffix = 0;
    bool childRejected = false, resumed = false;
    {
        internal::TargetPassScope scope(target);
        sh.inPass = true; sh.current = 0;
        const int start = submittedDraws;
        shadowDraw(mesh);
        prefix = submittedDraws - start;
        internal::restoreWindowContext(&trussc::internal::WindowRequestAccess::context(windows.secondary)); present();
        internal::restoreWindowContext(&(*renderFixture));
        const int beforeSuffix = submittedDraws;
        shadowDraw(mesh);
        internal::getPbrPipeline().shadowDrawMesh(mesh);
        suffix = submittedDraws - beforeSuffix;
        resumed = target.inPass && passes.back().action.colors[0].load_action == SG_LOADACTION_LOAD;
        Fbo child; child.allocate(8,8); child.begin(0,0,0);
        const auto beforeChild = submittedDraws;
        shadowDraw(mesh);
        childRejected = submittedDraws == beforeChild && !target.inPass;
        child.end();
        sh.inPass = false;
    }
    present();
    sg_destroy_view(view); sg_destroy_image(image); sg_destroy_shader(shader);
    std::printf("PARKED SHADOW prefix=%d suffix_after_park=%d LOAD=%d child_rejected=%d expected=1/2/1/1\n",prefix,suffix,resumed,childRejected);
    return prefix == 1 && suffix == 2 && resumed && childRejected;
}
bool foreignTeardownReplayFailureProbe() {
    DummyWindowPair windows;
    internal::restoreWindowContext(&(*renderFixture));
    Shader shader;
    bool ok = shader.load(descriptor);
    internal::ensureCurrentPass();
    shader.begin(); submit(shader);
    auto& target = internal::currentTarget();
    const auto token = target.activation;
    const auto before = submittedDraws;
    failAllocation = true;
    trussc::internal::WindowRequestAccess::context(windows.secondary).teardownTargets();
    ok &= !failAllocation && !target.inPass && !_sg.cur_pass.in_pass &&
        target.deferredShaderDraws.empty() && target.openShaderScopes == 1 &&
        !windows.main.shaderStack.empty() && windows.main.shaderStack.back() == &shader &&
        !sgl_tc_context_has_pending_draws(target.resources().context) && target.activation == token &&
        &internal::currentWindowContext() == &windows.main && submittedDraws == before;
    // Only the failed draw is skipped. Its owner's scope remains usable and
    // must still be ended normally after the foreign window is torn down.
    shader.end();
    ok &= !target.openShaderScopes && windows.main.shaderStack.empty();
    present();
    ok &= submittedDraws == before;
    // Recovery permits a new pass, with neither a stale draw nor a scope.
    internal::ensureCurrentPass(); recordTriangle(); present();
    ok &= submittedDraws == before + 1;
    std::printf("FOREIGN TEARDOWN stream_allocation_skip_preserves_owner=%d expected=1\n",ok);
    return ok;
}

// Same production scope used by Metal captureWindow, including calls nested
// inside present() and a foreign tick. The dummy backend cannot test GPU waits.
bool synchronousCapturePhaseProbe(bool secondary) {
    DummyWindowPair windows;
    auto* owner = secondary ? &trussc::internal::WindowRequestAccess::context(windows.secondary) : &windows.main;
    auto* foreign = secondary ? &windows.main : &trussc::internal::WindowRequestAccess::context(windows.secondary);
    auto queryCandidate = internal::makeConstructedAppAt<App>(owner);
    internal::AppOwnerScope queryOwner(internal::appOwner(*queryCandidate));
    internal::restoreWindowContext(owner);
    auto& target = internal::currentTarget();
    const auto token = target.activation;
    const auto epoch = owner->renderEpoch;
    const auto beforeCommits = commits;
    const auto beforeDraws = submittedDraws;
    beginFrame(); clear(1,0,0); setColor(1); drawRect(8,8,16,16);
    bool ok = !target.inPass && !target.passStartedThisFrame;
    const auto firstPassIndex = passes.size();
    auto capture = [&] {
        const auto before = commits;
        {
            internal::CapturePrefixScope phase;
            ok &= !target.inPass && !_sg.cur_pass.in_pass && commits == before &&
                target.activation == token && owner->renderEpoch == epoch;
        }
        ok &= target.inPass && passes.back().action.colors[0].load_action == SG_LOADACTION_LOAD;
    };
    capture(); // draw() phase
    ok &= submittedDraws == beforeDraws + 1 && !sgl_tc_context_has_pending_draws(target.resources().context);
    std::printf("PREFIX PROBE secondary=%d after scope draws=%d pending=%d expected_draws=1\n",
        secondary, submittedDraws - beforeDraws, sgl_tc_context_has_pending_draws(target.resources().context));
    ok &= passes.size() == firstPassIndex + 2;
    if (passes.size() > firstPassIndex) {
        const auto& firstPass = passes[firstPassIndex];
        ok &= firstPass.action.colors[0].load_action == SG_LOADACTION_CLEAR &&
            firstPass.action.colors[0].clear_value.r == 1 && firstPass.action.colors[0].clear_value.g == 0;
    }
    recordTriangle();
    internal::restoreWindowContext(foreign); internal::ensureCurrentPass(); recordTriangle();
    auto& foreignTarget = internal::currentTarget();
    internal::restoreWindowContext(owner); // parks the other window's pass
    ok &= !foreignTarget.inPass && !target.inPass;
    const auto emptyParkedPasses = passes.size();
    {
        internal::CapturePrefixScope phase;
    }
    ok &= !target.inPass && !foreignTarget.inPass && passes.size() == emptyParkedPasses;
    setColor(1); drawRect(40,8,16,16); // new CPU work on the lazy parked target
    const auto beforeParkedCapture = submittedDraws;
    capture();
    ok &= !foreignTarget.inPass && submittedDraws == beforeParkedCapture + 1 &&
        !sgl_tc_context_has_pending_draws(target.resources().context);
    {
        internal::CapturePrefixScope phase;
        phase.leaveParked(); // native capture failure/timeout
    }
    ok &= !target.inPass && !_sg.cur_pass.in_pass && target.activation == token;
    recordTriangle();
    int renderCaptures = 0;
    auto listener = internal::currentWindowContext().coreEvents->onRender.listen([&] { ++renderCaptures; capture(); recordTriangle(); });
    present();
    ok &= renderCaptures == 1 && commits == beforeCommits + 1 && submittedDraws == beforeDraws + 6 &&
        owner->renderEpoch == epoch + 1;
    const auto finishedPasses = passes.size();
    {
        internal::CapturePrefixScope phase; // completed afterFrame source
    }
    ok &= passes.size() == finishedPasses && !target.inPass && !owner->framePending;
    beginFrame(); clear(0,0,1); // the following frame has only a pending clear
    {
        internal::CapturePrefixScope phase;
        ok &= !target.inPass && passes.back().action.colors[0].load_action == SG_LOADACTION_CLEAR &&
            passes.back().action.colors[0].clear_value.b == 1 && submittedDraws == beforeDraws + 6;
        phase.leaveParked();
    }
    std::printf("SYNC CAPTURE PHASE secondary=%d draw_onRender_foreign_LOAD=%d expected=1\n", secondary,ok);
    return ok;
}

bool resourceRetirementProbe() {
    DummyWindowPair windows;
    internal::restoreWindowContext(&(*renderFixture));
    sg_image_desc imageDesc = {}; imageDesc.width = imageDesc.height = 2;
    imageDesc.pixel_format = SG_PIXELFORMAT_RGBA8;
    imageDesc.usage.copy_dst = true;
    const auto image = sg_make_image(imageDesc);
    sg_view_desc viewDesc = {}; viewDesc.texture.image = image;
    const auto view = sg_make_view(viewDesc);
    const auto sampler = sg_make_sampler(sg_sampler_desc{});
    sgl_enable_texture(); sgl_texture(view, sampler); recordTriangle(); sgl_disable_texture();
    internal::deferGpuDestroy(view); internal::deferGpuDestroy(image); internal::deferGpuDestroy(sampler);
    internal::restoreWindowContext(&trussc::internal::WindowRequestAccess::context(windows.secondary));
    present(); // Warm B's caches; A's referenced resources remain pending.
    sg_buffer_desc bufferDesc = {}; bufferDesc.size = 16; bufferDesc.usage.vertex_buffer = true; bufferDesc.usage.write_transient = true;
    const auto unrelated = sg_make_buffer(bufferDesc);
    internal::deferGpuDestroy(unrelated);
    internal::drainPendingGpuDestroys();
    bool ok = sg_query_buffer_state(unrelated) != SG_RESOURCESTATE_VALID;
    for (int i = 0; i < 3; ++i) present();
    ok &=  sg_query_view_state(view) == SG_RESOURCESTATE_VALID &&
        sg_query_image_state(image) == SG_RESOURCESTATE_VALID && sg_query_sampler_state(sampler) == SG_RESOURCESTATE_VALID &&
        sg_query_buffer_state(unrelated) != SG_RESOURCESTATE_VALID;
    internal::restoreWindowContext(&(*renderFixture));
    present();
    ok &= sg_query_view_state(view) != SG_RESOURCESTATE_VALID &&
        sg_query_image_state(image) != SG_RESOURCESTATE_VALID && sg_query_sampler_state(sampler) != SG_RESOURCESTATE_VALID;
    std::printf("RECORDING REFERENCES related_retained=1 unrelated_retired=1 consumed_retired=1 ok=%d\n",ok);
    return ok;
}

// #713: exercise WebGPU's upload layout without a WebGPU device. The dummy
// backend exposes the same feature flags; hooks inspect the actual core calls.
bool textureUploadLayoutProbe() {
    const auto savedFeatures = _sg.features;
    _sg.features.copy_buffer_to_image_relaxed_buffer_type = true;
    _sg.features.copy_buffer_to_image_relaxed_bytes_per_row = false;
    struct Trace { bool ok = true; int writes = 0, copies = 0; uint32_t source = 0; } trace;
    sg_trace_hooks hooks = {};
    hooks.user_data = &trace;
    hooks.write_buffer_transient = [](const sg_write_buffer_desc* desc, void* user) {
        auto& t = *static_cast<Trace*>(user);
        ++t.writes;
        const auto usage = sg_query_buffer_desc(desc->dst.buffer).usage;
        t.ok &= !usage.staging_buffer && usage.copy_src && usage.write_transient;
        t.ok &= desc->src.data.size == 512;
        if (desc->src.data.size == 512) {
            const auto* bytes = static_cast<const uint8_t*>(desc->src.data.ptr);
            for (int row = 0; row < 2; ++row) for (int col = 0; col < 256; ++col)
                t.ok &= bytes[row * 256 + col] == (col < 12 ? row * 12 + col + 1 : 0);
        }
    };
    hooks.copy_buffer_to_image = [](const sg_copy_buffer_to_image_desc* desc, void* user) {
        auto& t = *static_cast<Trace*>(user);
        ++t.copies;
        t.ok &= desc->src.bytes_per_row == 256 && desc->src.bytes_per_slice == 512;
        if (t.source) t.ok &= t.source != desc->src.buffer.id;
        t.source = desc->src.buffer.id;
    };
    const auto savedHooks = sg_install_trace_hooks(&hooks);
    {
        Texture texture;
        texture.allocate(3, 2, TextureFormat::RGBA8, TextureUsage::Dynamic);
        uint8_t bytes[24];
        for (int i = 0; i < 24; ++i) bytes[i] = static_cast<uint8_t>(i + 1);
        texture.loadData(bytes, 3, 2, 4);
        texture.loadData(bytes, 3, 2, 4);
        // Metadata only: padded rows would exceed signed buffer size. No large allocation.
        // Expected diagnostics must not bind the process logger to this temporary App.
        {
            internal::AppOwnerScope process({});
            internal::uploadImageData(texture.getImage(), {bytes, size_t(INT_MAX / 256 + 1) * 12});
            internal::uploadImageData(texture.getImage(), {bytes, size_t(INT_MAX)});
        }
    }
    sg_install_trace_hooks(&savedHooks);
    _sg.features = savedFeatures;
    sg_commit(); internal::drainPendingGpuDestroys();
    const bool ok = trace.ok && trace.writes == 2 && trace.copies == 2;
    std::printf("TEXTURE GPU STAGING padded_rows=1 distinct_sources=1 ok=%d\n", ok);
    return ok;
}

bool overflowWarningProbe() {
    DummyWindowPair windows;
    int warnings = 0;
    bool ok = true;
    const auto budget = internal::sglBudget();
    auto listener = getLogger().onLog.listen([&](LogEventArgs& event) {
        if (event.message.starts_with("[sokol_gl]")) {
            ++warnings;
            ok &= event.level == LogLevel::Warning && event.message ==
                "[sokol_gl] sokol_gl could not upload this frame (a single flush over 2 GB, or out of memory). Everything sokol_gl drew this frame was dropped.";
        }
    });
    auto frame = [&](internal::WindowContext& window, bool vertices, bool commands) {
        internal::restoreWindowContext(&window);
        auto* context = _sgl_lookup_context(sgl_get_context().id);
        context->error = {};
        context->error.vertices_full = vertices;
        context->error.commands_full = commands;
        internal::endGpuFrame();
        context->error = {};
    };
    auto& secondary = trussc::internal::WindowRequestAccess::context(windows.secondary);
    frame(windows.main, true, false);
    frame(windows.main, false, true);
    ok &= warnings == 1;
    frame(secondary, false, true);
    ok &= warnings == 2;
    frame(secondary, false, false);
    frame(windows.main, true, false);
    ok &= warnings == 2;
    frame(secondary, true, true);
    ok &= warnings == 3;
    frame(windows.main, false, false);
    frame(windows.main, false, true);
    ok &= warnings == 4;
    ok &= internal::sglBudget().maxVertices == budget.maxVertices &&
        internal::sglBudget().maxCommands == budget.maxCommands;
    frame(windows.main, false, false);
    frame(secondary, false, false);
    std::printf("SGL OVERFLOW per_window_gate_clean_frame_rearm=%d warnings=%d expected=4\n", ok, warnings);
    return ok;
}

bool growthFailureProbe() {
    const auto context = sgl_make_context(sgl_context_desc_t{});
    auto* ctx = _sgl_lookup_context(context.id);
    bool ok = _sgl_checked_capacity(INT_MAX, INT_MAX, 1, sizeof(_sgl_vertex_t)) == 0 &&
        _sgl_checked_capacity(4,4,1,SIZE_MAX) == 0;
    const int oldCap = ctx->vertices.cap, oldNext = ctx->vertices.next;
    ctx->vertices.cap = ctx->vertices.next = INT_MAX;
    ok &= !_sgl_next_vertex(ctx) && ctx->error.vertices_full;
    ctx->vertices.cap = oldCap; ctx->vertices.next = oldNext;
    const auto allocator = _sgl.desc.allocator;
    _sgl.desc.allocator.alloc_fn = [](size_t,void*) -> void* { return nullptr; };
    ctx->vertices.next = ctx->vertices.cap;
    ok &= !_sgl_next_vertex(ctx) && ctx->error.any;
    ctx->vertices.next = oldNext;
    _sgl.desc.allocator = allocator;
    sgl_destroy_context(context);
    std::printf("RECORDING GROWTH representation_and_allocation_failure=%d\n",ok);
    return ok;
}

// Inspect the real endStroke triangle stream without a native window/GPU.
bool strokeStyleProbe() {
    DummyWindowPair windows;
    internal::restoreWindowContext(&windows.main);
    auto style = scopedStyle();
    auto capture = [&](auto draw) {
        beginFrame();
        setStrokeWeight(20); setStrokeCap(StrokeCap::Butt); setStrokeJoin(StrokeJoin::Miter);
        draw();
        auto* context = _sgl_lookup_context(sgl_get_context().id);
        std::vector<Vec3> points;
        for (int i = 0; i < context->vertices.next; ++i) {
            const auto& p = context->vertices.ptr[i].pos;
            points.emplace_back(p[0], p[1], p[2]);
        }
        present();
        return points;
    };
    auto hasPoint = [](const auto& points, float x, float y) {
        return std::any_of(points.begin(), points.end(), [=](const Vec3& p) {
            return std::abs(p.x - x) < 0.001f && std::abs(p.y - y) < 0.001f;
        });
    };
    const auto caps = capture([] {
        beginStroke();
        setStrokeCap(StrokeCap::Round); vertex(0, 0);
        setStrokeCap(StrokeCap::Square); vertex(100, 0);
        setStrokeCap(StrokeCap::Butt); endStroke();
    });
    const bool capturedCaps = hasPoint(caps, -10, 0) && !hasPoint(caps, -10, -10) && hasPoint(caps, 110, -10);
    const auto joins = capture([] {
        beginStroke(); vertex(0, 0);
        vertex(100, 0);
        setStrokeJoin(StrokeJoin::Round); vertex(100, 100);
        setStrokeJoin(StrokeJoin::Bevel); vertex(200, 100);
        vertex(200, 200);
        setStrokeJoin(StrokeJoin::Miter); endStroke();
    });
    const bool capturedJoins = hasPoint(joins, 110, -10) && !hasPoint(joins, 90, 110) &&
        hasPoint(joins, 90, 100) && !hasPoint(joins, 210, 90);
    auto closed = [](StrokeCap cap) {
        setStrokeCap(cap); beginStroke();
        setStrokeJoin(StrokeJoin::Round); vertex(0, 0);
        setStrokeJoin(StrokeJoin::Miter); vertex(100, 0);
        setStrokeJoin(StrokeJoin::Bevel); vertex(100, 100);
        setStrokeJoin(StrokeJoin::Round); vertex(0, 100);
        setStrokeJoin(StrokeJoin::Bevel); vertex(0, 0);
        endStroke(true);
    };
    const auto loop = capture([&] { closed(StrokeCap::Round); });
    const auto noCaps = capture([&] { closed(StrokeCap::Butt); });
    const bool closingJoin = !hasPoint(loop, -10, -10) && hasPoint(loop, -10, 0) &&
        hasPoint(loop, 110, -10) && !hasPoint(loop, 110, 110) && loop == noCaps;
    std::printf("STROKE STYLE captured_caps=%d captured_joins=%d closing_first_join_and_no_caps=%d\n",
        capturedCaps, capturedJoins, closingJoin);
    return capturedCaps && capturedJoins && closingJoin;
}

bool curveRollbackProbe() {
    DummyWindowPair windows;
    internal::restoreWindowContext(&windows.main);
    auto& w = windows.main;
    const std::vector<Vec3> points{{0,0,0},{1,1,0},{2,2,0},{3,3,0}};
    ::trussc::internal::getDefaultContext().setCurveResolution(5);
    bool ok = true;
    for (bool closed : {false, true}) for (int mode : {0,1,2,3}) {
        w.shapeStarted = w.linesStarted = w.strokeStarted = false;
        if (mode == 0) { beginShape(); vertex(-1,-1); w.shapeVertices.shrink_to_fit(); }
        if (mode == 1) { beginLines(); vertex(-1,-1); w.linesVertices.shrink_to_fit(); }
        if (mode >= 2) {
            beginStroke();
            if (mode == 2) vertex(-1,-1);
            if (mode == 3) {
                ::trussc::internal::getDefaultContext().setStrokeCap(StrokeCap::Round);
            }
            w.strokeVertices.shrink_to_fit();
        }
        const auto captured = w.strokeVertices;
        ::trussc::internal::getDefaultContext().setStrokeCap(StrokeCap::Square);
        ::trussc::internal::getDefaultContext().setStrokeJoin(StrokeJoin::Bevel);
        const size_t original = mode == 3 ? 0 : 1;
        const int rejected = rejectedAllocations;
        allocationsUntilFailure = 1; // First growth succeeds; a later growth fails.
        if (closed) appendCurve(points, true); else appendCurve(points);
        allocationsUntilFailure = -1;
        ok &= rejectedAllocations > rejected;
        if (mode == 0) ok &= w.shapeVertices.size() == original && w.shapeVertices.front().x == -1;
        if (mode == 1) {
            ok &= w.linesVertices.size() == original && w.linesVertices.front().pos.x == -1;
            vertex(9,9); // The pre-existing unpaired vertex still pairs with this one.
            ok &= w.linesVertices.size() == 2 && w.linesVertices.back().pos.x == 9;
        }
        if (mode >= 2) {
            ok &= w.strokeVertices.size() == original;
            if (original) ok &= w.strokeVertices.front().cap == captured.front().cap &&
                                w.strokeVertices.front().join == captured.front().join;
        }
    }
    w.shapeStarted = w.linesStarted = w.strokeStarted = false;
    std::printf("CURVE ROLLBACK open/closed/shape/lines/stroke/empty_stroke=%d\n", ok);
    return ok;
}

bool rawFailureProbe() {
    DummyWindowPair windows;
    internal::restoreWindowContext(&trussc::internal::WindowRequestAccess::context(windows.secondary)); recordTriangle();
    const auto foreign = trussc::internal::WindowRequestAccess::context(windows.secondary).swapchainTarget.resources().context;
    internal::restoreWindowContext(&(*renderFixture)); recordTriangle();
    auto& target = internal::currentTarget();
    bool ok = true;
    internal::DeferredShaderDraw draw;
    target.deferredShaderDraws.shrink_to_fit();
    allocationsUntilFailure = 0;
    ok &= !internal::appendTargetRecording(target, target.deferredShaderDraws, std::move(draw));
    allocationsUntilFailure = -1;
    ok &= sgl_tc_context_has_pending_draws(foreign);
    submittedDraws = 0;
    present();
    ok &= submittedDraws == 1;
    internal::restoreWindowContext(&trussc::internal::WindowRequestAccess::context(windows.secondary));
    submittedDraws = 0; present(); ok &= submittedDraws == 1;
    // Curve allocation failure also logs and returns without escaping.
    const std::vector<Vec3> points(4, Vec3{});
    beginShape();
    failAllocation = true;
    appendCurve(points);
    ok &= !failAllocation;
    internal::currentWindowContext().shapeVertices.clear();
    internal::currentWindowContext().shapeStarted = false;
    std::printf("RAW FAILURE skipped_draw=1 foreign_draws=%d expected=1 ok=%d\n",submittedDraws,ok);
    return ok;
}

// Model macOS's synchronous update() resize after beginFrame, on Linux
// without a display. The real coordinator must refresh before CPU recording,
// not merely change the native pass extent after geometry was recorded.
bool resizeBeforeDrawProbe(float dpi, bool pixelPerfect, float fov) {
    DrawingWindowState windowState; internal::WindowContext& window = windowState.context;
    window.fbWidth = 64; window.fbHeight = 48; window.dpiScale = dpi;
    struct Acquisition { internal::WindowContext* window; int count = 0; } acquisition{&window};
    window.acquireSwapchainUser = &acquisition;
    window.acquireSwapchain = [](void* user) {
        auto& state = *static_cast<Acquisition*>(user);
        ++state.count;
        auto swapchain = dummySwapchain(nullptr);
        swapchain.width = state.window->fbWidth;
        swapchain.height = state.window->fbHeight;
        return swapchain;
    };
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &window;
    const bool previousPixelPerfect = internal::pixelPerfectMode();
    const float previousFov = internal::defaultScreenFov();
    internal::pixelPerfectMode() = pixelPerfect;
    internal::defaultScreenFov() = fov;
    beginFrame();
    auto& target = window.swapchainTarget;
    bool ok = target.viewport.active && target.viewport.w == 64 && target.camera.currentViewH == 48 / (pixelPerfect ? 1 : dpi);
    const auto automaticCamera = target.camera;
    target.viewport = {3, 4, 50, 30, true};
    target.camera.currentProjectionMatrix = Mat4::scale(7, 8, 9);
    internal::refreshWindowDrawingSize();
    ok &= target.viewport.x == 3 && target.camera.currentProjectionMatrix.m[0] == 7;
    target.camera = automaticCamera;
    target.viewport = {0, 0, 64, 48, true};
    window.fbWidth = 96; window.fbHeight = 80; // update() applies resize immediately
    internal::refreshWindowDrawingSize();
    const float viewW = float(getWindowWidth()), viewH = float(getWindowHeight());
    const Vec3 corner = worldToScreen(Vec3(viewW, viewH, 0));
    ok &= acquisition.count == 0 && target.width == 96 && target.height == 80 &&
        target.viewport.active && target.viewport.x == 0 && target.viewport.y == 0 &&
        target.viewport.w == 96 && target.viewport.h == 80 &&
        target.camera.currentViewW == viewW && target.camera.currentViewH == viewH &&
        std::abs(corner.x - viewW) < 0.001f && std::abs(corner.y - viewH) < 0.001f;
    drawRect(0, 0, viewW, viewH);
    internal::ensureCurrentPass();
    ok &= acquisition.count == 1 && target.binding.swapchain.width == 96 && target.binding.swapchain.height == 80;
    // Unchanged dimensions must preserve an explicit camera/viewport, and
    // park/resume must retain the owner's acquisition even if the OS resizes.
    target.viewport = {1, 2, 30, 20, true};
    const auto projection = target.camera.currentProjectionMatrix;
    internal::refreshWindowDrawingSize();
    target.endPass();
    window.fbWidth = 128; window.fbHeight = 96;
    internal::refreshWindowDrawingSize();
    internal::ensureCurrentPass();
    ok &= acquisition.count == 1 && target.width == 96 && target.viewport.x == 1 &&
        target.viewport.w == 30 && target.camera.currentProjectionMatrix.m[0] == projection.m[0];
    present();
    // The next frame resets the previous active viewport on every backend.
    beginFrame();
    ok &= target.width == 128 && target.viewport.x == 0 && target.viewport.w == 128 && target.viewport.h == 96;
    present();
    ok &= acquisition.count == 2;
    window.teardownTargets();
    target.resources().release();
    internal::pixelPerfectMode() = previousPixelPerfect;
    internal::defaultScreenFov() = previousFov;
    internal::currentWindowCtx() = previous;
    std::printf("RESIZE BEFORE DRAW dpi=%.0f pixelPerfect=%d fov=%.3f first_frame=%d\n", dpi, pixelPerfect, fov, ok);
    return ok;
}

// #914: setScissor/pushScissor/popScissor take the current target's logical
// coordinates (the units of drawRect). The target stores framebuffer pixels:
// logical * pixel scale on a window (1 in pixelPerfect mode), unchanged in an Fbo.
struct ClipRectNode : RectNode {
    using RectNode::beginDraw;
    using RectNode::endDraw;
};
bool scissorLogicalProbe(float dpi, bool pixelPerfect) {
    DrawingWindowState windowState; internal::WindowContext& window = windowState.context;
    window.fbWidth = 128; window.fbHeight = 96; window.dpiScale = dpi;
    window.acquireSwapchain = dummySwapchain;
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &window;
    const bool previousPixelPerfect = internal::pixelPerfectMode();
    internal::pixelPerfectMode() = pixelPerfect;
    beginFrame();
    auto& target = window.swapchainTarget;
    const float s = pixelPerfect ? 1.0f : dpi;
    auto is = [](const internal::ScissorRect& r, float x, float y, float w, float h) {
        return r.active && std::abs(r.x - x) < 1e-4f && std::abs(r.y - y) < 1e-4f &&
               std::abs(r.w - w) < 1e-4f && std::abs(r.h - h) < 1e-4f;
    };
    bool ok = !target.currentScissor.active;
    // The transform matrix does not move or scale a scissor.
    pushMatrix(); translate(50, 50); scale(3, 3);
    setScissor(10, 20, 30, 40);
    ok &= is(target.currentScissor, 10 * s, 20 * s, 30 * s, 40 * s);
    setScissor(1, 2, 3, 4);                       // ints convert to float, same units
    ok &= is(target.currentScissor, 1 * s, 2 * s, 3 * s, 4 * s);
    popMatrix();
    resetScissor();
    ok &= !target.currentScissor.active;
    // Nested push intersects in logical space; pop restores each level.
    pushScissor(10, 10, 40, 40);
    ok &= is(target.currentScissor, 10 * s, 10 * s, 40 * s, 40 * s);
    pushScissor(30, 20, 40, 10);                  // overlaps x 30..50, y 20..30
    ok &= is(target.currentScissor, 30 * s, 20 * s, 20 * s, 10 * s) && target.scissorStack.size() == 2;
    pushScissor(100, 100, 5, 5);                  // no overlap: empty, not negative
    ok &= target.currentScissor.active && target.currentScissor.w == 0 && target.currentScissor.h == 0;
    popScissor();
    ok &= is(target.currentScissor, 30 * s, 20 * s, 20 * s, 10 * s);
    popScissor();
    ok &= is(target.currentScissor, 10 * s, 10 * s, 40 * s, 40 * s);
    popScissor();
    ok &= !target.currentScissor.active && target.scissorStack.empty();
    // A clipping RectNode passes its model-space rectangle in logical units.
    // drawTree applies the local matrix before beginDraw(); mirror that here.
    {
        ClipRectNode node; node.setPos(5, 7); node.setSize(30, 40); node.setClipping(true);
        pushMatrix();
        multMatrix(node.getLocalMatrix());
        node.beginDraw();
        ok &= is(target.currentScissor, 5 * s, 7 * s, 30 * s, 40 * s);
        node.endDraw();
        popMatrix();
        ok &= !target.currentScissor.active && target.scissorStack.empty();
    }
    // An Fbo target is attachment pixels already: no scale at any host DPI.
    internal::RenderTarget fbo;
    fbo.isFbo = true; fbo.width = 64; fbo.height = 48;
    window.currentTarget = &fbo;
    pushScissor(4, 6, 20, 10);
    ok &= is(fbo.currentScissor, 4, 6, 20, 10);
    pushScissor(10, 8, 30, 30);
    ok &= is(fbo.currentScissor, 10, 8, 14, 8) && fbo.scissorStack.size() == 2;
    popScissor(); popScissor();
    ok &= !fbo.currentScissor.active && fbo.scissorStack.empty() && !target.currentScissor.active;
    window.currentTarget = &window.swapchainTarget;
    present();
    // A leaked scissor must be gone before another target selection or pass
    // can repair the sgl recording state on the next frame.
    pushScissor(1, 2, 3, 4);
    beginFrame();
    auto* context = _sgl_lookup_context(target.resources().context.id);
    _sgl_scissor_rect_args_t frameClip = {};
    for (int i = 0; i < context->commands.next; ++i) {
        const auto& command = context->commands.ptr[i];
        if (command.cmd == SGL_COMMAND_SCISSOR_RECT) frameClip = command.args.scissor_rect;
    }
    const bool frameReset = !target.currentScissor.active && target.scissorStack.empty() &&
        frameClip.x == 0 && frameClip.y == 0 && frameClip.w == target.width &&
        frameClip.h == target.height && frameClip.origin_top_left;
    std::printf("SCISSOR FRAME RESET dpi=%.2f pixel=%d ok=%d\n", dpi, pixelPerfect, frameReset);
    ok &= frameReset;
    present();
    window.teardownTargets();
    target.resources().release();
    internal::pixelPerfectMode() = previousPixelPerfect;
    internal::currentWindowCtx() = previous;
    std::printf("SCISSOR LOGICAL dpi=%.1f pixelPerfect=%d ok=%d\n", dpi, pixelPerfect, ok);
    return ok;
}



// Exercise the GPU fixture's unmatched-Fbo and review stack sequences through
// real Node dispatch. Invalid matrix pops name the active Fbo or window and
// never consume the window's live Node push; style pops have no target label.
bool targetStackDispatchProbe(bool rejectedPop, bool popOnFbo, bool stylePop = false) {
    DrawingWindowState windowState; internal::WindowContext& window = windowState.context;
    window.fbWidth = 64; window.fbHeight = 48;
    window.acquireSwapchain = dummySwapchain;
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &window;
    int unmatchedWarnings = 0, popWarnings = 0, unexpectedWarnings = 0;
    bool expectingUnmatched = false, expectingPop = false;
    const std::string expectedPop = stylePop
        ? "[RenderContext] popStyle() without a matching pushStyle() (inside trussc::App::draw())"
        : std::string("[RenderContext] popMatrix() without a matching pushMatrix() on ") +
            (popOnFbo ? "Fbo 16x12" : "window") + " (inside trussc::App::draw())";
    auto log = getLogger().onLog.listen([&](LogEventArgs& e) {
        if (e.level != LogLevel::Warning) return;
        if (expectingUnmatched && e.message == "[Fbo] end() discarded unmatched matrix, camera or scissor pushes")
            ++unmatchedWarnings;
        else if (expectingPop && e.message == expectedPop)
            ++popWarnings;
        else ++unexpectedWarnings;
    });
    struct StackApp : App {
        bool rejectedPop, popOnFbo, stylePop, ok = true;
        bool& expectingUnmatched;
        bool& expectingPop;
        StackApp(bool rejectedPop, bool popOnFbo, bool stylePop, bool& unmatched, bool& pop)
            : rejectedPop(rejectedPop), popOnFbo(popOnFbo), stylePop(stylePop), expectingUnmatched(unmatched), expectingPop(pop) { setPos(2, 3); }
        void draw() override {
            auto& screen = internal::currentTarget();
            const auto depth = screen.matrixStack.size();
            const auto model = getMatrix();
            const auto camera = screen.camera;
            Fbo fbo; fbo.allocate(16, 12);
            fbo.begin();
            EasyCam unmatched;
            if (!rejectedPop) { pushMatrix(); pushScissor(1, 1, 2, 2); unmatched.begin(); }
            expectingUnmatched = !rejectedPop; fbo.end(); expectingUnmatched = false;
            ok &= screen.matrixStack.size() == depth && depth == 1 &&
                screen.cameraStack.empty() && screen.scissorStack.empty() &&
                screen.camera.currentCameraContext == camera.currentCameraContext &&
                std::memcmp(getMatrix().m, model.m, sizeof(model.m)) == 0;
            fbo.begin();
            ok &= internal::currentTarget().matrixStack.empty() && internal::currentTarget().cameraStack.empty() &&
                internal::currentTarget().scissorStack.empty();
            fbo.end();
            pushMatrix(); translate(4, 5);
            const auto screenModel = getMatrix();
            auto& rc = internal::getDefaultContext();
            const auto floor = rc.setStackFloor(depth + 1, rc.getStyleStackDepth(), &typeid(App));
            if (rejectedPop && !popOnFbo) { expectingPop = true; popMatrix(); expectingPop = false; }
            fbo.begin();
            if (rejectedPop && popOnFbo) {
                expectingPop = true;
                if (stylePop) popStyle(); else popMatrix();
                expectingPop = false;
                ok &= rc.getStyleStackDepth() == 0;
            }
            ok &= internal::currentTarget().matrixStack.empty() && screen.matrixStack.size() == depth + 1;
            pushMatrix(); translate(2, 3); popMatrix();
            ok &= internal::currentTarget().matrixStack.empty() && !sgl_error().stack_underflow;
            fbo.end();
            ok &= screen.matrixStack.size() == depth + 1 &&
                std::memcmp(getMatrix().m, screenModel.m, sizeof(model.m)) == 0;
            rc.setStackFloor(floor); popMatrix();
            ok &= screen.matrixStack.size() == depth &&
                std::memcmp(getMatrix().m, model.m, sizeof(model.m)) == 0;
        }
    };
    bool ok;
    {
        auto candidate = internal::makeConstructedApp<StackApp>(rejectedPop, popOnFbo, stylePop, expectingUnmatched, expectingPop);
        auto& app = *candidate;
        internal::currentWindowContext().rootNode = candidate;
        beginFrame();
        { internal::EntryStackGuard draw(internal::AppEntry::Draw); app.handleDraw(); }
        auto& screen = window.swapchainTarget;
        ok = app.ok && screen.matrixStack.empty() && screen.cameraStack.empty() && screen.scissorStack.empty() &&
            internal::getDefaultContext().getStyleStackDepth() == 0 &&
            screen.currentMatrix.m[3] == 0 && screen.currentMatrix.m[7] == 0;
        present();
    }
    window.teardownTargets(); window.swapchainTarget.resources().release();
    internal::currentWindowCtx() = previous;
    ok &= unmatchedWarnings == int(!rejectedPop) && popWarnings == int(rejectedPop) && unexpectedWarnings == 0;
    std::printf("TARGET STACK DISPATCH rejectedPop=%d popOnFbo=%d stylePop=%d unmatched=%d pop=%d unexpected=%d ok=%d\n",
        rejectedPop, popOnFbo, stylePop, unmatchedWarnings, popWarnings, unexpectedWarnings, ok);
    return ok;
}

// Keep deliberate diagnostics and their OnceGate/rate-limit state local to
// this probe; the remaining suite also tests device teardown and ID reuse.
// Each call creates a fresh DrawingWindowState and RenderContext, resetting
// the shared node-draw warning rate limit between matrix and style cases.
bool targetStackDispatchChecks() {
    std::fflush(stdout);
    const pid_t child = fork();
    if (child == 0) {
        const bool ok = targetStackDispatchProbe(false, true) && targetStackDispatchProbe(true, true) &&
            targetStackDispatchProbe(true, false) && targetStackDispatchProbe(true, true, true);
        std::fflush(stdout);
        _exit(ok ? 0 : 1);
    }
    if (child < 0) return false;
    int status = 0;
    return waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

// Match the native resize driver's complete dispatch, including the implicit
// Node matrix push. Restore a child opened in update in events().draw,
// before handleDraw pushes that matrix; camera.end can still run in draw().
bool resizeAppDispatchProbe(bool resize, bool cameraScope) {
    DrawingWindowState windowState; internal::WindowContext& window = windowState.context;
    window.fbWidth = 64; window.fbHeight = 48;
    int acquisitions = 0, warnings = 0;
    window.acquireSwapchainUser = &acquisitions;
    window.acquireSwapchain = [](void* user) {
        ++*static_cast<int*>(user);
        auto swapchain = dummySwapchain(nullptr);
        swapchain.width = getFramebufferWidth(); swapchain.height = getFramebufferHeight();
        return swapchain;
    };
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &window;
    auto log = getLogger().onLog.listen([&](LogEventArgs& e) {
        if (e.level == LogLevel::Warning) ++warnings;
    });
    struct ResizeApp : App {
        bool resize, cameraScope, ok = true, drew = false;
        EasyCam camera;
        Fbo fbo;
        EventListener beforeDraw;
        internal::TargetCameraState selected;
        ResizeApp(bool resize, bool cameraScope) : resize(resize), cameraScope(cameraScope) {}
        void setup() override {
            setPos(2, 3);
            beforeDraw = events().draw.listen([this] {
                auto& window = internal::currentWindowContext();
                auto& child = internal::currentTarget();
                ok &= child.isFbo && child.width == 16 && child.height == 12 &&
                    child.matrixStack.empty() && child.cameraStack.empty() && child.scissorStack.empty();
                fbo.end();
                auto& target = internal::currentTarget();
                ok &= &target == &window.swapchainTarget && target.matrixStack.empty() &&
                    target.width == window.fbWidth && target.height == window.fbHeight &&
                    target.viewport.w == window.fbWidth && target.viewport.h == window.fbHeight;
                if (cameraScope) {
                    ok &= target.cameraStack.size() == 1 && !target.automaticScreenProjection;
                    for (int i = 0; i < 16; ++i)
                        ok &= target.camera.currentProjectionMatrix.m[i] == selected.currentProjectionMatrix.m[i] &&
                            target.camera.currentViewMatrix.m[i] == selected.currentViewMatrix.m[i];
                }
            });
        }
        void update() override {
            if (cameraScope) camera.begin();
            selected = internal::currentTarget().camera;
            if (resize) {
                internal::currentWindowContext().fbWidth = 96;
                internal::currentWindowContext().fbHeight = 80;
            }
            fbo.allocate(16, 12); fbo.begin();
        }
        void draw() override {
            drew = true;
            auto& target = internal::currentTarget();
            ok &= !target.isFbo && target.matrixStack.size() == 1 &&
                target.currentMatrix.m[3] == 2 && target.currentMatrix.m[7] == 3;
            if (cameraScope) camera.end();
            ok &= target.cameraStack.empty() && target.automaticScreenProjection &&
                target.camera.currentViewW == getWindowWidth() && target.camera.currentViewH == getWindowHeight();
            const auto corner = worldToScreen(Vec3(getWindowWidth(), getWindowHeight(), 0));
            ok &= std::abs(corner.x - getWindowWidth()) < 0.001f &&
                std::abs(corner.y - getWindowHeight()) < 0.001f;
            drawRect(0, 0, getWindowWidth(), getWindowHeight());
        }
    };
    bool ok;
    {
        auto candidate = internal::makeConstructedApp<ResizeApp>(resize, cameraScope);
        auto& app = *candidate;
        internal::currentWindowContext().rootNode = candidate;
        beginFrame();
        { internal::EntryStackGuard update(internal::AppEntry::Update); app.handleUpdate(); }
        auto* child = &internal::currentTarget();
        const auto context = sgl_get_context();
        internal::refreshWindowDrawingSize();
        ok = &internal::currentTarget() == child && sgl_get_context().id == context.id && acquisitions == 0;
        {
            internal::EntryStackGuard draw(internal::AppEntry::Draw);
            window.coreEvents->draw.notify();
            app.handleDraw();
            auto& target = window.swapchainTarget;
            ok &= app.ok && app.drew && target.matrixStack.empty() && target.cameraStack.empty() &&
                internal::getDefaultContext().getStyleStackDepth() == 0 &&
                target.currentMatrix.m[3] == 0 && target.currentMatrix.m[7] == 0;
            present();
        }
        ok &= acquisitions == 1;
    }
    window.teardownTargets(); window.swapchainTarget.resources().release();
    ok &= warnings == 0;
    internal::currentWindowCtx() = previous;
    std::printf("RESIZE APP DISPATCH resize=%d camera=%d warnings=%d acquisitions=%d ok=%d\n",
        resize, cameraScope, warnings, acquisitions, ok);
    return ok;
}

// #925: an Fbo begun in update() and still active when the tree draw starts is
// reported once, with the cause and the fix. Begin and end in the same callback
// (draw(), or update() with the end before draw) stays silent.
bool openFboAtDrawProbe(int mode) {   // 0: begin in update, end in draw  1: all in draw  2: all in update
    DrawingWindowState windowState; internal::WindowContext& window = windowState.context;
    window.fbWidth = 64; window.fbHeight = 48;
    window.acquireSwapchain = dummySwapchain;
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &window;
    int openWarnings = 0;
    auto log = getLogger().onLog.listen([&](LogEventArgs& e) {
        if (e.level == LogLevel::Warning && e.message == "[Fbo] an Fbo is still active when draw() starts "
            "(begin() was called earlier, e.g. in update()); call end() in the same callback that called begin()")
            ++openWarnings;
    });
    struct OpenApp : App {
        int mode;
        Fbo fbo;
        explicit OpenApp(int mode) : mode(mode) {}
        void setup() override { fbo.allocate(16, 12); }
        void update() override {
            if (mode == 0) fbo.begin();
            if (mode == 2) { fbo.begin(); fbo.end(); }
        }
        void draw() override {
            if (mode == 0) fbo.end();
            if (mode == 1) { fbo.begin(); fbo.end(); }
        }
    };
    bool ok = true;
    int perFrame[3] = {};
    {
        auto candidate = internal::makeConstructedApp<OpenApp>(mode);
        auto& app = *candidate;
        internal::currentWindowContext().rootNode = candidate;
        for (int frame = 0; frame < 3; ++frame) {
            beginFrame();
            { internal::EntryStackGuard update(internal::AppEntry::Update); app.handleUpdate(); }
            { internal::EntryStackGuard draw(internal::AppEntry::Draw); app.handleDraw(); present(); }
            perFrame[frame] = openWarnings;
        }
    }
    window.teardownTargets(); window.swapchainTarget.resources().release();
    internal::currentWindowCtx() = previous;
    // The streak repeats every frame, so it is reported on the first one only.
    const int expected = mode == 0 ? 1 : 0;
    ok &= perFrame[0] == expected && perFrame[1] == expected && perFrame[2] == expected;
    std::printf("OPEN FBO AT DRAW mode=%d warnings=%d,%d,%d ok=%d\n", mode, perFrame[0], perFrame[1], perFrame[2], ok);
    return ok;
}

// Public camera APIs opt out of automatic projection repair, independently
// of the viewport. Exercise real callback guards and Fbo parent restoration.
bool resizeSelectedStateProbe(int scenario) {
    const char* labels[] = {"explicit_ortho", "explicit_old_size", "easycam", "resize_listener",
                            "custom_viewport", "matrix_scope", "active_fbo", "active_fbo_camera",
                            "camera_closed_update", "camera_closed_draw", "camera_closed_after_fbo",
                            "nested_camera", "model_set_load"};
    DrawingWindowState windowState; internal::WindowContext& window = windowState.context;
    window.fbWidth = 64; window.fbHeight = 48;
    int acquisitions = 0;
    struct Provider { internal::WindowContext& window; int& count; } provider{window, acquisitions};
    window.acquireSwapchainUser = &provider;
    window.acquireSwapchain = [](void* user) {
        auto& state = *static_cast<Provider*>(user);
        ++state.count;
        auto swapchain = dummySwapchain(nullptr);
        swapchain.width = state.window.fbWidth; swapchain.height = state.window.fbHeight;
        return swapchain;
    };
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &window;
    const float previousFov = internal::defaultScreenFov();
    const bool previousPixel = internal::pixelPerfectMode();
    internal::defaultScreenFov() = TAU / 6;
    internal::pixelPerfectMode() = false;
    beginFrame();
    auto& target = window.swapchainTarget;
    EasyCam cam, innerCam;
    Fbo fbo, nested;
    const bool customProjection = scenario <= 3 || scenario == 7;
    const bool activeFbo = scenario == 6 || scenario == 7 || scenario == 10;
    {
        internal::EntryStackGuard update(internal::AppEntry::Update);
        if (scenario < 8) { window.fbWidth = 96; window.fbHeight = 80; }
        if (scenario == 0 || scenario == 7) setupScreenFovWithSize(0, 96, 80);
        if (scenario == 1) setupScreenFovWithSize(0, 64, 48);
        if (scenario == 2) cam.begin();
        if (scenario == 3) {
            internal::EntryStackGuard listener(internal::AppEntry::Event, "windowResized");
            setupScreenFovWithSize(0, 96, 80);
        }
        if (scenario == 4) {
            // There is no public setViewport API in this frozen revision;
            // model an internal/custom viewport selection directly.
            target.viewport = {3, 4, 50, 30, true};
        }
        if (scenario == 5) {
            pushMatrix(); translate(7, 8, 9); popMatrix();
        }
        if (scenario == 8) { cam.begin(); cam.end(); }
        if (scenario == 9 || scenario == 10 || scenario == 11) cam.begin();
        if (scenario == 11) innerCam.begin();
        if (scenario == 12) {
            pushMatrix();
            setMatrix(Mat4::translate(7, 8, 9));
            setMatrix(Mat4::translate(3, 4, 5));
            popMatrix();
            translate(2, 3, 0);
        }
        if (scenario >= 8) { window.fbWidth = 96; window.fbHeight = 80; }
        if (activeFbo) {
            fbo.allocate(16, 12); fbo.begin();
            nested.allocate(8, 6); nested.begin();
        }
    }
    const auto camera = target.camera;
    const auto viewport = target.viewport;
    const auto childCamera = internal::currentTarget().camera;
    const auto childViewport = internal::currentTarget().viewport;
    const auto childContext = sgl_get_context();
    internal::refreshWindowDrawingSize();
    bool ok = acquisitions == 0;
    if (activeFbo) {
        ok &= sgl_get_context().id == childContext.id &&
            internal::currentTarget().camera.currentCameraContext == childCamera.currentCameraContext &&
            internal::currentTarget().viewport.w == childViewport.w;
    }
    {
        internal::EntryStackGuard draw(internal::AppEntry::Draw);
        if (activeFbo) { nested.end(); fbo.end(); }
        if (scenario == 11) {
            innerCam.end();
            ok &= !target.automaticScreenProjection && target.cameraStack.size() == 1;
        }
        if (scenario == 9 || scenario == 10 || scenario == 11) cam.end();
        ok &= target.width == 96 && target.height == 80;
        if (scenario == 4) {
            ok &= target.viewport.x == viewport.x && target.viewport.y == viewport.y &&
                target.viewport.w == viewport.w && target.viewport.h == viewport.h;
        } else {
            ok &= target.viewport.x == 0 && target.viewport.y == 0 &&
                target.viewport.w == 96 && target.viewport.h == 80;
        }
        if (customProjection) {
            for (int i = 0; i < 16; ++i)
                ok &= target.camera.currentViewMatrix.m[i] == camera.currentViewMatrix.m[i] &&
                    target.camera.currentProjectionMatrix.m[i] == camera.currentProjectionMatrix.m[i];
            ok &= target.camera.currentCameraContext == camera.currentCameraContext &&
                target.camera.currentViewW == camera.currentViewW && target.camera.currentViewH == camera.currentViewH;
        } else {
            ok &= target.camera.currentViewW == 96 && target.camera.currentViewH == 80;
            const auto corner = worldToScreen(Vec3(96, 80, 0));
            ok &= std::abs(corner.x - 96) < 0.001f && std::abs(corner.y - 80) < 0.001f;
        }
        if (scenario == 2) ok &= target.cameraStack.size() == 1;
        drawRect(0, 0, 96, 80); internal::ensureCurrentPass();
        ok &= acquisitions == 1 && target.binding.swapchain.width == 96 && target.binding.swapchain.height == 80;
        if (scenario == 2) {
            cam.end();
            ok &= target.automaticScreenProjection && target.camera.currentViewW == 96 && target.camera.currentViewH == 80;
            // Check actual screen geometry after closing a camera that already
            // recorded into the acquired frame, not just the explicit camera.
            const Vec4 clip = target.camera.currentProjectionMatrix * target.camera.currentViewMatrix * Vec4(48, 40, 0, 1);
            ok &= std::abs((clip.x / clip.w + 1) * 0.5f * target.viewport.w - 48) < 0.001f &&
                  std::abs((1 - clip.y / clip.w) * 0.5f * target.viewport.h - 40) < 0.001f;
            drawRect(0, 40, 96, 40);
        }
        if (!customProjection) {
            const Vec4 clip = target.camera.currentProjectionMatrix * target.camera.currentViewMatrix * Vec4(48, 40, 0, 1);
            const float viewportW = scenario == 4 ? 50 : 96;
            const float viewportH = scenario == 4 ? 30 : 80;
            ok &= std::abs((clip.x / clip.w + 1) * 0.5f * 96 - 48) < 0.001f &&
                  std::abs((1 - clip.y / clip.w) * 0.5f * 80 - 40) < 0.001f &&
                  target.viewport.w == viewportW && target.viewport.h == viewportH;
            if (scenario == 12) ok &= target.currentMatrix.m[3] == 2 && target.currentMatrix.m[7] == 3;
        }
    }
    std::printf("RESIZE SELECTED %s pass=%dx%d viewport=%.0fx%.0f view=%.0fx%.0f ok=%d\n",
        labels[scenario], target.binding.swapchain.width, target.binding.swapchain.height,
        target.viewport.w, target.viewport.h, target.camera.currentViewW, target.camera.currentViewH, ok);
    present();
    window.teardownTargets();
    target.resources().release();
    internal::defaultScreenFov() = previousFov;
    internal::pixelPerfectMode() = previousPixel;
    internal::currentWindowCtx() = previous;
    return ok;
}

// An empty Shader scope reserves its ordering layer in update(). Resizing
// keeps the recording context; immediate geometry must still follow
// the deferred triangle, before ensureCurrentPass can reselect the target.
bool resizeOpenShaderProbe(bool resize, bool selectedState) {
    DrawingWindowState windowState; internal::WindowContext& window = windowState.context;
    window.fbWidth = 64; window.fbHeight = 48;
    int acquisitions = 0;
    window.acquireSwapchainUser = &acquisitions;
    window.acquireSwapchain = [](void* user) {
        ++*static_cast<int*>(user);
        auto swapchain = dummySwapchain(nullptr);
        swapchain.width = getFramebufferWidth(); swapchain.height = getFramebufferHeight();
        return swapchain;
    };
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &window;
    beginFrame();
    auto& target = window.swapchainTarget;
    Shader shader;
    bool ok = shader.load(descriptor);
    {
        internal::EntryStackGuard update(internal::AppEntry::Update);
        if (selectedState) {
            translate(2, 3, 0);
            setScissor(1, 2, 28, 26);
            enableDepthTest(); setBlendMode(BlendMode::Add);
            target.viewport = {3, 4, 50, 30, true};
            internal::applyTargetDrawingState();
        }
        shader.begin();
        if (resize) { window.fbWidth = 96; window.fbHeight = 80; }
    }
    const auto context = sgl_get_context();
    const auto selection = target.selectedPipeline;
    const int layer = target.sglLayerNext;
    ok &= layer == 1 && target.openShaderScopes == 1 && !target.inPass &&
        !sgl_tc_context_has_pending_draws(context);
    internal::refreshWindowDrawingSize();
    auto* ctx = _sgl_lookup_context(target.resources().context.id);
    ok &= context.id == sgl_get_context().id && ctx->layer_id == layer &&
        target.selectedPipeline == selection && acquisitions == 0;
    // Audit every other SGL state that target reselection reapplies, before
    // shader.end() or pass acquisition has a chance to repair it again.
    const auto projection = target.camera.currentProjectionMatrix.transposed();
    const auto modelview = (target.camera.currentViewMatrix * target.currentMatrix).transposed();
    ok &= std::memcmp(_sgl_matrix_projection(ctx), projection.m, sizeof(projection.m)) == 0 &&
        std::memcmp(_sgl_matrix_modelview(ctx), modelview.m, sizeof(modelview.m)) == 0 &&
        ctx->pip_stack[ctx->pip_tos].id == target.pipeline(internal::PipelineKey::immediate(selection)).immediate.id;
    _sgl_viewport_args_t viewport = {};
    _sgl_scissor_rect_args_t clip = {};
    for (int i = 0; i < ctx->commands.next; ++i) {
        const auto& command = ctx->commands.ptr[i];
        if (command.cmd == SGL_COMMAND_VIEWPORT) viewport = command.args.viewport;
        if (command.cmd == SGL_COMMAND_SCISSOR_RECT) clip = command.args.scissor_rect;
    }
    const int width = resize ? 96 : 64, height = resize ? 80 : 48;
    ok &= target.width == width && target.height == height;
    ok &= viewport.x == (selectedState ? 3 : 0) && viewport.y == (selectedState ? 4 : 0) &&
        viewport.w == (selectedState ? 50 : width) && viewport.h == (selectedState ? 30 : height) &&
        viewport.origin_top_left && clip.x == (selectedState ? 1 : 0) && clip.y == (selectedState ? 2 : 0) &&
        clip.w == (selectedState ? 28 : width) && clip.h == (selectedState ? 26 : height) && clip.origin_top_left;
    const Vec3 corner = worldToScreen(Vec3(float(width), float(height), 0));
    ok &= std::abs(corner.x - width) < 0.001f && std::abs(corner.y - height) < 0.001f;
    std::vector<int> counts;
    drawOrder = &counts;
    {
        internal::EntryStackGuard draw(internal::AppEntry::Draw);
        ShaderVertex triangle[3] = {{0,0,0,0,0,1,0,0,1}, {30,0,0,0,0,1,0,0,1}, {0,30,0,0,0,1,0,0,1}};
        shader.submitVertices(triangle, 3, PrimitiveType::Triangles);
        shader.end();
        drawRect(0, 0, 30, 30);
        for (int i = 0; i < ctx->commands.next; ++i)
            if (ctx->commands.ptr[i].cmd == SGL_COMMAND_DRAW) ok &= ctx->commands.ptr[i].layer_id == layer;
        ok &= acquisitions == 0;
    }
    present();
    drawOrder = nullptr;
    ok &= counts == std::vector<int>{3, 6} && acquisitions == 1;
    std::printf("RESIZE OPEN SHADER resize=%d selected=%d order=", resize, selectedState);
    for (int count : counts) std::printf("%d ", count);
    std::printf("expected=3 6 ok=%d\n", ok);
    window.teardownTargets();
    target.resources().release();
    internal::currentWindowCtx() = previous;
    return ok;
}

// Public Texture::bind stores its enabled flag, view and sampler in SGL,
// outside the target's CPU drawing state. Both empty and nonempty recordings
// must retain that selection through ortho/perspective extent repair.
bool resizeBoundTextureProbe(float fov, bool pending, bool resize) {
    DrawingWindowState windowState; internal::WindowContext& window = windowState.context;
    window.fbWidth = 64; window.fbHeight = 48;
    int acquisitions = 0;
    window.acquireSwapchainUser = &acquisitions;
    window.acquireSwapchain = [](void* user) {
        ++*static_cast<int*>(user);
        auto swapchain = dummySwapchain(nullptr);
        swapchain.width = getFramebufferWidth(); swapchain.height = getFramebufferHeight();
        return swapchain;
    };
    auto* previous = internal::currentWindowCtx();
    const float previousFov = internal::defaultScreenFov();
    internal::currentWindowCtx() = &window;
    internal::defaultScreenFov() = fov;
    beginFrame();
    auto& target = window.swapchainTarget;
    const auto context = sgl_get_context();
    const auto generation = target.resources().generation;
    Texture texture;
    texture.allocate(1, 1, 4, TextureUsage::Dynamic);
    const unsigned char red[4] = {255, 0, 0, 255};
    texture.loadData(red, 1, 1, 4);
    bool ok = texture.isAllocated();
    {
        internal::EntryStackGuard update(internal::AppEntry::Update);
        texture.bind();
        if (pending) drawRect(0, 0, 8, 8);
        if (resize) { window.fbWidth = 96; window.fbHeight = 80; }
    }
    internal::refreshWindowDrawingSize();
    auto* ctx = _sgl_lookup_context(sgl_get_context().id);
    ok &= context.id == sgl_get_context().id && generation == target.resources().generation &&
        target.resources().width == 64 && target.resources().height == 48 &&
        ctx->texturing_enabled && ctx->cur_view.id == texture.getView().id &&
        ctx->cur_smp.id == texture.getSampler().id && acquisitions == 0;
    {
        internal::EntryStackGuard draw(internal::AppEntry::Draw);
        drawRect(0, 0, 30, 30);
        texture.unbind();
    }
    int draws = 0;
    for (int i = 0; i < ctx->commands.next; ++i) {
        const auto& command = ctx->commands.ptr[i];
        if (command.cmd == SGL_COMMAND_DRAW) {
            ++draws;
            ok &= command.args.draw.view.id == texture.getView().id &&
                command.args.draw.smp.id == texture.getSampler().id;
        }
    }
    ok &= draws > 0 && acquisitions == 0 &&
        target.width == (resize ? 96 : 64) && target.height == (resize ? 80 : 48);
    present();
    ok &= acquisitions == 1;
    // Resource reconciliation still happens at the next safe beginFrame.
    beginFrame();
    ok &= target.resources().width == window.fbWidth && target.resources().height == window.fbHeight;
    present();
    std::printf("RESIZE BOUND TEXTURE fov=%.3f pending=%d resize=%d ok=%d\n", fov, pending, resize, ok);
    window.teardownTargets();
    target.resources().release();
    internal::defaultScreenFov() = previousFov;
    internal::currentWindowCtx() = previous;
    return ok;
}

// FullscreenShader acquires inside update(), before the normal refresh. Both
// native direct draws and subsequent SGL recording must use the acquired
// extent even if an explicit projection/camera is active. Selection controls
// cover custom viewport/scissor; restoring the old automatic viewport isolates
// refresh's own predicate from the initial-pass repair.
bool resizeEarlyAcquireProbe(int mode, bool resize, int selection) {
    const char* modes[] = {"automatic", "explicit_ortho", "easycam"};
    const char* selections[] = {"automatic", "custom_viewport", "custom_scissor", "restored_viewport"};
    DrawingWindowState windowState; internal::WindowContext& window = windowState.context;
    window.fbWidth = 64; window.fbHeight = 48;
    int acquisitions = 0;
    window.acquireSwapchainUser = &acquisitions;
    window.acquireSwapchain = [](void* user) {
        ++*static_cast<int*>(user);
        auto swapchain = dummySwapchain(nullptr);
        swapchain.width = getFramebufferWidth(); swapchain.height = getFramebufferHeight();
        return swapchain;
    };
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &window;
    beginFrame();
    auto& target = window.swapchainTarget;
    const auto context = sgl_get_context();
    const auto generation = target.resources().generation;
    const auto oldViewport = target.viewport;
    EasyCam camera;
    FullscreenShader fullscreen;
    bool ok = fullscreen.load(descriptor);
    Mat4 projection, view;
    const int width = resize ? 96 : 64, height = resize ? 80 : 48;
    auto stateMatches = [&] {
        const auto& vp = target.viewport;
        const auto& clip = target.currentScissor;
        bool matches = vp.x == (selection == 1 ? 3 : 0) && vp.y == (selection == 1 ? 4 : 0) &&
            vp.w == (selection == 1 ? 50 : width) && vp.h == (selection == 1 ? 30 : height);
        // Inspect actual commands and raw-sg state, not just CPU bookkeeping.
        auto* ctx = _sgl_lookup_context(context.id);
        _sgl_viewport_args_t recorded = {};
        _sgl_scissor_rect_args_t scissor = {};
        for (int i = 0; i < ctx->commands.next; ++i) {
            const auto& command = ctx->commands.ptr[i];
            if (command.cmd == SGL_COMMAND_VIEWPORT) recorded = command.args.viewport;
            if (command.cmd == SGL_COMMAND_SCISSOR_RECT) scissor = command.args.scissor_rect;
        }
        matches &= recorded.x == vp.x && recorded.y == vp.y && recorded.w == vp.w && recorded.h == vp.h &&
            recorded.origin_top_left && scissor.x == (clip.active ? clip.x : 0) &&
            scissor.y == (clip.active ? clip.y : 0) && scissor.w == (clip.active ? clip.w : width) &&
            scissor.h == (clip.active ? clip.h : height) && scissor.origin_top_left;
        if (mode != 0) {
            matches &= std::memcmp(target.camera.currentProjectionMatrix.m, projection.m, sizeof(projection.m)) == 0 &&
                std::memcmp(target.camera.currentViewMatrix.m, view.m, sizeof(view.m)) == 0 &&
                !target.automaticScreenProjection;
        }
        if (mode == 1 && selection != 1) {
            const auto corner = target.camera.currentProjectionMatrix * target.camera.currentViewMatrix *
                Vec4(float(width), float(height), 0, 1);
            matches &= std::abs((corner.x / corner.w + 1) * 0.5f * recorded.w - width) < 0.001f &&
                std::abs((1 - corner.y / corner.w) * 0.5f * recorded.h - height) < 0.001f;
        }
        return matches;
    };
    {
        internal::EntryStackGuard update(internal::AppEntry::Update);
        window.fbWidth = width; window.fbHeight = height;
        if (mode == 1) setupScreenFovWithSize(0, width, height);
        if (mode == 2) camera.begin();
        if (selection == 1) target.viewport = {3, 4, 50, 30, true};
        if (selection == 2) setScissor(1, 2, 28, 26);
        projection = target.camera.currentProjectionMatrix;
        view = target.camera.currentViewMatrix;
        std::vector<RasterAtDraw> directDraws;
        rasterAtDraw = &directDraws;
        fullscreen.draw();
        rasterAtDraw = nullptr;
        ok &= directDraws.size() == 1;
        for (const auto& state : directDraws) {
            ok &= state.viewport.x == (selection == 1 ? 3 : 0) && state.viewport.y == (selection == 1 ? 4 : 0) &&
                state.viewport.w == (selection == 1 ? 50 : width) && state.viewport.h == (selection == 1 ? 30 : height) &&
                state.viewport.active && state.scissor.x == (selection == 2 ? 1 : 0) &&
                state.scissor.y == (selection == 2 ? 2 : 0) && state.scissor.w == (selection == 2 ? 28 : width) &&
                state.scissor.h == (selection == 2 ? 26 : height) && state.scissor.active;
        }
        ok &= stateMatches(); // Must already be repaired inside update().
        drawRect(0, 0, width, height);
        ok &= stateMatches();
    }
    const auto binding = target.binding.swapchain;
    if (selection == 3) {
        target.viewport = oldViewport;
        target.automaticScreenWidth = 64; target.automaticScreenHeight = 48;
        internal::applyTargetDrawingState();
    }
    internal::refreshWindowDrawingSize();
    ok &= stateMatches() && acquisitions == 1 && target.width == width && target.height == height &&
        binding.width == width && binding.height == height && sgl_get_context().id == context.id &&
        target.resources().generation == generation;
    {
        internal::EntryStackGuard draw(internal::AppEntry::Draw);
        drawRect(0, 0, width, height);
        ok &= stateMatches();
        if (mode == 2) camera.end();
    }
    present();
    ok &= acquisitions == 1;
    std::printf("RESIZE EARLY ACQUIRE %s resize=%d selection=%s pass=%dx%d viewport=%.0fx%.0f acquisitions=%d ok=%d\n",
        modes[mode], resize, selections[selection], binding.width, binding.height,
        target.viewport.w, target.viewport.h, acquisitions, ok);
    window.teardownTargets();
    target.resources().release();
    internal::currentWindowCtx() = previous;
    return ok;
}

bool activeDestructionProbe() {
    std::fflush(stdout);
    const pid_t child = fork();
    if (child == 0) {
        rlimit limit = {0,0}; setrlimit(RLIMIT_CORE,&limit);
        DrawingWindowState windowState; internal::WindowContext& window = windowState.context;
        internal::currentWindowCtx() = &window;
        window.swapchainTarget.resources().context = sgl_default_context();
        window.acquireSwapchain = dummySwapchain;
        { Fbo active; active.allocate(8,8); active.begin(0,0,0); }
        _exit(3);
    }
    if (child < 0) return false;
    int status = 0;
    const bool rejected = waitpid(child,&status,0) == child && WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT;
    std::printf("ACTIVE DESTRUCTION rejected=%d expected=1\n",rejected);
    return rejected;
}

// Real coordinator and dummy SGL pool. Generations count every creation,
// including one freed immediately; pool occupancy checks balanced destruction.
uint64_t contextCreations() {
    uint64_t count = 0;
    for (int i = 1; i < _sgl.context_pool.pool.size; ++i)
        count += _sgl.context_pool.pool.gen_ctrs[i];
    return count;
}
int liveContexts() { return _sgl.context_pool.pool.size - 1 - _sgl.context_pool.pool.queue_top; }

struct ClosingWindow : Window {
    uint64_t& createdAfterClose;
    explicit ClosingWindow(uint64_t& count) : createdAfterClose(count) {
        native_ = this; internal::WindowRequestAccess::bindForTests(*this, 202); // Native stand-in; never passed to platform APIs.
        ctx_.fbWidth = ctx_.fbHeight = 100;
        ctx_.swapchainTarget.width = ctx_.swapchainTarget.height = 100;
        ctx_.swapchainTarget.colorFormat = SG_PIXELFORMAT_RGBA8;
        ctx_.swapchainTarget.sampleCount = 1;
        ctx_.acquireSwapchain = dummySwapchain;
        auto* previous = internal::currentWindowCtx();
        internal::restoreWindowContext(&ctx_);
        internal::restoreWindowContext(previous);
    }
    void finish() {
        if (!native_) return;
        native_ = nullptr; internal::WindowRequestAccess::unbind(*this);
        ctx_.targetsClosed = true;
        ctx_.teardownTargets();
        ctx_.acquireSwapchain = nullptr;
        ctx_.acquireSwapchainUser = nullptr;
        ctx_.activateNative = nullptr;
        ctx_.swapchainTarget.resources().release();
        const auto before = contextCreations();
        internal::WindowRequestAccess::endApp(*this);
        // Direct preparation and restoration must also respect terminal state.
        auto* previous = internal::currentWindowCtx();
        internal::restoreWindowContext(&ctx_);
        internal::prepareWindowTarget();
        internal::restoreWindowContext(previous);
        createdAfterClose += contextCreations() - before;
    }
    ~ClosingWindow() { finish(); }
};
struct ClosingParent : App {
    std::shared_ptr<ClosingWindow> child;
    int phase;
    explicit ClosingParent(int value) : phase(value) {}
    void exit() override { if (phase == 0) child.reset(); }
    void cleanup() override { if (phase == 1) child.reset(); }
    ~ClosingParent() override { child.reset(); }
};
bool closedWindowContextProbe() {
    getMainThreadId();
    bool ok = true;
    for (int phase = 0; phase < 3; ++phase) {
        const auto before = contextCreations();
        const auto live = liveContexts();
        auto* previous = internal::currentWindowCtx();
        uint64_t createdAfterClose = 0;
        {
            ClosingWindow parent(createdAfterClose);
            auto app = internal::makeConstructedApp<ClosingParent>(phase);
            app->child = std::make_shared<ClosingWindow>(createdAfterClose);
            app->child->setApp<App>();
            internal::applyPendingAppForTests(*app->child);
            internal::WindowRequestAccess::attachCandidate(parent, app); internal::applyPendingAppForTests(parent);
            app.reset(); // Only the window owns the outgoing App.
            ok &= contextCreations() - before == 2 && liveContexts() == live + 2;
            parent.finish(); parent.finish();
            ok &= !trussc::internal::WindowRequestAccess::context(parent).swapchainTarget.resources().context.id;
        }
        const auto creates = contextCreations() - before;
        const auto destroys = live + int(creates) - liveContexts();
        const bool balanced = creates == 2 && destroys == 2 && createdAfterClose == 0 &&
            liveContexts() == live && internal::currentWindowCtx() == previous;
        ok &= balanced;
        std::printf("CLOSED WINDOW CONTEXT phase=%d creates=%llu destroys=%d after_close=%llu ok=%d\n",
            phase, static_cast<unsigned long long>(creates), destroys,
            static_cast<unsigned long long>(createdAfterClose), balanced);
    }
    return ok;
}

extern "C" void retireAtNoexceptBoundary(sg_buffer handle) noexcept {
    internal::deferGpuDestroy(handle);
}
bool retirementFailureProbe() {
    // First retirement in this process: fail every C++ allocation, including
    // queue initialization/Debug proxies and failure reporting. The device
    // must keep the handle valid for recordings until it can be reclaimed.
    sg_buffer_desc desc = {}; desc.size = 16;
    desc.usage.vertex_buffer = true; desc.usage.write_transient = true;
    const auto handle = sg_make_buffer(&desc);
    const int before = rejectedAllocations;
    allocationsUntilFailure = 0;
    retireAtNoexceptBoundary(handle);
    allocationsUntilFailure = -1;
    const bool failed = rejectedAllocations > before;
    const bool ok = failed && sg_query_buffer_state(handle) == SG_RESOURCESTATE_VALID;
    // A rejected enqueue published nothing. Explicitly reclaim this test's
    // resource; normal use leaves it to device shutdown on this OOM fallback.
    if (failed) sg_destroy_buffer(handle);
    std::printf("GPU RETIREMENT allocation_failure_contained=%d resource_preserved=%d\n", failed, ok);
    return ok;
}

// #1566: exercise the real guards with the existing windowless GPU backend.
bool raiiPairsProbe() {
    DrawingWindowState drawing;
    auto& window = drawing.context;
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &window;
    window.swapchainTarget.resources().context = sgl_default_context();
    window.acquireSwapchain = dummySwapchain;
    Fbo fbo;
    fbo.allocate(32, 32);
    Shader shader, other;
    bool ok = shader.load(descriptor) && other.load(descriptor);
    auto earlyFbo = [&] { auto f = fbo.scoped(0, 0, 0); return; };
    earlyFbo();
    ok &= !fbo.isActive();
    auto earlyShader = [&] { auto guard = shader.scoped(); return; };
    earlyShader();
    ok &= window.shaderStack.empty();
    auto points = [] { vertex(4, 4); vertex(20, 4); vertex(20, 20); };
    noFill();
    for (bool stroke : {false, true}) {
        if (stroke) beginStroke(); else beginShape();
        points();
        int start = sgl_num_vertices();
        if (stroke) endStroke(true); else endShape(true);
        const int expected = sgl_num_vertices() - start;
        start = sgl_num_vertices();
        auto early = [&] {
            if (stroke) { auto guard = scopedStroke(true); points(); return; }
            auto guard = scopedShape(true);
            points();
            return;
        };
        early();
        ok &= !window.shapeStarted && !window.strokeStarted && expected > 0 &&
              sgl_num_vertices() - start == expected;
    }
    int warnings = 0;
    std::string warning;
    auto listener = getLogger().onLog.listen([&](LogEventArgs& event) {
        if (event.level == LogLevel::Warning) { ++warnings; warning = event.message; }
    });
    { auto guard = fbo.scoped(); fbo.end(); }
    ok &= !fbo.isActive();
    { auto guard = shader.scoped(); shader.end(); }
    ok &= window.shaderStack.empty();
    int count = 0;
    {
        auto guard = scopedShape();
        points();
        const int start = sgl_num_vertices();
        endShape();
        count = sgl_num_vertices();
        ok &= count > start;
    }
    ok &= !window.shapeStarted && sgl_num_vertices() == count;
    {
        auto guard = scopedStroke();
        points();
        const int start = sgl_num_vertices();
        endStroke();
        count = sgl_num_vertices();
        ok &= count > start;
    }
    ok &= !window.strokeStarted && sgl_num_vertices() == count && warnings == 0;
    { auto guard = shader.scoped(); shader.end(); other.begin(); }
    ok &= warnings == 1 && warning.find("end() called on wrong shader") != std::string::npos &&
          window.shaderStack.size() == 1 && window.shaderStack.back() == &other;
    other.end();
    ok &= window.shaderStack.empty();
    fill();
    window.swapchainTarget.endPass();
    sg_commit();
    sgl_tc_context_reset(sgl_default_context());
    internal::currentWindowCtx() = previous;
    std::printf("RAII PAIRS early_return_close_manual_end_expected_warning=%d\n", ok);
    return ok;
}

}
int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "--native-allocation-check") == 0) {
#ifdef TC_SHADOW_EGL_TEST
        const auto executable = fs::read_symlink("/proc/self/exe").parent_path() / "shadowAllocationGl";
        execl(executable.c_str(), executable.c_str(), static_cast<char*>(nullptr));
        std::perror("shadowAllocationGl exec");
        return 2;
#else
        std::puts("SKIP: surfaceless shadow check requires EGL development files");
        return 0;
#endif
    }
    sg_desc desc = {};
    // Multiple independent windows warm caches in this one process.
    desc.pipeline_pool_size = 2048;
    desc.environment.defaults.color_format = SG_PIXELFORMAT_RGBA8;
    desc.environment.defaults.depth_format = SG_PIXELFORMAT_DEPTH_STENCIL;
    desc.environment.defaults.sample_count = 1;
    sg_setup(&desc);
    sgl_desc_t gl = {}; gl.pipeline_pool_size = 256; sgl_setup(&gl);
    const bool bitmapLines = bitmapLineVertices::run() == 0;
    if (argc == 2 && std::strcmp(argv[1], "--bitmap-line-vertices") == 0) {
        sgl_shutdown();
        sg_shutdown();
        return bitmapLines ? 0 : 1;
    }
    DrawingWindowState rootFixture;
    auto& fixture = rootFixture.context;
    renderFixture = &fixture;
    internal::currentWindowCtx() = &fixture;
    const bool retirementFailure = retirementFailureProbe();
    if (!retirementFailure) return 1;
    if (!lateShader.load(descriptor)) return 1;
    sg_trace_hooks hooks = {}; hooks.draw = drawn; hooks.begin_pass = began; hooks.commit = committed; hooks.apply_pipeline = applied;
    hooks.apply_viewport = viewportApplied; hooks.apply_scissor_rect = scissorApplied; sg_install_trace_hooks(&hooks);
    if (!raiiPairsProbe()) return 1;
    internal::currentWindowCtx() = &fixture;
    const bool shaderTextureDraws = shaderTextureDrawProbe();
    if (argc == 2 && std::strcmp(argv[1], "--shader-texture") == 0)
        return shaderTextureDraws ? 0 : 1;
    const bool textureUploads = textureUploadLayoutProbe();
    const bool closedWindows = closedWindowContextProbe();
    if (argc > 1 && std::strcmp(argv[1],"--closed-window") == 0) return closedWindows ? 0 : 1;
    const bool targetStacks = targetStackDispatchChecks();
    bool teardown = true;
    for (bool explicitTeardown : {false,true}) for (bool otherCurrent : {false,true})
        teardown &= teardownProbe(explicitTeardown,otherCurrent);
    if (argc > 1 && std::strcmp(argv[1],"--teardown") == 0) return teardown ? 0 : 1;
    const bool inherited = inheritedPipelineProbe();
    const bool replay = replayFailureProbe(false) && replayFailureProbe(true);
    const bool normal = probe(false);
    const bool flushed = probe(true);
    const bool failedLease = leaseFailureProbe();
    const bool stores = storePolicyProbe();
    const bool pipelines = pipelineGenerationProbe();
    const bool recipes = recipeSelectionProbe();
    const bool lazyResize = lazyResizeProbe();
    const bool tickRestore = windowTickRestoreProbe();
    const bool interleaved = interleavedRewindProbe(false) && interleavedRewindProbe(true);
    const bool parity = noDrawParityProbe(false,true) && noDrawParityProbe(true,true) && noDrawParityProbe(false,false);
    const bool rawKinds = rawKindsLifetimeProbe();
    const bool parking = parkedWindowProbe(false) && parkedWindowProbe(true);
    const bool shadowOwnership = shadowOwnershipProbe();
    const bool shadowReplay = shadowReplayDrawingStateProbe();
    const bool shadowParking = parkedShadowProbe();
    const bool capturePhase = synchronousCapturePhaseProbe(false) && synchronousCapturePhaseProbe(true);
    const bool foreignTeardown = foreignTeardownReplayFailureProbe();
    const bool retirement = resourceRetirementProbe();
    const bool growth = growthFailureProbe();
    const bool overflowWarning = overflowWarningProbe();
    const bool rawFailure = rawFailureProbe();
    bool resizeBeforeDraw = true;
    for (float dpi : {1.0f, 2.0f}) for (bool pixelPerfect : {false, true}) for (float fov : {0.0f, TAU / 6})
        resizeBeforeDraw &= resizeBeforeDrawProbe(dpi, pixelPerfect, fov);
    for (int scenario = 0; scenario < 13; ++scenario) resizeBeforeDraw &= resizeSelectedStateProbe(scenario);
    for (bool resize : {false, true}) for (bool camera : {false, true})
        resizeBeforeDraw &= resizeAppDispatchProbe(resize, camera);
    for (bool resize : {false, true}) for (bool selected : {false, true})
        resizeBeforeDraw &= resizeOpenShaderProbe(resize, selected);
    for (int mode = 0; mode < 3; ++mode) resizeBeforeDraw &= openFboAtDrawProbe(mode);
    bool scissorLogical = true;
    for (float dpi : {1.0f, 2.0f, 1.5f}) for (bool pixelPerfect : {false, true})
        scissorLogical &= scissorLogicalProbe(dpi, pixelPerfect);
    const bool destruction = activeDestructionProbe();
    for (float fov : {0.0f, TAU / 6}) for (bool pending : {false, true}) for (bool resize : {false, true})
        resizeBeforeDraw &= resizeBoundTextureProbe(fov, pending, resize);
    for (int mode = 0; mode < 3; ++mode) for (bool resize : {false, true}) for (int selection = 0; selection < 4; ++selection)
        resizeBeforeDraw &= resizeEarlyAcquireProbe(mode, resize, selection);
    // Last: it shuts the device down and re-creates it.
    const bool strokeStyles = strokeStyleProbe();
    const bool curveRollback = curveRollbackProbe();
    const bool retirementRestart = retirementRestartProbe();
    const bool shadowRestart = shadowDeviceRestartProbe();
    const int result=bitmapLines && shaderTextureDraws && textureUploads && strokeStyles && curveRollback && retirementRestart && closedWindows && targetStacks && shadowReplay && shadowRestart && teardown && inherited && replay && normal && flushed && failedLease && stores && pipelines && recipes && lazyResize && tickRestore && interleaved && parity && rawKinds && parking && shadowOwnership && shadowParking && capturePhase && foreignTeardown && retirement && growth && overflowWarning && rawFailure && resizeBeforeDraw && scissorLogical && destruction ? 0 : 1;
    return result;
}
#else
#include <cstdio>
int main() {
    std::puts("SKIP: ELF dummy-backend override probe runs on Linux; use renderPassStack --gpu-check on this backend");
    return 0;
}
#endif
