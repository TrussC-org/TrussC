// #1830: scalar Z tweens preserve the other Euler components.
#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcWindowTest.h"
#include <cstdio>

using namespace tc;
namespace {
int failures = 0;
void check(const char* label, bool ok) {
    std::printf("%s: %s\n", label, ok ? "PASS" : "FAIL");
    if (!ok) ++failures;
}
bool approxEq(float a, float b) { return std::abs(a - b) < 0.0001f; }
bool sameMatrix(const Mat4& a, const Mat4& b) {
    for (int i = 0; i < 16; ++i) if (!approxEq(a.m[i], b.m[i])) return false;
    return true;
}
class StepTween : public TweenMod {
public:
    using TweenMod::earlyUpdate;
};
void step(StepTween& tween, double dt) {
    auto& ctx = internal::currentWindowContext();
    const double saved = ctx.updateDeltaTime;
    ctx.updateDeltaTime = dt;
    tween.earlyUpdate();
    ctx.updateDeltaTime = saved;
}
void checkEuler(const Node& node, float z) {
    const Vec3 e = node.getEuler();
    check("X/Y preserved and Z interpolated", approxEq(e.x, 0.5f) &&
          approxEq(e.y, 0.3f) && approxEq(e.z, z));
}
void testAxes() {
    for (int method = 0; method < 4; ++method) {
        Node node;
        node.setEuler(0.5f, 0.3f, 0.2f);
        auto tween = node.addMod<StepTween>();
        if (method == 0) tween->rotateTo(0.8f);
        if (method == 1) tween->rotateZTo(0.8f);
        if (method == 2) tween->rotateBy(0.6f);
        if (method == 3) tween->rotateZBy(0.6f);
        tween->duration(1).ease(EaseType::Linear).start();
        step(*tween, 0); checkEuler(node, 0.2f);
        step(*tween, 0.5); checkEuler(node, 0.5f);
        step(*tween, 0.5); checkEuler(node, 0.8f);
        check("completed at endpoint", tween->isComplete());
        if (method >= 2) {
            tween->start(); // The next relative tween reads the previous endpoint.
            step(*tween, 0); checkEuler(node, 0.8f);
            step(*tween, 0.5); checkEuler(node, 1.1f);
            step(*tween, 0.5); checkEuler(node, 1.4f);
        }
    }
}
void testZOnly() {
    for (int method = 0; method < 3; ++method) {
        Node node, legacy;
        node.setRot(-0.4f);
        const float from = node.getRot();
        auto tween = node.addMod<StepTween>();
        if (method == 0) tween->rotateTo(2 * TAU);
        if (method == 1) tween->rotateZTo(2 * TAU);
        if (method == 2) tween->rotateBy(2 * TAU - from);
        tween->duration(1).ease(EaseType::Linear).start();
        for (int frame = 0; frame <= 16; ++frame) {
            step(*tween, frame == 0 ? 0 : 1.0 / 16);
            const float current = from + (2 * TAU - from) * (float(frame) / 16);
            legacy.setRot(current);
            check("Z-only matches legacy every frame through multiple turns",
                  node.getQuaternion() == legacy.getQuaternion() && node.getRot() == legacy.getRot());
        }
    }
}
void testQuaternionAndChaining() {
    for (float pitch : {QUARTER_TAU - 0.02f, QUARTER_TAU - 0.001f, QUARTER_TAU}) {
        Node node, expected;
        node.setQuaternion(Quaternion::fromEuler(pitch, 0.3f, 0.7f));
        expected.setQuaternion(node.getQuaternion());
        const float from = node.getRot();
        auto tween = node.addMod<StepTween>();
        tween->rotateTo(0.8f).duration(1).ease(EaseType::Linear).start();
        for (int frame = 0; frame <= 2; ++frame) {
            Vec3 e = expected.getEuler();
            e.z = from + (0.8f - from) * (float(frame) / 2);
            expected.setEuler(e);
            step(*tween, frame == 0 ? 0 : 0.5);
            check("quaternion near gimbal lock follows the existing Euler-axis rule",
                  sameMatrix(node.getQuaternion().toMatrix(), expected.getQuaternion().toMatrix()));
        }
    }
    Node node, expected;
    node.setEuler(0.5f, 0.3f, 0.2f);
    auto tween = node.addMod<StepTween>();
    tween->rotateFrom(0.4f).rotateTo(1.0f).rotateXTo(0.9f).rotateYTo(0.7f)
        .duration(1).ease(EaseType::Linear).start();
    step(*tween, 0.5);
    expected.setEuler(0.7f, 0.5f, 0.7f);
    check("explicit Z start and simultaneous X/Y tweens", sameMatrix(node.getQuaternion().toMatrix(), expected.getQuaternion().toMatrix()));
    const auto target = Quaternion::fromEuler(-0.2f, 0.4f, -0.6f);
    tween->rotateTo(target).start();
    step(*tween, 1);
    check("quaternion tween still overrides Euler tweens", sameMatrix(node.getQuaternion().toMatrix(), target.toMatrix()));
}
}
TC_CORE_TEST_MAIN() {
    tcCoreTest::WindowFixture fixture;
    testAxes();
    testZOnly();
    testQuaternionAndChaining();
    return failures ? 1 : 0;
}
