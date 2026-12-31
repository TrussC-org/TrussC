#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include <limits>
#include <type_traits>
using namespace tc;
namespace {
int failures = 0;
void check(const char* label, bool ok) {
    std::printf("%s cameraNode: %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) ++failures;
}
bool approxEq(float a, float b) { return std::abs(a - b) < 0.001f; }
bool sameRect(const Rect& a, const Rect& b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}
bool same(const Mat4& a, const Mat4& b) {
    for (int i = 0; i < 16; ++i) if (!approxEq(a.m[i], b.m[i])) return false;
    return true;
}
static_assert(!std::is_copy_constructible_v<CameraViewScope> && !std::is_move_constructible_v<CameraViewScope>);
static_assert(!std::is_convertible_v<CameraViewScope, bool>);
void cpuChecks() {
    Window fixture;
    internal::WindowRequestAccess::bindForTests(fixture, 1881);
    auto& window = internal::WindowRequestAccess::context(fixture);
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &window;
    auto& target = window.swapchainTarget;
    target.width = window.fbWidth = 600; target.height = window.fbHeight = 400;
    window.dpiScale = 1;
    auto rig = std::make_shared<Node>();
    auto camera = std::make_shared<CameraNode>();
    rig->addChild(camera);
    const CameraNode& settings = *camera;
    check("default getters", approxEq(settings.getFov(), TAU / 8) && approxEq(settings.getFovDeg(), 45) &&
        approxEq(settings.getNearClip(), 0.1f) && settings.getFarClip() == 10000 && !settings.isOrtho() &&
        settings.getOrthoHeight() == 2 && settings.isClearEnabled() && !settings.hasFbo() &&
        settings.getClearColor() == Color(0, 0, 0, 0) && sameRect(settings.getViewportNormalized(), Rect(0, 0, 1, 1)));
    camera->setClearColor(Color(0.1f, 0.2f, 0.3f, 0.4f));
    camera->disableClear();
    check("clear getters", settings.getClearColor() == Color(0.1f, 0.2f, 0.3f, 0.4f) && !settings.isClearEnabled());
    camera->enableClear();
    check("clear reenabled", settings.isClearEnabled());
    bool drew = false;
    if (auto view = camera->scopedView()) { drew = view.active(); }
    check("one-line scope condition", drew);
    rig->setPos(10, 20, 30); rig->setScale(2, 3, 4);
    camera->setPos(0, 0, 10);
    setViewport(Rect(15, 25, 100, 80));
    target.currentScissor = {16, 26, 20, 20, true};
    target.camera.cameraPosition = Vec3(1, 2, 3);
    const auto savedCamera = target.camera;
    const auto savedViewport = target.viewport;
    const auto savedScissor = target.currentScissor;
    const auto savedPipeline = target.selectedPipeline;
    const auto savedMatrix = target.currentMatrix;
    const auto savedColor = getColor();
    {
        auto pass = camera->scopedView();
        check("pose scope active", pass.active());
        check("transformed eye for lighting", getCameraPos() == Vec3(10, 20, 70));
        check("parent scale does not scale view basis", approxEq(getViewMatrix().m[0], 1) && approxEq(getViewMatrix().m[5], 1));
        check("default lens and full destination override inherited viewport", same(getProjectionMatrix(),
            internal::toBackendClip(Mat4::perspective(TAU / 8, 1.5f, 0.1f, 10000))) && target.viewport.x == 0 && target.viewport.w == 600);
        check("identity model and enabled depth", same(target.currentMatrix, Mat4{}) && target.depthTestEnabled);
        setColor(0, 1, 0); translate(1, 2, 3); pushViewport(Rect(1, 2, 3, 4));
    }
    check("restore camera pointer, matrices, lighting", target.camera.currentCameraContext == savedCamera.currentCameraContext &&
        same(getViewMatrix(), savedCamera.currentViewMatrix) && same(getProjectionMatrix(), savedCamera.currentProjectionMatrix) && getCameraPos() == Vec3(1, 2, 3));
    check("restore viewport scissor depth model style pipeline and leaked push", target.viewport.x == savedViewport.x && target.viewport.w == savedViewport.w &&
        target.currentScissor.x == savedScissor.x && target.currentScissor.w == savedScissor.w && !target.depthTestEnabled &&
        same(target.currentMatrix, savedMatrix) && getColor() == savedColor && target.selectedPipeline == savedPipeline && target.viewportStack.empty());
    camera->setViewportNormalized(Rect(0.5f, 0, 0.5f, 1));
    camera->setOrtho(80, 1, 200);
    camera->setFovDeg(60); // Does not switch from ortho.
    check("ortho and stored fov getters", settings.isOrtho() && settings.getOrthoHeight() == 80 &&
        approxEq(settings.getFov(), TAU / 6) && approxEq(settings.getFovDeg(), 60) &&
        settings.getNearClip() == 1 && settings.getFarClip() == 200 &&
        sameRect(settings.getViewportNormalized(), Rect(0.5f, 0, 0.5f, 1)));
    rig->setPos(30, 40, 50);
    {
        auto pass = camera->scopedView();
        check("moving parent updates pose", getCameraPos() == Vec3(30, 40, 90));
        check("split aspect and independent ortho height", approxEq(getProjectionMatrix().m[0], 1.0f / 30) && approxEq(getProjectionMatrix().m[5], 1.0f / 40));
        check("split destination-relative origin", target.viewport.x == 300 && target.viewport.w == 300);
    }
    rig->setQuaternion(Quaternion::fromAxisAngle(Vec3(0, 1, 0), TAU / 4));
    {
        auto pass = camera->scopedView();
        const Vec3 forward = getViewMatrix() * (getCameraPos() + Vec3(-1, 0, 0));
        check("parent rotation supplies direction", approxEq(forward.x, 0) && approxEq(forward.y, 0) && approxEq(forward.z, -1));
    }
    // Off-center frustum: world origin projects to x=200 in this half viewport.
    rig->setPos(0, 0, 0); rig->setScale(1); rig->setQuaternion(Quaternion{});
    camera->setViewportNormalized(Rect(0, 0, 1, 1));
    const Mat4 shifted = Mat4::frustum(-1, 2, -1, 1, 1, 100);
    camera->setMatrices(Mat4{}, Mat4{});
    camera->setProjection(shifted); // Also exits direct mode.
    for (int convention : {0, 1}) {
        internal::clipZOverrideForTests() = convention;
        camera->useNodePose();
        auto pass = camera->scopedView();
        check("supplied lens and node lighting eye", pass.active() && getCameraPos() == Vec3(0, 0, 10) &&
            same(getProjectionMatrix(), internal::toBackendClip(shifted)));
        const auto context = target.camera.currentCameraContext;
        const auto screen = context->worldToScreen(Vec3(0, 0, 0));
        const Ray ray = context->screenPointToRay(screen.x, screen.y);
        const Vec3 hit = ray.at(-ray.origin.z / ray.direction.z);
        check("shifted screen-to-world picking ray", approxEq(screen.x, 200) && hit.length() < 0.001f);
    }
    internal::clipZOverrideForTests() = -1;
    rig->setPos(3, 0, 0);
    {
        auto pass = camera->scopedView();
        check("supplied lens follows parent pose", pass.active() && approxEq(getViewMatrix().m[3], -3) &&
            getCameraPos() == Vec3(3, 0, 10));
    }
    camera->setProjection(Mat4::scale(0));
    Mat4 badProjection; badProjection.m[0] = std::numeric_limits<float>::quiet_NaN();
    camera->setProjection(badProjection); camera->setFov(0);
    {
        auto pass = camera->scopedView();
        check("invalid projection or lens retains supplied lens", pass.active() &&
            same(getProjectionMatrix(), internal::toBackendClip(shifted)));
    }
    for (int setter = 0; setter < 6; ++setter) {
        camera->setProjection(shifted);
        switch (setter) {
            case 0: camera->setPerspective(TAU / 6, 1, 100); break;
            case 1: camera->setOrtho(80, 1, 100); break;
            case 2: camera->setFov(TAU / 6); break;
            case 3: camera->setFovDeg(60); break;
            case 4: camera->setNearClip(1); break;
            case 5: camera->setFarClip(100); break;
        }
        auto pass = camera->scopedView();
        const Mat4 computed = camera->isOrtho() ? Mat4::ortho(-60, 60, -40, 40, 1, 100)
            : Mat4::perspective(TAU / 6, 1.5f, 1, 100);
        check("last lens setter restores computed lens", pass.active() &&
            same(getProjectionMatrix(), internal::toBackendClip(computed)));
    }
    // Orbit pose and distance updates must preserve an explicitly supplied lens,
    // even when the stored computed lens is orthographic.
    auto* orbit = camera->addMod<OrbitMod>();
    camera->setProjection(shifted);
    orbit->setDistance(20);
    {
        auto pass = camera->scopedView();
        check("OrbitMod preserves supplied projection", pass.active() &&
            same(getProjectionMatrix(), internal::toBackendClip(shifted)));
    }
    camera->removeMod<OrbitMod>();
    camera->setViewportNormalized(Rect(0.5f, 0, 0.5f, 1));
    Mat4 glProjection = Mat4::perspective(TAU / 6, 0.75f, 0.5f, 400);
    const Mat4 directView = Mat4::lookAt(Vec3(5, 6, 7), Vec3(5, 6, 0), Vec3(0, 1, 0));
    camera->setMatrices(directView, glProjection);
    rig->setScale(0); // Direct mode overrides even a degenerate inherited pose.
    for (int convention : {0, 1}) {
        internal::clipZOverrideForTests() = convention;
        {
            auto pass = camera->scopedView();
            check("direct world matrices and derived lighting eye", pass.active() && same(getViewMatrix(), directView) && getCameraPos() == Vec3(5, 6, 7));
            check("GL clip-Z converted exactly once", same(getProjectionMatrix(), internal::toBackendClip(glProjection)));
        }
    }
    internal::clipZOverrideForTests() = -1;
    Mat4 singular = Mat4::scale(0, 1, 1);
    Mat4 nonfinite;
    nonfinite.m[0] = std::numeric_limits<float>::infinity();
    camera->setMatrices(singular, glProjection); camera->setMatrices(directView, singular);
    camera->setMatrices(nonfinite, glProjection); camera->setMatrices(directView, nonfinite);
    {
        auto pass = camera->scopedView();
        check("invalid matrices retain previous settings", pass.active() && same(getViewMatrix(), directView));
    }
    camera->useNodePose();
    {
        auto pass = camera->scopedView();
        check("degenerate inherited pose skipped without touching parent", !pass.active() && target.camera.currentCameraContext == savedCamera.currentCameraContext);
    }
    rig->setScale(1); rig->setQuaternion(Quaternion{});
    camera->setPerspective(TAU / 8, 0.1f, 10000);
    camera->setFov(0); camera->setFov(std::numeric_limits<float>::quiet_NaN());
    camera->setNearClip(0); camera->setFarClip(0.1f);
    camera->setPerspective(TAU, 1, 2); camera->setOrtho(0, 1, 2);
    camera->setViewportNormalized(Rect(0, 0, 0, 1));
    camera->setViewportNormalized(Rect(0.5f, 0, 1, 1));
    {
        auto pass = camera->scopedView();
        check("invalid lens and viewport retain last valid settings", pass.active() && same(getProjectionMatrix(),
            internal::toBackendClip(Mat4::perspective(TAU / 8, 0.75f, 0.1f, 10000))) && target.viewport.x == 300);
    }
    camera->setFovDeg(60); camera->setNearClip(1); camera->setFarClip(500);
    {
        auto pass = camera->scopedView();
        check("lens setters update stored projection", same(getProjectionMatrix(), internal::toBackendClip(Mat4::perspective(TAU / 6, 0.75f, 1, 500))));
    }
    check("perspective getters after setters and rejected input", !settings.isOrtho() &&
        approxEq(settings.getFov(), TAU / 6) && settings.getNearClip() == 1 && settings.getFarClip() == 500 &&
        sameRect(settings.getViewportNormalized(), Rect(0.5f, 0, 0.5f, 1)));
    // Every boundary must be shared, including odd extents and fractional DPI.
    for (float dpi : {1.0f, 1.25f, 1.3f}) {
        window.dpiScale = dpi;
        for (int extent : {32, 33, 127}) {
            target.width = window.fbWidth = extent;
            target.height = window.fbHeight = extent + 2;
            for (int parts : {2, 3}) for (int y = 0; y < parts; ++y) for (int x = 0; x < parts; ++x) {
                camera->setViewportNormalized(Rect(float(x) / parts, float(y) / parts, 1.0f / parts, 1.0f / parts));
                auto pass = camera->scopedView();
                const int x0 = int(std::round(float(x) / parts * extent));
                const int x1 = int(std::round((float(x) / parts + 1.0f / parts) * extent));
                const int y0 = int(std::round(float(y) / parts * (extent + 2)));
                const int y1 = int(std::round((float(y) / parts + 1.0f / parts) * (extent + 2)));
                const auto& v = target.viewport;
                const auto& sc = target.currentScissor;
                check("rounded pixel edges tile viewport and clear scissor", pass.active() &&
                    v.x == x0 && v.y == y0 && v.w == x1 - x0 && v.h == y1 - y0 &&
                    sc.x == v.x && sc.y == v.y && sc.w == v.w && sc.h == v.h);
            }
        }
    }
    window.dpiScale = 1;
    target.width = window.fbWidth = 600; target.height = window.fbHeight = 400;
    camera->setViewportNormalized(Rect(0.5f, 0, 0.5f, 1));
    int lensWarnings = 0;
    auto lensListener = getLogger().onLog.listen([&](const LogEventArgs& e) {
        if (e.level == LogLevel::Warning && e.message.find("[CameraNode] invalid camera settings") == 0) ++lensWarnings;
    });
    auto retainedLens = [&](const char* label, const Mat4& expected, auto update) {
        const int before = lensWarnings;
        update();
        auto pass = camera->scopedView();
        check(label, pass.active() && same(getProjectionMatrix(), internal::toBackendClip(expected)) && lensWarnings == before + 1);
    };
    const Mat4 working = Mat4::perspective(TAU / 6, 0.75f, 1, 500);
    retainedLens("unusable perspective retains working lens with warning", working, [&] { camera->setPerspective(TAU / 8, 1e20f, 2e20f); });
    retainedLens("unusable ortho retains working lens with warning", working, [&] { camera->setOrtho(std::numeric_limits<float>::denorm_min(), 1, 500); });
    retainedLens("unusable fov retains working lens with warning", working, [&] { camera->setFov(std::numeric_limits<float>::denorm_min()); });
    camera->setPerspective(TAU / 6, 1, 2e20f);
    const Mat4 wideClips = Mat4::perspective(TAU / 6, 0.75f, 1, 2e20f);
    retainedLens("unusable near setter retains working lens with warning", wideClips, [&] { camera->setNearClip(1e20f); });
    camera->setPerspective(TAU / 6, 1e10f, 2e10f);
    const Mat4 largeClips = Mat4::perspective(TAU / 6, 0.75f, 1e10f, 2e10f);
    retainedLens("unusable far setter retains working lens with warning", largeClips, [&] { camera->setFarClip(2e30f); });
    camera->setViewportNormalized(Rect(0, 0, 1, 1));
    camera->setPerspective(TAU / 6, 1, 500);
    retainedLens("destination aspect checked before retaining ortho lens", Mat4::perspective(TAU / 6, 1.5f, 1, 500),
        [&] { camera->setOrtho(3e38f, 1, 500); });
    int warnings = 0;
    auto listener = getLogger().onLog.listen([&](const LogEventArgs& e) {
        if (e.level == LogLevel::Warning && e.message.find("[CameraNode] borrowed Fbo") == 0) ++warnings;
    });
    { Fbo expired; camera->setFbo(expired); check("Fbo selection stored", settings.hasFbo()); }
    check("expired Fbo remains selected until reset", settings.hasFbo());
    for (int i = 0; i < 2; ++i) {
        auto pass = camera->scopedView();
        check("expired Fbo skips without fallback or parent mutation", !pass.active() && target.camera.currentCameraContext == savedCamera.currentCameraContext);
    }
    check("expired warning emitted once", warnings == 1);
    camera->resetFbo();
    check("Fbo selection reset", !settings.hasFbo());
    int zeroWarnings = 0;
    auto zeroListener = getLogger().onLog.listen([&](const LogEventArgs& e) {
        if (e.level == LogLevel::Warning && e.message == "[CameraNode] destination size is 0; pass skipped") ++zeroWarnings;
    });
    target.width = 0;
    bool drewZero = false;
    if (auto view = camera->scopedView()) { drewZero = true; }
    check("zero destination warns and bool skips body", !drewZero && zeroWarnings == 1 &&
        target.camera.currentCameraContext == savedCamera.currentCameraContext && target.viewport.x == savedViewport.x);
    target.width = 600;
    camera->setViewportNormalized(Rect(0, 0, 0.0001f, 1));
    {
        auto view = camera->scopedView();
        check("rounded zero viewport inactive", !view && !view.active() && target.viewport.x == savedViewport.x);
    }
    camera->setViewportNormalized(Rect(0, 0, 1, 1));
    try {
        auto pass = camera->scopedView();
        check("resetFbo selects current destination", pass.active());
        throw 1881;
    } catch (int) {}
    check("exception restores parent", target.camera.currentCameraContext == savedCamera.currentCameraContext && target.viewport.x == savedViewport.x);
    internal::currentWindowCtx() = previous;
}
} // namespace
TC_CORE_TEST_MAIN() { cpuChecks(); return failures ? 1 : 0; }
