#include "tc/utils/internal/tcBrowser.h"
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
        return 0;
    }
});

namespace trussc::internal {

bool openBrowserUrl(const std::string& url) {
    return tcOpenBrowserUrl(url.c_str()) != 0;
}

} // namespace trussc::internal
