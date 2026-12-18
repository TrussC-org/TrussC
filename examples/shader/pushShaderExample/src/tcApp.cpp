// =============================================================================
// pushShaderExample - Apply a custom shader to ordinary drawing commands.
//
// Compare the same shapes with and without pushShader/popShader.
// Immediate lines bypass this shader path; use triangle-based strokes instead.
// =============================================================================

#include "tcApp.h"

void tcApp::setup() {
    // Load shader
    if (!shader.load(rainbow_shader_desc)) {
        logError("tcApp") << "Failed to load shader";
    }

    createStarMesh();
}

void tcApp::createStarMesh() {
    // Create a 5-pointed star mesh
    starMesh.setMode(PrimitiveMode::TriangleFan);
    starMesh.clear();

    float outerRadius = 40.0f;
    float innerRadius = 16.0f;
    int points = 5;

    // Center vertex
    starMesh.addVertex(0, 0, 0);
    starMesh.addColor(colors::white);

    // Star points
    for (int i = 0; i <= points * 2; i++) {
        float angle = (float)i / (points * 2) * TAU - TAU * 0.25f;
        float radius = (i % 2 == 0) ? outerRadius : innerRadius;
        float x = cos(angle) * radius;
        float y = sin(angle) * radius;
        starMesh.addVertex(x, y, 0);
        starMesh.addColor(colors::yellow);
    }
}

// Six kinds of drawing, side by side, centered on y = 0
void tcApp::drawShapes() {
    setColor(0.95f, 0.42f, 0.40f);
    drawRect(75, -35, 90, 70);

    setColor(0.35f, 0.60f, 0.95f);
    drawCircle(264, 0, 40);

    setColor(0.45f, 0.85f, 0.60f);
    drawTriangle(363, 35, 453, 35, 408, -40);

    setColor(0.66f, 0.52f, 0.95f);
    beginShape();
    vertex(517, -35);
    vertex(587, -35);
    vertex(597, 5);
    vertex(552, 38);
    vertex(507, 5);
    endShape(true);

    pushMatrix();
    translate(696, 0);
    starMesh.draw();
    popMatrix();

    // A thick line. drawLine() is not drawn while a shader is pushed; strokes are.
    setColor(0.98f, 0.80f, 0.38f);
    setStrokeWeight(8.0f);
    setStrokeCap(StrokeCap::Round);
    setStrokeJoin(StrokeJoin::Round);
    beginStroke();
    vertex(795, -15);
    vertex(825, 15);
    vertex(855, -15);
    vertex(885, 15);
    endStroke();
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    // Values the shader reads
    vs_params_t vsParams = {};
    vsParams.screenSize[0] = getWindowWidth();
    vsParams.screenSize[1] = getWindowHeight();

    effect_params_t fsParams = {};
    fsParams.time = getElapsedTimef();
    fsParams.effectStrength = effectStrength;

    // Top row: ordinary drawing
    pushMatrix();
    translate(0, 210);
    drawShapes();
    popMatrix();

    // Bottom row: the same calls between pushShader() and popShader()
    pushMatrix();
    translate(0, 430);
    pushShader(shader);
    shader.setUniform(1, &vsParams, sizeof(vsParams));
    shader.setUniform(0, &fsParams, sizeof(fsParams));
    drawShapes();
    popShader();
    popMatrix();

    setColor(0.9f);
    drawBitmapString("UP / DOWN: effect strength " + toString(effectStrength * 100, 0) + "%", 60, 50);
    drawBitmapString("Normal", 60, 130);
    drawBitmapString("Between pushShader() and popShader()", 60, 350);
    drawBitmapString("drawRect", 75, 510);
    drawBitmapString("drawCircle", 224, 510);
    drawBitmapString("drawTriangle", 363, 510);
    drawBitmapString("beginShape", 507, 510);
    drawBitmapString("Mesh", 656, 510);
    drawBitmapString("beginStroke", 795, 510);
}

void tcApp::keyPressed(int key) {
    if (key == KEY_UP)   effectStrength = min(1.0f, effectStrength + 0.1f);
    if (key == KEY_DOWN) effectStrength = max(0.0f, effectStrength - 0.1f);
}
