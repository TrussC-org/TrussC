#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include <cstdio>

namespace {
using namespace tc;
bool manualMode = false;
struct tcApp : App {
    bool companions = true, captureRequested = false;
    std::vector<std::shared_ptr<Window>> windows;
    EventListener captureListener;
    explicit tcApp(bool createCompanions = true) : companions(createCompanions) {}
    void setup() override {
#ifndef __EMSCRIPTEN__
        if (!manualMode) return;
        captureListener = events().afterFrame.listen([this] {
            if (!captureRequested) return;
            captureRequested = false;
            Pixels pixels;
            const bool captured = captureWindow(pixels);
            logNotice("transparentWindow") << "captureWindow: " << captured;
            if (captured) pixels.save(getWindow()->getTitle() + ".capture.png");
        });
        if (companions) {
            for (bool transparent : {true, false}) {
                auto window = createWindow(WindowSettings{}.setSize(288, 192).setHighDpi(false)
                    .setDecorated(false).setTransparent(transparent)
                    .setTitle(transparent ? "transparent-undecorated" : "opaque-undecorated"));
                if (window) { window->setApp<tcApp>(false); windows.push_back(window); }
            }
        }
#endif
    }
    void keyPressed(int key) override {
        if (key == 'Q') exitApp();
        if (key == 'S') {
            captureRequested = true;
            saveScreenshot(getWindow()->getTitle() + ".screenshot.png");
        }
    }
    void draw() override {
        clear();
        setBlendMode(BlendMode::Alpha);
        setColor(1, 0, 0, 1);
        drawRect(32, 0, 32, 64);
        setColor(1, 0, 0, 0.5f);
        drawRect(64, 0, 32, 64);
#ifdef __EMSCRIPTEN__
        // The host captures the composited page after this frame is presented;
        // the readiness condition counts frames, never elapsed time.
        EM_ASM({ window.tcTransparentFrame = (window.tcTransparentFrame || 0) + 1; });
#else
        if (!manualMode) exitApp();
#endif
    }
};
#if defined(__linux__) && !defined(__EMSCRIPTEN__) && !defined(__ANDROID__)
int displayFailures = 0, creationWarnings = 0;
struct LinuxProbe : App {
    std::shared_ptr<Window> secondary;
    void setup() override {
        secondary = createWindow(WindowSettings{}.setSize(96, 64).setTransparent(true));
        if (!secondary) ++displayFailures;
    }
    void draw() override {
        if (sapp_query_desc().alpha || creationWarnings != 2) ++displayFailures;
        std::printf("transparentWindow Linux: %s (opaque descriptor, two creation warnings)\n",
                    displayFailures ? "FAIL" : "PASS");
        exitApp(displayFailures ? 1 : 0);
    }
};
#endif
bool descriptorChecks() {
    WindowSettings settings;
    int warnings = 0;
    auto listener = getLogger().onLog.listen([&](LogEventArgs& e) {
        if (e.level == LogLevel::Warning && e.message.find("setTransparent") != std::string::npos) ++warnings;
    });
    const auto opaque = internal::buildNativeWindowDescriptor(settings, false);
    bool ok = !settings.transparent && !opaque.transparent && warnings == 0;
    ok = (&settings.setTransparent(true) == &settings) && ok;
    for (bool decorated : {true, false}) {
        settings.setDecorated(decorated);
        const auto transparent = internal::buildNativeWindowDescriptor(settings, false);
        ok = ok && transparent.borderless == !decorated;
        ok = ok && transparent.transparent == (Platform::isMacOS() || Platform::isWeb());
    }
    ok = ok && warnings == ((Platform::isMacOS() || Platform::isWeb()) ? 0 : 2);
    settings.setTransparent(false);
    ok = ok && !internal::buildNativeWindowDescriptor(settings, false).transparent;
    std::printf("transparentWindow descriptors: %s (default, chaining, decoration, per-creation warnings)\n", ok ? "PASS" : "FAIL");
    return ok;
}
}
TC_CORE_TEST_MAIN(int argc, char** argv) {
#ifdef __EMSCRIPTEN__
    (void)argc; (void)argv;
    const bool opaque = EM_ASM_INT({ return new URLSearchParams(location.search).has('opaque'); });
    tc::WindowSettings settings;
    settings.setSize(96, 64).setSampleCount(1).setHighDpi(false);
    if (!opaque) settings.setTransparent(true);
    return tc::runApp<tcApp>(settings);
#else
    if (argc > 1 && std::string(argv[1]) == "--manual") {
        manualMode = true;
        return tc::runApp<tcApp>(tc::WindowSettings{}.setSize(288, 192).setHighDpi(false)
            .setDecorated(true).setTransparent(true).setTitle("main-transparent-decorated"));
    }
#if defined(__linux__) && !defined(__ANDROID__)
    if (argc > 1 && std::string(argv[1]) == "--display") {
        auto listener = tc::getLogger().onLog.listen([](tc::LogEventArgs& e) {
            if (e.level == tc::LogLevel::Warning && e.message.find("setTransparent") != std::string::npos) ++creationWarnings;
        });
        return tcCoreTest::runDisplayTest<LinuxProbe>(tc::WindowSettings{}.setSize(96, 64).setTransparent(true), displayFailures);
    }
#endif
    return descriptorChecks() ? 0 : 1;
#endif
}
