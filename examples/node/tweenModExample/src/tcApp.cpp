// =============================================================================
// tweenModExample - Animate a node with TweenMod.
//
// Add a TweenMod to a node, then say where it should end up:
//     tween->moveTo(x, y).duration(1).ease(EaseType::Cubic, EaseMode::InOut).start();
// moveTo, scaleTo and rotateBy can be chained into one animation.
// The three small boxes make the same move with different easing curves.
// =============================================================================

#include "tcApp.h"

static const Color kCoral(0.95f, 0.42f, 0.40f), kGreen(0.45f, 0.85f, 0.60f);
static const Color kBlue(0.35f, 0.60f, 0.95f), kYellow(0.98f, 0.80f, 0.38f);
static const Color kViolet(0.66f, 0.52f, 0.95f);

static constexpr float kStartX = 300, kTargetX = 780;

shared_ptr<Box> tcApp::addBox(float y, float size, Color color) {
    auto box = make_shared<Box>(kStartX, y, size, color);
    addChild(box);
    boxes.push_back(box);
    return box;
}

void tcApp::setup() {
    moveBox   = addBox(120, 56, kBlue);
    scaleBox  = addBox(200, 56, kGreen);
    rotateBox = addBox(280, 56, kCoral);
    comboBox  = addBox(360, 56, kYellow);

    cubicBox   = addBox(470, 24, kViolet);
    elasticBox = addBox(510, 24, kViolet);
    bounceBox  = addBox(550, 24, kViolet);

    play();
}

void tcApp::play() {
    for (auto& box : boxes) box->reset();

    moveBox->tween->moveTo(kTargetX, 120)
        .duration(1.0f)
        .ease(EaseType::Cubic, EaseMode::InOut)
        .start();

    scaleBox->tween->scaleTo(1.6f)
        .duration(1.0f)
        .ease(EaseType::Back, EaseMode::Out)      // overshoots, then settles
        .start();

    rotateBox->tween->rotateBy(TAU)
        .duration(1.0f)
        .ease(EaseType::Cubic, EaseMode::InOut)
        .start();

    // All three at once
    comboBox->tween->moveTo(kTargetX, 360)
        .scaleTo(1.4f)
        .rotateBy(TAU / 2)
        .duration(1.0f)
        .ease(EaseType::Cubic, EaseMode::InOut)
        .start();

    // The same move, three easing curves
    cubicBox->tween->moveTo(kTargetX, 470).duration(1.0f).ease(EaseType::Cubic, EaseMode::Out).start();
    elasticBox->tween->moveTo(kTargetX, 510).duration(1.0f).ease(EaseType::Elastic, EaseMode::Out).start();
    bounceBox->tween->moveTo(kTargetX, 550).duration(1.0f).ease(EaseType::Bounce, EaseMode::Out).start();
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    // Where the moving boxes are headed
    setColor(0.3f);
    drawLine(kTargetX, 80, kTargetX, 570);

    setColor(0.9f);
    drawBitmapString("SPACE: play again", 60, 50);
    drawBitmapString("moveTo()", 60, 114);
    drawBitmapString("scaleTo()", 60, 194);
    drawBitmapString("rotateBy()", 60, 274);
    drawBitmapString("all three", 60, 354);
    drawBitmapString("EaseType::Cubic", 60, 464);
    drawBitmapString("EaseType::Elastic", 60, 504);
    drawBitmapString("EaseType::Bounce", 60, 544);
}

void tcApp::keyPressed(int key) {
    if (key == KEY_SPACE) play();
}
