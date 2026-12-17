// =============================================================================
// meshAppendExample - Build one mesh out of simple shapes with Mesh::append().
//
// A tree is a trunk and three cones appended into one mesh. The forest is that
// tree appended again and again, each copy moved and turned by the mesh's own
// scale() / rotateY() / translate(). In the end everything is a single mesh,
// drawn with one draw() call.
//
// The colours are vertex colours, so they stay with each part when the meshes
// are appended.
// =============================================================================

#include "tcApp.h"

static const int kTrees = 24;

// Give every vertex of a mesh the same colour
static void paint(Mesh& mesh, Color color) {
    for (int i = 0; i < mesh.getNumVertices(); i++) {
        mesh.addColor(color);
    }
}

void tcApp::setup() {
    Color brown(0.36f, 0.24f, 0.15f);
    Color green(0.08f, 0.38f, 0.20f);
    Color grass(0.34f, 0.56f, 0.20f);

    // A tree: a trunk and three cones, with its root at the origin
    tree = createCylinder(10, 80, 8);
    tree.translate(0, 40, 0);
    paint(tree, brown);

    Mesh bottom = createCone(75, 110, 7);
    bottom.translate(0, 115, 0);
    paint(bottom, green);
    tree.append(bottom);

    Mesh middle = createCone(58, 100, 7);
    middle.translate(0, 180, 0);
    paint(middle, green);
    tree.append(middle);

    Mesh top = createCone(40, 95, 7);
    top.translate(0, 245, 0);
    paint(top, green);
    tree.append(top);

    // The forest: the ground, and the tree appended many times
    forest = createCylinder(820, 10, 48);
    forest.translate(0, -5, 0);
    paint(forest, grass);

    for (int i = 0; i < kTrees; i++) {
        float angle = i * TAU * 0.382f;
        float radius = 150 * sqrt(float(i));

        Mesh copy = tree;
        copy.scale(1.0f + 0.3f * sin(i * 2.4f));       // some taller, some shorter
        copy.rotateY(i);
        copy.translate(cos(angle) * radius, 0, sin(angle) * radius);
        forest.append(copy);
    }

    material = Material::plastic(Color(1.0f), 0.9f);

    cam.setDistance(2100);
    cam.setTarget(0, 100, 0);
    cam.setElevation(0.06f * TAU);
    cam.enableMouseInput();

    // A warm light from the upper left and a blue one from the right
    sun.setDirectional(Vec3(0.6f, -1.0f, -0.7f));
    sun.setDiffuse(1.0f, 0.95f, 0.85f);
    sun.setIntensity(1.6f);
    sky.setDirectional(Vec3(-0.9f, 0.1f, -0.3f));
    sky.setDiffuse(0.35f, 0.60f, 0.95f);
    sky.setIntensity(0.5f);
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    cam.begin();
    clearLights();
    addLight(sun);
    addLight(sky);
    setCameraPos(cam.getPos());

    setMaterial(material);
    forest.draw();
    clearMaterial();

    cam.end();

    setColor(0.9f);
    drawBitmapString("vertices in a tree: " + toString(tree.getNumVertices()), 60, 50);
    drawBitmapString("vertices in the forest: " + toString(forest.getNumVertices()) + ", drawn with one draw()", 60, 68);
}
