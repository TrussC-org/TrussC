// =============================================================================
// vectorMathExample - Compare Vec2 directions, rotations, interpolation, and moving particles.
//
// Shows vector arithmetic and geometric relationships with labeled drawings.
// =============================================================================

#include "tcApp.h"
#include <iostream>

using namespace std;

// ---------------------------------------------------------------------------
// HSB to RGB conversion
// ---------------------------------------------------------------------------
void tcApp::setColorHSB(float h, float s, float b, float a) {
    h = h - floor(h);  // Clamp to 0-1
    float r, g, bl;

    int i = (int)(h * 6);
    float f = h * 6 - i;
    float p = b * (1 - s);
    float q = b * (1 - f * s);
    float t = b * (1 - (1 - f) * s);

    switch (i % 6) {
        case 0: r = b; g = t; bl = p; break;
        case 1: r = q; g = b; bl = p; break;
        case 2: r = p; g = b; bl = t; break;
        case 3: r = p; g = q; bl = b; break;
        case 4: r = t; g = p; bl = b; break;
        case 5: r = b; g = p; bl = q; break;
        default: r = g = bl = 0; break;
    }
    setColor(r, g, bl, a);
}

// ---------------------------------------------------------------------------
// setup
// ---------------------------------------------------------------------------
void tcApp::setup() {
    logNotice("tcApp") << "03_math: Vector & Matrix Demo";
    logNotice("tcApp") << "  - Space: Switch mode";
    logNotice("tcApp") << "  - Click: Spawn particles";
    logNotice("tcApp") << "  - ESC: Quit";
}

// ---------------------------------------------------------------------------
// update
// ---------------------------------------------------------------------------
void tcApp::update() {
    if (mode_ == 3) {
        updateParticles();
    }
}

// ---------------------------------------------------------------------------
// draw
// ---------------------------------------------------------------------------
void tcApp::draw() {
    clear(0.1f, 0.1f, 0.15f);

    switch (mode_) {
        case 0: drawVec2Demo(); break;
        case 1: drawRotationDemo(); break;
        case 2: drawLerpDemo(); break;
        case 3: drawParticleDemo(); break;
    }

    // Instructions at the bottom of the screen
    setColor(0.5f, 0.5f, 0.5f);
    drawBitmapString("[SPACE] next mode  [Click] spawn particles (mode 3)  [ESC] quit", 20, getHeight() - 20);
}

// ---------------------------------------------------------------------------
// Vec2 basic operations demo
// ---------------------------------------------------------------------------
void tcApp::drawVec2Demo() {
    Vec2 center(getWidth() / 2.f, getHeight() / 2.f);
    Vec2 mouse(getGlobalMouseX(), getGlobalMouseY());

    // Vector to mouse
    Vec2 toMouse = mouse - center;

    // Normalize
    Vec2 dir = toMouse.normalized();

    // Display length
    float len = toMouse.length();

    // Angle
    float angle = toMouse.angle();

    // Draw arrow from center
    setColor(0.3f, 0.8f, 0.3f);
    drawLine(center.x, center.y, mouse.x, mouse.y);

    // Display normalized vector (fixed length)
    Vec2 normEnd = center + dir * 100;
    setColor(1.0f, 0.5f, 0.2f);
    drawLine(center.x, center.y, normEnd.x, normEnd.y);

    // Perpendicular vector
    Vec2 perp = dir.perpendicular() * 50;
    setColor(0.2f, 0.5f, 1.0f);
    drawLine(center.x, center.y, center.x + perp.x, center.y + perp.y);
    drawLine(center.x, center.y, center.x - perp.x, center.y - perp.y);

    // Center point
    setColor(1.0f, 1.0f, 1.0f);
    drawCircle(center.x, center.y, 8);

    // Mouse point
    setColor(1.0f, 0.3f, 0.3f);
    drawCircle(mouse.x, mouse.y, 8);

    // Display angle as arc
    setColor(1.0f, 1.0f, 0.3f, 0.5f);
    int segments = 32;
    float arcLen = fmin(len, 80.0f);
    for (int i = 0; i < segments; i++) {
        float a1 = (float)i / segments * angle;
        float a2 = (float)(i + 1) / segments * angle;
        Vec2 p1 = center + Vec2::fromAngle(a1, arcLen);
        Vec2 p2 = center + Vec2::fromAngle(a2, arcLen);
        drawLine(p1.x, p1.y, p2.x, p2.y);
    }

    // Title and description
    setColor(1.0f, 1.0f, 1.0f);
    drawBitmapString("Mode 0: Vec2 Basic Operations", 20, 25);
    setColor(0.7f, 0.7f, 0.7f);
    drawBitmapString("Move mouse to see vector operations", 20, 45);

    // Vector information
    setColor(0.3f, 0.8f, 0.3f);
    drawBitmapString(format("toMouse: ({:.1f}, {:.1f})", toMouse.x, toMouse.y), 20, 80);
    drawBitmapString(format("length: {:.1f}", len), 20, 95);

    setColor(1.0f, 1.0f, 0.3f);
    drawBitmapString(format("angle: {:.2f} rad ({:.1f} deg)", angle, angle * 360.0f / TAU), 20, 115);

    setColor(1.0f, 0.5f, 0.2f);
    drawBitmapString(format("normalized: ({:.2f}, {:.2f})", dir.x, dir.y), 20, 135);

    setColor(0.2f, 0.5f, 1.0f);
    drawBitmapString(format("perpendicular: ({:.2f}, {:.2f})", perp.x / 50, perp.y / 50), 20, 155);
}

