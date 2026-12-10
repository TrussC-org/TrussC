// =============================================================================
// textureExample - Compare texture filters on a slime image and wrap modes on a brick image.
// =============================================================================
// Top row: Filter comparison (Nearest / Linear / Cubic) - Slime
// Bottom row: Wrap comparison (Repeat / ClampToEdge / MirroredRepeat) - Brick
// =============================================================================

#include "tcApp.h"
#include <cmath>
#include <algorithm>

void tcApp::setup() {
    logNotice("tcApp") << "=== textureExample ===";
    logNotice("tcApp") << "Texture Filter & Wrap Mode Demo";
    logNotice("tcApp") << "[UP/DOWN] Change scale";
    logNotice("tcApp") << "[1] Scale 4x  [2] Scale 8x  [3] Scale 16x  [4] Scale 32x";

    // --- For Filter comparison (Slime) ---
    imgOriginal_.allocate(SRC_SIZE, SRC_SIZE, 4);
    generatePixelArt(imgOriginal_);
    imgOriginal_.update();

    imgNearest_.allocate(SRC_SIZE, SRC_SIZE, 4);
    generatePixelArt(imgNearest_);
    imgNearest_.setFilter(TextureFilter::Nearest);
    imgNearest_.update();

    imgLinear_.allocate(SRC_SIZE, SRC_SIZE, 4);
    generatePixelArt(imgLinear_);
    imgLinear_.setFilter(TextureFilter::Linear);
    imgLinear_.update();

    // Cubic is generated in update()

    // --- For Wrap comparison (Brick) ---
    imgBrickRepeat_.allocate(BRICK_SIZE, BRICK_SIZE, 4);
    generateBrickPattern(imgBrickRepeat_);
    imgBrickRepeat_.setFilter(TextureFilter::Nearest);
    imgBrickRepeat_.setWrap(TextureWrap::Repeat);
    imgBrickRepeat_.update();

    imgBrickClamp_.allocate(BRICK_SIZE, BRICK_SIZE, 4);
    generateBrickPattern(imgBrickClamp_);
    imgBrickClamp_.setFilter(TextureFilter::Nearest);
    imgBrickClamp_.setWrap(TextureWrap::ClampToEdge);
    imgBrickClamp_.update();

    imgBrickMirrored_.allocate(BRICK_SIZE, BRICK_SIZE, 4);
    generateBrickPattern(imgBrickMirrored_);
    imgBrickMirrored_.setFilter(TextureFilter::Nearest);
    imgBrickMirrored_.setWrap(TextureWrap::MirroredRepeat);
    imgBrickMirrored_.update();
}

void tcApp::update() {
    // Regenerate Cubic image when scale changes
    if (scale_ != lastScale_) {
        int newSize = (int)(SRC_SIZE * scale_);
        upscaleBicubic(imgOriginal_, imgCubic_, newSize, newSize);
        imgCubic_.setFilter(TextureFilter::Nearest);
        imgCubic_.update();
        lastScale_ = scale_;
    }
}

