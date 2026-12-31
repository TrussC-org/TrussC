#include "tc/utils/internal/tcBrowser.h"
#include "tc/utils/tcLog.h"

namespace trussc::internal {

bool openBrowserUrl(const std::string&) {
    logWarning("launchBrowser") << "not supported on this platform";
    return false;
}

} // namespace trussc::internal
