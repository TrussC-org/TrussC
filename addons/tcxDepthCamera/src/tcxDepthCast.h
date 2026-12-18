#pragma once

// =============================================================================
// tcxDepthCast.h - Capability queries for Camera
// =============================================================================
//
// A device advertises device-specific features by inheriting capability
// interfaces (tcxDepthCapabilities.h). The single source of truth for "does
// this camera have feature X" is whether it inherits interface X, so we query
// with a dynamic_cast rather than a hand-maintained bool flag.
//
// as<Cap>() does the check AND returns the usable pointer in one cast:
//
//   if (auto* s = as<IStereoRaw>(*cam)) { auto& left = s->getLeftInfrared(); }
//
// (Common streams - color, IR - are NOT capabilities; query them directly on
// the camera with hasColor() / hasInfrared().)
//
// =============================================================================

#include "tcxDepthCameraBase.h"
#include "tcxDepthCapabilities.h"
#include <memory>
#include <utility>

namespace tcx::depthcamera {

using namespace trussc;

// -- as<Cap>(cam) -> Cap* (nullptr if the camera lacks the capability) --------
template <class Cap>
Cap* as(Camera& cam) { return dynamic_cast<Cap*>(&cam); }

template <class Cap>
const Cap* as(const Camera& cam) { return dynamic_cast<const Cap*>(&cam); }

template <class Cap>
Cap* as(Camera* cam) { return cam ? dynamic_cast<Cap*>(cam) : nullptr; }

template <class Cap>
Cap* as(const std::shared_ptr<Camera>& cam) {
    return cam ? dynamic_cast<Cap*>(cam.get()) : nullptr;
}

// -- is<Cap>(cam) -> bool -----------------------------------------------------
template <class Cap>
bool is(const Camera& cam) { return dynamic_cast<const Cap*>(&cam) != nullptr; }

template <class Cap>
bool is(const std::shared_ptr<Camera>& cam) {
    return cam && dynamic_cast<const Cap*>(cam.get()) != nullptr;
}

// -- Readable named wrappers (free functions; base class stays untouched) -----
inline bool isStereoCam(const Camera& c)   { return is<IStereoRaw>(c); }
inline bool hasConfidence(const Camera& c) { return is<IConfidenceMap>(c); }

// Sensor kind is informational, not a capability - report it from the enum.
inline bool isToF(const Camera& c) { return c.getSensorType() == SensorType::ToF; }

} // namespace tcx::depthcamera

// Compatibility functions forward explicitly; generic parameters let canonical
// overloads participate in argument-dependent lookup without ambiguity.
namespace tcx {
template<class Cap, class CameraType>
[[deprecated("Use tcx::depthcamera::as. Will be removed in v1.0.0")]]
inline auto as(CameraType&& camera)
    -> decltype(depthcamera::as<Cap>(std::forward<CameraType>(camera))) {
    return depthcamera::as<Cap>(std::forward<CameraType>(camera));
}
template<class Cap, class CameraType>
[[deprecated("Use tcx::depthcamera::is. Will be removed in v1.0.0")]]
inline auto is(CameraType&& camera)
    -> decltype(depthcamera::is<Cap>(std::forward<CameraType>(camera))) {
    return depthcamera::is<Cap>(std::forward<CameraType>(camera));
}
template<class = void>
[[deprecated("Use tcx::depthcamera::isStereoCam. Will be removed in v1.0.0")]]
inline bool isStereoCam(const depthcamera::Camera& camera) { return depthcamera::isStereoCam(camera); }
template<class = void>
[[deprecated("Use tcx::depthcamera::hasConfidence. Will be removed in v1.0.0")]]
inline bool hasConfidence(const depthcamera::Camera& camera) { return depthcamera::hasConfidence(camera); }
template<class = void>
[[deprecated("Use tcx::depthcamera::isToF. Will be removed in v1.0.0")]]
inline bool isToF(const depthcamera::Camera& camera) { return depthcamera::isToF(camera); }
} // namespace tcx
