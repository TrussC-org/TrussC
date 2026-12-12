#pragma once
#include <algorithm>

namespace gui2 {
// Width encodes phase share; declaration alpha is independent of measured weight.
inline float lifecycleFillWidth(double share, float slotWidth, float zoom) {
    return share > 0 ? (std::max)(2 * zoom, static_cast<float>(share) * slotWidth) : 0;
}
inline float lifecycleDeclarationAlpha(bool declared, bool fillsOnly, bool paper) {
    return declared && !fillsOnly ? (paper ? .35f : .30f) : 0;
}
}
