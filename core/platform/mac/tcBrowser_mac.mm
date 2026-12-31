#include "tc/utils/internal/tcBrowser.h"
#include "tc/utils/tcLog.h"
#import <Cocoa/Cocoa.h>

namespace trussc::internal {

bool openBrowserUrl(const std::string& url) {
    @autoreleasepool {
        NSString* text = [[NSString alloc] initWithBytes:url.data()
            length:url.size() encoding:NSUTF8StringEncoding];
        NSURL* target = text ? [NSURL URLWithString:text] : nil;
        if (!target) {
            logWarning("launchBrowser") << "URL could not be parsed; non-ASCII characters must be percent-encoded";
            return false;
        }
        if (![[NSWorkspace sharedWorkspace] openURL:target]) {
            logWarning("launchBrowser") << "The system refused to open the URL";
            return false;
        }
        return true;
    }
}

} // namespace trussc::internal
