#pragma once

namespace trussc {

// Auto follows the system for native window chrome.
enum class Appearance { Auto, Light, Dark };

// Returns the cached process appearance, always Light or Dark.
Appearance getSystemAppearance();

} // namespace trussc
