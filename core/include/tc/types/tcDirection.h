#pragma once

// =============================================================================
// tcDirection.h - Generic direction/position enum
// =============================================================================
// Used for text alignment, layout specification, etc.
// Type-safe with enum class, yet can be written concisely like trussc::Left

#include "../utils/tcReflect.h"

namespace trussc {

// Direction/position specification (generic)
enum class Direction {
    Left,
    Center,
    Right,
    Top,
    Bottom,
    Baseline  // Text-specific: character baseline
};
TC_ENUM_LABELS(Direction, "Left", "Center", "Right", "Top", "Bottom", "Baseline")

// Expand to namespace (can be written concisely like trussc::Left)
inline constexpr Direction Left = Direction::Left;
inline constexpr Direction Center = Direction::Center;
inline constexpr Direction Right = Direction::Right;
inline constexpr Direction Top = Direction::Top;
inline constexpr Direction Bottom = Direction::Bottom;
inline constexpr Direction Baseline = Direction::Baseline;

} // namespace trussc
