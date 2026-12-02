#include <TrussC.h>
#include "tc/app/internal/tcAppearance.h"
#include "tc/app/internal/tcPendingAppearance.h"
#include "../../common/tcCoreTest.h"
#include "../../common/tcWindowTest.h"
#include <cstdio>
#include <thread>

using namespace tc;
namespace {
int failures = 0;
void check(const char* label, bool ok) {
    std::printf("systemAppearance: %s: %s\n", label, ok ? "PASS" : "FAIL");
    if (!ok) ++failures;
}
#ifndef __EMSCRIPTEN__
void checkPendingFirstAnswer() {
    internal::PendingAppearance pending;
    std::atomic<Appearance> cache{Appearance::Light};
    check("pending first answer is provisionally Light", cache.load() == Appearance::Light);
    const auto start = std::chrono::steady_clock::now();
    pending.wait(cache);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    check("pending query times out with provisional Light", cache.load() == Appearance::Light &&
        elapsed >= std::chrono::milliseconds(250));
    const auto again = std::chrono::steady_clock::now();
    pending.wait(cache);
    check("later pending queries do not wait again", std::chrono::steady_clock::now() - again < std::chrono::milliseconds(50));
    pending.publish(Appearance::Dark);
    auto delivery = pending.deliver(Appearance::Dark, true, cache);
    check("answer after timeout requests an event and window pass", delivery.changed && delivery.applyWindows);
    pending.reset();
    cache.store(Appearance::Light);
    std::thread answer([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        pending.publish(Appearance::Dark);
    });
    pending.wait(cache);
    answer.join();
    check("early query waits and caches first answer", cache.load() == Appearance::Dark);
    delivery = pending.deliver(Appearance::Dark, true, cache);
    check("queried first answer forces window pass without event", !delivery.changed && delivery.applyWindows);
    delivery = pending.deliver(Appearance::Dark, true, cache);
    check("equal first answer forces window pass only once", !delivery.changed && !delivery.applyWindows);
    pending.deliver(Appearance::Light, false, cache);
    pending.wait(cache);
    check("late query preserves subsequent change", cache.load() == Appearance::Light);
    pending.reset();
    pending.publish(Appearance::Light);
    delivery = pending.deliver(Appearance::Light, true, cache);
    check("Light fallback also forces first window pass", !delivery.changed && delivery.applyWindows);
}
#endif
struct Probe : App {
    EventListener listener;
    int calls = 0;
    void setup() override {
        const auto initial = getSystemAppearance();
        check("system resolves to Light or Dark", initial == Appearance::Light || initial == Appearance::Dark);
        listener = tc::runtime().events().appearanceChanged.listen([this](AppearanceEventArgs& args) {
            check("delivery is on main thread", isMainThread());
            check("cache is updated before delivery", getSystemAppearance() == args.appearance);
            check("Runtime listener restores App ownership", internal::currentAppOwner() == internal::appOwner(*this));
            ++calls;
        });
        internal::setSystemAppearanceForTest(initial);
        check("equal value does not notify", calls == 0);
        const auto changed = initial == Appearance::Dark ? Appearance::Light : Appearance::Dark;
#ifndef __EMSCRIPTEN__
        std::thread worker([changed] {
            internal::setSystemAppearanceForTest(changed);
            internal::setSystemAppearanceForTest(changed);
        });
        worker.join();
        check("worker defers delivery", calls == 0);
        internal::drainMainThreadQueue();
#else
        internal::setSystemAppearanceForTest(changed);
        internal::setSystemAppearanceForTest(changed);
#endif
        check("one event per change", calls == 1);
        internal::setSystemAppearanceForTest(initial);
        check("return to initial value notifies", calls == 2);
    }
    void update() override { exitApp(); }
};
}
TC_CORE_TEST_MAIN() {
    getMainThreadId();
#ifndef __EMSCRIPTEN__
    checkPendingFirstAnswer();
    Appearance beforeRun = Appearance::Auto;
    std::thread query([&] { beforeRun = getSystemAppearance(); });
    query.join();
    check("query without windows or a host loop resolves", beforeRun == Appearance::Light || beforeRun == Appearance::Dark);
#endif
    check("zero-window headless run succeeds", runHeadlessApp<Probe>() == 0);
    internal::beginRuntimeRun();
    internal::beginFrameworkLifetime();
    {
        Window beforeCreation;
        check("default appearance is Auto", beforeCreation.getAppearance() == Appearance::Auto);
        beforeCreation.setAppearance(Appearance::Dark);
        check("pre-creation request retained", beforeCreation.getAppearance() == Appearance::Dark);
        tcCoreTest::WindowFixture fixture;
        for (auto value : {Appearance::Light, Appearance::Dark, Appearance::Auto}) {
            fixture.window->setAppearance(value);
            check("window requested setting round-trips", fixture.window->getAppearance() == value);
            fixture.window->setAppearance(value == Appearance::Auto ? Appearance::Light : Appearance::Auto);
            setWindowAppearance(value);
            check("free setter routes to current window", fixture.window->getAppearance() == value);
        }
    }
    int afterStop = 0;
    auto listener = tc::runtime().events().appearanceChanged.listen([&](AppearanceEventArgs&) { ++afterStop; });
#ifndef __EMSCRIPTEN__
    auto changed = getSystemAppearance() == Appearance::Dark ? Appearance::Light : Appearance::Dark;
    std::thread pending([changed] { internal::setSystemAppearanceForTest(changed); });
    pending.join();
#endif
    internal::shutdownRuntime();
    internal::drainMainThreadQueue();
    check("stopped watcher discards queued delivery", afterStop == 0);
    std::printf("systemAppearance: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
