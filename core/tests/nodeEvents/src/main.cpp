// Headless picking regression: enableEvents gates custom Node and Mod shapes,
// without pruning enabled descendants or changing reverse draw order.
#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include <cstdio>

using namespace tc;

namespace {
int failures = 0;
void check(const char* name, bool ok) {
    std::printf("%s: %s\n", name, ok ? "PASS" : "FAIL");
    if (!ok) ++failures;
}

class ShapeNode : public Node {
public:
    int tests = 0;
    bool accepts = true;
protected:
    bool hitTest(const Ray& ray, float& distance) override {
        ++tests;
        const auto h = ray.intersectSphere(30.0f);
        distance = h.t;
        return accepts && h.hit;
    }
};

class ShapeMod : public Mod {
public:
    int tests = 0;
protected:
    bool hitTest(const Ray& ray, float& distance) override {
        ++tests;
        const auto h = ray.intersectSphere(30.0f);
        distance = h.t;
        return h.hit;
    }
};

void verifyPicking(bool screen) {
    auto root = std::make_shared<Node>();
    auto back = std::make_shared<RectNode>();
    back->setRect(-50, -50, 100, 100);
    back->enableEvents();
    root->addChild(back);
    auto front = std::make_shared<ShapeNode>();
    root->addChild(front);
    const auto pick = [&]() {
        return screen ? root->findHitNodeFromScreen(0, 0)
                      : root->findHitNode(Ray(Vec3(0, 0, 100), Vec3(0, 0, -1)));
    };
    check("default-disabled custom shape falls through", pick().node == back && front->tests == 0);
    front->enableEvents();
    check("enabled custom shape wins", pick().node == front && front->tests == 1);
    front->disableEvents();
    check("disabled custom shape is not called", pick().node == back && front->tests == 1);
    front->enableEvents();
    auto mod = front->addMod<ShapeMod>();
    check("node hit short-circuits Mod", pick().node == front && mod->tests == 0);
    front->accepts = false;
    check("Mod supplies shape after node misses", pick().node == front && mod->tests == 1);
    front->disableEvents();
    const int testsBefore = front->tests;
    check("disabled owner skips both shape tests", pick().node == back &&
          front->tests == testsBefore && mod->tests == 1);

    auto child = std::make_shared<ShapeNode>();
    child->enableEvents();
    front->addChild(child);
    check("enabled child of disabled parent remains pickable", pick().node == child);
    check("disabled ancestor shapes stay skipped", front->tests == testsBefore && mod->tests == 1);
    front->enableEvents();
    check("children precede enabled parent's shapes", pick().node == child && front->tests == testsBefore);
    child->disableEvents();
    check("disabling child exposes parent's Mod", pick().node == front && mod->tests == 2);

    auto plain = std::make_shared<Node>();
    auto plainMod = plain->addMod<ShapeMod>();
    root->addChild(plain);
    check("default-disabled plain owner skips Mod", pick().node == front && plainMod->tests == 0);
    plain->enableEvents();
    check("enabled plain owner with Mod wins", pick().node == plain && plainMod->tests == 1);
    plain->disableEvents();
    check("disabled plain owner falls through", pick().node == front && plainMod->tests == 1);

    auto rect = std::make_shared<RectNode>();
    // The ray misses the rectangle but intersects the Mod's sphere.
    rect->setPos(10, 10);
    rect->setSize(1, 1);
    auto rectMod = rect->addMod<ShapeMod>();
    root->addChild(rect);
    check("default-disabled RectNode cannot be hit through Mod", pick().node == front && rectMod->tests == 0);
    rect->enableEvents();
    check("enabled RectNode can be hit through Mod", pick().node == rect && rectMod->tests == 1);
    rect->disableEvents();
    check("disabled RectNode skips Mod again", pick().node == front && rectMod->tests == 1);
}
} // namespace

TC_CORE_TEST_MAIN() {
    std::puts("Fixed ray");
    verifyPicking(false);
    std::puts("Screen point (headless fallback ray)");
    verifyPicking(true);
    return failures ? 1 : 0;
}
