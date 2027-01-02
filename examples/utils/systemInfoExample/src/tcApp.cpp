// =============================================================================
// systemInfoExample - Display device status and sensor readings.
//
// Availability depends on the platform and hardware; some readings require
// OS permission and may be unavailable on desktop systems.
// =============================================================================

#include "tcApp.h"

void tcApp::setup() {
#ifndef __EMSCRIPTEN__
    setImmersiveMode(true);
#endif
}

void tcApp::update() {
}

void tcApp::draw() {
    clear(0.08f);

    float x = 20;
    float y = 30;
    float w = getWidth() - 40;
    float barH = 18;
    float lineH = 24;

    // --- Battery ---
    y = drawSection(x, y, "Battery");
#ifdef __EMSCRIPTEN__
    float battery = -1;
    bool charging = false;
#else
    float battery = getBatteryLevel();
    bool charging = isBatteryCharging();
#endif
    string batteryStr = (battery < 0) ? "N/A" : to_string((int)(battery * 100)) + "%" + (charging ? " [charging]" : "");
    drawBar(x, y, w, barH, max(battery, 0.f), batteryStr);
    y += lineH + 8;

    // --- Volume ---
    y = drawSection(x, y, "Volume");
#ifdef __EMSCRIPTEN__
    float vol = -1;
#else
    float vol = getSystemVolume();
#endif
    if (vol < 0) {
        drawBar(x, y, w, barH, 0, "N/A");
    } else {
        drawBar(x, y, w, barH, vol, "Volume: " + to_string((int)(vol * 100)) + "%");
    }
    y += lineH + 8;

    // --- Brightness ---
    // Note: on Android, the value is gamma-corrected (perceptual), not linear.
    // Slider at max may report ~0.64 rather than 1.0. This is normal OS behavior.
    // On iOS, the value matches the slider position linearly (0.0 - 1.0).
    y = drawSection(x, y, "Brightness");
#ifdef __EMSCRIPTEN__
    float bright = -1;
#else
    float bright = getSystemBrightness();
#endif
    if (bright < 0) {
        drawBar(x, y, w, barH, 0, "N/A");
    } else {
        drawBar(x, y, w, barH, bright, "Brightness: " + to_string((int)(bright * 100)) + "%");
    }
    y += lineH + 8;

    // --- Thermal ---
    y = drawSection(x, y, "Thermal");
#ifdef __EMSCRIPTEN__
    auto state = ThermalState::Nominal;
    float temp = -1;
#else
    auto state = getThermalState();
    float temp = getThermalTemperature();
#endif
    string stateNames[] = {"Nominal", "Fair", "Serious", "Critical"};
    Color stateColors[] = {colors::green, colors::yellow, colors::orange, colors::red};
    int si = (int)state;
    setColor(stateColors[si]);
    string tempStr = (temp < 0) ? "" : " (" + to_string((int)temp) + "C)";
    drawBitmapString(stateNames[si] + tempStr, x, y);
    setColor(colors::white);
    y += lineH + 8;

    // --- Accelerometer ---
    y = drawSection(x, y, "Accelerometer");
#ifdef __EMSCRIPTEN__
    Vec3 accel;
#else
    Vec3 accel = getAccelerometer();
#endif
    drawBitmapString("x:" + to_string(accel.x).substr(0,5)
                  + " y:" + to_string(accel.y).substr(0,5)
                  + " z:" + to_string(accel.z).substr(0,5), x, y);
    y += lineH + 8;

    // --- Gyroscope ---
    y = drawSection(x, y, "Gyroscope");
#ifdef __EMSCRIPTEN__
    Vec3 gyro;
#else
    Vec3 gyro = getGyroscope();
#endif
    drawBitmapString("x:" + to_string(gyro.x).substr(0,5)
                  + " y:" + to_string(gyro.y).substr(0,5)
                  + " z:" + to_string(gyro.z).substr(0,5), x, y);
    y += lineH;
#ifdef __EMSCRIPTEN__
    Quaternion att;
#else
    Quaternion att = getDeviceOrientation();
#endif
    drawBitmapString("q: " + to_string(att.w).substr(0,5)
                  + " " + to_string(att.x).substr(0,5)
                  + " " + to_string(att.y).substr(0,5)
                  + " " + to_string(att.z).substr(0,5), x, y);
    y += lineH + 8;

    // --- Compass ---
    y = drawSection(x, y, "Compass");
#ifdef __EMSCRIPTEN__
    float heading = 0;
#else
    float heading = getCompassHeading();
#endif
    drawBitmapString("Heading: " + to_string(heading / TAU * 360).substr(0,5) + " deg", x, y);
    // Draw a simple needle
    float cx = x + w - 30;
    float cy = y - 4;
    noFill();
    setColor(0.3f);
    drawCircle(cx, cy, 20);
    setColor(colors::red);
    drawLine(cx, cy, cx - sin(heading) * 18, cy - cos(heading) * 18);
    setColor(colors::white);
    y += lineH + 8;

    // --- Proximity ---
    y = drawSection(x, y, "Proximity");
#ifdef __EMSCRIPTEN__
    bool prox = false;
#else
    bool prox = isProximityClose();
#endif
    setColor(prox ? colors::red : colors::green);
    drawBitmapString(prox ? "CLOSE" : "far", x, y);
    setColor(colors::white);
    y += lineH + 8;

    // --- Location ---
    y = drawSection(x, y, "Location");
#ifdef __EMSCRIPTEN__
    Location loc;
#else
    auto loc = getLocation();
#endif
    if (loc.accuracy >= 0) {
        drawBitmapString("Lat: " + to_string(loc.latitude), x, y);
        y += lineH;
        drawBitmapString("Lon: " + to_string(loc.longitude), x, y);
        y += lineH;
        drawBitmapString("Alt: " + to_string((int)loc.altitude) + "m  Acc: " + to_string((int)loc.accuracy) + "m", x, y);
    } else {
        drawBitmapString("Requesting...", x, y);
    }
}

void tcApp::touchPressed(const TouchEventArgs& touch) {
    // Toggle immersive mode on tap
#ifndef __EMSCRIPTEN__
    setImmersiveMode(!getImmersiveMode());
#endif
}

// --- Helpers ---

void tcApp::drawBar(float x, float y, float w, float h, float value, const string& label) {
    // Background
    setColor(0.2f);
    drawRect(x, y, w, h);
    // Fill
    setColor(0.15f, 0.5f, 0.8f);
    drawRect(x, y, w * clamp(value, 0.f, 1.f), h);
    // Label
    setColor(colors::white);
    drawBitmapString(label, x + 4, y + 2);
}

float tcApp::drawSection(float x, float y, const string& title) {
    setColor(0.5f);
    drawBitmapString(title, x, y);
    setColor(colors::white);
    return y + 20;
}
