#pragma once

// =============================================================================
// tcxDepthCapabilities.h - Optional capability interfaces for depth cameras
// =============================================================================
//
// The common streams (depth, color, IR) live in the canonical Frame on the
// Camera base. Capability interfaces are only for genuinely device-specific
// data that does NOT fit that uniform representation. A device composes the ones
// it supports via multiple inheritance:
//
//   class Gemini : public Camera, public IStereoRaw { ... };
//
// These interfaces do NOT inherit Camera, so there is no diamond - it
// behaves like Java's "implements" of several interfaces. Query at runtime with
// as<>() / is<>() (see tcxDepthCast.h):
//
//   if (auto* s = as<IStereoRaw>(*cam)) { auto& left = s->getLeftInfrared(); }
//
// =============================================================================

#include "tcxDepthTypes.h"

namespace tcx::depthcamera {

using namespace trussc;

// -----------------------------------------------------------------------------
// IStereoRaw - device is a stereo pair and can hand back both raw IR views
// (the single registered IR image lives on the frame; this is the L/R pair).
// -----------------------------------------------------------------------------
class IStereoRaw {
public:
    virtual ~IStereoRaw() = default;

    virtual const Pixels& getLeftInfrared()  const = 0;
    virtual const Pixels& getRightInfrared() const = 0;
    virtual float getBaseline() const = 0;  // meters between the two sensors
};

// -----------------------------------------------------------------------------
// IConfidenceMap - per-pixel confidence / amplitude (typical of ToF)
// Useful for masking out flying pixels / low-confidence depth.
// -----------------------------------------------------------------------------
class IConfidenceMap {
public:
    virtual ~IConfidenceMap() = default;

    virtual const Pixels& getConfidencePixels() const = 0;
    virtual float getConfidenceAt(int x, int y) const = 0;  // normalized 0-1
};

} // namespace tcx::depthcamera

// Compatibility names are removed in v1.0.0.
namespace tcx { using IStereoRaw [[deprecated("Use tcx::depthcamera::IStereoRaw. Will be removed in v1.0.0")]] = tcx::depthcamera::IStereoRaw; }
namespace tcx { using IConfidenceMap [[deprecated("Use tcx::depthcamera::IConfidenceMap. Will be removed in v1.0.0")]] = tcx::depthcamera::IConfidenceMap; }
