// =============================================================================
// blendingExample - The same three circles drawn with each blend mode.
//
// Every panel has a dark-to-light backdrop, so you can see how a mode
// behaves over dark and over bright pixels as the circles travel down it.
// =============================================================================

#include "tcApp.h"

struct Mode { BlendMode mode; const char* name; const char* note; };
static const Mode kModes[] = {
    { BlendMode::Alpha,    "Alpha",    "transparency" },
    { BlendMode::Add,      "Add",      "glow"         },
    { BlendMode::Multiply, "Multiply", "shadow"       },
    { BlendMode::Screen,   "Screen",   "soft light"   },
    { BlendMode::Subtract, "Subtract", "darken"       },
    { BlendMode::Disabled, "Disabled", "overwrite"    },
};
static constexpr int kCount = 6;

static const Color kCircleColors[3] = {
    Color(0.95f, 0.40f, 0.35f, 0.8f),
    Color(0.40f, 0.85f, 0.55f, 0.8f),
    Color(0.35f, 0.55f, 0.95f, 0.8f),
};

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    // Panel layout: six panels in a row
    const float panelW = 136, panelH = 400, gap = 16;
    const float left = 32, top = 110;
    const int bands = 8;   // backdrop steps from dark to light

    float time = getElapsedTimef();

    for (int i = 0; i < kCount; i++) {
        float x = left + i * (panelW + gap);

        // Backdrop: bands from dark (top) to light (bottom)
        setBlendMode(BlendMode::Disabled);
        for (int b = 0; b < bands; b++) {
            setColor(0.05f + 0.85f * b / (bands - 1));
            drawRect(x, top + b * panelH / bands, panelW, panelH / bands);
        }

        // Three circles circling a point that moves up and down the panel
        setBlendMode(kModes[i].mode);
        Vec2 center(x + panelW / 2, top + panelH / 2 + sin(time * 0.5f) * 130);
        for (int c = 0; c < 3; c++) {
            float angle = time * 0.8f + c * TAU / 3;
            setColor(kCircleColors[c]);
            drawCircle(center + Vec2(cos(angle), sin(angle)) * 26, 38);
        }

        // Labels
        setBlendMode(BlendMode::Alpha);
        setColor(0.9f);
        drawBitmapString(kModes[i].name, x, top - 22);
        setColor(0.55f);
        drawBitmapString(kModes[i].note, x, top + panelH + 10);
    }

    setColor(0.9f);
    drawBitmapString("Blend modes", left, 40);
    setColor(0.55f);
    drawBitmapString("setBlendMode(mode) changes how new pixels mix with what is already there.", left, 60);
}
