#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

using namespace tc;
namespace {
int failures = 0;
std::atomic<int> callbackCalls{0};
int warnings = 0;
std::string warningMessage;
void check(const char* label, bool ok) {
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) ++failures;
}
struct SilentApp : App {};
struct OutputApp : App {
    void audioOut(AudioOutBuffer&) override { ++callbackCalls; }
};
struct InputApp : App {
    void audioIn(const AudioInBuffer&) override { ++callbackCalls; }
};
struct BothApp final : OutputApp {
    void audioIn(const AudioInBuffer&) override { ++callbackCalls; }
};
struct InheritedApp : OutputApp {};
struct VirtualApp : virtual App {
    void audioOut(AudioOutBuffer&) override { ++callbackCalls; }
};
class PrivateApp : public App {
    void audioIn(const AudioInBuffer&) override { ++callbackCalls; }
};
struct OverloadedApp : OutputApp {
    using OutputApp::audioOut;
    void audioOut(int) {}
};
// Standard C++ cannot distinguish an inaccessible/ambiguous callback name
// from an override without invoking it. Check the documented conservative case.
struct HiddenNameApp : App { void audioOut(int) {} };
static_assert(!internal::AppAudioOverride<SilentApp>::value);
static_assert(internal::AppAudioOverride<OutputApp>::value);
static_assert(internal::AppAudioOverride<InputApp>::value);
static_assert(internal::AppAudioOverride<BothApp>::value);
static_assert(internal::AppAudioOverride<InheritedApp>::value);
static_assert(internal::AppAudioOverride<VirtualApp>::value);
static_assert(internal::AppAudioOverride<PrivateApp>::value);
static_assert(internal::AppAudioOverride<OverloadedApp>::value);

// Match launcher attribution while exercising the shared post-setup hook.
void setupApp(App& app) {
    internal::AppOwnerScope owner(internal::appOwner(app));
    internal::setupNodeOnce(app);
}
template<class T> void checkStartup(const char* label, int expectedWarnings) {
    warnings = 0;
    auto app = internal::makeConstructedAppAt<T>(&internal::nonWindowContext());
    check("construction is quiet", warnings == 0);
    setupApp(*app);
    check(label, warnings == expectedWarnings);
    setupApp(*app);
    check("repeated setup entry does not repeat warning", warnings == expectedWarnings);
    check("diagnosis never invokes audio callbacks or starts an engine",
          callbackCalls == 0 && !AudioEngine::getInstance().isInitialized());
    internal::detachAppAudio(*app);
}
struct InitializedApp : OutputApp {
    void setup() override {
        AudioSettings settings;
        settings.backend = AudioBackend::Null;
        check("explicit setup init succeeds", AudioEngine::getInstance().init(settings));
    }
    // The null backend may call this on another thread; no shared counter.
    void audioOut(AudioOutBuffer&) override {}
};
struct HeadlessProbe : OutputApp {
    void setup() override { check("headless setup precedes warning", warnings == 0); }
    void update() override {
        check("headless warning precedes first update", warnings == 1);
        exitApp();
    }
};
}

TC_CORE_TEST_MAIN() {
    getMainThreadId();
    auto log = getLogger().onLog.listen([](LogEventArgs& e) {
        if (e.level == LogLevel::Warning && e.message.find("after setup(). Call AudioEngine") != std::string::npos) {
            ++warnings;
            warningMessage = e.message;
        }
    });
    checkStartup<SilentApp>("ordinary App has no warning", 0);
    checkStartup<OutputApp>("audioOut override warns", 1);
    checkStartup<InputApp>("audioIn override warns", 1);
    checkStartup<BothApp>("both overrides in final class produce one warning", 1);
    checkStartup<InheritedApp>("inherited override warns", 1);
    checkStartup<VirtualApp>("virtual App base override warns", 1);
    checkStartup<PrivateApp>("private override warns", 1);
    checkStartup<OverloadedApp>("overloaded callback warns", 1);
    checkStartup<HiddenNameApp>("hidden callback name conservatively warns", 1);
    check("warning gives exact fix and allows delayed initialization",
          warningMessage.find("AudioEngine::getInstance().init()") != std::string::npos &&
          warningMessage.find("calling init() later") != std::string::npos);

    auto& engine = AudioEngine::getInstance();
    warnings = 0;
    auto initialized = internal::makeConstructedAppAt<InitializedApp>(&internal::nonWindowContext());
    setupApp(*initialized);
    check("initialization inside setup suppresses warning", warnings == 0);
    internal::detachAppAudio(*initialized);
    engine.shutdown();

    warnings = 0;
    auto output = internal::makeConstructedAppAt<OutputApp>(&internal::nonWindowContext());
    setupApp(*output);
    check("delayed init initially warns once", warnings == 1);
    AudioSettings settings;
    settings.backend = AudioBackend::Null;
    check("later explicit init remains supported", engine.init(settings));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (callbackCalls == 0 && std::chrono::steady_clock::now() < deadline)
        std::this_thread::yield();
    internal::detachAppAudio(*output);
    check("delayed initialization delivers real null-backend callbacks", callbackCalls > 0);
    check("later init does not repeat startup warning", warnings == 1);
    auto alreadyRunning = internal::makeConstructedAppAt<InputApp>(&internal::nonWindowContext());
    setupApp(*alreadyRunning);
    check("already initialized engine suppresses warning", warnings == 1);
    internal::detachAppAudio(*alreadyRunning);
    engine.shutdown();

    callbackCalls = 0;
    warnings = 0;
    check("headless runner completes", runHeadlessApp<HeadlessProbe>() == 0);
    check("headless startup warns exactly once without audio side effects",
          warnings == 1 && callbackCalls == 0 && !engine.isInitialized());
    return failures ? 1 : 0;
}
