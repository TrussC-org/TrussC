#include "tc/utils/tcBrowser.h"
#include "tc/utils/internal/tcBrowser.h"
#include "tc/utils/tcLog.h"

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
        logWarning("launchBrowser") << "Platform did not accept the URL request";
        return false;
    }
    return true;
}

} // namespace trussc
