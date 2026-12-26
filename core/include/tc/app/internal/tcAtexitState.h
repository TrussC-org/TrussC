#pragma once

namespace trussc::internal {
// Main-thread process termination only; never reset or exposed as public API.
struct AtexitState {
    bool ending = false;
};
// Defined in tcGlobal.cpp so the host and hot-reload guests share one state.
AtexitState& atexitState() noexcept;
}
