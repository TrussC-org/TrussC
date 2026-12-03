#include "tcProfiler.h"
#include "internal/tcProfilerInternal.h"
#include "tcLog.h"
#include "tcTypeName.h"
#include "tcOnceGate.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <thread>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_OSX && (defined(__aarch64__) || defined(__x86_64__))
#define TC_MACH_PROFILER 1
#include <mach/mach.h>
#include <mach/thread_status.h>
#include <pthread.h>
#include <dlfcn.h>
#if defined(__aarch64__)
#include <ptrauth.h>
#endif
#endif
#endif
#ifndef TC_MACH_PROFILER
#define TC_MACH_PROFILER 0
#endif

namespace trussc {
namespace internal {
namespace { constinit std::atomic<const ProfileScope*> profileScopeSlot{nullptr}; }
std::atomic<const ProfileScope*>& currentProfileScope() noexcept { return profileScopeSlot; }

bool profileStackContains(uintptr_t address, size_t bytes, uintptr_t begin, uintptr_t end) noexcept {
    return address >= begin && address <= end && bytes <= end - address &&
        address % alignof(uintptr_t) == 0;
}
void walkProfileStack(ProfileStack& stack, uintptr_t fp, uintptr_t begin, uintptr_t end) noexcept {
    size_t walked = 0;
    while (fp) {
        if (walked++ == stack.addresses.size() || stack.count == stack.addresses.size() ||
            !profileStackContains(fp, 2 * sizeof(uintptr_t), begin, end)) {
            stack.truncated = true; break;
        }
        const auto* frame = reinterpret_cast<const uintptr_t*>(fp);
        const uintptr_t next = frame[0];
        uintptr_t returnAddress = frame[1];
#if TC_MACH_PROFILER && defined(__aarch64__)
        returnAddress = reinterpret_cast<uintptr_t>(ptrauth_strip(
            reinterpret_cast<void*>(returnAddress), ptrauth_key_return_address));
#endif
        if (returnAddress) stack.addresses[stack.count++] = returnAddress;
        if (!next) break;
        if (next <= fp) { stack.truncated = true; break; }
        fp = next;
    }
}

void expireProfileSamples(std::deque<ProfileSample>& samples, double cutoff) {
    // A retirement can arrive before the worker appends an earlier capture.
    std::erase_if(samples, [=](const auto& sample) { return sample.time < cutoff; });
}

Profile aggregateProfile(const std::deque<ProfileSample>& samples, const ProfileSymbols& symbols, double begin, double end) {
    Profile out;
    out.seconds = std::max(0.0, end - begin);
    std::map<uintptr_t, ProfileFunction> functions;
    std::map<uint64_t, ProfileNode> nodes;
    std::map<std::string, ProfileClass> classes;
    std::map<std::string, std::set<uint64_t>> instances;
    std::set<uint64_t> retired;
    // Death after a selected subwindow still determines current liveness.
    for (const auto& sample : samples) if (sample.retired) retired.insert(sample.id);
    for (const auto& sample : samples) {
        if (sample.retired || sample.time < begin || sample.time > end) continue;
        if (sample.dropped) { ++out.dropped; continue; }
        ++out.samples;
        if (sample.truncated) ++out.truncated;
        std::set<uintptr_t> seen;
        for (size_t i = 0; i < sample.frames.size(); ++i) {
            const auto& frame = symbols.functions[sample.frames[i]];
            auto [it, added] = functions.try_emplace(frame.address, frame);
            auto& fn = it->second;
            if (added) fn.self = fn.total = 0;
            if (i == 0) ++fn.self;
            if (seen.insert(frame.address).second) ++fn.total;
        }
        if (sample.type == ProfileSymbols::noType) continue; // Includes GpuWait with no current Node.
        const auto& type = symbols.types[sample.type];
        const auto phase = static_cast<size_t>(sample.phase);
        auto& cls = classes[type];
        cls.type = type;
        ++cls.samples;
        ++cls.byPhase[phase];
        instances[type].insert(sample.id);
        if (retired.contains(sample.id)) continue; // Fold into class only.
        auto& node = nodes[sample.id];
        node.id = sample.id;
        node.type = type;
        ++node.samples;
        ++node.byPhase[phase];
    }
    for (auto& [address, fn] : functions) out.functions.push_back(std::move(fn));
    for (auto& [id, node] : nodes) out.nodes.push_back(std::move(node));
    for (auto& [type, cls] : classes) {
        cls.instances = instances[type].size();
        out.classes.push_back(std::move(cls));
    }
    std::stable_sort(out.functions.begin(), out.functions.end(), [](const auto& a, const auto& b) {
        return a.self != b.self ? a.self > b.self : a.total > b.total;
    });
    std::stable_sort(out.nodes.begin(), out.nodes.end(), [](const auto& a, const auto& b) { return a.samples > b.samples; });
    std::stable_sort(out.classes.begin(), out.classes.end(), [](const auto& a, const auto& b) { return a.samples > b.samples; });
    return out;
}
} // namespace internal

namespace {
using Clock = std::chrono::steady_clock;
double profileNow() { return std::chrono::duration<double>(Clock::now().time_since_epoch()).count(); }
std::atomic<bool> profileRetaining{false};
struct ProfilerState {
    std::mutex mutex;
    std::condition_variable wake;
    std::thread worker;
    std::deque<internal::ProfileSample> samples;
    internal::ProfileSymbols symbols; // Guarded by mutex, including reset.
    std::set<uint64_t> stoppedLiveIds; // Built once at stop, erased on retirement.
    std::atomic<bool> running{false};
    double hz = 100, window = 60, started = 0, stopped = 0;
#if TC_MACH_PROFILER
    thread_t target = MACH_PORT_NULL;
    uintptr_t stackBegin = 0, stackEnd = 0;
#endif
    ~ProfilerState() {
        profileRetaining.store(false);
        running.store(false);
        wake.notify_all();
        if (worker.joinable()) worker.join();
#if TC_MACH_PROFILER
        if (target != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), target);
#endif
    }
};
ProfilerState& profiler() { static ProfilerState state; return state; }

#if TC_MACH_PROFILER
struct RawProfileSample : internal::ProfileStack {
    uint64_t id = 0;
    const std::type_info* type = nullptr;
    ProfilePhase phase = ProfilePhase::None;
    bool dropped = false;
};
void captureSuspended(const ProfilerState& state, RawProfileSample& raw) {
    uintptr_t pc = 0, fp = 0;
#if defined(__aarch64__)
    arm_thread_state64_t registers{};
    mach_msg_type_number_t count = ARM_THREAD_STATE64_COUNT;
    if (thread_get_state(state.target, ARM_THREAD_STATE64,
                         reinterpret_cast<thread_state_t>(&registers), &count) != KERN_SUCCESS) {
        raw.dropped = true; return;
    }
    pc = arm_thread_state64_get_pc(registers);
    fp = arm_thread_state64_get_fp(registers);
#else
    x86_thread_state64_t registers{};
    mach_msg_type_number_t count = x86_THREAD_STATE64_COUNT;
    if (thread_get_state(state.target, x86_THREAD_STATE64,
                         reinterpret_cast<thread_state_t>(&registers), &count) != KERN_SUCCESS) {
        raw.dropped = true; return;
    }
    pc = registers.__rip;
    fp = registers.__rbp;
#endif
    if (pc) raw.addresses[raw.count++] = pc;
    const auto* scope = internal::currentProfileScope().load(std::memory_order_acquire);
    if (scope && internal::profileStackContains(reinterpret_cast<uintptr_t>(scope), sizeof(*scope), state.stackBegin, state.stackEnd)) {
        raw.id = scope->instanceId;
        raw.type = scope->type;
        raw.phase = scope->phase;
    }
    internal::walkProfileStack(raw, fp, state.stackBegin, state.stackEnd);
    if (raw.count == 0) raw.dropped = true;
}
ProfileFunction symbolize(uintptr_t lookup) {
    Dl_info info{};
    ProfileFunction result;
    if (dladdr(reinterpret_cast<void*>(lookup), &info)) {
        if (info.dli_fname) result.module = info.dli_fname;
        result.address = info.dli_saddr ? reinterpret_cast<uintptr_t>(info.dli_saddr) : lookup;
        result.name = info.dli_sname ? internal::demangleTypeName(info.dli_sname) :
            result.module + "+" + std::to_string(lookup - reinterpret_cast<uintptr_t>(info.dli_fbase));
    } else { result.address = lookup; result.name = "[unresolved]"; }
    return result;
}
void sampleMainThread(ProfilerState& state) {
    const auto interval = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1 / state.hz));
    auto deadline = Clock::now() + interval;
    while (state.running.load()) {
        {
            std::unique_lock lock(state.mutex);
            if (state.wake.wait_until(lock, deadline, [&] { return !state.running.load(); })) break;
        }
        internal::ProfileSample sample;
        sample.time = profileNow();
        RawProfileSample raw; // Initialized before suspension, no dynamic storage.
        if (thread_suspend(state.target) == KERN_SUCCESS) {
            // No locks, allocation, logging, ObjC or symbolization in this window.
            captureSuspended(state, raw);
            if (thread_resume(state.target) != KERN_SUCCESS) {
                // Do not symbolize or take the store lock if resume failed:
                // the target may still own allocator/loader/store locks.
                state.running.store(false);
                return;
            }
        } else raw.dropped = true;
        try {
            sample.id = raw.id;
            sample.phase = raw.phase;
            sample.dropped = raw.dropped;
            sample.truncated = raw.truncated;
            std::lock_guard lock(state.mutex);
            if (sample.time >= state.started) {
                // RTTI/loader work happens only on cache misses, after resume.
                // Reset owns this same lock, so indices always match the tables.
                sample.type = state.symbols.type(raw.type, internal::demangleTypeName);
                sample.frames.reserve(raw.count);
                for (size_t i = 0; i < raw.count; ++i)
                    sample.frames.push_back(state.symbols.function(raw.addresses[i], i != 0, symbolize));
                state.samples.push_back(std::move(sample));
            }
            internal::expireProfileSamples(state.samples, profileNow() - state.window);
        } catch (...) {
            try {
                internal::ProfileSample missed;
                missed.time = sample.time;
                missed.dropped = true;
                std::lock_guard lock(state.mutex);
                internal::expireProfileSamples(state.samples, profileNow() - state.window);
                if (missed.time >= state.started) state.samples.push_back(std::move(missed));
            } catch (...) {} // Even the failure record can run out of memory.
        }
        // Skip missed deadlines rather than suspending repeatedly to catch up.
        deadline += interval;
        if (deadline <= Clock::now()) deadline = Clock::now() + interval;
    }
}
#endif
} // namespace

