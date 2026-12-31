// =============================================================================
// keyboardExample - Key events and key state.
//
// keyPressed() / keyReleased() are called once per key, with a key code.
// isKeyPressed() tells whether a key is held down right now; the square uses
// it to move while an arrow key is held.
// =============================================================================

#include "tcApp.h"

// The stage the square moves in
static constexpr float kStageX = 420, kStageY = 110, kStageW = 480, kStageH = 430;
static constexpr float kSquare = 60;

// A readable name for a key code
static string keyName(int key) {
    switch (key) {
        case KEY_SPACE:     return "SPACE";
        case KEY_ENTER:     return "ENTER";
        case KEY_TAB:       return "TAB";
        case KEY_ESCAPE:    return "ESCAPE";
        case KEY_BACKSPACE: return "BACKSPACE";
        case KEY_LEFT:      return "LEFT";
        case KEY_RIGHT:     return "RIGHT";
        case KEY_UP:        return "UP";
        case KEY_DOWN:      return "DOWN";
    }
    if (key > 32 && key < 127) return string(1, char(key));   // letters arrive as capitals
    return "code " + toString(key);
}

// A key cap that lights up while its key is held
static void drawKeyCap(int key, const string& label, float x, float y) {
    if (isKeyPressed(key)) setColor(0.98f, 0.80f, 0.38f);
    else setColor(0.15f, 0.17f, 0.22f);
    drawRectRounded(x, y, 38, 38, 6);

    if (isKeyPressed(key)) setColor(0.07f, 0.08f, 0.10f);
    else setColor(0.55f);
    drawBitmapString(label, x + 15, y + 13);
}

void tcApp::update() {
    // Key state: move the square while an arrow key is held
    float step = 300 * getDeltaTime();
    if (isKeyPressed(KEY_LEFT))  squarePos.x -= step;
    if (isKeyPressed(KEY_RIGHT)) squarePos.x += step;
    if (isKeyPressed(KEY_UP))    squarePos.y -= step;
    if (isKeyPressed(KEY_DOWN))  squarePos.y += step;

    // Keep it inside the stage
    squarePos.x = clamp(squarePos.x, kStageX + kSquare / 2, kStageX + kStageW - kSquare / 2);
    squarePos.y = clamp(squarePos.y, kStageY + kSquare / 2, kStageY + kStageH - kSquare / 2);
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    // Stage and square
    setColor(0.15f, 0.17f, 0.22f);
    drawRect(kStageX, kStageY, kStageW, kStageH);
    setColor(0.35f, 0.60f, 0.95f);
    drawRect(squarePos.x - kSquare / 2, squarePos.y - kSquare / 2, kSquare, kSquare);

    setColor(0.9f);
    drawBitmapString("Press any key. Arrow keys move the square.", 60, 60);
    drawBitmapString("isKeyPressed()", kStageX, kStageY - 22);

    if (lastKey != 0) {
        drawBitmapString("last key: " + keyName(lastKey) + " (code " + toString(lastKey) + ")", 60, 130);
    }

    // Events, newest first
    drawBitmapString("events:", 60, 180);
    for (size_t i = 0; i < history.size(); i++) {
        drawBitmapString(history[i], 60, 200 + i * 18);
    }

    // Arrow keys
    drawKeyCap(KEY_UP,    "^", 102, 458);
    drawKeyCap(KEY_LEFT,  "<", 60,  500);
    drawKeyCap(KEY_DOWN,  "v", 102, 500);
    drawKeyCap(KEY_RIGHT, ">", 144, 500);
}

void tcApp::keyPressed(int key) {
    lastKey = key;
    history.push_front("keyPressed   " + keyName(key));
    if (history.size() > 10) history.pop_back();
}

void tcApp::keyReleased(int key) {
    history.push_front("keyReleased  " + keyName(key));
    if (history.size() > 10) history.pop_back();
}
