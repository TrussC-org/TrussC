#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include "../../../platform/tcWindowCaptureAlpha.h"
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {
using namespace tc;
int failures = 0;
#ifndef __EMSCRIPTEN__
bool transparent = false, completed = false, drawCaptureChecked = false;
#endif
void check(const char* label, bool ok) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) ++failures;
}
void conversionChecks() {
    // Exhaust every channel/alpha pair, including invalid premultiplied RGB,
    // to check rounding, saturation, alpha preservation and zero-alpha cleanup.
    bool straightOk = true, opaqueOk = true;
    for (int alpha = 0; alpha < 256; ++alpha) {
        for (int color = 0; color < 256; ++color) {
            unsigned char rgba[] = {static_cast<unsigned char>(color), 0, 0,
                                    static_cast<unsigned char>(alpha)};
            internal::normalizeWindowCaptureAlpha(rgba, 1, true);
            const int expected = alpha ? std::min(255, int(std::round(color * 255.0 / alpha))) : 0;
            straightOk &= rgba[0] == expected && rgba[1] == 0 && rgba[2] == 0 && rgba[3] == alpha;
            unsigned char opaque[] = {static_cast<unsigned char>(color), 17, 91,
                                      static_cast<unsigned char>(alpha)};
            internal::normalizeWindowCaptureAlpha(opaque, 1, false);
            opaqueOk &= opaque[0] == color && opaque[1] == 17 && opaque[2] == 91 && opaque[3] == 255;
        }
    }
    check("straight conversion: all channel/alpha pairs", straightOk);
    check("opaque conversion preserves every RGB value", opaqueOk);
    unsigned char pixels[] = {128, 64, 32, 128, 17, 23, 99, 0, 11, 22, 33, 255};
    const unsigned char expected[] = {255, 128, 64, 128, 0, 0, 0, 0, 11, 22, 33, 255};
    internal::normalizeWindowCaptureAlpha(pixels, 3, true);
    check("multiple pixels and all RGB channels", std::memcmp(pixels, expected, sizeof pixels) == 0);
    internal::normalizeWindowCaptureAlpha(nullptr, 0, true);
}
void encodingChecks() {
    Pixels original;
    original.allocate(3, 1, 4);
    const unsigned char bytes[] = {128, 0, 0, 128, 0, 0, 0, 0, 23, 67, 91, 255};
    std::memcpy(original.getData(), bytes, sizeof bytes);
    Pixels normalized;
    normalized.allocate(3, 1, 4);
    std::memcpy(normalized.getData(), bytes, sizeof bytes);
    internal::normalizeWindowCaptureAlpha(normalized.getData(), 3, false);
    for (const char* extension : {"png", "jpg", "bmp"}) {
        const auto sourcePath = fs::current_path() / (std::string(".capture-alpha-source.") + extension);
        const auto resultPath = fs::current_path() / (std::string(".capture-alpha-result.") + extension);
        check("encode original RGB", internal::saveScreenshotPixels(original, sourcePath));
        check("encode normalized RGB", internal::saveScreenshotPixels(normalized, resultPath));
        Pixels source, result;
        const bool loaded = source.load(sourcePath) && result.load(resultPath);
        bool equal = loaded && source.getWidth() == 3 && result.getWidth() == 3;
        if (equal) {
            for (int x = 0; x < 3; ++x) {
                equal &= std::memcmp(source.getData() + x * source.getChannels(),
                    result.getData() + x * result.getChannels(), 3) == 0;
            }
        }
        std::printf("format: %s\n", extension);
        check("encoding preserves opaque RGB", equal);
        if (std::strcmp(extension, "png") == 0) {
            check("PNG stores alpha 255", loaded && result.getChannels() == 4 &&
                result.getData()[3] == 255 && result.getData()[7] == 255 && result.getData()[11] == 255);
        }
        std::error_code error;
        fs::remove(sourcePath, error);
        fs::remove(resultPath, error);
    }
}
#ifndef __EMSCRIPTEN__
struct CaptureApp : App {
    bool saveFinished = false;
    EventListener saveListener;
    EventListener listener;
    Pixels captured;
    const fs::path queuedPath = fs::current_path() / ".capture-straight-alpha-queued.png";
    void checkPixels(const Pixels& pixels, const char* label) {
        bool correct = true;
        for (int y = 0; y < pixels.getHeight(); ++y) {
            for (int x = 0; x < pixels.getWidth(); ++x) {
                const auto* pixel = pixels.getData() + (size_t(y) * pixels.getWidth() + x) * 4;
                const bool red = x < pixels.getWidth() / 2;
                const int expectedRed = red ? (transparent ? 255 : 128) : 0;
                const int expectedAlpha = transparent ? (red ? 128 : 0) : 255;
                correct &= std::abs(int(pixel[0]) - expectedRed) <= 1 && pixel[1] == 0 &&
                    pixel[2] == 0 && std::abs(int(pixel[3]) - expectedAlpha) <= (transparent ? 1 : 0);
            }
        }
        check(label, correct);
    }
    void setup() override {
        saveListener = onScreenshotSave().listen([this](ScreenshotSaveEventArgs& e) {
            if (e.path == queuedPath) { check("queued save completes", bool(e.result)); saveFinished = true; }
        });
        listener = events().afterFrame.listen([this] {
            if (completed) return;
            Pixels pixels;
            const bool ok = grabScreen(pixels);
            check("grabScreen succeeds", ok);
            if (ok) {
                checkPixels(pixels, "afterFrame pixels match window appearance and export alpha");
                // Exercise the platform file path as well as direct Pixels.
                const auto path = fs::current_path() / ".capture-straight-alpha.png";
                check("screenshot encoder succeeds", internal::saveScreenshotPixels(pixels, path));
                Pixels decoded;
                check("saved PNG loads", static_cast<bool>(decoded.load(path)));
                check("PNG and grabScreen have identical bytes", decoded.getTotalBytes() == pixels.getTotalBytes() &&
                    decoded.getData() && std::memcmp(decoded.getData(), pixels.getData(), pixels.getTotalBytes()) == 0);
                std::error_code error;
                std::filesystem::remove(path, error);
            }
            captured = std::move(pixels);
            completed = true;
        });
    }
    void update() override {
        if (!completed || !saveFinished) return;
        Pixels decoded;
        check("queued saveScreenshot PNG loads", static_cast<bool>(decoded.load(queuedPath)));
        check("queued screenshot and grabScreen have identical bytes", decoded.getTotalBytes() == captured.getTotalBytes() &&
            decoded.getData() && std::memcmp(decoded.getData(), captured.getData(), captured.getTotalBytes()) == 0);
        std::error_code error;
        fs::remove(queuedPath, error);
        exitApp();
    }
    void draw() override {
        clear();
        setBlendMode(BlendMode::Alpha);
        setColor(1, 0, 0, 0.5f);
        drawRect(0, 0, getWindowWidth() / 2, getWindowHeight());
        if (!completed) {
            // No prior pass: clear/draw only recorded commands. grabScreen must
            // open and flush that pending pass before selecting its drawable.
            Pixels pixels;
            const bool ok = grabScreen(pixels);
            drawCaptureChecked = true;
            check("draw-time grabScreen succeeds with no prior pass", ok);
            if (ok) checkPixels(pixels, "draw-time pixels match window appearance and export alpha");
            check("saveScreenshot queues capture", saveScreenshot(queuedPath));
        }
    }
};
#endif
}
TC_CORE_TEST_MAIN(int argc, char** argv) {
    conversionChecks();
    encodingChecks();
#ifdef __EMSCRIPTEN__
    (void)argc; (void)argv;
    return failures ? 1 : 0;
#else
    if (argc <= 1 || std::strcmp(argv[1], "--screen") != 0) return failures ? 1 : 0;
    transparent = argc > 2 && std::strcmp(argv[2], "--transparent") == 0;
    if (transparent && !Platform::isMacOS()) {
        std::printf("SKIP transparent native window requires macOS\n");
        return failures ? 1 : 0;
    }
    WindowSettings settings;
    settings.setSize(96, 64).setSampleCount(1).setHighDpi(false).setTransparent(transparent);
    return tcCoreTest::runDisplayTest<CaptureApp>(settings, failures, [] {
        check("draw-time capture case ran", drawCaptureChecked);
        check("capture checks completed", completed);
    });
#endif
}