namespace internal {
void retireProfileNode(uint64_t id) noexcept {
    if (!profileRetaining.load(std::memory_order_relaxed)) return;
    auto& state = profiler();
    try {
        std::lock_guard lock(state.mutex);
        ProfileSample sample;
        if (!state.running.load()) {
            if (!state.stoppedLiveIds.erase(id)) return;
        }
        sample.time = state.running.load() ? profileNow() : state.stopped;
        sample.id = id;
        sample.retired = true;
        const double cutoff = sample.time - state.window;
        state.samples.push_back(std::move(sample));
        if (state.running.load()) expireProfileSamples(state.samples, cutoff);
    } catch (...) {} // Node destruction must not throw.
}
} // namespace internal

bool startProfiling(double sampleHz, double windowSeconds) {
#if TC_MACH_PROFILER
    if (!pthread_main_np() || !std::isfinite(sampleHz) || sampleHz <= 0 ||
        !std::isfinite(windowSeconds) || windowSeconds <= 0 ||
        1 / sampleHz < std::chrono::duration<double>(Clock::duration(1)).count() ||
        1 / sampleHz >= std::chrono::duration<double>(Clock::time_point::max() - Clock::now()).count()) return false;
    stopProfiling();
    auto& state = profiler();
    if (state.target != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), state.target);
    state.target = mach_thread_self();
    state.stackEnd = reinterpret_cast<uintptr_t>(pthread_get_stackaddr_np(pthread_self()));
    state.stackBegin = state.stackEnd - pthread_get_stacksize_np(pthread_self());
    {
        std::lock_guard lock(state.mutex);
        state.hz = sampleHz;
        state.window = windowSeconds;
    }
    resetProfiling();
    state.running.store(true);
    profileRetaining.store(true);
    try { state.worker = std::thread(sampleMainThread, std::ref(state)); }
    catch (...) { state.running.store(false); profileRetaining.store(false); return false; }
    return true;