// ---------------------------------------------------------------------------
// Rotation demo
// ---------------------------------------------------------------------------
void tcApp::drawRotationDemo() {
    double t = getElapsedTime();
    Vec2 center(getWidth() / 2.f, getHeight() / 2.f);

    // Rotating point cloud
    int numPoints = 12;
    float baseRadius = 150;

    for (int i = 0; i < numPoints; i++) {
        float baseAngle = (float)i / numPoints * TAU;
        Vec2 point = Vec2::fromAngle(baseAngle, baseRadius);

        // Rotate over time
        point = point.rotated((float)t * 0.5f);

        // Rotate smaller circles around each point
        int numSub = 6;
        float subRadius = 30;
        for (int j = 0; j < numSub; j++) {
            float subAngle = (float)j / numSub * TAU;
            Vec2 subPoint = Vec2::fromAngle(subAngle, subRadius);
            subPoint = subPoint.rotated((float)t * 2.0f + baseAngle);

            Vec2 finalPos = center + point + subPoint;

            setColorHSB((float)i / numPoints, 0.7f, 1.0f, 0.8f);
            drawCircle(finalPos.x, finalPos.y, 5);
        }

        // Main point
        Vec2 mainPos = center + point;
        setColorHSB((float)i / numPoints, 0.5f, 1.0f);
        drawCircle(mainPos.x, mainPos.y, 10);
    }

    // Center
    setColor(1.0f, 1.0f, 1.0f);
    drawCircle(center.x, center.y, 5);

    // Title and description
    setColor(1.0f, 1.0f, 1.0f);
    drawBitmapString("Mode 1: Vec2 Rotation", 20, 25);
    setColor(0.7f, 0.7f, 0.7f);
    drawBitmapString("Vec2::fromAngle() creates vectors from angle", 20, 45);
    drawBitmapString("Vec2::rotated() rotates vectors around origin", 20, 60);

    setColor(0.8f, 0.8f, 0.8f);
    drawBitmapString(format("time: {:.1f} sec", t), 20, 90);
}

