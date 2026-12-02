#include "tc/utils/internal/tcBrowser.h"
#include "tc/utils/tcLog.h"
#include <emscripten.h>

EM_JS(int, tcOpenBrowserUrl, (const char* url), {
    // "noopener" makes window.open return null even on success, so open first and
    // then cut the new tab's reference back to this page; null means a popup blocker.
    try {
        const opened = window.open(UTF8ToString(url), "_blank");
        if (!opened) return 0;
        opened.opener = null;
        return 1;
    } catch (error) {
        return -1;
    }
});

namespace trussc::internal {

bool openBrowserUrl(const std::string& url) {
    const int result = tcOpenBrowserUrl(url.c_str());
    if (result == 0) {
        logWarning("launchBrowser") << "The popup was blocked; call launchBrowser from a user gesture such as a click or key handler";
        return false;
    }
    if (result == -1) {
        logWarning("launchBrowser") << "window.open failed";
        return false;
    }
    return true;
}

} // namespace trussc::internal
