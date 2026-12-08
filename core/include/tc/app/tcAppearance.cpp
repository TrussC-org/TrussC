#include <TrussC.h>
#include "internal/tcAppearance.h"
#include <cstdlib>
#include <mutex>
#if defined(__linux__) && !defined(__ANDROID__)
#include "internal/tcPendingAppearance.h"
#endif

namespace trussc {
namespace {
struct AppearanceState {
    std::atomic<Appearance> cached{Appearance::Light};
    std::atomic<bool> testOverride{false};
    TC_MUTEX mutex;
    std::shared_ptr<std::atomic<bool>> token;
#if defined(__linux__) && !defined(__ANDROID__)
    internal::PendingAppearance firstAnswer;
#endif
};
AppearanceState& appearanceState() {
    // Runtime's exit hook and late static destructors can still stop the
    // watcher. Keep its mutex alive, like Runtime and the resource-load host.
    static auto* state = [] {
        auto* value = new AppearanceState;
        std::atexit(internal::stopSystemAppearance);
        return value;
    }();
    return *state;
}
Appearance resolved(Appearance appearance) {
    return appearance == Appearance::Dark ? Appearance::Dark : Appearance::Light;
}
void deliverAppearance(Appearance appearance, bool firstNativeAnswer) {
    auto& state = appearanceState();
    appearance = resolved(appearance);
#if defined(__linux__) && !defined(__ANDROID__)
    const auto delivery = state.firstAnswer.deliver(appearance, firstNativeAnswer, state.cached);
    const bool changed = delivery.changed;
    if (!delivery.applyWindows) return;
#else
    const bool changed = state.cached.exchange(appearance) != appearance;
    if (!changed) return;
#endif
    // Apply before user callbacks, which may close or replace windows.
    for (auto* window : internal::openWindows()) {
        if (window->getAppearance() == Appearance::Auto) internal::applyNativeWindowAppearance(*window);
    }
    if (changed) internal::dispatchAppearanceChanged(appearance);
}
}
namespace internal {
void startSystemAppearance() {
    auto& state = appearanceState();
    std::lock_guard lock(state.mutex);
    if (state.token) return;
    // Start from the App loop or an explicit query, never descriptor creation
    // (Android builds its descriptor on a different thread). Pin this caller
    // before the native worker can make the first main-thread delivery.
    (void)Thread::getMainThreadId();
    state.token = std::make_shared<std::atomic<bool>>(true);
    state.testOverride.store(false);
#if defined(__linux__) && !defined(__ANDROID__)
    state.firstAnswer.reset();
#endif
    AppOwnerScope process({});
#if defined(__linux__) && !defined(__ANDROID__)
    state.cached.store(Appearance::Light);
    startNativeAppearanceWatcher(state.token);
#else
    state.cached.store(resolved(startNativeAppearanceWatcher(state.token)));
#endif
}
void stopSystemAppearance() noexcept {
    auto& state = appearanceState();
    std::lock_guard lock(state.mutex);
    if (!state.token) return;
    state.token->store(false);
    stopNativeAppearanceWatcher();
    state.token.reset();
}
void postSystemAppearance(Appearance appearance, AppearanceToken token, bool firstNativeAnswer) {
#if defined(__linux__) && !defined(__ANDROID__)
    if (firstNativeAnswer) appearanceState().firstAnswer.publish(resolved(appearance));
#endif
    AppOwnerScope process({});
    runOnMainThread([appearance, firstNativeAnswer] { deliverAppearance(appearance, firstNativeAnswer); }, std::move(token));
}
Appearance cachedSystemAppearance() {
    return appearanceState().cached.load();
}
void setSystemAppearanceForTest(Appearance appearance) {
    startSystemAppearance();
    AppearanceToken token;
    {
        std::lock_guard lock(appearanceState().mutex);
        token = appearanceState().token;
        appearanceState().testOverride.store(true);
    }
    postSystemAppearance(appearance, std::move(token));
}
}
Appearance getSystemAppearance() {
    internal::startSystemAppearance();
#if defined(__linux__) && !defined(__ANDROID__)
    appearanceState().firstAnswer.wait(appearanceState().cached);
#endif
#if defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IOS)
    // Mobile has no watcher; sample the cheap native configuration on demand.
    if (!appearanceState().testOverride.load())
        appearanceState().cached.store(resolved(internal::startNativeAppearanceWatcher({})));
#endif
    return appearanceState().cached.load();
}
void Window::setAppearance(Appearance appearance) {
    appearance_ = appearance;
    if (isOpen()) internal::applyNativeWindowAppearance(*this);
}
Appearance Window::getAppearance() const { return appearance_; }
void setWindowAppearance(Appearance appearance) {
    if (auto* window = internal::currentWindow()) window->setAppearance(appearance);
}

#if !defined(__APPLE__) && !defined(_WIN32) && !defined(__linux__) && !defined(__EMSCRIPTEN__)
namespace internal {
Appearance startNativeAppearanceWatcher(AppearanceToken) { return Appearance::Light; }
void stopNativeAppearanceWatcher() noexcept {}
void applyNativeWindowAppearance(Window&) {}
}
#endif
} // namespace trussc
