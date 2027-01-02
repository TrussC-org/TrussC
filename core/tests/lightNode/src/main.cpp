#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include <functional>
#include <limits>
#include <stdexcept>
#include <type_traits>
using namespace tc;
namespace {
int failures = 0;
void check(const char* label, bool ok) {
    std::printf("%s lightNode: %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) ++failures;
}
bool approxEq(float a, float b) { return std::abs(a - b) < 0.0001f; }
bool same(Vec3 a, Vec3 b) { return (a - b).length() < 0.0001f; }
struct Driver : Scene3D { using Scene3D::drawChildren; };
struct Probe : Node {
    std::function<void()> action;
    void draw() override { if (action) action(); }
};
std::shared_ptr<CameraNode> camera() {
    auto result = std::make_shared<CameraNode>();
    result->disableClear();
    return result;
}
static_assert(std::is_same_v<decltype(std::declval<LightNode>().setIntensity(1)), LightNode&>);
void runChecks() {
    Window fixture;
    internal::WindowRequestAccess::bindForTests(fixture, 2172);
    auto* previous = internal::currentWindowCtx();
    auto& ctx = internal::WindowRequestAccess::context(fixture);
    internal::currentWindowCtx() = &ctx;
    ctx.swapchainTarget.width = ctx.fbWidth = 128;
    ctx.swapchainTarget.height = ctx.fbHeight = 64;
    ctx.dpiScale = 1;
    // Slot ownership survives list edits and cannot leak to another light at
    // the same active-list index. Destruction invalidates every association.
    {
        auto owner = std::make_unique<Light>();
        owner->enableShadow();
        Light sibling;
        sibling.enableShadow();
        ctx.shadow.lightOwner[0] = owner.get();
        ctx.shadow.count = 1;
        auto packed = internal::enabledPbrLights(std::vector<Light*>{&sibling});
        check("sibling index reuse cannot borrow another light's map",
            internal::pbrShadowLightIndex(packed, ctx.shadow.lightOwner[0]) == -1);
        packed = internal::enabledPbrLights(std::vector<Light*>{&sibling, owner.get()});
        check("owner follows reordered registration",
            internal::pbrShadowLightIndex(packed, ctx.shadow.lightOwner[0]) == 1);
        owner.reset();
        check("destroyed owner invalidates slot", ctx.shadow.lightOwner[0] == nullptr &&
            internal::pbrShadowLightIndex(packed, ctx.shadow.lightOwner[0]) == -1);
        ctx.shadow.count = 0;
    }
    auto scene = std::make_shared<Driver>();
    scene->addCamera(camera());
    auto probe = std::make_shared<Probe>();
    auto rig = std::make_shared<Node>();
    auto light = std::make_shared<LightNode>();
    scene->addChild(probe); // A mesh before its light still receives the light.
    scene->addChild(rig);
    rig->addChild(light);
    Light captured;
    int draws = 0;
    probe->action = [&] {
        ++draws;
        check("automatic collection before draw", getNumLights() == 1);
        if (getNumLights()) captured = *ctx.activeLights.back();
    };
    scene->drawChildren();
    check("default forward and restored list", same(captured.getDirection(), Vec3(0, 0, -1)) && getNumLights() == 0);
    light->setPoint(1, 2, 3);
    rig->setPos(10, 20, 30); rig->setScale(2, 3, 4); rig->setEuler(0, TAU / 4, 0);
    scene->setPos(900, 800, 700); scene->setScale(0);
    scene->drawChildren();
    check("parent translation rotation scale; Scene3D resets origin", same(captured.getPos(), Vec3(22, 26, 28)) &&
        same(captured.getDirection(), Vec3(-1, 0, 0)) && captured.getType() == LightType::Point);
    light->setEuler(0.3f, 0.4f, 0.5f);
    scene->drawChildren();
    const auto world = light->getGlobalMatrix();
    check("nonuniform scale normalizes transformed forward", same(captured.getDirection(),
        Vec3(-world.m[2], -world.m[6], -world.m[10]).normalized()) && approxEq(captured.getDirection().length(), 1));
    rig->setPos(0, 0, 0); rig->setScale(1); rig->setQuaternion(Quaternion{});
    for (Vec3 direction : {Vec3(1, -2, -3), Vec3(0, 1, 0), Vec3(0, -1, 0), Vec3(0, 0, 1)}) {
        light->setDirectional(direction);
        check("direction setter writes quaternion", same(light->getQuaternion().rotate(Vec3(0, 0, -1)), direction.normalized()));
        scene->drawChildren();
        check("direction follows node rotation", same(captured.getDirection(), direction.normalized()));
    }
    light->setSpot(Vec3(3, 4, 5), Vec3(0, 0, -1), 0.2f, 0.5f);
    Light expected;
    expected.setSpot(Vec3(3, 4, 5), Vec3(0, 0, -1), 0.2f, 0.5f);
    Texture texture;
    IesProfile ies;
    light->setAmbient(Color(0.1f, 0.2f, 0.3f)).setAmbient(0.2f, 0.3f, 0.4f, 0.5f)
        .setDiffuse(Color(0.2f)).setDiffuse(0.5f, 0.6f, 0.7f)
        .setSpecular(Color(0.3f)).setSpecular(0.8f, 0.7f, 0.6f)
        .setIntensity(3).setAttenuation(1, 2, 3).setProjectionTexture(&texture)
        .setLensShift(0.1f, -0.2f).setProjectorAspect(2).setIesProfile(&ies).disable();
    scene->drawChildren();
    check("setter parity colors intensity attenuation", captured.getAmbient() == Color(0.2f, 0.3f, 0.4f, 0.5f) &&
        captured.getDiffuse() == Color(0.5f, 0.6f, 0.7f) && captured.getSpecular() == Color(0.8f, 0.7f, 0.6f) &&
        captured.getIntensity() == 3 && captured.getConstantAttenuation() == 1 && captured.getLinearAttenuation() == 2 &&
        captured.getQuadraticAttenuation() == 3 && !captured.isEnabled());
    check("setter parity spot projector IES", same(captured.getPos(), expected.getPos()) &&
        captured.getSpotInnerCos() == expected.getSpotInnerCos() && captured.getSpotOuterCos() == expected.getSpotOuterCos() &&
        captured.getProjectionTexture() == &texture && captured.getLensShiftX() == 0.1f && captured.getLensShiftY() == -0.2f &&
        captured.getProjectorAspect() == 2 && captured.getIesProfile() == &ies);
    light->setSpot(Vec3(0, 0, 0), Vec3(0, 0, -1));
    light->setProjectorAspect(1);
    scene->drawChildren();
    const Mat4 unrolled = captured.computeProjectorViewProj();
    light->setRot(TAU / 4);
    scene->drawChildren();
    const Mat4 rolled = captured.computeProjectorViewProj();
    check("projector roll follows Node rotation", unrolled.m[0] > 0 && approxEq(rolled.m[0], 0) && rolled.m[1] > 0);
    light->setPos(3, 4, 5);
    light->enable().setProjectionTexture(nullptr).setIesProfile(nullptr);
    light->setSpot(0.1f, 0.4f); // Type and cone only: preserves Node pose.
    light->setEuler(0, TAU / 4, 0);
    scene->drawChildren();
    check("enable, type-only cone, later Node rotation", captured.isEnabled() &&
        same(captured.getDirection(), Vec3(-1, 0, 0)) && same(captured.getPos(), Vec3(3, 4, 5)) &&
        approxEq(captured.getSpotInnerCos(), std::cos(0.1f)));
    light->setPoint(); light->setDirectional(); light->setSpot(); light->setSpot(1, 2, 3, 0, -1, 0);
    scene->drawChildren();
    check("scalar spot overload", same(captured.getPos(), Vec3(1, 2, 3)) && same(captured.getDirection(), Vec3(0, -1, 0)));
    probe->action = [&] { check("pruned subtree", getNumLights() == 0); };
    rig->setActive(false); scene->drawChildren(); rig->setActive(true);
    rig->setVisible(false); scene->drawChildren(); rig->setVisible(true);
    rig->removeChild(light); scene->drawChildren();
    scene->addChild(light);
    probe->action = [&] { check("reparented light", getNumLights() == 1); };
    scene->drawChildren();
    int invalidWarnings = 0;
    int overflowWarnings = 0;
    auto listener = getLogger().onLog.listen([&](const LogEventArgs& e) {
        if (e.message.find("invalid light pose") != std::string::npos) ++invalidWarnings;
        if (e.message.find("Scene3D") != std::string::npos && e.message.find("8 lights") != std::string::npos) ++overflowWarnings;
    });
    probe->action = [&] { check("invalid pose omitted", getNumLights() == 0); };
    light->setX(std::numeric_limits<float>::quiet_NaN()); scene->drawChildren(); scene->drawChildren();
    light->setPos(0, 0, 0); light->setScale(0); scene->drawChildren();
    check("invalid warning once per node", invalidWarnings == 1);
    light->setScale(1);
    Light outside;
    addLight(outside);
    auto nested = std::make_shared<Driver>(); nested->addCamera(camera());
    auto innerLight = std::make_shared<LightNode>(); nested->addChild(innerLight);
    auto innerProbe = std::make_shared<Probe>(); nested->addChild(innerProbe);
    scene->addChild(nested);
    probe->action = [&] { check("outer stops before nested", getNumLights() == 2 && ctx.activeLights.front() == &outside); };
    innerProbe->action = [&] { check("nested inherits outer and adds own light", getNumLights() == 3 && ctx.activeLights.front() == &outside); };
    scene->drawChildren();
    check("nested and outer restoration", ctx.activeLights == std::vector<Light*>({&outside}));
    scene->removeChild(nested);
    // A collected snapshot remains unchanged in both cameras, even if draw edits the descriptor.
    scene->addCamera(camera());
    int pass = 0;
    light->setIntensity(2);
    probe->action = [&] {
        ++pass;
        check("same snapshot in both cameras", getNumLights() == 2 && ctx.activeLights.back()->getIntensity() == 2);
        light->setIntensity(9);
        clearLights();
    };
    scene->drawChildren();
    check("two cameras restore entering list", pass == 2 && ctx.activeLights == std::vector<Light*>({&outside}));
    probe->action = [&] { check("draw edit is read on next traversal", ctx.activeLights.back()->getIntensity() == 9); };
    scene->drawChildren();
    // Disabled lights occupy slots. Outside lights precede tree order.
    std::vector<std::shared_ptr<LightNode>> extra;
    for (int i = 0; i < 7; ++i) {
        auto node = std::make_shared<LightNode>(); node->setIntensity(float(i + 10)).disable();
        scene->addChild(node); extra.push_back(node);
    }
    probe->action = [&] {
        check("first eight including outside and disabled slots", getNumLights() == 8 && ctx.activeLights.front() == &outside &&
            ctx.activeLights.back()->getIntensity() == 15 && !ctx.activeLights.back()->isEnabled());
    };
    scene->drawChildren(); scene->drawChildren();
    check("one overflow warning per scene lifetime", overflowWarnings == 1);
    scene->removeChild(extra.back()); extra.pop_back(); scene->drawChildren();
    check("eight does not add warnings", overflowWarnings == 1);
    Light replacement;
    probe->action = [&] { clearLights(); addLight(replacement); };
    scene->drawChildren();
    check("restore after clear and replace", ctx.activeLights == std::vector<Light*>({&outside}));
    auto doomed = std::make_unique<Light>(); addLight(*doomed);
    probe->action = [&] { doomed.reset(); throw std::runtime_error("test unwind"); };
    try { scene->drawChildren(); } catch (const std::runtime_error&) {}
    check("unwind never restores destroyed light", ctx.activeLights == std::vector<Light*>({&outside}) && ctx.savedLightLists == nullptr);
    // Destroy a light while the list is cleared inside nested saved scopes.
    auto owner = std::make_unique<Light>(); addLight(*owner);
    {
        internal::ScopedLightList outer(ctx);
        clearLights();
        internal::ScopedLightList inner(ctx);
        owner.reset();
    }
    check("destroy scrubs every saved scope", ctx.activeLights == std::vector<Light*>({&outside}));
    clearLights();
    auto lifetimeScene = std::make_shared<Driver>();
    lifetimeScene->addCamera(camera()); lifetimeScene->addCamera(camera());
    auto retained = std::make_shared<LightNode>();
    std::weak_ptr<LightNode> alive = retained;
    auto removal = std::make_shared<Probe>();
    lifetimeScene->addChild(removal); lifetimeScene->addChild(retained);
    removal->action = [&] {
        if (retained) { lifetimeScene->removeChild(retained); retained.reset(); }
        check("removed light retained through both camera passes", !alive.expired() && getNumLights() == 1);
    };
    lifetimeScene->drawChildren();
    check("collected light released after traversal", alive.expired() && getNumLights() == 0);
    auto skippedScene = std::make_shared<Driver>();
    auto invalidCamera = camera(); invalidCamera->setScale(0);
    skippedScene->addCamera(invalidCamera);
    skippedScene->addChild(std::make_shared<LightNode>());
    addLight(outside);
    skippedScene->drawChildren();
    check("skipped camera restores entering list", ctx.activeLights == std::vector<Light*>({&outside}) && ctx.savedLightLists == nullptr);
    clearLights();
    // Each window retains its own entering list and saved-scope chain.
    Window otherFixture;
    internal::WindowRequestAccess::bindForTests(otherFixture, 2173);
    auto& otherCtx = internal::WindowRequestAccess::context(otherFixture);
    Light otherLight;
    {
        internal::ScopedLightList saved(ctx);
        internal::currentWindowCtx() = &otherCtx;
        addLight(otherLight);
        check("independent window light state", otherCtx.activeLights == std::vector<Light*>({&otherLight}) &&
            otherCtx.savedLightLists == nullptr && ctx.savedLightLists != nullptr);
        clearLights();
        internal::currentWindowCtx() = &ctx;
    }
    auto empty = std::make_shared<Driver>();
    empty->addChild(light); empty->drawChildren();
    check("no-camera and unattached lights do nothing", getNumLights() == 0);
    internal::currentWindowCtx() = previous;
}
}
TC_CORE_TEST_MAIN() { runChecks(); return failures ? 1 : 0; }
