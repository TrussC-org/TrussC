#pragma once

// =============================================================================
// tcLightingState.h - Lighting state (breadcrumb; per-window)
// =============================================================================
//
// The lighting state (activeLights, currentMaterial,
// pbrExposure, currentEnvironment) used to be process globals here. It is now
// PER-WINDOW: it lives in internal::WindowContext (tc/app/tcWindowContext.h)
// and is reached through internal::currentWindowContext(). Single-window apps
// are unchanged (the main window is the only context). The explicit PBR
// camera position now lives in currentTarget().camera and follows camera scopes.
//
// The limits internal::maxLights / internal::maxShadowLights also moved to
// tcWindowContext.h (the shadow-slot arrays need maxShadowLights at definition
// time). This file is kept as the documented home of the lighting state and to
// preserve the include-order contract (included before tc3DGraphics.h).
//
// =============================================================================

#include <vector>

namespace trussc {

// Forward declarations
class Light;
class Material;

} // namespace trussc

namespace trussc::internal {

class ScopedMaterialState {
public:
    explicit ScopedMaterialState(WindowContext& context) : context_(context) {
        saved_.material = context.currentMaterial;
        saved_.previous = context.savedMaterials;
        context.savedMaterials = &saved_;
    }
    ~ScopedMaterialState() {
        context_.currentMaterial = saved_.material;
        context_.savedMaterials = saved_.previous;
    }
    ScopedMaterialState(const ScopedMaterialState&) = delete;
    ScopedMaterialState& operator=(const ScopedMaterialState&) = delete;
private:
    WindowContext& context_;
    SavedMaterialState saved_;
};

// Stack-linked saved lists also participate in Light destruction cleanup.
class ScopedLightList {
public:
    explicit ScopedLightList(WindowContext& context) : context_(context) {
        context_.activeLights.reserve(maxLights);
        saved_.count = context_.activeLights.size();
        std::copy(context_.activeLights.begin(), context_.activeLights.end(), saved_.lights);
        saved_.previous = context_.savedLightLists;
        context_.savedLightLists = &saved_;
    }
    ~ScopedLightList() {
        context_.activeLights.assign(saved_.lights, saved_.lights + saved_.count);
        context_.savedLightLists = saved_.previous;
    }
    ScopedLightList(const ScopedLightList&) = delete;
    ScopedLightList& operator=(const ScopedLightList&) = delete;
private:
    WindowContext& context_;
    SavedLightList saved_;
};

} // namespace trussc::internal
