// =============================================================================
// fboBlendModeExample - Blend modes work the same inside an Fbo.
//
// A row of tiles (one per blend mode) is drawn twice:
// top row straight to the screen with circles, bottom row into an Fbo with
// squares. Where the shapes overlap, both rows should show the same colors.
// =============================================================================

#include "tcApp.h"

struct Mode { BlendMode mode; const char* name; };
static const Mode kModes[] = {
    { BlendMode::Alpha,    "Alpha"    },
    { BlendMode::Add,      "Add"      },
    { BlendMode::Multiply, "Multiply" },
    { BlendMode::Screen,   "Screen"   },
    { BlendMode::Subtract, "Subtract" },
};
static constexpr int kCount = 5;
static constexpr float kTile = 150;            // tile size
static constexpr float kStep = 164;            // tile + gap
static constexpr float kRowW = kStep * kCount;

void tcApp::setup() {
    fbo_.allocate(int(kRowW), int(kTile));
}

// One of the three overlapping shapes in a tile
static void drawShape(Shape shape, float x, float y) {
    if (shape == Shape::Circle) drawCircle(x, y, 38);
    else drawRect(x - 34, y - 34, 68, 68);
}

// Each tile: a gray background, then red, green and blue shapes
// drawn with that tile's blend mode
void tcApp::drawRow(Shape shape) {
    for (int i = 0; i < kCount; i++) {
        pushMatrix();
        translate(i * kStep, 0);

        setBlendMode(BlendMode::Alpha);
        setColor(0.5f);
        drawRect(0, 0, kTile, kTile);

        setBlendMode(kModes[i].mode);
        setColor(0.80f, 0.20f, 0.20f);
        drawShape(shape, 55, 54);
        setColor(0.20f, 0.70f, 0.25f);
        drawShape(shape, 95, 66);
        setColor(0.20f, 0.30f, 0.85f);
        drawShape(shape, 75, 98);

        popMatrix();
    }
    resetBlendMode();
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    const float left = 120, top = 160, bottom = 370;

    // Top row: circles, straight to the screen
    pushMatrix();
    translate(left, top);
    drawRow(Shape::Circle);
    popMatrix();

    // Bottom row: squares inside an Fbo, then the Fbo on screen
    fbo_.begin(0.07f, 0.08f, 0.10f, 1.0f);
    drawRow(Shape::Square);
    fbo_.end();
    setColor(1.0f);
    fbo_.draw(left, bottom);

    // Labels
    setColor(0.9f);
    drawBitmapString("Blend modes: screen vs. Fbo", left, 70);
    for (int i = 0; i < kCount; i++) {
        drawBitmapString(kModes[i].name, left + i * kStep, top - 22);
    }
    setColor(0.55f);
    drawBitmapString("Circles or squares, the overlaps show the same colors.", left, 90);
    drawBitmapString("SCREEN", 40, top + kTile / 2);
    drawBitmapString("FBO", 40, bottom + kTile / 2);
}
