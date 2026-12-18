// =============================================================================
// soundPlayerExample - Play music and sound effects with adjustable volume, pan, and speed and a playback progress bar.
//
// Audio source:
//   "113 2b loose-pants 4.2 mono" by astro_denticle
//   https://freesound.org/
//   License: CC0 (Public Domain)
//   Thanks to astro_denticle for sharing this great beat loop!
// =============================================================================

#include "tcApp.h"
#include "TrussC.h"

void tcApp::setup() {
    setFps(VSYNC);

    // Audio file path (CC0 sample audio in data folder)
    musicPath = getDataPath("beat_loop.aac");

    logNotice("tcApp") << "Trying to load: " << musicPath;
    if (music.load(musicPath)) {
        musicLoaded = true;
        music.setLoop(true);
        logNotice("tcApp") << "Music loaded: " << musicPath << " (" << music.getDuration() << " sec)";
    } else {
        logNotice("tcApp") << "Music not found: " << musicPath << " - using test tone";
        music.loadTestTone(440.0f, 3.0f);
        music.setLoop(true);
        musicLoaded = true;
    }

    // Sound effect (using test tone)
    sfx.loadTestTone(880.0f, 0.2f);  // A5 (880Hz), 0.2 seconds
    sfxLoaded = true;

    logNotice("tcApp") << "=== Controls ===";
    logNotice("tcApp") << "SPACE: Play/Stop music";
    logNotice("tcApp") << "P: Pause/Resume music";
    logNotice("tcApp") << "S: Play sound effect";
    logNotice("tcApp") << "UP/DOWN: Volume control";
    logNotice("tcApp") << "LEFT/RIGHT: Pan control";
    logNotice("tcApp") << "+/-: Speed control (-10 ~ +10, 0 = freeze, negative = reverse)";
    logNotice("tcApp") << "0: Reset speed to 1.0";
    logNotice("tcApp") << "================";
}

void tcApp::draw() {
    clear(0.12f);

    float y = 50;

    // Title
    setColor(colors::white);
    drawBitmapString("TrussC Sound Player Example", 50, y);
    y += 40;

    // Control instructions
    setColor(0.7f);
    drawBitmapString("Controls:", 50, y);
    y += 25;
    drawBitmapString("  SPACE - Play/Stop music", 50, y);
    y += 20;
    drawBitmapString("  P - Pause/Resume music", 50, y);
    y += 20;
    drawBitmapString("  S - Play sound effect", 50, y);
    y += 20;
    drawBitmapString("  UP/DOWN - Volume control", 50, y);
    y += 20;
    drawBitmapString("  LEFT/RIGHT - Pan control", 50, y);
    y += 20;
    drawBitmapString("  +/- - Speed (-10 ~ +10, 0 = freeze, negative = reverse)", 50, y);
    y += 20;
    drawBitmapString("  0   - Reset speed to 1.0", 50, y);
    y += 40;

    // Music status
    setColor(colors::white);
    drawBitmapString("=== Music ===", 50, y);
    y += 25;

    if (musicLoaded) {
        std::string status = music.isPlaying() ? "Playing" :
                            (music.isPaused() ? "Paused" : "Stopped");
        setColor(music.isPlaying() ? colors::lime : colors::gray);
        drawBitmapString("Status: " + status, 50, y);
        y += 20;

        setColor(0.7f);
        drawBitmapString(format("Position: {:.1f} / {:.1f} sec",
                music.getCurrentTime(), music.getDuration()), 50, y);
        y += 20;

        drawBitmapString(format("Volume: {:.0f}%", music.getVolume() * 100), 50, y);
        y += 20;

        drawBitmapString(format("Pan: {:.1f} ({})", music.getPan(),
                music.getPan() < -0.1f ? "Left" : music.getPan() > 0.1f ? "Right" : "Center"), 50, y);
        y += 20;

        drawBitmapString(format("Speed: {:.1f}x", music.getSpeed()), 50, y);
        y += 20;

        drawBitmapString(std::string("Loop: ") + (music.isLoop() ? "ON" : "OFF"), 50, y);
        y += 30;

        // Progress bar
        float pos = music.getCurrentTime();
        float dur = music.getDuration();
        float progress = dur > 0 ? pos / dur : 0;

        setColor(0.24f);
        drawRect(50, y, 300, 20);
        setColor(colors::dodgerBlue);
        drawRect(50, y, 300 * progress, 20);
        y += 40;
    } else {
        setColor(colors::red);
        drawBitmapString("Music file not found: " + musicPath.string(), 50, y);
        y += 40;
    }

    // Sound effect status
    setColor(colors::white);
    drawBitmapString("=== Sound Effect ===", 50, y);
    y += 25;

    std::string status = sfx.isPlaying() ? "Playing" : "Ready";
    setColor(sfx.isPlaying() ? colors::lime : colors::gray);
    drawBitmapString("Status: " + status, 50, y);

    // FPS
    setColor(0.4f);
    drawBitmapString("FPS: " + std::to_string((int)getFrameRate()), 50, getHeight() - 40);
}

