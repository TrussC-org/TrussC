// =============================================================================
// projectorSimulationExample - A light that projects a moving image.
//
// A spot light can project a texture, like a video projector. Here the texture
// is an Fbo that is redrawn every frame, so the projected picture moves.
// The projector stands on the floor in front of three panels:
//   - the picture bends where the panels meet, as real projected light does
//   - setLensShift() raises the picture without tilting the projector
//   - the projector casts shadows (enableShadow), so one panel can shade another
// The lamp above the screen uses an IES profile: measured data that describes
// how a real light fixture spreads its light.
// =============================================================================

#include "tcApp.h"

void tcApp::setup() {
    cam.setDistance(820);
    cam.setTarget(0, 140, 0);
    cam.setAzimuth(0.05f * TAU);
    cam.setElevation(0.04f * TAU);
    cam.enableMouseInput();

    // Scene (y is up). Dark surfaces, so the projected picture is not washed out.
    floorMesh = createPlane(600, 600);
    centerPanel = createPlane(200, 300);
    wingPanel = createPlane(230, 300);

    floorMaterial.setBaseColor(0.12f, 0.11f, 0.10f).setMetallic(0.0f).setRoughness(0.9f);
    screenMaterial.setBaseColor(0.15f, 0.14f, 0.13f).setMetallic(0.0f).setRoughness(0.7f);
    projectorMaterial = Material::iron();

    // Projector: 16:9 picture, shifted fully upward so its bottom edge is at projector height
    image.allocate(512, 288);
    projector.setProjectionTexture(&image.getTexture());
    projector.setProjectorAspect(16.0f / 9.0f);
    projector.setLensShift(0.0f, 1.0f);
    projector.setDiffuse(1.0f, 1.0f, 1.0f);
    projector.setIntensity(6.0f);
    projector.setAttenuation(1.0f, 0.0f, 0.0f);
    projector.enableShadow(1024);
    placeProjector();

    // A dim light from behind the camera, so the panels can be seen where the projector does not reach
    roomLight.setDirectional(Vec3(0.3f, -0.5f, -0.8f));
    roomLight.setDiffuse(0.6f, 0.65f, 0.7f);
    roomLight.setIntensity(0.6f);

    // Downlight above the panels. The IES data: bright in the middle, fading out by 50 degrees.
    iesProfile.loadFromString(
        "IESNA:LM-63-2002\n"
        "[TEST] Narrow spot\n"
        "TILT=NONE\n"
        "1 -1 1.0 19 1 1 2 0.0 0.0 0.0\n"
        "1.0 1 100\n"
        "0 5 10 15 20 25 30 35 40 45 50 55 60 65 70 75 80 85 90\n"
        "0\n"
        "1000 990 960 900 820 700 560 400 250 120 30 0 0 0 0 0 0 0 0\n"
    );
    downlight.setSpot(Vec3(0, 350, 100), Vec3(0, -1, 0), 0.0f, QUARTER_TAU);
    downlight.setDiffuse(1.0f, 0.95f, 0.85f);
    downlight.setIntensity(8.0f);
    downlight.setAttenuation(1.0f, 0.0f, 0.0f);
    downlight.setIesProfile(&iesProfile);

}

// The projector looks straight at the screen (toward -z) from where it stands
void tcApp::placeProjector() {
    projector.setSpot(projectorPos, Vec3(0, 0, -1), 0.0f, 0.45f);
}

// Rings that grow from the center of the picture
void tcApp::drawProjectedImage() {
    const Color colors[4] = {
        Color(0.95f, 0.42f, 0.40f), Color(0.98f, 0.80f, 0.38f),
        Color(0.45f, 0.85f, 0.60f), Color(0.35f, 0.60f, 0.95f),
    };
    const float spacing = 60;
    float travelled = getElapsedTimef() * 40;        // how far every ring has grown, in pixels
    int passed = int(travelled / spacing);           // how many rings have left the center so far

    image.begin(0.0f, 0.0f, 0.0f, 1.0f);
    // Largest first, so the smaller rings are drawn on top
    for (int i = 6; i >= 0; i--) {
        float radius = fmod(travelled, spacing) + i * spacing;
        setColor(colors[(i - passed % 4 + 4) % 4]);
        drawCircle(256, 144, radius);
    }
    image.end();
}

// Drawn twice per frame: once to find the projector's shadows, once for the picture you see
void tcApp::drawScene(bool shadowPass) {
    auto drawMesh = [&](Mesh& mesh) {
        if (shadowPass) shadowDraw(mesh);
        else mesh.draw();
    };

    // Floor: a plane laid flat
    setMaterial(floorMaterial);
    pushMatrix();
    rotateX(-QUARTER_TAU);
    drawMesh(floorMesh);
    popMatrix();

    // Three panels standing side by side, not quite in line
    setMaterial(screenMaterial);
    pushMatrix();
    translate(10, 150, 0);
    rotateY(-0.05f);
    drawMesh(centerPanel);
    popMatrix();

    pushMatrix();
    translate(-205, 150, 25);
    rotateY(0.6f);
    drawMesh(wingPanel);
    popMatrix();

    pushMatrix();
    translate(215, 150, -10);
    rotateY(-0.25f);
    drawMesh(wingPanel);
    popMatrix();
}

void tcApp::draw() {
    drawProjectedImage();

    clear(0.07f, 0.08f, 0.10f);

    cam.begin();

    clearLights();
    addLight(projector);
    addLight(downlight);
    addLight(roomLight);
    setCameraPos(cam.getPos());

    // Shadows first: the scene as the projector sees it
    beginShadowPass(projector);
    drawScene(true);
    endShadowPass();

    // Then the scene itself
    drawScene(false);

    // A box where the projector stands
    setMaterial(projectorMaterial);
    pushMatrix();
    translate(projectorPos);
    drawBox(30, 20, 40);
    popMatrix();

    clearMaterial();
    cam.end();

    // The picture being projected
    setColor(1.0f);
    image.draw(750, 82, 150, 84);

    setColor(0.9f);
    drawBitmapString("Right-drag: move the projector.  Left-drag: turn the camera.", 60, 50);
    drawBitmapString("projected image", 750, 60);
}

// Right-drag: slide the projector over the floor
void tcApp::mouseDragged(const MouseDragEventArgs& e) {
    if (e.button != MouseButton::Right) return;
    projectorPos.x = (e.pos.x / getWindowWidth() - 0.5f) * 600;
    projectorPos.z = 200 + (e.pos.y / getWindowHeight() - 0.5f) * 600;
    placeProjector();
}
