// =============================================================================
// clippingExample - Cut a node's children off at its edges.
//
// Two identical boxes hold the same bouncing balls. The balls travel a little
// past the edges of their box. The left box has setClipping(true), so the part
// of a ball outside the box is not drawn. The right box draws it.
// =============================================================================

#include "tcApp.h"

static constexpr float kBoxW = 340, kBoxH = 300, kBoxY = 190;
static constexpr float kLeftX = 80, kRightX = 540;
static constexpr float kOvershoot = 20;   // how far a ball's center may leave the box

void Ball::update() {
    Vec3 pos = getPos();
    pos.x += velocity.x * getDeltaTime();
    pos.y += velocity.y * getDeltaTime();

    // Turn around a little outside the box
    if (pos.x < -kOvershoot)             velocity.x = abs(velocity.x);
    if (pos.x > boxSize.x + kOvershoot)  velocity.x = -abs(velocity.x);
    if (pos.y < -kOvershoot)             velocity.y = abs(velocity.y);
    if (pos.y > boxSize.y + kOvershoot)  velocity.y = -abs(velocity.y);

    setPos(pos);
}

void Ball::draw() {
    setColor(color);
    drawCircle(0, 0, radius);
}

void tcApp::addBox(float x, bool clipping) {
    auto box = make_shared<Box>();
    box->setRect(x, kBoxY, kBoxW, kBoxH);
    box->setClipping(clipping);
    addChild(box);

    const Color colors[4] = {
        Color(0.95f, 0.42f, 0.40f), Color(0.98f, 0.80f, 0.38f),
        Color(0.45f, 0.85f, 0.60f), Color(0.35f, 0.60f, 0.95f),
    };
    const Vec2 starts[4]     = { {60, 70}, {250, 90}, {120, 230}, {290, 250} };
    const Vec2 velocities[4] = { {90, 60}, {-70, 80}, {60, -100}, {-110, -50} };

    for (int i = 0; i < 4; i++) {
        auto ball = make_shared<Ball>();
        ball->setPos(starts[i].x, starts[i].y);
        ball->velocity = velocities[i];
        ball->boxSize = Vec2(kBoxW, kBoxH);
        ball->color = colors[i];
        box->addChild(ball);
    }
}

void tcApp::setup() {
    addBox(kLeftX, true);
    addBox(kRightX, false);
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    setColor(0.9f);
    drawBitmapString("Clipping: children are cut off at the edges of their parent", kLeftX, 60);
    drawBitmapString("setClipping(true)", kLeftX, kBoxY - 60);
    drawBitmapString("setClipping(false)", kRightX, kBoxY - 60);
    setColor(0.55f);
    drawBitmapString("Both boxes hold the same balls.", kLeftX, 80);
}
