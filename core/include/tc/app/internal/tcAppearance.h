#pragma once
#include "../tcAppearance.h"
#include <atomic>
#include <memory>

namespace trussc {
class Window;
namespace internal {
using AppearanceToken = std::weak_ptr<std::atomic<bool>>;
void startSystemAppearance();
void stopSystemAppearance() noexcept;
void postSystemAppearance(Appearance appearance, AppearanceToken token, bool firstNativeAnswer = false);
void setSystemAppearanceForTest(Appearance appearance);
void dispatchAppearanceChanged(Appearance appearance);
// The cached value without starting the watcher or waiting for a first answer.
Appearance cachedSystemAppearance();
Appearance startNativeAppearanceWatcher(AppearanceToken token);
void stopNativeAppearanceWatcher() noexcept;
void applyNativeWindowAppearance(Window& window);
} // namespace internal
} // namespace trussc
