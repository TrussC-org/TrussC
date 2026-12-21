// =============================================================================
// strokeMeshExample - Compare StrokeMesh caps, joins, closed stars, and a stroke with varying width.
//
// StrokeMesh turns a path into triangles for repeated drawing with stroke styling.
// =============================================================================

#include "tcApp.h"

// Layout: caps in rows, joins in columns, closed stars in a fourth column
static constexpr float kColX[4] = { 250, 430, 610, 790 };
static constexpr float kRowY[3] = { 130, 250, 370 };
static constexpr float kWaveY = 505;
static constexpr float kWidth = 16;

static constexpr StrokeCap kCaps[] = { StrokeCap::Butt, StrokeCap::Round, StrokeCap::Square };
static constexpr StrokeJoin kJoins[] = { StrokeJoin::Miter, StrokeJoin::Round, StrokeJoin::Bevel };

static const char* kCapNames[3]  = { "BUTT", "ROUND", "SQUARE" };
static const char* kJoinNames[3] = { "MITER", "ROUND", "BEVEL" };
static const Color kRowColors[3] = {
    Color(0.95f, 0.42f, 0.40f), Color(0.45f, 0.85f, 0.60f), Color(0.35f, 0.60f, 0.95f),
};
static const Color kYellow(0.98f, 0.80f, 0.38f);

void tcApp::setup() {
    // Open path: a zigzag for every cap / join combination
    for (int cap = 0; cap < 3; cap++) {
        for (int join = 0; join < 3; join++) {
            float cx = kColX[join], cy = kRowY[cap];

            StrokeMesh stroke;
            stroke.addVertex(cx - 60, cy);
            stroke.addVertex(cx - 15, cy - 35);
            stroke.addVertex(cx + 15, cy + 35);
            stroke.addVertex(cx + 60, cy);
            stroke.setWidth(kWidth);
            stroke.setCapType(kCaps[cap]);
            stroke.setJoinType(kJoins[join]);
            stroke.setColor(kRowColors[cap]);
            stroke.update();
            zigzags.push_back(stroke);
        }
    }

    // Closed path: a star has no ends, so only the join type matters
    for (int join = 0; join < 3; join++) {
        Path star;
        for (int i = 0; i < 10; i++) {
            float angle = i * TAU / 10 - TAU / 4;
            float r = (i % 2 == 0) ? 40 : 18;
            star.addVertex(kColX[3] + cos(angle) * r, kRowY[join] + sin(angle) * r);
        }
        star.close();

        StrokeMesh stroke;
        stroke.setShape(star);
        stroke.setWidth(kWidth);
        stroke.setJoinType(kJoins[join]);
        stroke.setColor(kYellow);
        stroke.update();
        stars.push_back(stroke);
    }

    // Variable width: every vertex carries its own width
    const int points = 60;
    for (int i = 0; i < points; i++) {
        float t = float(i) / (points - 1);
        float x = kColX[0] - 60 + t * (kColX[3] + 40 - (kColX[0] - 60));
        float y = kWaveY + sin(t * TAU) * 25;
        float width = 3 + 27 * sin(t * TAU / 2);   // thin, thick in the middle, thin
        wave.addVertexWithWidth(x, y, width);
    }
    wave.setColor(Color(0.9f));
    wave.setCapType(StrokeCap::Round);
    wave.setJoinType(StrokeJoin::Round);
    wave.update();
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    for (auto& s : zigzags) s.draw();
    for (auto& s : stars) s.draw();
    wave.draw();

    // Column headers: join types
    setColor(0.9f);
    for (int join = 0; join < 3; join++) {
        drawBitmapString(kJoinNames[join], kColX[join] - 60, 50);
    }
    drawBitmapString("closed path", kColX[3] - 40, 50);

    // Row labels: cap types (and the join of each star)
    for (int cap = 0; cap < 3; cap++) {
        drawBitmapString(kCapNames[cap], 60, kRowY[cap] - 6);
    }
    drawBitmapString("variable width", 60, kWaveY - 6);

    setColor(0.55f);
    drawBitmapString("cap / join", 60, 50);
    for (int join = 0; join < 3; join++) {
        drawBitmapString(kJoinNames[join], kColX[3] + 60, kRowY[join] - 6);
    }
}
