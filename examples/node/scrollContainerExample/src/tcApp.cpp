// =============================================================================
// scrollContainerExample - Show content that is larger than its area.
//
// A ScrollContainer shows one content node and scrolls it with the mouse
// wheel (or a drag on a touch screen). A ScrollBar is a separate node that you add to it.
// Three areas: a list that scrolls vertically, a row that scrolls
// horizontally, and a sheet that scrolls both ways.
// The two lists use LayoutMod: a gap between the items, and padding
// between the items and the edge of the area.
// =============================================================================

#include "tcApp.h"

static const Color kCoral(0.95f, 0.42f, 0.40f), kBlue(0.35f, 0.60f, 0.95f);

void tcApp::addScrollArea(float x, float y, float w, float h, shared_ptr<RectNode> content,
                          bool horizontal, bool vertical) {
    auto area = make_shared<ScrollContainer>();
    area->setRect(x, y, w, h);
    area->setHorizontalScrollEnabled(horizontal);
    area->setVerticalScrollEnabled(vertical);
    area->setContent(content);
    addChild(area);
    areas.push_back(area);

    if (horizontal) {
        auto bar = make_shared<ScrollBar>(area.get(), ScrollBar::Horizontal);
        area->addChild(bar);
        bars.push_back(bar);
    }
    if (vertical) {
        auto bar = make_shared<ScrollBar>(area.get(), ScrollBar::Vertical);
        area->addChild(bar);
        bars.push_back(bar);
    }
}

void tcApp::setup() {
    // Vertical: a column of 20 items, 8 apart and 16 from the edges.
    // LayoutMod makes the column as tall as its items.
    auto column = make_shared<RectNode>();
    column->setSize(300, 0);
    auto columnLayout = column->addMod<LayoutMod>(LayoutDirection::Vertical, 8.0f);
    columnLayout->setPadding(16);
    columnLayout->setMainAxis(AxisMode::Content);
    for (int i = 1; i <= 20; i++) {
        column->addChild(make_shared<Item>(268, 50, kBlue, "Item " + toString(i)));
    }
    columnLayout->updateLayout();
    addScrollArea(60, 110, 300, 430, column, false, true);

    // Horizontal: a row of 12 items
    auto row = make_shared<RectNode>();
    row->setSize(0, 130);
    auto rowLayout = row->addMod<LayoutMod>(LayoutDirection::Horizontal, 8.0f);
    rowLayout->setPadding(16);
    rowLayout->setMainAxis(AxisMode::Content);
    for (int i = 1; i <= 12; i++) {
        row->addChild(make_shared<Item>(98, 98, kCoral, "Item " + toString(i)));
    }
    rowLayout->updateLayout();
    addScrollArea(420, 110, 480, 130, row, true, false);

    // Both ways: a sheet of 1200 x 840
    auto sheet = make_shared<GridSheet>();
    sheet->setSize(1200, 840);
    addScrollArea(420, 300, 480, 240, sheet, true, true);
}

void tcApp::update() {
    // Keep the scroll range and the bars in step with the content
    for (auto& area : areas) area->updateScrollBounds();
    for (auto& bar : bars) bar->updateFromContainer();
}

void tcApp::draw() {
    clear(0.17f, 0.18f, 0.22f);

    // Each scroll area sits in a dark recess
    setColor(0.07f, 0.08f, 0.10f);
    for (auto& area : areas) {
        drawRect(area->getX(), area->getY(), area->getWidth(), area->getHeight());
    }

    setColor(0.9f);
    drawBitmapString("Scroll with the mouse wheel over each area.", 60, 50);
    drawBitmapString("Vertical", 60, 88);
    drawBitmapString("Horizontal", 420, 88);
    drawBitmapString("Both ways", 420, 278);
}
