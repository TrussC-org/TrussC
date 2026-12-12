// =============================================================================
// meshTextureExample - Put a picture on a 3D shape with Mesh::draw(texture).
//
// Every corner of a mesh has a texture coordinate (u, v): the place in the
// picture that belongs there. u runs from 0 to 1 across the picture, v from
// 0 to 1 down it. The picture on the left is made so that you can read them:
// more red means a larger u, more green a larger v, and the white corner is (0, 0).
//
// How each shape made by create...() spreads the picture:
//   plane     the whole picture, once
//   box       the whole picture on each of the six sides
//   sphere    like a world map: u goes around, v from the top pole to the bottom
//   cylinder  u goes around the side, v from top to bottom
//   cone      u goes around, v from the tip to the base
//   torus     u goes around the ring, v around the tube
// (createIcoSphere() has no texture coordinates.)
// =============================================================================

#include "tcApp.h"

// A picture that shows its own coordinates
void tcApp::makeTexture() {
    const int size = 256, cells = 8;

    // Smaller copies (mipmaps) keep the lines calm when a shape is small or turned away
    texture.allocate(size, size, 4, true);
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            float u = float(x) / size;
            float v = float(y) / size;

            Color color(0.15f + 0.8f * u, 0.15f + 0.8f * v, 0.45f);                 // red = u, green = v
            if (x % (size / cells) < 2 || y % (size / cells) < 2) color = Color(0.07f, 0.08f, 0.10f);   // grid lines
            if (x < size / cells && y < size / cells) color = Color(1.0f);          // the corner (0, 0)
            texture.setColor(x, y, color);
        }
    }
    texture.update();
}

void tcApp::setup() {
    makeTexture();

    plane = createPlane(120, 120);
    box = createBox(95);
    sphere = createSphere(65, 32);
    cylinder = createCylinder(45, 120, 32);
    cone = createCone(55, 120, 32);
    torus = createTorus(50, 22, 32, 24);

    cam.setDistance(760);
    cam.setTarget(-190, 0, 0);          // leave room on the left for the flat picture
    cam.setElevation(0.05f * TAU);
    cam.enableMouseInput();
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    // The same picture on six shapes
    struct Shape { Mesh& mesh; string name; };
    Shape shapes[] = {
        { plane, "plane" }, { box, "box" }, { sphere, "sphere" },
        { cylinder, "cylinder" }, { cone, "cone" }, { torus, "torus" },
    };
    Vec3 labels[6];

    cam.begin();
    float turn = getElapsedTimef() * 0.5f;
    for (int i = 0; i < 6; i++) {
        float x = (i % 3 - 1) * 180;
        float y = (i / 3 == 0) ? 125 : -125;

        pushMatrix();
        translate(x, y, 0);
        rotateY(turn);
        shapes[i].mesh.draw(texture);
        popMatrix();

        labels[i] = worldToScreen(Vec3(x, y - 95, 0));   // where to write the name
    }
    cam.end();

    // The picture itself, flat
    setColor(1.0f);
    texture.draw(60, 170, 260, 260);

    setColor(0.9f);
    drawBitmapString("The same texture on six shapes. Drag to turn the camera.", 60, 50);
    drawBitmapString("(0, 0)", 60, 148);
    drawBitmapString("u", 190, 148, Direction::Center, Direction::Top);
    drawBitmapString("(1, 0)", 320, 148, Direction::Right, Direction::Top);
    drawBitmapString("v", 42, 300, Direction::Center, Direction::Center);
    drawBitmapString("(0, 1)", 60, 440);
    for (int i = 0; i < 6; i++) {
        drawBitmapString(shapes[i].name, labels[i].x, labels[i].y, Direction::Center, Direction::Top);
    }
}