void tcApp::draw() {
    clear(0.15f, 0.15f, 0.18f);

    float w = getWidth();
    float h = getHeight();

    // Title
    setColor(1.0f, 1.0f, 1.0f);
    drawBitmapString("Texture Filter & Wrap Mode Demo", 20, 25);
    setColor(0.6f, 0.6f, 0.6f);
    drawBitmapString("Scale: " + to_string((int)scale_) + "x  [UP/DOWN or 1-4]", 20, 42);

    // Layout calculation
    float margin = 15;
    float headerHeight = 55;
    float labelHeight = 20;
    float availWidth = w - margin * 4;
    float availHeight = h - headerHeight - margin * 3 - labelHeight * 2;
    float colWidth = availWidth / 3;
    float rowHeight = availHeight / 2;

    float imgSize = std::min<float>(colWidth - 20, rowHeight - 30);

    // --- Top row: Filter comparison (Slime) ---
    float row1Y = headerHeight + (rowHeight - imgSize) / 2;

    // Row label
    setColor(0.8f, 0.8f, 0.8f);
    drawBitmapString("Filter:", margin, row1Y - 5);

    for (int i = 0; i < 3; i++) {
        float x = margin + i * (colWidth + margin) + (colWidth - imgSize) / 2;

        // Background
        setColor(0.25f, 0.25f, 0.28f);
        drawRect(x - 3, row1Y - 3, imgSize + 6, imgSize + 6);

        // Image
        setColor(1.0f, 1.0f, 1.0f);
        if (i == 0) {
            imgNearest_.draw(x, row1Y, imgSize, imgSize);
            setColor(0.4f, 0.8f, 1.0f);
            drawBitmapString("NEAREST", x + imgSize / 2 - 28, row1Y + imgSize + 15);
        } else if (i == 1) {
            imgLinear_.draw(x, row1Y, imgSize, imgSize);
            setColor(1.0f, 0.8f, 0.4f);
            drawBitmapString("LINEAR", x + imgSize / 2 - 24, row1Y + imgSize + 15);
        } else {
            imgCubic_.draw(x, row1Y, imgSize, imgSize);
            setColor(0.8f, 1.0f, 0.4f);
            drawBitmapString("CUBIC", x + imgSize / 2 - 20, row1Y + imgSize + 15);
        }
    }

    // --- Bottom row: Wrap comparison (Brick) ---
    float row2Y = headerHeight + rowHeight + margin + (rowHeight - imgSize) / 2;

    // Row label
    setColor(0.8f, 0.8f, 0.8f);
    drawBitmapString("Wrap:", margin, row2Y - 5);

    // For Wrap mode, set UV outside 0-1 range to show repetition
    // Use drawSubsection to extend UV range
    float uvScale = 4.0f;  // Display 4x4 tiles

    for (int i = 0; i < 3; i++) {
        float x = margin + i * (colWidth + margin) + (colWidth - imgSize) / 2;

        // Background
        setColor(0.25f, 0.25f, 0.28f);
        drawRect(x - 3, row2Y - 3, imgSize + 6, imgSize + 6);

        // Image (draw with extended UV range)
        setColor(1.0f, 1.0f, 1.0f);
        if (i == 0) {
            imgBrickRepeat_.getTexture().drawSubsection(x, row2Y, imgSize, imgSize,
                                           0, 0, BRICK_SIZE * uvScale, BRICK_SIZE * uvScale);
            setColor(1.0f, 0.6f, 0.6f);
            drawBitmapString("REPEAT", x + imgSize / 2 - 24, row2Y + imgSize + 15);
        } else if (i == 1) {
            imgBrickClamp_.getTexture().drawSubsection(x, row2Y, imgSize, imgSize,
                                          0, 0, BRICK_SIZE * uvScale, BRICK_SIZE * uvScale);
            setColor(0.6f, 1.0f, 0.6f);
            drawBitmapString("CLAMP", x + imgSize / 2 - 20, row2Y + imgSize + 15);
        } else {
            imgBrickMirrored_.getTexture().drawSubsection(x, row2Y, imgSize, imgSize,
                                             0, 0, BRICK_SIZE * uvScale, BRICK_SIZE * uvScale);
            setColor(0.6f, 0.6f, 1.0f);
            drawBitmapString("MIRRORED", x + imgSize / 2 - 32, row2Y + imgSize + 15);
        }
    }

    // Original size display
    setColor(0.5f, 0.5f, 0.5f);
    drawBitmapString("Original:", w - 100, h - 45);
    setColor(1.0f, 1.0f, 1.0f);
    imgOriginal_.draw(w - 100, h - 30, SRC_SIZE, SRC_SIZE);
    imgBrickRepeat_.draw(w - 50, h - 30, BRICK_SIZE * 2, BRICK_SIZE * 2);
}

void tcApp::keyPressed(int key) {
    if (key == SAPP_KEYCODE_UP) {
        scale_ = std::min<float>(scale_ * 2.0f, 32.0f);
        logNotice("tcApp") << "Scale: " << scale_ << "x";
    } else if (key == SAPP_KEYCODE_DOWN) {
        scale_ = std::max<float>(scale_ / 2.0f, 2.0f);
        logNotice("tcApp") << "Scale: " << scale_ << "x";
    } else if (key == '1') {
        scale_ = 4.0f;
    } else if (key == '2') {
        scale_ = 8.0f;
    } else if (key == '3') {
        scale_ = 16.0f;
    } else if (key == '4') {
        scale_ = 32.0f;
    }
}

// ---------------------------------------------------------------------------
// Bicubic interpolation weight function (Catmull-Rom spline)
// ---------------------------------------------------------------------------
float tcApp::cubicWeight(float t) {
    t = fabs(t);
    if (t < 1.0f) {
        return (1.5f * t - 2.5f) * t * t + 1.0f;
    } else if (t < 2.0f) {
        return ((-0.5f * t + 2.5f) * t - 4.0f) * t + 2.0f;
    }
    return 0.0f;
}

// ---------------------------------------------------------------------------
// Upscale with bicubic interpolation
// ---------------------------------------------------------------------------
void tcApp::upscaleBicubic(const Image& src, Image& dst, int newWidth, int newHeight) {
    int srcW = src.getWidth();
    int srcH = src.getHeight();

    dst.allocate(newWidth, newHeight, 4);

    for (int y = 0; y < newHeight; y++) {
        for (int x = 0; x < newWidth; x++) {
            float srcX = (x + 0.5f) * srcW / newWidth - 0.5f;
            float srcY = (y + 0.5f) * srcH / newHeight - 0.5f;

            int ix = (int)floor(srcX);
            int iy = (int)floor(srcY);
            float fx = srcX - ix;
            float fy = srcY - iy;

            float r = 0, g = 0, b = 0, a = 0;
            float weightSum = 0;

            for (int dy = -1; dy <= 2; dy++) {
                float wy = cubicWeight(fy - dy);
                int sy = clamp(iy + dy, 0, srcH - 1);

                for (int dx = -1; dx <= 2; dx++) {
                    float wx = cubicWeight(fx - dx);
                    int sx = clamp(ix + dx, 0, srcW - 1);

                    float w = wx * wy;
                    Color c = src.getColor(sx, sy);

                    r += c.r * w;
                    g += c.g * w;
                    b += c.b * w;
                    a += c.a * w;
                    weightSum += w;
                }
            }

            if (weightSum > 0) {
                r /= weightSum;
                g /= weightSum;
                b /= weightSum;
                a /= weightSum;
            }

            dst.setColor(x, y, Color(
                clamp(r, 0.0f, 1.0f),
                clamp(g, 0.0f, 1.0f),
                clamp(b, 0.0f, 1.0f),
                clamp(a, 0.0f, 1.0f)
            ));
        }
    }
}

