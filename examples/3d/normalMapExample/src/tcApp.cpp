// =============================================================================
// normalMapExample - Add surface detail without adding geometry.
//
// Both spheres are the same smooth mesh with the same material. The right one
// also has a normal map: a texture that tells, for every pixel, which way the
// surface faces. Light then falls on it as if it had grooves, although the
// shape itself has not changed (look at its outline).
//
// A normal map stores a direction (x, y, z) as a color (r, g, b):
// -1..1 becomes 0..1. A flat surface is (0, 0, 1), the light blue (0.5, 0.5, 1).
// =============================================================================

#include "tcApp.h"

// A normal map of grooves that run around the sphere
void tcApp::makeNormalMap() {
    const int size = 256;
    const int grooves = 18;
    const float depth = 0.9f;

    Pixels pixels;
    pixels.allocate(size, size, 4);
    for (int y = 0; y < size; y++) {
        // The surface height is a wave along v; its slope tilts the normal up and down
        float v = float(y) / size;
        float slope = sin(v * TAU * grooves) * depth;
        Vec3 normal = Vec3(0, slope, 1).normalized();

        // Direction -> color
        Color color(normal.x * 0.5f + 0.5f, normal.y * 0.5f + 0.5f, normal.z * 0.5f + 0.5f);
        for (int x = 0; x < size; x++) {
            pixels.setColor(x, y, color);
        }
    }
    normalMap.allocate(pixels, TextureUsage::Immutable);
}

void tcApp::setup() {
    cam.setDistance(560);
    cam.setTarget(85, 0, 0);           // leave room on the right for the picture of the normal map
    cam.setElevation(0.04f * TAU);
    cam.enableMouseInput();

    sphere = createSphere(100, 64);

    // Surroundings to reflect, and two lights
    env.loadProcedural();
    setEnvironment(env);

    keyLight.setDirectional(Vec3(-0.5f, -1.0f, -0.8f));
    keyLight.setDiffuse(1.0f, 0.95f, 0.85f);
    keyLight.setIntensity(1.2f);

    fillLight.setDirectional(Vec3(0.7f, -0.3f, 0.4f));
    fillLight.setDiffuse(0.4f, 0.5f, 0.7f);
    fillLight.setIntensity(0.4f);

    makeNormalMap();

    smooth.setBaseColor(0.62f, 0.10f, 0.06f)
          .setMetallic(0.0f)
          .setRoughness(0.35f);

    ribbed = smooth;
    ribbed.setNormalMap(&normalMap);
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    cam.begin();

    clearLights();
    addLight(keyLight);
    addLight(fillLight);
    setCameraPos(cam.getPos());

    setMaterial(smooth);
    pushMatrix();
    translate(-115, 0, 0);
    sphere.draw();
    popMatrix();

    setMaterial(ribbed);
    pushMatrix();
    translate(115, 0, 0);
    sphere.draw();
    popMatrix();

    clearMaterial();

    // Where to write the labels: under each sphere
    Vec3 leftLabel = worldToScreen(Vec3(-115, -130, 0));
    Vec3 rightLabel = worldToScreen(Vec3(115, -130, 0));

    cam.end();

    // The normal map itself, as an ordinary image
    setColor(1.0f);
    normalMap.draw(700, 225, 150, 150);

    setColor(0.9f);
    drawBitmapString("the normal map", 700, 203);
    drawBitmapString("Its colors are directions,", 700, 387);
    drawBitmapString("not the sphere's color.", 700, 405);
    drawBitmapString("no normal map", leftLabel.x, leftLabel.y, Direction::Center, Direction::Top);
    drawBitmapString("setNormalMap()", rightLabel.x, rightLabel.y, Direction::Center, Direction::Top);
    drawBitmapString("The same mesh and material. Drag to turn the camera.", 60, 50);
}
