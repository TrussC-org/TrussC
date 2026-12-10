// =============================================================================
// videoPlayerExample - Play a video with VideoPlayer and view playback progress, volume, and speed.
// =============================================================================
// Demonstrates video playback using tc::VideoPlayer.
// - Space: Play/Pause
// - R: Restart from beginning
// - Left/Right arrows: Seek
// - Up/Down arrows: Volume
// - [ / ]: Speed down/up
// - L: Load video (enter path in console)
// =============================================================================

#include "tcApp.h"

void tcApp::setup() {
    setWindowTitle("Video Player Example");

    // Auto-load a bundled sample if present (the only way to load on iOS,
    // where there is no file dialog / drag & drop)
    if (std::filesystem::exists(getDataPath("test.mp4"))) {
        loadVideo(getDataPath("test.mp4"));
    }

    // You can set a video path here for testing
    // videoPath_ = "/path/to/your/video.mp4";
    // loadVideo(videoPath_);

    logNotice("tcApp") << "Press 'L' to load a video file";
}

void tcApp::loadVideo(const fs::path& path) {
    logNotice("tcApp") << "Loading video: " << path.string();

    if (video_.load(path)) {
        logNotice("tcApp") << "Video loaded: " << (int)video_.getWidth() << "x"
                             << (int)video_.getHeight() << ", "
                             << video_.getDuration() << " sec";
        video_.play();
    } else {
        logError("tcApp") << "Failed to load video: " << path.string();
    }
}

void tcApp::update() {
    video_.update();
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

        // Progress bar at bottom
        float barHeight = 10;
        float barY = getHeight() - barHeight;
        float progress = video_.getPosition();

        // Background
        setColor(0.2f);
        drawRect(20, barY, getWidth() - 40, barHeight);

        // Progress
        setColor(0.4f, 0.78f, 0.4f);
        drawRect(20, barY, (getWidth() - 40) * progress, barHeight);

        // Info display at top
        if (showInfo_) {
            pushStyle();
            setTextAlign(Left, Baseline);
            setColor(1.0f);
            int currentFrame = video_.getCurrentFrame();
            int totalFrames = video_.getTotalFrames();
            float currentTime = video_.getPosition() * video_.getDuration();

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
            string volSpeed = "Vol: " + to_string((int)(video_.getVolume() * 100)) + "% | " +
                             "Speed: " + to_string(video_.getSpeed()).substr(0, 4) + "x";
            drawBitmapString(volSpeed, getWidth() - 20, 20);
            popStyle();
        }
    } else {
        // No video loaded
        pushStyle();
        setColor(1.0f);
        setTextAlign(Center, Baseline);
        drawBitmapString("No video loaded", getWidth() / 2, getHeight() / 2 - 20);
        drawBitmapString("Press 'L' or drop a video file", getWidth() / 2, getHeight() / 2);
        popStyle();
    }

    // Controls help
    setColor(0.78f);
    drawBitmapString("Space: Play/Pause | R: Restart | Arrows: Seek/Vol | []: Speed | I: Info | L: Load",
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
        video_.setPosition(video_.getPosition() - 0.05f);
    }
    else if (key == KEY_RIGHT) {
        // Seek forward 5%
        video_.setPosition(video_.getPosition() + 0.05f);
    }
    else if (key == KEY_UP) {
        // Volume up
        video_.setVolume(video_.getVolume() + 0.1f);
    }
    else if (key == KEY_DOWN) {
        // Volume down
        video_.setVolume(video_.getVolume() - 0.1f);
    }
    else if (key == '[') {
        // Speed down
        video_.setSpeed(video_.getSpeed() - 0.25f);
    }
    else if (key == ']') {
        // Speed up
        video_.setSpeed(video_.getSpeed() + 0.25f);
    }
    else if (key == 'I') {
        showInfo_ = !showInfo_;
    }
#if !(defined(__APPLE__) && TARGET_OS_IOS)
    else if (key == 'L') {
        // Open file dialog (sync dialogs are unavailable on iOS)
        auto result = loadDialog("Select Video File", "");
        if (result.success) {
            loadVideo(result.filePath);
        }
    }
#endif
}

void tcApp::filesDropped(const vector<fs::path>& files) {
    if (!files.empty()) {
        loadVideo(files[0]);
    }
}