#else
    (void)sampleHz; (void)windowSeconds;
    static OnceGate warning;
    if (warning.isFirstTime()) logWarning("Profiler") << "not supported on this platform yet";
    return false;
#endif
}
void stopProfiling() {
    auto& state = profiler();
    {
        std::lock_guard lock(state.mutex);
        if (state.running.exchange(false)) state.stopped = profileNow();
    }
    state.wake.notify_all();
    if (state.worker.joinable()) state.worker.join();
    std::lock_guard lock(state.mutex);
    state.stoppedLiveIds.clear();
    // One scan per stop, rather than one full-window scan per Node destructor.
    for (const auto& sample : state.samples)
        if (!sample.retired && sample.type != internal::ProfileSymbols::noType) state.stoppedLiveIds.insert(sample.id);
    for (const auto& sample : state.samples)
        if (sample.retired) state.stoppedLiveIds.erase(sample.id);
}
void resetProfiling() {
    auto& state = profiler();
    std::lock_guard lock(state.mutex);
    state.samples.clear();
    state.symbols = {};
    state.stoppedLiveIds.clear();
    state.started = state.stopped = profileNow();
    profileRetaining.store(state.running.load());
}
bool isProfiling() { return profiler().running.load(); }
Profile getProfile(double seconds) {
    auto& state = profiler();
    std::lock_guard lock(state.mutex);
    const double end = state.running.load() ? profileNow() : state.stopped;
    const double window = std::isfinite(seconds) && seconds > 0 ? std::min(seconds, state.window) : state.window;
    internal::expireProfileSamples(state.samples, end - state.window);
    auto result = internal::aggregateProfile(state.samples, state.symbols, std::max(state.started, end - window), end);
    result.running = state.running.load();
    result.sampleHz = state.hz;
    return result;
}
} // namespace trussc
