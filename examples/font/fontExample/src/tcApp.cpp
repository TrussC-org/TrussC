// =============================================================================
// fontExample - Draw text with a TrueType font.
//
// Left:  the same font at three sizes, and the box that getBBox() reports.
// Right: how the position you pass to drawString() relates to the text
//        (horizontal and vertical alignment), and line height.
// The red lines and dots mark the positions passed to drawString().
// =============================================================================

#include "tcApp.h"

void tcApp::setup() {
    // TC_FONT_SANS is a sans-serif font that exists on every platform
    small.load(TC_FONT_SANS, 14);
    medium.load(TC_FONT_SANS, 24);
    large.load(TC_FONT_SANS, 48);
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    const float left = 60, right = 520;
    const string lines = "Line 1\nLine 2\nLine 3";

    // ---- Guides: the positions passed to drawString() ----
    setColor(0.95f, 0.42f, 0.40f);
    drawLine(right + 190, 114, right + 190, 210);        // x for the horizontal alignment
    drawLine(right, 300, right + 380, 300);              // y for the vertical alignment

    // The box getBBox() reports, placed at the text position
    Rect box = large.getBBox("Bounding box");
    noFill();
    drawRect(left + box.x, 400 + box.y, box.width, box.height);
    fill();

    // ---- Labels ----
    setColor(0.55f);
    drawBitmapString("48 px", left, 92);
    drawBitmapString("24 px", left, 196);
    drawBitmapString("14 px", left, 266);
    drawBitmapString("getBBox()", left, 366);
    drawBitmapString("Left, Center, Right", right, 92);
    drawBitmapString("Top, Center, Bottom, Baseline", right, 256);
    drawBitmapString("0.8 em", right, 366);
    drawBitmapString("default", right + 130, 366);
    drawBitmapString("1.5 em", right + 260, 366);

    // ---- Text ----
    setColor(0.9f);

    // Sizes
    large.drawString("Hello, TrussC!", left, 112);
    medium.drawString("The quick brown fox jumps", left, 216);
    small.drawString("The quick brown fox jumps over the lazy dog.", left, 286);
    large.drawString("Bounding box", left, 400);

    // Horizontal alignment: which side of the text sits on x
    medium.drawString("Left", right + 190, 118, Left, Top);
    medium.drawString("Center", right + 190, 148, Center, Top);
    medium.drawString("Right", right + 190, 178, Right, Top);

    // Vertical alignment: which part of the text sits on y
    medium.drawString("Top", right, 300, Left, Top);
    medium.drawString("Center", right + 70, 300, Left, Center);
    medium.drawString("Bottom", right + 170, 300, Left, Bottom);
    medium.drawString("Baseline", right + 275, 300, Left, Baseline);

    // Line height
    medium.setLineHeightEm(0.8f);
    medium.drawString(lines, right, 388);
    medium.resetLineHeight();
    medium.drawString(lines, right + 130, 388);
    medium.setLineHeightEm(1.5f);
    medium.drawString(lines, right + 260, 388);
    medium.resetLineHeight();
}