// ---------------------------------------------------------------------------
// Linear interpolation demo
// ---------------------------------------------------------------------------
void tcApp::drawLerpDemo() {
    double t = getElapsedTime();
    Vec2 mouse(getGlobalMouseX(), getGlobalMouseY());

    // Multiple points follow the mouse using lerp
    static vector<Vec2> followers;
    if (followers.empty()) {
        Vec2 start(getWidth() / 2.f, getHeight() / 2.f);
        for (int i = 0; i < 20; i++) {
            followers.push_back(start);
        }
    }

    // First point directly follows the mouse
    followers[0] = followers[0].lerp(mouse, 0.1f);

    // Following points chase the previous point
    for (size_t i = 1; i < followers.size(); i++) {
        float lerpAmount = 0.15f - (float)i * 0.005f;
        followers[i] = followers[i].lerp(followers[i - 1], lerpAmount);
    }

    // Draw
    for (size_t i = 0; i < followers.size(); i++) {
        float ratio = (float)i / followers.size();
        setColorHSB(ratio * 0.3f + (float)t * 0.1f, 0.8f, 1.0f, 1.0f - ratio * 0.5f);

        float radius = 20.0f - (float)i * 0.8f;
        drawCircle(followers[i].x, followers[i].y, radius);
    }

    // Connect with lines
    setColor(1.0f, 1.0f, 1.0f, 0.3f);
    for (size_t i = 1; i < followers.size(); i++) {
        drawLine(followers[i - 1].x, followers[i - 1].y,
                    followers[i].x, followers[i].y);
    }

    // Title and description
    setColor(1.0f, 1.0f, 1.0f);
    drawBitmapString("Mode 2: Vec2 Lerp (Linear Interpolation)", 20, 25);
    setColor(0.7f, 0.7f, 0.7f);
    drawBitmapString("Move mouse - circles follow with easing", 20, 45);
    drawBitmapString("Vec2::lerp(target, amount) blends positions", 20, 60);

    setColor(0.8f, 0.8f, 0.8f);
    drawBitmapString(format("followers: {}", followers.size()), 20, 90);
}

// ---------------------------------------------------------------------------
// Particle demo
// ---------------------------------------------------------------------------
void tcApp::drawParticleDemo() {
    // Auto-spawn particles
    double t = getElapsedTime();
    if (fmod(t, 0.05) < getDeltaTime()) {
        float cx = getWidth() / 2.f;
        float cy = getHeight() / 2.f;
        float x = cx + cos(t * 2) * 150;
        float y = cy + sin(t * 3) * 100;
        spawnParticle(x, y);
    }

    drawParticles();

    // Title and description
    setColor(1.0f, 1.0f, 1.0f);
    drawBitmapString("Mode 3: Particle System with Vec2", 20, 25);
    setColor(0.7f, 0.7f, 0.7f);
    drawBitmapString("Click to spawn particles", 20, 45);
    drawBitmapString("Uses Vec2 for pos, vel, acc (physics)", 20, 60);

    setColor(0.8f, 0.8f, 0.8f);
    drawBitmapString(format("particles: {}", particles_.size()), 20, 90);
}

void tcApp::spawnParticle(float x, float y) {
    Particle p;
    p.pos = Vec2(x, y);

    // Random direction
    float angle = random(TAU);
    float speed = random(50, 150);
    p.vel = Vec2::fromAngle(angle, speed);

    p.acc = Vec2(0, 50);  // Gravity
    p.radius = random(5, 15);
    p.hue = tc::random();
    p.life = random(2, 4);
    p.maxLife = p.life;

    particles_.push_back(p);
}

void tcApp::updateParticles() {
    float dt = (float)getDeltaTime();

    for (auto& p : particles_) {
        // Add acceleration to velocity
        p.vel += p.acc * dt;

        // Add velocity to position
        p.pos += p.vel * dt;

        // Decrease lifetime
        p.life -= dt;

        // Limit velocity
        p.vel.limit(300);
    }

    // Remove dead particles
    particles_.erase(
        remove_if(particles_.begin(), particles_.end(),
            [](const Particle& p) { return p.life <= 0; }),
        particles_.end()
    );
}

void tcApp::drawParticles() {
    for (const auto& p : particles_) {
        float lifeRatio = p.life / p.maxLife;
        setColorHSB(p.hue, 0.8f, 1.0f, lifeRatio);
        drawCircle(p.pos.x, p.pos.y, p.radius * lifeRatio);
    }
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------
void tcApp::keyPressed(int key) {
    if (key == KEY_ESCAPE) {
        sapp_request_quit();
    }
    else if (key == KEY_SPACE) {
        mode_ = (mode_ + 1) % NUM_MODES;
        logNotice("tcApp") << "Mode: " << mode_;
    }
}

void tcApp::mousePressed(const MouseEventArgs& e) {
    if (mode_ == 3) {
        // Spawn particles
        for (int i = 0; i < 20; i++) {
            spawnParticle(e.pos.x, e.pos.y);
        }
    }
}
