// =============================================================================
// videoPlayerWebExample - Play a test pattern video from a URL with VideoPlayer and view playback progress in a web browser.
// =============================================================================
// Web-only VideoPlayer sample using external URL.
// - Space: Play/Pause
// - R: Restart from beginning
// - Left/Right arrows: Seek
// - Up/Down arrows: Volume
//
// Video: TrussC test pattern (10 s loop with timecode, frame counter and a
// beep on every second), drawn and recorded with TrussC.
// =============================================================================

#include "tcApp.h"
#include "TrussC.h"

void tcApp::setup() {
    setWindowTitle("Video Player Example (Web)");

    // TrussC test pattern (1280x720, 30 fps, 10 s)
    string videoUrl = "https://wasm.trussc.org/media/testcard-720p-20261231.mp4";

    logNotice("tcApp") << "Loading video from URL...";

    if (video_.load(videoUrl)) {
        logNotice("tcApp") << "Video loading started";
        // Start paused, user presses Space to play
        loading_ = false;
    } else {
        logError("tcApp") << "Failed to load video";
    }
}

void tcApp::update() {
    video_.update();

    // Detect when loading completes
    if (loading_ && video_.isLoaded()) {
        loading_ = false;
        logNotice("tcApp") << "Video loaded: " << (int)video_.getWidth() << "x"
                             << (int)video_.getHeight() << ", "
                             << video_.getDuration() << " sec";
    }
}

void tcApp::draw() {
    clear(0.12f);

    if (video_.isLoaded()) {
        // Draw video centered
        float scale = std::min(getWidth() / video_.getWidth(),
                               getHeight() / video_.getHeight());
        float w = video_.getWidth() * scale;
        float h = video_.getHeight() * scale;
        float x = (getWidth() - w) / 2;
        float y = (getHeight() - h) / 2;

        video_.draw(x, y, w, h);

        // Reset color after texture draw
        setColor(1.0f);

        // Progress bar
        float barHeight = 10;
        float barY = getHeight() - barHeight;
        float progress = video_.getPos();

        // Background
        setColor(0.2f);
        drawRect(20, barY, getWidth() - 40, barHeight);

        // Progress
        setColor(0.4f, 0.78f, 0.4f);
        drawRect(20, barY, (getWidth() - 40) * progress, barHeight);

        // Info display
        if (showInfo_) {
            pushStyle();

            setTextAlign(Left, Baseline);
            setColor(1.0f);
            int currentFrame = video_.getCurrentFrame();
            int totalFrames = video_.getTotalFrames();
            float currentTime = video_.getPos() * video_.getDuration();

            string info = formatTime(currentTime) + " / " +
                         formatTime(video_.getDuration()) +
                         " (" + to_string(currentFrame) + "/" +
                         to_string(totalFrames) + ")";

            drawBitmapString(info, 20, 20);

            string state = video_.isPlaying() ? "Playing" :
                           video_.isPaused() ? "Paused" : "Stopped";
            setTextAlign(Center, Baseline);
            drawBitmapString("State: " + state, getWidth() / 2, 20);

            setTextAlign(Right, Baseline);
            drawBitmapString("Volume: " + to_string((int)(video_.getVolume() * 100)) + "%", getWidth() - 20, 20);

            popStyle();
        }
    } else {
        pushStyle();
        // Loading / Ready to play
        setColor(1.0f);

        setTextAlign(Center, Baseline);
        drawBitmapString("Press Space to play", getWidth() / 2, getHeight() / 2 - 20);
        drawBitmapString("TrussC test pattern", getWidth() / 2, getHeight() / 2);
        popStyle();
    }

    // Controls help
    setColor(0.78f);
    drawBitmapString("Space: Play/Pause | R: Restart | Arrows: Seek/Volume | I: Info",
                    20, getHeight() - 30);
}

string tcApp::formatTime(float seconds) {
    int min = (int)seconds / 60;
    int sec = (int)seconds % 60;
    return to_string(min) + ":" + (sec < 10 ? "0" : "") + to_string(sec);
}

void tcApp::keyPressed(int key) {
    if (key == ' ') {
        // Toggle play/pause
        if (video_.isPlaying()) {
            video_.setPaused(true);
        } else {
            video_.setPaused(false);
            if (!video_.isPlaying()) {
                video_.play();
            }
        }
    }
    else if (key == 'R') {
        video_.stop();
        video_.play();
    }
    else if (key == KEY_LEFT) {
        // Seek backward 5%
        video_.setPos(video_.getPos() - 0.05f);
    }
    else if (key == KEY_RIGHT) {
        // Seek forward 5%
        video_.setPos(video_.getPos() + 0.05f);
    }
    else if (key == KEY_UP) {
        // Volume up
        video_.setVolume(video_.getVolume() + 0.1f);
    }
    else if (key == KEY_DOWN) {
        // Volume down
        video_.setVolume(video_.getVolume() - 0.1f);
    }
    else if (key == 'I') {
        showInfo_ = !showInfo_;
    }
}
