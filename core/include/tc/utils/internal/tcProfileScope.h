#pragma once
#include "../tcProfiler.h"
#include <typeinfo>
#if TC_PROFILER
#include <atomic>
namespace trussc::internal {
// One host-owned slot, also used by inline Node dispatch in reload guests.
struct ProfileScope;
std::atomic<const ProfileScope*>& currentProfileScope() noexcept;
extern constinit std::atomic<const ProfileScope*> profileScopeSlot;
inline std::atomic<const ProfileScope*>& inlineProfileScope() noexcept {
#if defined(TC_HOT_RELOAD_GUEST) || defined(TC_PROFILE_SCOPE_CALL)
    // Windows guests must reach host data through a function. Static addons linked
    // into a Windows guest DLL lack the guest define and would import the slot as
    // code, so hot-reload Windows builds set TC_PROFILE_SCOPE_CALL on TrussC's
    // public definitions. Plain Windows apps keep the inline slot.
    return currentProfileScope();
#else
    return profileScopeSlot;
#endif
}
static_assert(std::atomic<const ProfileScope*>::is_always_lock_free);
struct ProfileOwner { uint64_t id = 0; const std::type_info* type = nullptr; };
ProfileOwner profileAppOwner() noexcept;
ProfileOwner profileWindowOwner(uint32_t window) noexcept;
struct ProfileScope {
    uint64_t instanceId;
    const std::type_info* type;
    ProfilePhase phase;
    const ProfileScope* prev;
    ProfileScope(uint64_t id, const std::type_info* ti, ProfilePhase p = ProfilePhase::Count) noexcept
        : instanceId(id), type(ti), phase(p), prev(nullptr) {
        auto& current = inlineProfileScope();
        prev = current.load(std::memory_order_relaxed);
        if (p == ProfilePhase::Count) phase = prev ? prev->phase : ProfilePhase::Count;
        current.store(this, std::memory_order_release);
    }
    ProfileScope(ProfileOwner owner, ProfilePhase p = ProfilePhase::Count) noexcept
        : ProfileScope(owner.id, owner.type, p) {}
    // Static ambient context is never linked into a stack scope's prev chain.
    struct Ambient {};
    constexpr explicit ProfileScope(Ambient) noexcept
        : instanceId(0), type(nullptr), phase(ProfilePhase::Idle), prev(nullptr) {}
    ~ProfileScope() { inlineProfileScope().store(prev, std::memory_order_release); }
    ProfileScope(const ProfileScope&) = delete;
    ProfileScope& operator=(const ProfileScope&) = delete;
};

extern ProfileScope profileAmbientScope;
extern std::atomic<const ProfileScope*> profileAmbientSlot;
void clearProfileIdle() noexcept;
void setProfileIdle(ProfileOwner owner = {}) noexcept;
} // namespace trussc::internal
#else
namespace trussc::internal {
struct ProfileScope {
    ProfileScope(uint64_t, const std::type_info*, ProfilePhase = ProfilePhase::Count) noexcept {}
};
}
#endif
