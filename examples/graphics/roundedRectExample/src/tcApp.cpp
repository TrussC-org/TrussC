// =============================================================================
// roundedRectExample - Compare sharp, rounded, squircle, and superellipse rectangles side by side.
// Compares four rectangle drawing methods:
//   - drawRect: sharp corners
//   - drawRectRounded: circular arc corners
//   - drawRectSquircle: curvature-continuous corners (iOS-style)
//   - drawSuperellipse: Lamé curve inscribed in the rect (Apple-icon-like)
// =============================================================================

#include "tcApp.h"

static const Color kText(0.9f), kDim(0.55f);
static const Color kCoral(0.95f, 0.42f, 0.40f), kGreen(0.45f, 0.85f, 0.60f);
static const Color kBlue(0.35f, 0.60f, 0.95f), kViolet(0.66f, 0.52f, 0.95f);

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    // --- Four kinds of rectangle, same size and corner radius ---
    const float size = 180, radius = 36;
    const float y = 110;

    setColor(kCoral);
    drawRect(60, y, size, size);

    setColor(kGreen);
    drawRectRounded(280, y, size, size, radius);       // corners are circle arcs

    setColor(kBlue);
    drawRectSquircle(500, y, size, size, radius);      // corners ease in smoothly (iOS style)

    setColor(kViolet);
    drawSuperellipse(720, y, size, size);              // the whole outline is one curve

    setColor(kText);
    drawBitmapString("drawRect", 60, y - 22);
    drawBitmapString("drawRectRounded", 280, y - 22);
    drawBitmapString("drawRectSquircle", 500, y - 22);
    drawBitmapString("drawSuperellipse", 720, y - 22);

    // --- Superellipse exponent n: from a star, through a circle (n = 2), to nearly a square ---
    const float ns[] = { 0.7f, 1.0f, 2.0f, 4.0f, 10.0f };
    const float small = 120, step = 180;
    const float y2 = 400;

    for (int i = 0; i < 5; i++) {
        float x = 60 + i * step;
        setColor(kViolet);
        drawSuperellipse(x, y2, small, small, ns[i]);
        setColor(kDim);
        drawBitmapString("n = " + toString(ns[i], 1), x, y2 + small + 12);
    }

    setColor(kText);
    drawBitmapString("drawSuperellipse(x, y, w, h, n)", 60, y2 - 22);
}
