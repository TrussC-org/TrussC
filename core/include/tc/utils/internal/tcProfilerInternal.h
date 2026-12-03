#pragma once
#include "../tcProfiler.h"
#include <atomic>
#include <deque>
#include <typeinfo>

namespace trussc::internal {

// One host-owned slot, also used by inline Node dispatch in reload guests.
struct ProfileScope;
std::atomic<const ProfileScope*>& currentProfileScope() noexcept;
static_assert(std::atomic<const ProfileScope*>::is_always_lock_free);
struct ProfileScope {
    uint64_t instanceId;
    const std::type_info* type;
    ProfilePhase phase;
    const ProfileScope* prev;
    ProfileScope(uint64_t id, const std::type_info* ti, ProfilePhase p) noexcept
        : instanceId(id), type(ti), phase(p), prev(nullptr) {
        auto& current = currentProfileScope();
        prev = current.load(std::memory_order_relaxed);
        current.store(this, std::memory_order_release);
    }
    ~ProfileScope() { currentProfileScope().store(prev, std::memory_order_release); }
    ProfileScope(const ProfileScope&) = delete;
    ProfileScope& operator=(const ProfileScope&) = delete;
};

// Fixed depth is a crash guard, shared with deterministic frame-walk tests.
struct ProfileStack {
    std::array<uintptr_t, 256> addresses{};
    size_t count = 0;
    bool truncated = false;
};
bool profileStackContains(uintptr_t address, size_t bytes, uintptr_t begin, uintptr_t end) noexcept;
void walkProfileStack(ProfileStack& stack, uintptr_t fp, uintptr_t begin, uintptr_t end) noexcept;

// Owned strings/frames are populated only after resuming. Retirement records
// share the sample window: no live-node registry or Node ownership is needed.
struct ProfileSample {
    double time = 0;
    uint64_t id = 0;
    std::string type;
    ProfilePhase phase = ProfilePhase::None;
    bool retired = false, dropped = false, truncated = false;
    std::vector<ProfileFunction> frames; // Leaf first.
};
void retireProfileNode(uint64_t id) noexcept;
void expireProfileSamples(std::deque<ProfileSample>& samples, double cutoff);
Profile aggregateProfile(const std::deque<ProfileSample>& samples, double begin, double end);

} // namespace trussc::internal
