#include <TrussC.h>
#include "tc/app/internal/tcAppearance.h"
#import <Cocoa/Cocoa.h>

namespace {
trussc::Appearance readAppearance() {
    if (!NSApp) return trussc::Appearance::Light;
    NSAppearanceName name = [NSApp.effectiveAppearance bestMatchFromAppearancesWithNames:
        @[NSAppearanceNameAqua, NSAppearanceNameDarkAqua]];
    return [name isEqualToString:NSAppearanceNameDarkAqua] ? trussc::Appearance::Dark : trussc::Appearance::Light;
}
}

@interface TCSystemAppearanceObserver : NSObject {
@public
    trussc::internal::AppearanceToken token;
    BOOL observing;
}
- (void)attach;
- (void)detach;
@end
@implementation TCSystemAppearanceObserver
- (void)attach {
    if (observing || !NSApp) return;
    observing = YES;
    [NSApp addObserver:self forKeyPath:@"effectiveAppearance" options:0 context:nullptr];
}
- (void)observeValueForKeyPath:(NSString*)keyPath ofObject:(id)object
                      change:(NSDictionary*)change context:(void*)context {
    (void)keyPath;
    (void)object;
    (void)change;
    (void)context;
    trussc::internal::postSystemAppearance(readAppearance(), token);
}
- (void)detach {
    if (!observing) return;
    [NSApp removeObserver:self forKeyPath:@"effectiveAppearance"];
    observing = NO;
}
- (void)dealloc {
    [self detach];
}
@end

namespace trussc::internal {
namespace {
TCSystemAppearanceObserver* observer;
id launchObserver;
}
Appearance startNativeAppearanceWatcher(AppearanceToken token) {
    __block Appearance initial = Appearance::Light;
    auto start = ^{
        @autoreleasepool {
            observer = [TCSystemAppearanceObserver new];
            observer->token = token;
            [observer attach];
            initial = readAppearance();
            TCSystemAppearanceObserver* observed = observer;
            // A headless query can precede NSApplication creation.
            launchObserver = [[NSNotificationCenter defaultCenter]
                addObserverForName:NSApplicationDidFinishLaunchingNotification object:nil
                queue:[NSOperationQueue mainQueue] usingBlock:^(NSNotification*) {
                    if (!appRunIsAlive(token)) return;
                    [observed attach];
                    postSystemAppearance(readAppearance(), token);
                }];
        }
    };
    if ([NSThread isMainThread] || !NSApp) start();
    else dispatch_sync(dispatch_get_main_queue(), start);
    return initial;
}
void stopNativeAppearanceWatcher() noexcept {
    auto stop = ^{
        @autoreleasepool {
            if (launchObserver) [[NSNotificationCenter defaultCenter] removeObserver:launchObserver];
            launchObserver = nil;
            [observer detach];
            observer = nil;
        }
    };
    if ([NSThread isMainThread] || !NSApp) stop();
    else dispatch_sync(dispatch_get_main_queue(), stop);
}
void applyNativeWindowAppearance(Window& window) {
    if (observer && !observer->observing && NSApp) {
        [observer attach];
        postSystemAppearance(readAppearance(), observer->token);
    }
    auto handle = WindowRequestAccess::binding(window).handle;
    NSWindow* native = (__bridge NSWindow*)sapp_tc_window_macos_get_window(handle);
    if (!native) return;
    switch (window.getAppearance()) {
        case Appearance::Auto:
            native.appearance = nil;
            break;
        case Appearance::Light:
            native.appearance = [NSAppearance appearanceNamed:NSAppearanceNameAqua];
            break;
        case Appearance::Dark:
            native.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
            break;
    }
}
} // namespace trussc::internal
