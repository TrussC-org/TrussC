// =============================================================================
// 3DPrimitivesExample - The ready-made 3D shapes, each one a Mesh from a create...() function.
//
// Round shapes are built from flat triangles. The last arguments of the
// create...() functions say how many: more of them look smoother and cost more.
//
// 1-4 changes how finely the shapes are divided. W shows or hides the triangles.
// Drag to turn the camera.
// =============================================================================

#include "tcApp.h"

static const char* kNames[] = {
    "createPlane", "createBox", "createSphere", "createIcoSphere",
    "createCylinder", "createCapsule", "createCone", "createTorus",
};

// Under lights a color looks paler than the same color drawn flat, so these are deeper
static const Color kColors[] = {
    Color(0.85f, 0.16f, 0.14f), Color(0.90f, 0.55f, 0.08f), Color(0.12f, 0.62f, 0.28f), Color(0.10f, 0.30f, 0.85f),
    Color(0.38f, 0.20f, 0.85f), Color(0.85f, 0.16f, 0.14f), Color(0.90f, 0.55f, 0.08f), Color(0.12f, 0.62f, 0.28f),
};

void tcApp::makeShapes() {
    // How many pieces around a round shape, for detail 1 to 4
    const int around[] = { 6, 12, 24, 48 };
    int n = around[detail - 1];

    shapes[0] = createPlane(130, 130, detail, detail);
    shapes[1] = createBox(100);
    shapes[2] = createSphere(65, n);
    shapes[3] = createIcoSphere(65, detail - 1);
    shapes[4] = createCylinder(42, 130, n);
    shapes[5] = createCapsule(36, 62, n);
    shapes[6] = createCone(52, 130, n);
    shapes[7] = createTorus(48, 20, n, n);
}

void tcApp::setup() {
    makeShapes();
    for (int i = 0; i < kShapes; i++) {
        materials[i] = Material::plastic(kColors[i], 0.7f);
    }

    cam.setDistance(760);
    cam.setElevation(0.04f * TAU);
    cam.enableMouseInput();

    keyLight.setDirectional(Vec3(0.5f, -1.0f, -0.8f));
    keyLight.setIntensity(2.0f);
    fillLight.setDirectional(Vec3(-0.8f, 0.3f, -0.4f));
    fillLight.setIntensity(0.8f);
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    Vec3 labels[kShapes];
    float turn = getElapsedTimef() * 0.4f;

    cam.begin();
    setCameraPos(cam.getPos());

    for (int i = 0; i < kShapes; i++) {
        float x = (i % 4 - 1.5f) * 210;
        float y = (i / 4 == 0) ? 110 : -130;

        pushMatrix();
        translate(x, y, 0);
        rotateY(turn);
        rotateX(0.05f * TAU);

        // The surface, lit
        clearLights();
        addLight(keyLight);
        addLight(fillLight);
        setMaterial(materials[i]);
        shapes[i].draw();

        // Its triangles, as plain dark lines
        if (wireframe) {
            clearMaterial();
            clearLights();
            setColor(0.07f, 0.08f, 0.10f);
            scale(1.01f);                 // a hair larger, so the lines stay in front of the surface
            shapes[i].drawWireframe();
        }
        popMatrix();

        labels[i] = worldToScreen(Vec3(x, y - 95, 0));   // where to write the name
    }
    clearMaterial();
    clearLights();
    cam.end();

    setColor(0.9f);
    drawBitmapString("detail: " + toString(detail) + "  (1-4)", 60, 50);
    drawBitmapString("W: triangles " + string(wireframe ? "on" : "off"), 60, 68);
    for (int i = 0; i < kShapes; i++) {
        drawBitmapString(kNames[i], labels[i].x, labels[i].y, Direction::Center, Direction::Top);
    }
}

void tcApp::keyPressed(int key) {
    if (key >= '1' && key <= '4') {
        detail = key - '0';
        makeShapes();
    }
    if (key == 'W') wireframe = !wireframe;
}
