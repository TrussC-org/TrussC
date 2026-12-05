#pragma once
#include "tcAnnotations.h"
#include <array>
#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>

namespace trussc {

enum class TC_LUA_SKIP ProfilePhase : uint8_t { Setup, Prelude, Event, Update, Draw, Submit, Present, Idle, Cleanup, Count }; // Count is not serialized.

struct TC_LUA_SKIP ProfileFunction {
    std::string name, module;
    uintptr_t address = 0;
    uint64_t self = 0, total = 0;
};
struct TC_LUA_SKIP ProfileEdge {
    std::string caller, callee;
    uintptr_t callerAddress = 0, calleeAddress = 0;
    uint64_t samples = 0;
};
struct TC_LUA_SKIP ProfileNode {
    uint64_t id = 0;
    std::string type;
    bool alive = true;
    uint64_t samples = 0;
    std::array<uint64_t, static_cast<std::size_t>(ProfilePhase::Count)> byPhase{}; // Indexed by ProfilePhase.
};
struct TC_LUA_SKIP ProfileClass {
    std::string type;
    uint64_t instances = 0, samples = 0; // Distinct sampled IDs, including dead ones.
    std::array<uint64_t, static_cast<std::size_t>(ProfilePhase::Count)> byPhase{};
};
struct TC_LUA_SKIP Profile {
    bool running = false;
    double seconds = 0, sampleHz = 1000;
    uint64_t samples = 0, dropped = 0, truncated = 0;
    uint64_t unattributed = 0; // Accepted samples with no active scope.
    std::vector<ProfileFunction> functions;
    std::vector<ProfileEdge> edges;
    std::vector<ProfileNode> nodes; // Only live sampled instances; dead ones remain in classes.
    std::vector<ProfileClass> classes;
};

// Main-thread API. Start replaces the session; stop freezes its window; reset
// clears data without changing whether the sampler runs. macOS/Linux desktop arm64/x86-64, Windows x64 (MSVC/clang-cl).
// Included in every configuration except Release and MinSizeRel.
// Build/platform capability only; a supported sampler can still fail to start.
TC_LUA_SKIP bool isProfilingSupported();
TC_LUA_SKIP bool startProfiling(double sampleHz = 1000, double windowSeconds = 60);
TC_LUA_SKIP void stopProfiling();
TC_LUA_SKIP void resetProfiling();
TC_LUA_SKIP bool isProfiling();
// Zero selects the retained window; positive seconds selects its trailing part.
// Functions: self descending, then total descending. Nodes/classes: samples descending.
// Edges: samples descending, then caller name, then callee name.
TC_LUA_SKIP Profile getProfile(double seconds = 0);

} // namespace trussc
