// =============================================================================
// stencilExample - Draw only inside (or outside) shapes of any form.
//
// The stencil buffer is an invisible image the same size as the screen.
// In shape mode, drawing goes into that invisible image instead of the screen.
// After that, every pixel is either in the shapes or not:
// inside mode draws only where the shapes are, outside mode only where they
// are not. Unlike rectangle clipping, the mask can be any shapes, and they combine.
// =============================================================================

#include "tcApp.h"

static const Color kStripes[4] = {
    Color(0.95f, 0.42f, 0.40f), Color(0.98f, 0.80f, 0.38f),
    Color(0.45f, 0.85f, 0.60f), Color(0.35f, 0.60f, 0.95f),
};

// The mask: a circle and a triangle, overlapping
static void drawMaskShapes(float cx, float cy) {
    drawCircle(cx - 50, cy - 40, 90);
    drawTriangle(cx + 20, cy - 70, cx - 60, cy + 130, cx + 140, cy + 130);
}

// A square filled with colored stripes that slide sideways
static void drawStripes(float x, float y, float size) {
    const float stripeW = 38;
    float slide = fmod(getElapsedTimef() * 30, stripeW * 4);
    for (int i = -4; i < size / stripeW + 1; i++) {
        float x0 = max(x, x + i * stripeW + slide);
        float x1 = min(x + size, x + (i + 1) * stripeW + slide);
        if (x1 <= x0) continue;
        setColor(kStripes[(i + 4) % 4]);
        drawRect(x0, y, x1 - x0, size);
    }
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    const float size = 380, top = 130;
    const float leftX = 70, rightX = 510;

    // Start each frame with an empty stencil
    clearStencil();

    // Shape mode: these shapes go into the stencil, not onto the screen
    setStencilDesc(StencilDesc::shape());
    drawMaskShapes(leftX + size / 2, top + size / 2);
    drawMaskShapes(rightX + size / 2, top + size / 2);
    drawCircle(getMouseX(), getMouseY(), 50);   // one more shape that follows the mouse

    // Inside mode: the stripes appear only where the shapes are
    setStencilDesc(StencilDesc::inside());
    drawStripes(leftX, top, size);

    // Outside mode: the stripes appear everywhere except the shapes
    setStencilDesc(StencilDesc::outside());
    drawStripes(rightX, top, size);

    // Back to normal drawing
    resetStencilDesc();

    setColor(0.9f);
    drawBitmapString("Stencil: the same shapes used as a mask, two ways", leftX, 60);
    drawBitmapString("StencilDesc::inside()", leftX, top - 22);
    drawBitmapString("StencilDesc::outside()", rightX, top - 22);
    setColor(0.55f);
    drawBitmapString("Move the mouse: its circle is part of the mask too.", leftX, 80);
}
