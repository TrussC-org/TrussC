#pragma once

namespace trussc::internal {
// Process startup, after the launch App's setup. Available in compiled-out builds too.
void initializeProfileCapture();
// Null outside the one-shot request: no clock reads or allocations in ordinary turns.
extern void (*profileCaptureTick)();
}
