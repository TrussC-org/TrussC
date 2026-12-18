// =============================================================================
// screenshotExample - Watch animated circles and save the window image with saveScreenshot().
//
// Requests a screenshot and displays the resulting file information.
// =============================================================================

#include "tcApp.h"

namespace fs = std::filesystem;

void tcApp::setup() {
    screenshotListener = onScreenshotSave().listen([this](ScreenshotSaveEventArgs& e) {
        if (e.result) { ++screenshotCount; logNotice("tcApp") << "Saved: " << e.path.string(); }
        else logWarning("tcApp") << e.result.message;
    });
    logNotice("tcApp") << "screenshotExample: saveScreenshot() Demo";
    logNotice("tcApp") << "  - Press SPACE to capture screenshot";
    logNotice("tcApp") << "  - Uses OS window capture (no FBO needed)";

    // Save path (data folder)
    savePath = getDataPath("");
    logNotice("tcApp") << "Screenshots will be saved to: " << savePath.string();
}

void tcApp::update() {
    time = getElapsedTime();
}

void tcApp::draw() {
    // Clear background (dark blue-purple)
    clear(0.2f, 0.2f, 0.3f);

    // Demo drawing: rotating circles
    int numCircles = 12;
    float centerX = getWindowWidth() / 2.0f;
    float centerY = getWindowHeight() / 2.0f;
    float radius = 150.0f;

    for (int i = 0; i < numCircles; i++) {
        float angle = (float(i) / numCircles) * TAU + time;
        float x = centerX + cos(angle) * radius;
        float y = centerY + sin(angle) * radius;

        // Change hue
        float hue = float(i) / numCircles;
        Color c = Color::fromHSB(hue, 0.8f, 1.0f);
        setColor(c);

        float circleRadius = 30.0f + sin(time * 2.0f + i) * 10.0f;
        drawCircle(x, y, circleRadius);
    }

    // Large circle in center
    setColor(1.0f);
    drawCircle(centerX, centerY, 50.0f + sin(time * 3.0f) * 20.0f);

    // Grid lines
    setColor(1.0f, 1.0f, 1.0f, 0.2f);
    for (int x = 0; x < getWindowWidth(); x += 50) {
        drawLine(x, 0, x, getWindowHeight());
    }
    for (int y = 0; y < getWindowHeight(); y += 50) {
        drawLine(0, y, getWindowWidth(), y);
    }

    // Display information
    drawBitmapStringHighlight("saveScreenshot() Demo", 10, 20,
        Color(0, 0, 0, 0.7f), Color(1, 1, 1));

    string sizeStr = "Window: " + to_string(getWindowWidth()) + "x" + to_string(getWindowHeight());
    drawBitmapStringHighlight(sizeStr, 10, 40,
        Color(0, 0, 0, 0.7f), Color(1, 1, 1));

    drawBitmapStringHighlight("Press SPACE to capture", 10, 60,
        Color(0, 0, 0, 0.7f), Color(1, 1, 1));

    string countStr = "Saved: " + to_string(screenshotCount);
    drawBitmapStringHighlight(countStr, 10, 80,
        Color(0, 0, 0, 0.7f), Color(1, 1, 1));
}

void tcApp::keyPressed(int key) {
    if (key == ' ') {
        string filename = "screenshot_" + to_string(requestedCount++) + ".png";
        fs::path filepath = savePath / filename;

        // Queue the finished frame; the listener reports when the file is written.
        if (saveScreenshot(filepath)) {
            logNotice("tcApp") << "Queued: " << filepath.string();
        } else {
            logWarning("tcApp") << "Failed to save: " << filepath.string();
        }
    }
}
