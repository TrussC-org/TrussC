// Headless picking regression: enableEvents gates custom Node and Mod shapes,
// without pruning enabled descendants or changing reverse draw order.
// RectNode bounds stay half-open across direct, clipped and composited picking;
// adjacent siblings dispatch to the containing rectangle. Layer getters report settings.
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
// The same local rectangle must be used by direct, ray and tree picking.
void verifyRectBounds(RectNode& node) {
    node.enableEvents();
    for (Vec2 size : {Vec2(10, 8), Vec2(0, 8), Vec2(10, 0), Vec2(0, 0)}) {
        node.setSize(size);
        const Rect bounds(0, 0, size.x, size.y);
        for (Vec2 point : {Vec2(0, 0), Vec2(9.5f, 7.5f), Vec2(10, 4),
                           Vec2(5, 8), Vec2(10, 8), Vec2(-1, 4), Vec2(5, -1)}) {
            float distance = -1;
            const bool expected = bounds.contains(point.x, point.y);
            check("2D hit matches half-open Rect::contains", node.hitTest(point) == expected);
            check("ray hit matches half-open Rect::contains",
                  node.hitTest(Ray(Vec3(point.x, point.y, 10), Vec3(0, 0, -1)), distance) == expected);
            if (expected) check("ray hit preserves distance", distance == 10);
        }
    }
}

template<class Canvas>
void verifyCanvasBounds(bool screen, bool clipping = true) {
    auto root = std::make_shared<Node>();
    auto canvas = std::make_shared<Canvas>();
    root->addChild(canvas);
    canvas->setRect(20, 30, 10, 8);
    canvas->setClipping(clipping);
    auto child = std::make_shared<RectNode>();
    child->enableEvents();
    // Deliberately extends past all edges: the canvas must reject these hits.
    child->setRect(-10, -10, 40, 40);
    canvas->addChild(child);
    const auto pick = [&](float x, float y) {
        return screen ? root->findHitNodeFromScreen(x, y)
                      : root->findHitNode(Ray(Vec3(x, y, 100), Vec3(0, 0, -1)));
    };
    check("canvas includes top-left", pick(20, 30).node == child);
    check("canvas includes interior", pick(29.5f, 37.5f).node == child);
    check("canvas excludes right edge", !pick(30, 34).hit());
    check("canvas excludes bottom edge", !pick(25, 38).hit());
    check("canvas excludes left exterior", !pick(19, 34).hit());
    check("canvas excludes top exterior", !pick(25, 29).hit());
    for (Vec2 size : {Vec2(0, 8), Vec2(10, 0), Vec2(0, 0)}) {
        canvas->setSize(size);
        check("zero-area canvas rejects descendants", !pick(20, 30).hit());
    }
}

// Use Window's real press/release dispatch so shared-edge ownership is
// checked as an event, in either sibling insertion order and on both axes.
void verifyAdjacentEvents() {
    Window window;
    internal::WindowRequestAccess::bindForTests(window, 2036);
    auto& context = internal::WindowRequestAccess::context(window);
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &context;
    for (bool vertical : {false, true}) for (bool reverse : {false, true}) {
        auto root = std::make_shared<Node>();
        auto first = std::make_shared<RectNode>();
        auto second = std::make_shared<RectNode>();
        first->setSize(10, 10);
        second->setRect(vertical ? 0 : 10, vertical ? 10 : 0, 10, 10);
        first->enableEvents(); second->enableEvents();
        root->addChild(reverse ? second : first);
        root->addChild(reverse ? first : second);
        context.rootNode = root;
        int firstPresses = 0, secondPresses = 0;
        auto a = first->mousePressed.listen([&](MouseEventArgs&) { ++firstPresses; });
        auto b = second->mousePressed.listen([&](MouseEventArgs&) { ++secondPresses; });
        MouseEventArgs event;
        event.pos = event.globalPos = vertical ? Vec2(5, 10) : Vec2(10, 5);
        event.button = MouseButton::Left;
        event.syncLegacy();
        check("shared edge belongs only to second rectangle",
              !first->hitTest(event.pos) &&
              second->hitTest(vertical ? Vec2(5, 0) : Vec2(0, 5)));
        internal::WindowRequestAccess::dispatchMousePressToTree(window, event);
        internal::WindowRequestAccess::dispatchMouseReleaseToTree(window, event);
        check("only containing sibling receives shared-edge event",
              firstPresses == 0 && secondPresses == 1);
    }
    context.rootNode.reset();
    internal::currentWindowCtx() = previous;
}

void verifyLayerGetters() {
    LayerNode layer;
    const LayerNode& settings = layer;
    check("layer getter defaults", settings.getClearColor() == Color(0, 0, 0, 0) &&
          settings.isClearEnabled() && settings.getOpacity() == 1);
    layer.setClearColor(Color(0.1f, 0.2f, 0.3f, 0.4f));
    layer.disableClear();
    check("layer clear getters track setters",
          settings.getClearColor() == Color(0.1f, 0.2f, 0.3f, 0.4f) && !settings.isClearEnabled());
    layer.enableClear();
    check("layer clear can be reenabled", settings.isClearEnabled());
    layer.setOpacity(0.4f);
    check("layer opacity getter tracks setter", settings.getOpacity() == 0.4f);
    layer.setOpacity(-1);
    check("layer opacity getter reports lower clamp", settings.getOpacity() == 0);
    layer.setOpacity(2);
    check("layer opacity getter reports upper clamp", settings.getOpacity() == 1);
    layer.setOpacity(std::numeric_limits<float>::quiet_NaN());
    check("layer opacity getter reports nonfinite fallback", settings.getOpacity() == 0);
}
} // namespace

TC_CORE_TEST_MAIN() {
    std::puts("Fixed ray");
    verifyPicking(false);
    std::puts("Screen point (headless fallback ray)");
    verifyPicking(true);
    RectNode rect;
    verifyRectBounds(rect);
    RectNodeButton button;
    verifyRectBounds(button);
    Texture texture;
    TextureNode textureNode(texture);
    verifyRectBounds(textureNode);
    for (bool screen : {false, true}) {
        verifyCanvasBounds<RectNode>(screen);
        verifyCanvasBounds<LayerNode>(screen);
        verifyCanvasBounds<ViewportNode>(screen);
        verifyCanvasBounds<LayerNode>(screen, false);
        verifyCanvasBounds<ViewportNode>(screen, false);
    }
    verifyAdjacentEvents();
    verifyLayerGetters();
    return failures ? 1 : 0;
}
