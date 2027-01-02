#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include <cstring>
#include <functional>
#include <stdexcept>
#include <type_traits>
using namespace tc;
namespace {
int failures = 0;
bool completed = false;
void check(const char* label, bool ok) {
    std::printf("%s scene3DShadows: %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) ++failures;
}
struct World : Scene3D { using Scene3D::drawChildren; };
struct Root : Node { using Node::drawChildren; };
struct Probe : Node {
    int color = 0, depth = 0, hooks = 0;
    std::function<void()> action;
    void draw() override {
        if (isShadowPass()) ++depth;
        else ++color;
        if (action) action();
    }
    void beginDraw() override { ++hooks; }
};
struct DrawMod : Mod {
    int draws = 0;
    void draw() override { ++draws; }
};
std::shared_ptr<CameraNode> camera() {
    auto view = std::make_shared<CameraNode>();
    view->setPos(0, 0, 100);
    view->setOrtho(64, 1, 200);
    view->disableClear();
    return view;
}
std::shared_ptr<World> world(int cameras = 1) {
    auto scene = std::make_shared<World>();
    for (int i = 0; i < cameras; ++i) scene->addCamera(camera());
    return scene;
}
std::shared_ptr<LightNode> sun(std::shared_ptr<World> scene, int resolution = 64) {
    auto light = std::make_shared<LightNode>();
    light->setDirectional(0.6f, 0, -1).enableShadow(resolution).setShadowArea(Vec3(0), 64);
    scene->addChild(light);
    return light;
}
static_assert(std::is_same_v<decltype(std::declval<LightNode>().enableShadow()), LightNode&>);
static_assert(std::is_same_v<decltype(std::declval<LightNode>().disableShadow()), LightNode&>);
static_assert(std::is_same_v<decltype(std::declval<LightNode>().setShadowBias(1)), LightNode&>);
static_assert(std::is_same_v<decltype(std::declval<LightNode>().setShadowArea(Vec3(0), 1)), LightNode&>);
static_assert(std::is_same_v<decltype(std::declval<LightNode>().setShadowSoftness(1)), LightNode&>);
static_assert(std::is_same_v<decltype(std::declval<LightNode>().setShadowSamples(1)), LightNode&>);
void apiChecks() {
    Light expected;
    LightNode light;
    check("shadow defaults mirror Light", light.isShadowEnabled() == expected.isShadowEnabled() &&
        light.getShadowResolution() == expected.getShadowResolution() && light.getShadowBias() == expected.getShadowBias() &&
        light.getShadowSoftness() == expected.getShadowSoftness() && light.getShadowSamples() == expected.getShadowSamples() &&
        light.getShadowAreaCenter() == expected.getShadowAreaCenter() && light.getShadowAreaRadius() == expected.getShadowAreaRadius());
    light.enableShadow().setShadowBias(0.25f).setShadowArea(Vec3(1, 2, 3), 40).setShadowSoftness(3).setShadowSamples(100);
    check("forwarded settings and samples clamp", light.isShadowEnabled() && light.getShadowResolution() == 1024 &&
        light.getShadowBias() == 0.25f && light.getShadowAreaCenter() == Vec3(1, 2, 3) && light.getShadowAreaRadius() == 40 &&
        light.getShadowSoftness() == 3 && light.getShadowSamples() == 36);
    light.disableShadow().setShadowSamples(0);
    check("disable and lower samples clamp", !light.isShadowEnabled() && light.getShadowSamples() == 1);
    Node node;
    check("default caster", node.isCastShadow());
    node.setCastShadow(false);
    check("caster opt-out", !node.isCastShadow());
    check("outside a pass", !isShadowPass());
}
void zeroShadowChecks() {
    Window fixture;
    internal::WindowRequestAccess::bindForTests(fixture, 2177);
    auto* previous = internal::currentWindowCtx();
    auto& ctx = internal::WindowRequestAccess::context(fixture);
    internal::currentWindowCtx() = &ctx;
    ctx.swapchainTarget.width = ctx.fbWidth = 128;
    ctx.swapchainTarget.height = ctx.fbHeight = 64;
    ctx.dpiScale = 1;
    auto scene = world(2);
    auto probe = std::make_shared<Probe>();
    scene->addChild(probe);
    auto light = std::make_shared<LightNode>();
    scene->addChild(light);
    for (int i = 0; i < 3; ++i) scene->drawChildren();
    check("no shadows means only C color callbacks", probe->color == 6 && probe->depth == 0);
    check("no shadows means zero cache allocations, preparation, replay nodes or storage",
        ctx.shadow.automaticCacheAllocations == 0 && ctx.shadow.automaticScratchAllocations == 0 && ctx.shadow.automaticPreparations == 0 &&
        ctx.shadow.automaticTraversals == 0 && ctx.shadow.automaticNodes == 0 && !ctx.shadow.storage);
    auto bounds = world();
    auto directional = std::make_shared<LightNode>();
    directional->setDirectional(0,0,-1).enableShadow();
    directional->setPos(100,200,300); directional->setScale(3);
    bounds->addChild(directional);
    auto sample = std::make_shared<Probe>(); bounds->addChild(sample);
    sample->action = [&] {
        const auto& resolved = *ctx.activeLights.back();
        Light expected;
        expected.setDirectional(0,0,-1);
        const auto a = resolved.computeShadowViewProj(), b = expected.computeShadowViewProj();
        bool equal = true;
        for (int i = 0; i < 16; ++i) equal &= std::abs(a.m[i] - b.m[i]) < 0.0001f;
        check("directional default area ignores node position and scale",
            equal && resolved.getShadowAreaCenter() == Vec3(0) && resolved.getShadowAreaRadius() == 500);
    };
    bounds->drawChildren();
    internal::currentWindowCtx() = previous;
}
class ShadowApp : public App {
    Fbo canvas_;
    Mesh triangle_;
    Material material_;
    void next() {
        clearLights();
        ++internal::currentWindowContext().resourceTickCount;
    }
    void render(const std::shared_ptr<World>& scene) {
        canvas_.begin(0, 0, 0);
        scene->drawChildren();
        canvas_.end();
    }
    void counters() {
        next();
        auto scene = world(2);
        scene->setPos(900, 800, 700);
        scene->setScale(0);
        auto probe = std::make_shared<Probe>();
        auto mod = probe->addMod<DrawMod>();
        probe->setPos(2, 3, 4);
        scene->addChild(probe);
        auto first = sun(scene);
        auto second = sun(scene);
        second->setIntensity(2);
        std::weak_ptr<LightNode> removedNode = second;
        auto stamp = std::make_shared<CameraContext>();
        probe->setCameraContext(stamp);
        probe->action = [&] {
            if (isShadowPass()) {
                check("replay does not stamp picking cameras", probe->getCameraContext() == stamp);
                check("replay starts at scene identity", getMatrix() * Vec3(0) == Vec3(2, 3, 4));
                check("light snapshot survives drawing edits", getNumLights() == 2 &&
                    internal::currentWindowContext().activeLights.back()->getIntensity() == 2);
                first->disableShadow().setIntensity(9);
                if (second) { scene->removeChild(second); second.reset(); }
            }
            setMaterial(material_);
            triangle_.draw();
            clearMaterial();
        };
        auto& sh = internal::currentWindowContext().shadow;
        const auto preparations = sh.automaticPreparations;
        const auto traversals = sh.automaticTraversals;
        render(scene);
        check("C plus S callbacks and color-only hooks/Mods", probe->color == 2 && probe->depth == 2 && probe->hooks == 2 && mod->draws == 2);
        check("one preparation and S traversals", sh.automaticPreparations == preparations + 1 && sh.automaticTraversals == traversals + 2);
        probe->action = [&] {
            check("same-frame reentry retains light values and lifetime", getNumLights() == 2 &&
                internal::currentWindowContext().activeLights.front()->getIntensity() == 1);
        };
        render(scene);
        check("second entry adds cameras, not shadows", probe->color == 4 && probe->depth == 2 && sh.automaticPreparations == preparations + 1);
        next();
        probe->action = [&] {
            check("draw edits apply next frame", !isShadowPass() && getNumLights() == 1 &&
                internal::currentWindowContext().activeLights.front()->getIntensity() == 9);
            setMaterial(material_);
            triangle_.draw();
            const auto& commands = internal::currentTarget().deferredPbrDraws;
            if (!commands.empty()) {
                const auto& cmd = commands.back().cmd;
                bool stale = false;
                for (int s = 0; s < int(cmd.shared.shadowMapParams[1]); ++s) stale |= cmd.shared.shadowSlotParams[s][0] >= 0;
                check("automatic maps are not reused after disable/removal", !stale);
            }
            clearMaterial();
        };
        render(scene);
        check("removed node lifetime invalidates its snapshot slot", removedNode.expired() && sh.lightOwner[1] == nullptr && sh.lightLifetimeOwner[1] == nullptr);
        check("next-frame disable prevents preparation and replay", probe->color == 6 && probe->depth == 2 && sh.automaticPreparations == preparations + 1);
    }
    void pruning() {
        next();
        auto scene = world();
        sun(scene);
        auto excluded = std::make_shared<Probe>();
        auto child = std::make_shared<Probe>();
        excluded->setCastShadow(false);
        excluded->addChild(child);
        scene->addChild(excluded);
        auto hidden = std::make_shared<Probe>(); hidden->setVisible(false); scene->addChild(hidden);
        auto inactive = std::make_shared<Probe>(); inactive->setActive(false); scene->addChild(inactive);
        auto viewport = std::make_shared<ViewportNode>(); viewport->setSize(16, 16);
        auto viewportProbe = std::make_shared<Probe>(); viewport->addChild(viewportProbe); scene->addChild(viewport);
        auto layer = std::make_shared<LayerNode>(); layer->setSize(16, 16);
        auto layerProbe = std::make_shared<Probe>(); layer->addChild(layerProbe); scene->addChild(layer);
        render(scene);
        check("opt-out only prunes depth subtree", excluded->color == 1 && child->color == 1 && excluded->depth == 0 && child->depth == 0);
        check("hidden/inactive subtrees are not replayed", hidden->color == 0 && hidden->depth == 0 && inactive->color == 0 && inactive->depth == 0);
        check("viewport and layer contents only run in color", viewportProbe->color == 1 && viewportProbe->depth == 0 && layerProbe->color == 1 && layerProbe->depth == 0);
        next();
        auto outer = world(2), inner = world(2);
        sun(outer); sun(inner);
        auto outerProbe = std::make_shared<Probe>(), innerProbe = std::make_shared<Probe>();
        outer->addChild(outerProbe); inner->addChild(innerProbe); outer->addChild(inner);
        render(outer);
        check("nested worlds prepare local maps once and stop parent replay", outerProbe->depth == 1 && outerProbe->color == 2 && innerProbe->depth == 1 && innerProbe->color == 4);
        const auto allocations = internal::currentWindowContext().shadow.automaticCacheAllocations;
        const auto scratchAllocations = internal::currentWindowContext().shadow.automaticScratchAllocations;
        next(); render(outer);
        next(); render(outer);
        check("steady frames reuse shadow caches and traversal storage",
            internal::currentWindowContext().shadow.automaticCacheAllocations == allocations &&
            internal::currentWindowContext().shadow.automaticScratchAllocations == scratchAllocations);
        next();
        auto empty = world(0);
        sun(empty);
        auto skipped = std::make_shared<Probe>(); empty->addChild(skipped);
        const auto preparations = internal::currentWindowContext().shadow.automaticPreparations;
        render(empty);
        check("no-camera scene skips preparation", skipped->color == 0 && skipped->depth == 0 &&
            internal::currentWindowContext().shadow.automaticPreparations == preparations);
    }
    void admission() {
        int overflowWarnings = 0, pointWarnings = 0;
        auto listener = getLogger().onLog.listen([&](const LogEventArgs& event) {
            if (event.message.find("more than 4 shadow passes") != std::string::npos) ++overflowWarnings;
            if (event.message.find("point light shadows not") != std::string::npos) ++pointWarnings;
        });
        next();
        auto scene = world();
        auto probe = std::make_shared<Probe>(); scene->addChild(probe);
        for (int i = 0; i < 5; ++i) sun(scene);
        probe->action = [] { if (!isShadowPass()) check("all five lights still illuminate", getNumLights() == 5); };
        render(scene);
        check("fifth light still illuminates without a fifth pass", probe->color == 1 && probe->depth == 4 && internal::currentWindowContext().shadow.count == 4);
        next();
        render(scene);
        check("overflow warns once across frames", overflowWarnings == 1);
        next();
        auto rejected = world();
        auto point = sun(rejected); point->setPoint();
        auto invalid = sun(rejected, 0);
        auto skipped = std::make_shared<Probe>(); rejected->addChild(skipped);
        const auto traversals = internal::currentWindowContext().shadow.automaticTraversals;
        render(rejected); render(rejected);
        check("unsupported/failed admissions never replay draw", skipped->color == 2 && skipped->depth == 0 &&
            internal::currentWindowContext().shadow.automaticTraversals == traversals);
        next(); render(rejected);
        check("point light warns once across frames", pointWarnings == 1);
        next();
        Light manual;
        manual.setDirectional(0, 0, -1); manual.enableShadow(64);
        addLight(manual);
        beginShadowPass(manual);
        check("manual isShadowPass", isShadowPass());
        canvas_.begin(0,0,0);
        check("child target is not a shadow pass", !isShadowPass());
        canvas_.end();
        check("shadow query resumes with its target", isShadowPass());
        endShadowPass();
        Light invalidManual;
        invalidManual.enableShadow(0); addLight(invalidManual);
        beginShadowPass(invalidManual);
        check("failed admission preserves earlier slots", !isShadowPass() &&
            internal::currentWindowContext().shadow.count == 1 &&
            internal::currentWindowContext().shadow.lightOwner[0] == &manual);
        removeLight(invalidManual);
        auto mixed = world(); sun(mixed);
        auto mixedProbe = std::make_shared<Probe>(); mixed->addChild(mixedProbe);
        render(mixed);
        auto& sh = internal::currentWindowContext().shadow;
        check("manual-before uses first shared slot", sh.count == 2 && sh.lightOwner[0] == &manual && !sh.automatic[0] && sh.automatic[1]);
        manual.enableShadow(256);
        beginShadowPass(manual); endShadowPass();
        check("manual-after growth preserves automatic slot", sh.count == 3 && sh.automatic[1] && sh.lightOwner[2] == &manual && sh.storage->resolution >= 256);
        render(mixed);
        check("growth does not rerun cached callbacks", mixedProbe->depth == 1 && mixedProbe->color == 2);
        beginShadowPass(manual); endShadowPass();
        check("each manual begin still consumes a slot", sh.count == 4 && sh.lightOwner[3] == &manual);
        clearLights();
    }
    void suppressionAndUnwind() {
        next();
        auto scene = world(); sun(scene);
        auto probe = std::make_shared<Probe>(); scene->addChild(probe);
        Mesh points; points.setMode(PrimitiveMode::Points); points.addVertex(0, 0, 0);
        Texture texture;
        texture.allocate(1, 1, 4, TextureUsage::Dynamic);
        probe->action = [&] {
            if (!isShadowPass()) return;
            const int commands = sgl_num_commands();
            drawRect(0, 0, 20, 20);
            drawLine(0, 0, 20, 20);
            drawBitmapString("no depth text", 0, 0);
            texture.draw(0, 0);
            points.draw();
            triangle_.drawWireframe();
            check("non-mesh submissions are suppressed", sgl_num_commands() == commands &&
                internal::currentTarget().deferredShaderDraws.empty() && internal::currentTarget().deferredPbrDraws.empty());
        };
        render(scene);
        next();
        const auto matrixDepth = internal::getDefaultContext().getMatrixStackDepth();
        const auto styleDepth = internal::getDefaultContext().getStyleStackDepth();
        setMaterial(material_);
        auto* target = &internal::currentTarget();
        probe->action = [] { if (isShadowPass()) throw std::runtime_error("depth unwind"); };
        try { scene->drawChildren(); } catch (const std::runtime_error&) {}
        check("exception restores pass, target, light list, material, and stacks", !isShadowPass() &&
            &internal::currentTarget() == target && getNumLights() == 0 && internal::currentWindowContext().currentMaterial == &material_ &&
            internal::getDefaultContext().getMatrixStackDepth() == matrixDepth && internal::getDefaultContext().getStyleStackDepth() == styleDepth);
        clearMaterial();
    }
public:
    void setup() override {
        canvas_.allocate(128, 64);
        triangle_ = createPlane(12, 12);
        material_.setBaseColor(0.5f, 0.5f, 0.5f).setRoughness(1);
    }
    void draw() override {
        counters(); pruning(); admission(); suppressionAndUnwind();
        check("normal pass query restored", !isShadowPass());
        completed = true;
        exitApp();
    }
    void exit() override { clearLights(); clearMaterial(); }
};
}
TC_CORE_TEST_MAIN(int argc, char** argv) {
    apiChecks();
    zeroShadowChecks();
    if (argc < 2 || std::strcmp(argv[1], "--gpu-check") != 0) return failures ? 1 : 0;
    WindowSettings settings;
    settings.setSize(128, 64);
    settings.setHighDpi(false);
    settings.sampleCount = 1;
    return tcCoreTest::runDisplayTest<ShadowApp>(settings, failures, [] { check("completed", completed); });
}
