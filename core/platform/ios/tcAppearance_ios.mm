#include <TrussC.h>
#include "tc/app/internal/tcAppearance.h"
#import <UIKit/UIKit.h>

namespace trussc::internal {
// Mobile appearance is sampled on demand; no change event on iOS.
Appearance startNativeAppearanceWatcher(AppearanceToken) {
    return UITraitCollection.currentTraitCollection.userInterfaceStyle == UIUserInterfaceStyleDark
        ? Appearance::Dark : Appearance::Light;
}
void stopNativeAppearanceWatcher() noexcept {}
void applyNativeWindowAppearance(Window&) {}
} // namespace trussc::internal
