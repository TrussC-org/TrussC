// =============================================================================
// depthTestExample - Let near things hide far things, whatever the drawing order.
//
// The stairs are drawn from the nearest step to the farthest one.
// With the depth test on, every pixel remembers how far away it is, and a
// farther step cannot paint over a nearer one. With the depth test off,
// whatever is drawn last ends up on top: the far steps cover the near ones.
//
// SPACE switches the depth test. Drag to turn the camera.
// =============================================================================

#include "tcApp.h"

static const int kSteps = 5;
static const float kStepWidth = 280, kStepRise = 54, kStepDepth = 110, kBoard = 8;

void tcApp::setup() {
    cam.setDistance(900);
    cam.setTarget(0, -40, 0);
    cam.setAzimuth(0.09f * TAU);
    cam.setElevation(0.07f * TAU);
    cam.enableMouseInput();
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    // A camera turns the depth test on for everything drawn inside it
    cam.begin();
    if (!depthTest) disableDepthTest();

    // From the nearest step (low, in front) to the farthest (tall, at the back)
    const float floorY = -kSteps * kStepRise / 2;
    for (int i = 0; i < kSteps; i++) {
        float gray = remap(i, 0, kSteps - 1, 0.3f, 1.0f);   // the higher the step, the whiter
        float height = (i + 1) * kStepRise;
        float z = (kSteps / 2 - i) * kStepDepth;

        // The block, darker, and on top of it the board you step on
        setColor(gray * 0.55f);
        drawBox(0, floorY + (height - kBoard) / 2, z, kStepWidth, height - kBoard, kStepDepth);
        setColor(gray);
        drawBox(0, floorY + height - kBoard / 2, z + 2, kStepWidth, kBoard, kStepDepth + 8);
    }

    cam.end();

    setColor(0.9f);
    drawBitmapString("depth test: " + string(depthTest ? "on" : "off"), 60, 50);
    drawBitmapString("SPACE: switch", 60, 68);
}

void tcApp::keyPressed(int key) {
    if (key == ' ') depthTest = !depthTest;
}
