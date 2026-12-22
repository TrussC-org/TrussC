// #236: radians are canonical; explicit Deg companions preserve degree input.
#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"

#include <cstdio>
#include <cstring>
#include <limits>

using namespace tc;

namespace {
// Keep numeric radius/angle arguments valid for every circle center form.
template <typename Number>
constexpr bool circleArcCallable = requires(Path& p, Number n) {
    p.arc(Vec2{}, n, n, n);
    p.arc(Vec2{}, n, n, n, true);
    p.arc(Vec3{}, n, n, n);
    p.arc(Vec3{}, n, n, n, false);
    p.arc(n, n, n, n, n);
    p.arc(n, n, n, n, n, true);
};
static_assert(circleArcCallable<int> && circleArcCallable<float> && circleArcCallable<double>);

template <typename P>
constexpr bool legacyVec2ArcCallable = requires(P& p) {
    p.arc(Vec2{}, 80.0f, 40.0f, 0.0f, 1.5f);
};
template <typename P>
constexpr bool legacyVec3ArcCallable = requires(P& p) {
    p.arc(Vec3{}, 80.0f, 40.0f, 0.0f, 1.5f);
};
template <typename P>
constexpr bool legacyXYArcCallable = requires(P& p) {
    p.arc(0.0f, 0.0f, 80.0f, 40.0f, 0.0f, 1.5f);
};
static_assert(!legacyVec2ArcCallable<Path> && !legacyVec3ArcCallable<Path> && !legacyXYArcCallable<Path>);

int failures = 0;
int fovWarnings = 0;
bool gpuFinished = false;

void check(const char* name, bool ok) {
    std::printf("%s: %s\n", name, ok ? "PASS" : "FAIL");
    if (!ok) ++failures;
}
bool approxEq(float a, float b) { return std::abs(a - b) < 0.0001f; }
bool sameMatrix(const Mat4& a, const Mat4& b) {
    for (int i = 0; i < 16; ++i) if (!approxEq(a.m[i], b.m[i])) return false;
    return true;
}
bool samePath(const Path& a, const Path& b) {
    const auto& av = a.getVertices();
    const auto& bv = b.getVertices();
    if (av.empty() || av.size() != bv.size()) return false;
    for (size_t i = 0; i < av.size(); ++i) {
        if (!approxEq(av[i].x, bv[i].x) || !approxEq(av[i].y, bv[i].y) ||
            !approxEq(av[i].z, bv[i].z)) return false;
    }
    return true;
}

// Frozen pre-#2032 elliptical sampler: compare every vertex after the rename.
Path legacyEllipse(const Vec3& center, float radiusX, float radiusY,
                   float angleBegin, float angleEnd, bool clockwise, int circleResolution) {
    Path expected;
    float diff = angleEnd - angleBegin;

    // Adjust segment count based on angle size
    int segments = std::max(2, (int)(std::abs(diff) / TAU * circleResolution));

    for (int i = 0; i <= segments; i++) {
        float t = (float)i / segments;
        float angle = clockwise ? (angleBegin + diff * t) : (angleBegin - diff * t);

        Vec3 p;
        p.x = center.x + std::cos(angle) * radiusX;
        p.y = center.y + std::sin(angle) * radiusY;
        p.z = center.z;

        expected.lineTo(p);
    }
    return expected;
}

void testArcs() {
    Path integerCircle, explicitCircle;
    integerCircle.arc(Vec2(0, 0), 50, 25, 0, true); // Integer radius and angles must still pick the circle overload (#2032).
    explicitCircle.arc(Vec2(0, 0), 50.0f, 25.0f, 0.0f, true);
    check("integer arc selects the circle overload", samePath(integerCircle, explicitCircle));
    Path circleXY, circleVec3;
    circleXY.arc(0, 0, 50, 25, 0, true);
    circleVec3.arc(Vec3{0, 0, 0}, 50, 25, 0, true);
    check("all circle center forms agree", samePath(integerCircle, circleXY) && samePath(integerCircle, circleVec3));
    for (bool clockwise : {true, false}) {
        for (auto span : {Vec2{0, TAU * 0.75f}, Vec2{TAU / 8, -TAU / 4}, Vec2{1, 1}}) {
            Path renamed;
            renamed.ellipseArc(Vec3{3, 4, 5}, 20, 10, span.x, span.y, clockwise, 32);
            check("renamed ellipse retains every legacy vertex",
                  samePath(renamed, legacyEllipse(Vec3{3, 4, 5}, 20, 10, span.x, span.y, clockwise, 32)));
        }
    }
    Path defaultEllipse;
    defaultEllipse.ellipseArc(Vec2{3, 4}, 20, 10, 0, TAU);
    check("default ellipse resolution retains legacy vertices",
          samePath(defaultEllipse, legacyEllipse(Vec3{3, 4, 0}, 20, 10, 0, TAU, true, 20)));

    for (bool clockwise : {true, false}) {
        Path radians, degrees;
        radians.ellipseArc(Vec3{3, 4, 5}, 20, 10, 0.0f, 3 * TAU / 4, clockwise, 32);
        degrees.ellipseArcDeg(Vec3{3, 4, 5}, 20, 10, 0.0f, 270.0f, clockwise, 32);
        check("Vec3 elliptical radian/Deg vertices match in both directions", samePath(radians, degrees));
        const auto& end = radians.getVertices().back();
        check("elliptical endpoint has the expected angle and height",
              approxEq(end.x, 3) && approxEq(end.y, clockwise ? -6 : 14) && approxEq(end.z, 5));
    }
    Path radXY, degXY, radVec, degVec;
    radXY.ellipseArc(3.0f, 4.0f, 20.0f, 10.0f, TAU / 8, TAU / 4, 32);
    degXY.ellipseArcDeg(3, 4, 20, 10, 45, 90, 32);
    radVec.ellipseArc(Vec2{3, 4}, 20.0f, 10.0f, TAU / 8, TAU / 4, 32);
    degVec.ellipseArcDeg(Vec2{3, 4}, 20, 10, 45, 90, 32);
    check("XY elliptical radians/Deg match", samePath(radXY, degXY));
    check("Vec2 elliptical radians/Deg match", samePath(radVec, degVec));
    check("elliptical overloads agree", samePath(radXY, radVec));
}

void testDefaults() {
    check("initial default is TAU/8 radians", approxEq(getDefaultScreenFov(), TAU / 8));
    setDefaultScreenFov(TAU / 6);
    check("radian default reads as 60 degrees", approxEq(getDefaultScreenFovDeg(), 60));
    setDefaultScreenFovDeg(30);
    check("degree default reads as TAU/12 radians", approxEq(getDefaultScreenFov(), TAU / 12));
    setDefaultScreenFov(0);
    check("zero default is orthographic", getDefaultScreenFov() == 0);
    setDefaultScreenFovDeg(30);
    setDefaultScreenFovDeg(0);
    check("zero degree default is orthographic", getDefaultScreenFov() == 0 && getDefaultScreenFovDeg() == 0);
    setDefaultScreenFov(TAU / 8);
    setDefaultScreenOrtho();
    check("named orthographic default returns zero", getDefaultScreenFov() == 0);
    check("zero defaults do not warn", fovWarnings == 0);
    setDefaultScreenFov(TAU / 8);
}

void testInvalid() {
    auto& ctx = internal::currentWindowContext();
    const Mat4 projection = ctx.currentTarget->camera.currentProjectionMatrix;
    const Mat4 view = ctx.currentTarget->camera.currentViewMatrix;
    const float fov = ctx.currentTarget->camera.currentScreenFov;
    const float defaultFov = getDefaultScreenFov();
    const float width = ctx.currentTarget->camera.currentViewW, height = ctx.currentTarget->camera.currentViewH;
    const auto unchanged = [&] {
        return sameMatrix(projection, ctx.currentTarget->camera.currentProjectionMatrix) &&
               sameMatrix(view, ctx.currentTarget->camera.currentViewMatrix) && fov == ctx.currentTarget->camera.currentScreenFov &&
               defaultFov == getDefaultScreenFov() && width == ctx.currentTarget->camera.currentViewW && height == ctx.currentTarget->camera.currentViewH;
    };
    setupScreenPerspective(60);
    setupScreenPerspective(60);
    check("60 radians warns once and preserves projection", fovWarnings == 1 && unchanged());
    for (float bad : {60.0f, -1.0f, HALF_TAU,
                      std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        setupScreenFov(bad);
        setupScreenPerspective(bad);
        setupScreenFovWithSize(bad, 123, 456);
        setDefaultScreenFov(bad);
        check("all radian public entry points ignore invalid FOV", unchanged());
    }
    for (float bad : {-1.0f, 180.0f, 360.0f,
                      std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        setupScreenFovDeg(bad);
        setupScreenPerspectiveDeg(bad);
        setupScreenFovWithSizeDeg(bad, 123, 456);
        setDefaultScreenFovDeg(bad);
        check("all degree public entry points ignore invalid FOV", unchanged());
    }
    check("invalid screen FOV warnings remain once-only", fovWarnings == 1);
}

// Start each call in perspective so a rejected zero cannot pass by leaving ortho unchanged.
void testZeroFov(Fbo& fbo) {
    auto& ctx = internal::currentWindowContext();
    const int warningsBefore = fovWarnings;
    setupScreenOrtho();
    const Mat4 ortho = ctx.currentTarget->camera.currentProjectionMatrix;
    const Mat4 view = ctx.currentTarget->camera.currentViewMatrix;
    const float width = ctx.currentTarget->camera.currentViewW, height = ctx.currentTarget->camera.currentViewH;
    const auto checkSetup = [&](const char* name, auto setup) {
        setupScreenPerspective(TAU / 6);
        setup();
        check(name, ctx.currentTarget->camera.currentScreenFov == 0 && sameMatrix(ortho, ctx.currentTarget->camera.currentProjectionMatrix) &&
              sameMatrix(view, ctx.currentTarget->camera.currentViewMatrix) && ctx.currentTarget->camera.currentViewW == width && ctx.currentTarget->camera.currentViewH == height);
    };
    checkSetup("setupScreenFov(0) matches setupScreenOrtho", [] { setupScreenFov(0); });
    checkSetup("setupScreenFovDeg(0) matches setupScreenOrtho", [] { setupScreenFovDeg(0); });
    checkSetup("setupScreenPerspective(0) matches setupScreenOrtho", [] { setupScreenPerspective(0); });
    checkSetup("setupScreenPerspectiveDeg(0) matches setupScreenOrtho", [] { setupScreenPerspectiveDeg(0); });
    checkSetup("setupScreenFovWithSize(0) matches setupScreenOrtho",
               [&] { setupScreenFovWithSize(0, width, height); });
    checkSetup("setupScreenFovWithSizeDeg(0) matches setupScreenOrtho",
               [&] { setupScreenFovWithSizeDeg(0, width, height); });

    // Screen defaults only affect the swapchain; Fbo begins with its fixed camera.
    fbo.begin();
    const Mat4 fboDefaultProjection = ctx.currentTarget->camera.currentProjectionMatrix;
    const Mat4 fboView = ctx.currentTarget->camera.currentViewMatrix;
    fbo.end();
    const auto checkDefault = [&](const char* name, auto setDefault) {
        setDefaultScreenFov(TAU / 6);
        setupScreenPerspective(TAU / 6);
        const Mat4 before = ctx.currentTarget->camera.currentProjectionMatrix;
        setDefault();
        const bool defaultState = getDefaultScreenFov() == 0 && getDefaultScreenFovDeg() == 0 &&
                                  approxEq(ctx.currentTarget->camera.currentScreenFov, TAU / 6) && sameMatrix(before, ctx.currentTarget->camera.currentProjectionMatrix);
        internal::setupScreenFov(getDefaultScreenFov());
        const bool frameOrtho = ctx.currentTarget->camera.currentScreenFov == 0 && sameMatrix(ortho, ctx.currentTarget->camera.currentProjectionMatrix) &&
                                sameMatrix(view, ctx.currentTarget->camera.currentViewMatrix);
        fbo.begin();
        check(name, defaultState && frameOrtho && approxEq(ctx.currentTarget->camera.currentScreenFov, TAU / 8) &&
              sameMatrix(fboDefaultProjection, ctx.currentTarget->camera.currentProjectionMatrix) && sameMatrix(fboView, ctx.currentTarget->camera.currentViewMatrix));
        fbo.end();
    };
    checkDefault("setDefaultScreenFov(0) selects orthographic projection", [] { setDefaultScreenFov(0); });
    checkDefault("setDefaultScreenFovDeg(0) selects orthographic projection", [] { setDefaultScreenFovDeg(0); });
    checkDefault("setDefaultScreenOrtho matches setDefaultScreenFov(0)", [] { setDefaultScreenOrtho(); });
    check("zero public FOV calls do not warn", fovWarnings == warningsBefore);
    setDefaultScreenFov(TAU / 8);
}

class AngleApp : public App {
public:
    void setup() override { fbo_.allocate(32, 32); }
    void draw() override {
        auto& ctx = internal::currentWindowContext();
        check("window starts with radians", approxEq(ctx.currentTarget->camera.currentScreenFov, TAU / 8));
        setupScreenPerspective();
        const Mat4 defaultProjection = ctx.currentTarget->camera.currentProjectionMatrix;
        setupScreenPerspectiveDeg();
        check("no-argument perspective defaults match", sameMatrix(defaultProjection, ctx.currentTarget->camera.currentProjectionMatrix) &&
              approxEq(ctx.currentTarget->camera.currentScreenFov, TAU / 8));
        setupScreenPerspective(TAU / 6);
        const Mat4 projection = ctx.currentTarget->camera.currentProjectionMatrix;
        const Mat4 view = ctx.currentTarget->camera.currentViewMatrix;
        setupScreenPerspectiveDeg(60);
        check("perspective radian/Deg projection and camera match",
              sameMatrix(projection, ctx.currentTarget->camera.currentProjectionMatrix) && sameMatrix(view, ctx.currentTarget->camera.currentViewMatrix));
        setupScreenFov(TAU / 6);
        setupScreenFovDeg(60);
        check("screen FOV radian/Deg projection matches perspective",
              sameMatrix(projection, ctx.currentTarget->camera.currentProjectionMatrix));
        setupScreenFovWithSize(TAU / 6, 80, 40, 0.25f, 750);
        const Mat4 sized = ctx.currentTarget->camera.currentProjectionMatrix;
        setupScreenFovWithSizeDeg(60, 80, 40, 0.25f, 750);
        check("explicit-size radian/Deg projection matches", sameMatrix(sized, ctx.currentTarget->camera.currentProjectionMatrix));
        testZeroFov(fbo_);
        testInvalid();

        // The FBO saves/restores radians, then the fullscreen-shader restore
        // path feeds the saved FOV back to the internal projection setup.
        setupScreenPerspective(TAU / 6);
        setDefaultScreenFovDeg(30);
        fbo_.begin();
        check("FBO uses fixed TAU/8 independently of the screen default", approxEq(ctx.currentTarget->camera.currentScreenFov, TAU / 8));
        fbo_.end();
        check("FBO restores radians and screen projection", approxEq(ctx.currentTarget->camera.currentScreenFov, TAU / 6) &&
              sameMatrix(projection, ctx.currentTarget->camera.currentProjectionMatrix));
        internal::setupScreenFovWithSize(ctx.currentTarget->camera.currentScreenFov, ctx.currentTarget->camera.currentViewW, ctx.currentTarget->camera.currentViewH);
        check("shader-style restore retains the projection", sameMatrix(projection, ctx.currentTarget->camera.currentProjectionMatrix));
        setupScreenOrtho();
        check("public ortho selects zero FOV", ctx.currentTarget->camera.currentScreenFov == 0.0f);
        const Mat4 ortho = ctx.currentTarget->camera.currentProjectionMatrix;
        internal::setupScreenFov(0);
        check("internal zero still restores orthographic projection", sameMatrix(ortho, ctx.currentTarget->camera.currentProjectionMatrix));
        setDefaultScreenFov(TAU / 8);
        gpuFinished = true;
        exitApp();
    }
private:
    Fbo fbo_;
};
} // namespace

TC_CORE_TEST_MAIN(int argc, char** argv) {
    auto listener = getLogger().onLog.listen([](LogEventArgs& e) {
        if (e.level == LogLevel::Warning && e.message.find("FOV out of range") != std::string::npos) ++fovWarnings;
    });
    // A long, straight path exercises both overloads beyond the former limit.
    std::vector<Vec3> points(100001, Vec3{0, 0, 0});
    auto& shape = internal::currentWindowContext();
    beginShape();
    appendCurve(points);
    check("long open curve appends vertices", !shape.shapeVertices.empty());
    beginShape();
    appendCurve(points, true);
    check("long closed curve appends vertices", !shape.shapeVertices.empty());
    shape.shapeVertices.clear();
    shape.shapeStarted = false;
    testArcs();
    testDefaults();
    if (argc > 1 && std::strcmp(argv[1], "--gpu-check") == 0) {
        WindowSettings settings;
        settings.setSize(64, 64);
        settings.setHighDpi(false);
        settings.sampleCount = 1;
        return tcCoreTest::runDisplayTest<AngleApp>(settings, failures, [] {
            check("projection checks completed", gpuFinished);
        });
    } else {
        testInvalid();
        std::printf("SKIP: projection checks need --gpu-check and a display\n");
    }
    return failures ? 1 : 0;
}
