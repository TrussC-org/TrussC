#include "tc/utils/tcBrowser.h"
#include "tc/utils/internal/tcBrowser.h"
#include "tc/utils/tcLog.h"

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

namespace trussc {

bool launchBrowser(const std::string& url) {
    return launchBrowser(url, {"http", "https"});
}

bool launchBrowser(const std::string& url, const std::vector<std::string>& schemes) {
    std::string reason;
    if (!internal::browserUrlAllowed(url, schemes, &reason)) {
        logWarning("launchBrowser") << reason;
        return false;
    }
    if (!internal::openBrowserUrl(url)) {
        // Mobile stubs already log the platform-specific reason.
#if !defined(__ANDROID__) && !(defined(__APPLE__) && TARGET_OS_IPHONE)
        logWarning("launchBrowser") << "Platform did not accept the URL request";
#endif
        return false;
    }
    return true;
}

} // namespace trussc
