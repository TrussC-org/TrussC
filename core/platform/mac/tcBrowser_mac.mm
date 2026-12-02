#include "tc/utils/internal/tcBrowser.h"
#import <Cocoa/Cocoa.h>

namespace trussc::internal {

bool openBrowserUrl(const std::string& url) {
    @autoreleasepool {
        NSString* text = [[NSString alloc] initWithBytes:url.data()
            length:url.size() encoding:NSUTF8StringEncoding];
        NSURL* target = text ? [NSURL URLWithString:text] : nil;
        return target && [[NSWorkspace sharedWorkspace] openURL:target];
    }
}

} // namespace trussc::internal
