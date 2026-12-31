// =============================================================================
// coordinateConversionExample - Convert between the window and the 3D world.
//
// The blue sheet is the plane z = 0 of the 3D world.
//
// screenToWorld(): from a point on the window to a point in the world.
// screenToWorld(mouse, 0) gives the point of the sheet under the mouse:
// the ring follows it, and a click leaves a marker there.
//
// worldToScreen(): the other way, from a point in the world to the window.
// It tells where to write the coordinates next to each marker.
//
// Both use the current camera, so call them between cam.begin() and cam.end().
// =============================================================================

#include "tcApp.h"

void tcApp::setup() {
    cam.setDistance(620);
    cam.setAzimuth(-0.09f * TAU);     // look at the sheet from the side
    cam.setElevation(0.06f * TAU);    // and from a little above
    cam.enableMouseInput();           // drag to turn the camera
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    cam.begin();

    // The sheet: the plane z = 0, as a grid of 500 x 300 with a line every 50
    setColor(0.35f, 0.60f, 0.95f, 0.5f);
    for (float x = -250; x <= 250; x += 50) drawLine(x, -150, 0, x, 150, 0);
    for (float y = -150; y <= 150; y += 50) drawLine(-250, y, 0, 250, y, 0);
    setColor(0.35f, 0.60f, 0.95f, 0.12f);
    drawRect(-250, -150, 500, 300);

    // Window -> world: where the mouse is on the sheet
    pointer = screenToWorld(getMousePos(), 0);

    // What follows lies exactly on the sheet, so draw it without the depth test
    disableDepthTest();

    // The x and y axes, crossing at the origin (0, 0, 0)
    setColor(0.9f);
    drawLine(-250, 0, 0, 250, 0, 0);
    drawLine(0, -150, 0, 0, 150, 0);

    noFill();
    drawCircle(pointer, 14);
    fill();
    setColor(0.98f, 0.80f, 0.38f);
    for (const Vec3& marker : markers) {
        drawCircle(marker, 10);
    }
    enableDepthTest();

    // World -> window: where each marker is on the window
    vector<Vec3> labelPositions;
    for (const Vec3& marker : markers) {
        labelPositions.push_back(worldToScreen(marker));
    }

    Vec3 xEnd = worldToScreen(Vec3(250, 0, 0));
    Vec3 yEnd = worldToScreen(Vec3(0, 150, 0));

    cam.end();

    // The labels are ordinary 2D drawing, at the converted positions
    setColor(0.9f);
    for (size_t i = 0; i < markers.size(); i++) {
        string text = toString(markers[i].x, 0) + ", " + toString(markers[i].y, 0);
        drawBitmapString(text, labelPositions[i].x + 16, labelPositions[i].y - 6);
    }

    drawBitmapString("x = 250", xEnd.x + 10, xEnd.y - 6);
    drawBitmapString("y = 150", yEnd.x - 28, yEnd.y - 22);

    drawBitmapString("Click the sheet to leave a marker. Drag to turn the camera.", 60, 50);
}

void tcApp::mousePressed(const MouseEventArgs& e) {
    markers.push_back(pointer);
}
