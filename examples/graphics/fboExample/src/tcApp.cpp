// =============================================================================
// fboExample - Draw into an offscreen image, then use that image.
//
// An Fbo is an image you can draw into. Between begin() and end(), drawing
// goes into the Fbo instead of the window. Afterwards the Fbo is drawn like
// any image: at its own size, scaled, or only a part of it.
// =============================================================================

#include "tcApp.h"

// The part of the Fbo shown on the right, in Fbo pixels
static constexpr float kCropX = 100, kCropY = 75, kCropW = 200, kCropH = 150;

void tcApp::setup() {
    fbo.allocate(400, 300);
}

// A grid and a circle that travels around. Coordinates are those of the Fbo: (0, 0) is its top left.
void tcApp::drawScene() {
    setColor(0.25f);
    for (float x = 0; x <= 400; x += 50) drawLine(x, 0, x, 300);
    for (float y = 0; y <= 300; y += 50) drawLine(0, y, 400, y);

    float t = getElapsedTimef();
    setColor(0.95f, 0.42f, 0.40f);
    drawCircle(200 + cos(t * 0.7f) * 130, 150 + sin(t * 1.1f) * 90, 40);

    setColor(0.9f);
    drawBitmapString("Fbo 400 x 300", 12, 12);
}

void tcApp::draw() {
    // Draw into the Fbo. begin() with a color clears it first.
    fbo.begin(0.15f, 0.17f, 0.22f, 1.0f);
    drawScene();
    fbo.end();

    clear(0.07f, 0.08f, 0.10f);
    setColor(1.0f);

    // At its own size
    fbo.draw(60, 150);

    // Scaled to half
    fbo.draw(500, 150, 200, 150);

    // Only a part of it, at its own size
    fbo.getTexture().drawSubsection(720, 150, kCropW, kCropH, kCropX, kCropY, kCropW, kCropH);

    // Mark that part on the first one, and frame its copy in the same color
    noFill();
    setColor(0.98f, 0.80f, 0.38f);
    drawRect(60 + kCropX, 150 + kCropY, kCropW, kCropH);
    drawRect(720, 150, kCropW, kCropH);
    fill();

    setColor(0.9f);
    drawBitmapString("fbo.draw(x, y)", 60, 128);
    drawBitmapString("fbo.draw(x, y, w, h)", 500, 128);
    drawBitmapString("drawSubsection()", 720, 128);
    drawBitmapString("scaled to half", 500, 312);
    drawBitmapString("the framed part", 720, 312);
}
