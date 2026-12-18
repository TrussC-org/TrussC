#include <TrussC.h>
#include "tc/app/internal/tcAppearance.h"
#include <emscripten.h>

namespace {
trussc::internal::AppearanceToken watcherToken;
}
extern "C" EMSCRIPTEN_KEEPALIVE void tcSystemAppearanceChanged(int dark) {
    trussc::internal::postSystemAppearance(dark ? trussc::Appearance::Dark : trussc::Appearance::Light, watcherToken);
}
EM_JS(int, tcStartAppearanceWatcher, (), {
    if (typeof matchMedia !== 'function') return 0;
    var query = matchMedia('(prefers-color-scheme: dark)');
    var listener = function(event) { _tcSystemAppearanceChanged(event.matches ? 1 : 0); };
    if (query.addEventListener) query.addEventListener('change', listener);
    else query.addListener(listener);
    Module.tcAppearanceWatcher = {query: query, listener: listener};
    return query.matches ? 1 : 0;
});
EM_JS(void, tcStopAppearanceWatcher, (), {
    var watcher = Module.tcAppearanceWatcher;
    if (!watcher) return;
    if (watcher.query.removeEventListener) watcher.query.removeEventListener('change', watcher.listener);
    else watcher.query.removeListener(watcher.listener);
    delete Module.tcAppearanceWatcher;
});
namespace trussc::internal {
Appearance startNativeAppearanceWatcher(AppearanceToken token) {
    watcherToken = std::move(token);
    return tcStartAppearanceWatcher() ? Appearance::Dark : Appearance::Light;
}
void stopNativeAppearanceWatcher() noexcept {
    tcStopAppearanceWatcher();
    watcherToken.reset();
}
void applyNativeWindowAppearance(Window&) {}
} // namespace trussc::internal
