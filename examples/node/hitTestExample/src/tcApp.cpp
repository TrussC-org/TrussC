// =============================================================================
// hitTestExample - Which node does a click land on?
//
// Left:  three overlapping buttons. Only the one in front gets the click.
// Right: buttons on a turning panel. Hit testing follows each node's position
//        and rotation, so no extra code is needed to click them.
// =============================================================================

#include "tcApp.h"

static const Color kCoral(0.95f, 0.42f, 0.40f), kGreen(0.45f, 0.85f, 0.60f);
static const Color kBlue(0.35f, 0.60f, 0.95f), kYellow(0.98f, 0.80f, 0.38f);

void tcApp::setup() {
    // Overlapping buttons. Children added later are drawn in front.
    const Color colors[3] = { kCoral, kGreen, kBlue };
    for (int i = 0; i < 3; i++) {
        auto button = make_shared<CounterButton>(colors[i]);
        button->setPos(60 + i * 50, 240 + i * 50);
        addChild(button);
    }

    // Turning panel with two buttons on it
    auto panel = make_shared<TurningPanel>();
    panel->setPos(700, 340);
    addChild(panel);

    auto upper = make_shared<CounterButton>(kYellow);
    upper->setPos(-100, -90);
    panel->addChild(upper);

    auto lower = make_shared<CounterButton>(kBlue);
    lower->setPos(-100, 10);
    panel->addChild(lower);
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    setColor(0.9f);
    drawBitmapString("Overlap", 60, 110);
    drawBitmapString("Rotation", 520, 110);
    setColor(0.55f);
    drawBitmapString("Only the button in front counts the click.", 60, 130);
    drawBitmapString("Clicks land on the turning buttons too.", 520, 130);
}
