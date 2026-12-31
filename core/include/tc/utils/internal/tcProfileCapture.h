#pragma once

namespace trussc::internal {
// Process startup, before constructing or setting up the launch App.
void initializeProfileCapture();
// Main-thread shutdown saves an unfinished request before App teardown.
void shutdownProfileCapture() noexcept;
// Construct the profiler state now, so it outlives exit hooks registered after it.
void constructProfilerState();
// Changes whenever startProfiling() begins a new session.
uint64_t profileSession();
// Preserve the capture start even when setup overruns the requested duration.
void retainProfileCaptureStart(bool retain);
// Null outside the one-shot request: no clock reads or allocations in ordinary turns.
extern void (*profileCaptureTick)();
}
