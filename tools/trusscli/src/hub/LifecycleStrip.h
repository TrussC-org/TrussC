#pragma once
#include "../RunProfile.h"
#include <algorithm>
#include <cmath>

namespace gui2 {
// Presence of a response or zero-valued counters is not lifecycle evidence.
// Stack data is authoritative; older apps use the four scope phase counters.
inline bool lifecycleHasSamples(const projectOps::ProfileView& profile) {
    const auto positive = [](double value) { return std::isfinite(value) && value > 0; };
    if (profile.hasLifecycleClasses) {
        for (const auto& group : profile.lifecycleClasses)
            for (double samples : group.byPhase) if (positive(samples)) return true;
    } else if (profile.hasLifecycleStacks) {
        for (const auto& stack : profile.lifecycleStacks)
            for (double samples : stack.byPhase) if (positive(samples)) return true;
    } else {
        for (const auto& row : profile.classes)
            for (size_t phase : {projectOps::phaseSetup, projectOps::phaseUpdate,
                                projectOps::phaseDraw, projectOps::phaseEvent})
                if (row.byPhase[phase] && positive(*row.byPhase[phase])) return true;
    }
    return false;
}
// Width encodes phase share; declaration alpha is independent of measured weight.
inline float lifecycleFillWidth(double share, float slotWidth, float zoom) {
    return share > 0 ? (std::max)(2 * zoom, static_cast<float>(share) * slotWidth) : 0;
}
inline float lifecycleDeclarationAlpha(bool declared, bool fillsOnly, bool paper) {
    return declared && !fillsOnly ? (paper ? .35f : .30f) : 0;
}
}
