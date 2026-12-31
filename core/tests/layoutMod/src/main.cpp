#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include <cmath>
#include <cstdio>

using namespace tc;
using namespace std;

namespace {
int failures = 0;
void check(bool condition, const char* message) {
    if (!condition) { ++failures; fprintf(stderr, "FAIL: %s\n", message); }
}
bool approxEq(float a, float b) { return std::abs(a - b) < 0.0001f; }

void fillChecks(LayoutDirection direction) {
    const bool vertical = direction == LayoutDirection::Vertical;
    auto parent = make_shared<RectNode>();
    parent->setSize(103.5f, 103.5f);
    auto layout = parent->addMod<LayoutMod>(direction, 2.25f);
    layout->setPadding(3, 5, 7, 11);
    auto mainSize = [vertical](const auto& node) { return vertical ? node->getHeight() : node->getWidth(); };
    auto crossSize = [vertical](const auto& node) { return vertical ? node->getWidth() : node->getHeight(); };
    auto mainPos = [vertical](const auto& node) { return vertical ? node->getY() : node->getX(); };
    const float leading = vertical ? 3 : 11;
    const float trailing = vertical ? 7 : 5;
    const float crossPadding = vertical ? 16 : 10;
    layout->setMainAxis(AxisMode::Fill);
    check(approxEq(mainSize(parent), 103.5f), "empty Fill preserves parent size");

    auto first = make_shared<RectNode>(); first->setSize(9, 9);
    auto inactive = make_shared<RectNode>(); inactive->setSize(17, 17); inactive->setActive(false);
    auto second = make_shared<RectNode>(); second->setSize(21, 21);
    auto third = make_shared<RectNode>(); third->setSize(33, 33);
    parent->addChild(first);
    parent->addChild(inactive);
    parent->addChild(make_shared<Node>());
    parent->addChild(second);
    parent->addChild(third);
    layout->setCrossAxis(AxisMode::Fill);
    const float available = 103.5f - leading - trailing - 4.5f;
    check(approxEq(mainSize(first), available / 3) && approxEq(mainSize(second), available / 3),
          "Fill shares available main length and overrides fixed sizes");
    check(mainSize(third) == float(double(available) - double(mainSize(first)) - double(mainSize(second))),
          "last participating child gets floating-point remainder");
    check(approxEq(mainPos(first), leading) &&
          approxEq(mainPos(second), leading + mainSize(first) + 2.25f) &&
          approxEq(mainPos(third) + mainSize(third), 103.5f - trailing),
          "positions include padding and gaps and finish at trailing padding");
    check(approxEq(crossSize(first), 103.5f - crossPadding) &&
          approxEq(crossSize(second), crossSize(first)) && approxEq(crossSize(third), crossSize(first)),
          "both axes can Fill simultaneously");
    check(approxEq(mainSize(inactive), 17), "inactive child keeps its fixed size");
    check(approxEq(mainSize(parent), 103.5f), "Fill does not resize parent");
    layout->updateLayout();
    check(mainSize(third) == float(double(available) - double(mainSize(first)) - double(mainSize(second))), "repeat layout is stable");

    parent->setSize(1, 1);
    layout->setPadding(0).setSpacing(0);
    check(approxEq(mainSize(first), 1.0f / 3) &&
          mainSize(third) == float(1.0 - double(mainSize(first)) - double(mainSize(second))),
          "fractional lengths are not rounded to pixels");
    second->setActive(false); third->setActive(false);
    layout->updateLayout();
    check(mainSize(first) == 1 && mainPos(first) == 0, "single participating child gets entire length");

    layout->setMainAxis(AxisMode::None);
    first->setSize(12, 14);
    layout->updateLayout();
    check(mainSize(first) == (vertical ? 14 : 12), "None preserves main size");
    layout->setMainAxis(AxisMode::Content);
    check(mainSize(parent) == mainSize(first), "Content still fits child main size");
}
// Exercise supported size hooks that change the other axis during Fill.
class Square : public RectNode {
public:
    explicit Square(bool vertical) : vertical_(vertical) {}
    void onSizeChanged() override {
        if (vertical_) setWidth(getHeight());
        else setHeight(getWidth());
    }
private:
    bool vertical_;
};

void contentAfterFillChecks(LayoutDirection direction) {
    const bool vertical = direction == LayoutDirection::Vertical;
    auto parent = make_shared<RectNode>();
    parent->setSize(300, 300);
    auto child = make_shared<Square>(vertical);
    child->setSize(100, 100);
    parent->addChild(child);
    auto layout = parent->addMod<LayoutMod>(direction);
    layout->setPadding(3, 5, 7, 11).setCrossAxis(AxisMode::Content);
    layout->setMainAxis(AxisMode::Fill);
    const float side = vertical ? 290 : 284;
    const float cross = side + (vertical ? 16 : 10);
    check(child->getWidth() == side && child->getHeight() == side,
          "main Fill invokes the child's aspect ratio hook");
    check((vertical ? parent->getWidth() : parent->getHeight()) == cross,
          "cross Content fits the resized child immediately after the Fill setter");
    layout->updateLayout();
    check((vertical ? parent->getWidth() : parent->getHeight()) == cross,
          "Content after Fill remains stable on repeat layout");

    // Also exercise Content enabled after Fill, not just the reverse order.
    layout->setCrossAxis(AxisMode::None);
    parent->setSize(400, 400);
    layout->setCrossAxis(AxisMode::Content);
    const float resizedCross = (vertical ? 390 : 384) + (vertical ? 16 : 10);
    check((vertical ? parent->getWidth() : parent->getHeight()) == resizedCross,
          "cross Content setter measures after main Fill on a resized parent");
}

void manyChildrenChecks(LayoutDirection direction, int count) {
    const bool vertical = direction == LayoutDirection::Vertical;
    auto parent = make_shared<RectNode>();
    parent->setSize(1000, 1000);
    for (int i = 0; i < count; ++i) {
        auto child = make_shared<RectNode>();
        child->setSize(1, 1);
        parent->addChild(child);
    }
    auto layout = parent->addMod<LayoutMod>(direction);
    layout->setMainAxis(AxisMode::Fill);
    const auto children = parent->getChildren();
    const float share = 1000.0f / count;
    double total = 0;
    bool positive = true, equalShares = true;
    for (const auto& node : children) {
        auto child = static_pointer_cast<RectNode>(node);
        const float size = vertical ? child->getHeight() : child->getWidth();
        total += size;
        positive = positive && size > 0;
        equalShares = equalShares && std::abs(size - share) < 0.0001f;
    }
    check(positive, "positive available length gives every child a positive size");
    check(equalShares, "large participant counts retain equal shares within rounding error");
    check(std::abs(total - 1000.0) < 0.00001,
          "assigned sizes sum to available length at large participant counts");
    auto last = static_pointer_cast<RectNode>(children.back());
    check(approxEq((vertical ? last->getY() + last->getHeight()
                             : last->getX() + last->getWidth()), 1000),
          "large layouts finish at the parent edge");
    last->enableEvents();
    check(last->hitTest(Vec2(last->getWidth() / 2, last->getHeight() / 2)),
          "last child retains a hittable interior");
}
} // namespace

TC_CORE_TEST_MAIN() {
    fillChecks(LayoutDirection::Vertical);
    fillChecks(LayoutDirection::Horizontal);
    for (auto direction : {LayoutDirection::Vertical, LayoutDirection::Horizontal}) {
        contentAfterFillChecks(direction);
        manyChildrenChecks(direction, 10000);
        manyChildrenChecks(direction, 50000);
    }
    printf("layoutMod: %d failures\n", failures);
    return failures ? 1 : 0;
}