void tcApp::keyPressed(int key) {
    if (key == ' ') {
        // Space: Play/Stop music
        if (musicLoaded) {
            if (music.isPlaying() || music.isPaused()) {
                music.stop();
                logNotice("tcApp") << "Music stopped";
            } else {
                music.play();
                logNotice("tcApp") << "Music playing";
            }
        }
    }
    else if (key == 'P') {
        // P: Pause/Resume
        if (musicLoaded) {
            if (music.isPaused()) {
                music.resume();
                logNotice("tcApp") << "Music resumed";
            } else if (music.isPlaying()) {
                music.pause();
                logNotice("tcApp") << "Music paused";
            }
        }
    }
    else if (key == 'S') {
        // S: Play sound effect
        if (sfxLoaded) {
            sfx.play();
            logNotice("tcApp") << "SFX playing";
        }
    }
    else if (key == SAPP_KEYCODE_UP) {
        // Volume up
        float vol = music.getVolume() + 0.1f;
        if (vol > 1.0f) vol = 1.0f;
        music.setVolume(vol);
        logNotice("tcApp") << "Volume: " << (int)(vol * 100) << "%";
    }
    else if (key == SAPP_KEYCODE_DOWN) {
        // Volume down
        float vol = music.getVolume() - 0.1f;
        if (vol < 0.0f) vol = 0.0f;
        music.setVolume(vol);
        logNotice("tcApp") << "Volume: " << (int)(vol * 100) << "%";
    }
    else if (key == SAPP_KEYCODE_LEFT) {
        // Pan left
        float pan = music.getPan() - 0.1f;
        music.setPan(pan);
        logNotice("tcApp") << "Pan: " << music.getPan();
    }
    else if (key == SAPP_KEYCODE_RIGHT) {
        // Pan right
        float pan = music.getPan() + 0.1f;
        music.setPan(pan);
        logNotice("tcApp") << "Pan: " << music.getPan();
    }
    else if (key == '+' || key == '=' || key == SAPP_KEYCODE_KP_ADD) {
        // Speed up (0.5 step — covers the [-10, +10] range without too
        // much keymashing)
        music.setSpeed(music.getSpeed() + 0.5f);
        logNotice("tcApp") << "Speed: " << music.getSpeed() << "x";
    }
    else if (key == '-' || key == SAPP_KEYCODE_KP_SUBTRACT) {
        // Speed down — goes negative for reverse playback on eager voices
        music.setSpeed(music.getSpeed() - 0.5f);
        logNotice("tcApp") << "Speed: " << music.getSpeed() << "x";
    }
    else if (key == '0') {
        // Reset speed to 1.0 (quick recovery if you reverse off into a corner)
        music.setSpeed(1.0f);
        logNotice("tcApp") << "Speed reset to 1.0x";
    }
}