// ---------------------------------------------------------------------------
// Generate pixel art (Slime)
// ---------------------------------------------------------------------------
void tcApp::generatePixelArt(Image& img) {
    // Make background transparent
    for (int y = 0; y < SRC_SIZE; y++) {
        for (int x = 0; x < SRC_SIZE; x++) {
            img.setColor(x, y, Color(0, 0, 0, 0));
        }
    }

    Color body(0.3f, 0.8f, 0.4f, 1.0f);
    Color bodyLight(0.5f, 0.9f, 0.6f, 1.0f);
    Color bodyDark(0.2f, 0.6f, 0.3f, 1.0f);
    Color eye(0.1f, 0.1f, 0.1f, 1.0f);
    Color eyeHighlight(1.0f, 1.0f, 1.0f, 1.0f);
    Color mouth(0.15f, 0.15f, 0.15f, 1.0f);

    for (int x = 5; x <= 10; x++) { img.setColor(x, 4, bodyLight); }
    for (int x = 4; x <= 11; x++) { img.setColor(x, 5, body); }
    for (int x = 3; x <= 12; x++) { img.setColor(x, 6, body); }
    for (int x = 3; x <= 12; x++) { img.setColor(x, 7, body); }
    for (int x = 3; x <= 12; x++) { img.setColor(x, 8, body); }
    for (int x = 3; x <= 12; x++) { img.setColor(x, 9, body); }
    for (int x = 4; x <= 11; x++) { img.setColor(x, 10, body); }
    for (int x = 5; x <= 10; x++) { img.setColor(x, 11, bodyDark); }
    for (int x = 6; x <= 9; x++) { img.setColor(x, 12, bodyDark); }

    img.setColor(5, 5, bodyLight);
    img.setColor(6, 5, bodyLight);
    img.setColor(4, 6, bodyLight);
    img.setColor(5, 6, bodyLight);

    img.setColor(5, 7, eye); img.setColor(6, 7, eye);
    img.setColor(5, 8, eye); img.setColor(6, 8, eye);
    img.setColor(5, 7, eyeHighlight);

    img.setColor(9, 7, eye); img.setColor(10, 7, eye);
    img.setColor(9, 8, eye); img.setColor(10, 8, eye);
    img.setColor(9, 7, eyeHighlight);

    img.setColor(7, 9, mouth);
    img.setColor(8, 9, mouth);

    img.setColor(3, 7, bodyDark); img.setColor(3, 8, bodyDark); img.setColor(3, 9, bodyDark);
    img.setColor(12, 7, bodyDark); img.setColor(12, 8, bodyDark); img.setColor(12, 9, bodyDark);
}

// ---------------------------------------------------------------------------
// Generate brick pattern (8x8)
// ---------------------------------------------------------------------------
void tcApp::generateBrickPattern(Image& img) {
    Color brick(0.8f, 0.4f, 0.3f, 1.0f);      // Brick color
    Color brickDark(0.6f, 0.3f, 0.2f, 1.0f);  // Dark brick
    Color mortar(0.5f, 0.5f, 0.45f, 1.0f);    // Mortar

    // Fill with mortar color
    for (int y = 0; y < BRICK_SIZE; y++) {
        for (int x = 0; x < BRICK_SIZE; x++) {
            img.setColor(x, y, mortar);
        }
    }

    // Top row bricks (rows 0-2, no offset)
    for (int y = 0; y < 3; y++) {
        for (int x = 0; x < 3; x++) {
            img.setColor(x, y, (y == 0 || x == 0) ? brickDark : brick);
        }
        for (int x = 4; x < 7; x++) {
            img.setColor(x, y, (y == 0 || x == 4) ? brickDark : brick);
        }
    }

    // Bottom row bricks (rows 4-6, half offset)
    for (int y = 4; y < 7; y++) {
        // Left half
        for (int x = 0; x < 1; x++) {
            img.setColor(x, y, (y == 4) ? brickDark : brick);
        }
        // Center
        for (int x = 2; x < 5; x++) {
            img.setColor(x, y, (y == 4 || x == 2) ? brickDark : brick);
        }
        // Right edge
        for (int x = 6; x < 8; x++) {
            img.setColor(x, y, (y == 4 || x == 6) ? brickDark : brick);
        }
    }
}
