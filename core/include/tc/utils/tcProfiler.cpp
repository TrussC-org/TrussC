#include "tcProfiler.h"
#include "internal/tcProfilerInternal.h"
#include "internal/tcProfileCapture.h"
#include "tcLog.h"
#include "tcThreadName.h"
#include <stdexcept>
#include <cstdio>
#include <system_error>
#if TC_PROFILER
#include "tcTypeName.h"
#include "tcThread.h"
#include <tcPlatform.h>
#include "internal/tcProfileClassify.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <tuple>
#include <charconv>
#include <cstring>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_OSX && (defined(__aarch64__) || defined(__x86_64__))
#define TC_MACH_PROFILER 1
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach/mach_error.h>
#include <mach/thread_info.h>
#include <mach/thread_status.h>
#include <pthread.h>
#include <pthread/qos.h>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#if defined(__aarch64__)
#include <ptrauth.h>
#endif
#endif
#endif
#ifndef TC_MACH_PROFILER
#define TC_MACH_PROFILER 0
#endif

#if defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__) && \
    (defined(__x86_64__) || defined(__aarch64__))
#define TC_LINUX_PROFILER 1
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <sstream>
#include <csignal>
#include <dlfcn.h>
#include <link.h>
#include <pthread.h>
#include <semaphore.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>
#else
#define TC_LINUX_PROFILER 0
#endif

// x64 only: ARM64 Windows cannot be validated yet and stays unsupported.
// MSVC-compatible compilers only: the copied-stack unwind relies on SEH.
#if defined(_WIN32) && defined(_MSC_VER) && defined(_M_X64) && !defined(_M_ARM64EC)
#define TC_WIN_PROFILER 1
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>
#include <intrin.h>
#include "internal/tcProfilerWinState.h"
// Missing from some SDK headers.
#ifndef SYMOPT_DISABLE_SYMSRV_AUTODETECTION
#define SYMOPT_DISABLE_SYMSRV_AUTODETECTION 0x02000000
#endif
#ifndef UNDNAME_NO_PTR64
#define UNDNAME_NO_PTR64 0x20000
#endif
#ifndef SYMOPT_IGNORE_CVREC
#define SYMOPT_IGNORE_CVREC 0x00000080
#endif
#else
#define TC_WIN_PROFILER 0
#endif
#define TC_NATIVE_PROFILER (TC_MACH_PROFILER || TC_LINUX_PROFILER || TC_WIN_PROFILER)
#if TC_LINUX_PROFILER
#include "internal/tcProfilerElf.h"
#endif

namespace trussc {
namespace internal {
size_t profileSymbolStorageBytes(const ProfileSymbols& symbols);
std::atomic<void(*)()> profileSamplerDiscoveryForTest{nullptr};
#if TC_WIN_PROFILER
std::atomic<uint64_t> profileWindowsNtQueries{0};
std::atomic<double> profileWindowsSecondsPerCycleForTest{0};
#endif
namespace { constinit std::atomic<uint64_t> profileImagesEpoch{0}; }
// The sampler thread's name. Linux discovery also skips it by name: after
// stopProfiling() joins a sampler, its /proc/self/task entry can stay until the
// kernel reaps it, and the next session's sampler must not list it as a worker.
#if TC_NATIVE_PROFILER
namespace { constexpr char profileSamplerName[] = "tc-profiler"; }
#endif
static_assert(std::atomic<uint64_t>::is_always_lock_free);
void profileImagesChanged() noexcept { profileImagesEpoch.fetch_add(1, std::memory_order_relaxed); }
uint64_t profileImageEpoch() noexcept { return profileImagesEpoch.load(std::memory_order_relaxed); }
#if TC_MACH_PROFILER
std::atomic<void(*)()> profileMachBeforeResolveForTest{nullptr};
std::atomic<void(*)(uint64_t, size_t, bool)> profileMachSampleForTest{nullptr};
#endif
constinit std::atomic<const ProfileScope*> profileScopeSlot{nullptr};
constinit ProfileScope profileAmbientScope{ProfileScope::Ambient{}};
constinit std::atomic<const ProfileScope*> profileAmbientSlot{nullptr};
void clearProfileIdle() noexcept { profileAmbientSlot.store(nullptr, std::memory_order_release); }
void setProfileIdle(ProfileOwner owner) noexcept {
    clearProfileIdle();
    profileAmbientScope.instanceId = owner.id;
    profileAmbientScope.type = owner.type;
    profileAmbientSlot.store(&profileAmbientScope, std::memory_order_release);
}
std::atomic<const ProfileScope*>& currentProfileScope() noexcept { return profileScopeSlot; }

double drawProfileInterval(uint64_t& state, double baseSeconds) noexcept {
    uint64_t value = (state += UINT64_C(0x9e3779b97f4a7c15));
    value = (value ^ (value >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    value = (value ^ (value >> 27)) * UINT64_C(0x94d049bb133111eb);
    value ^= value >> 31;
    const double unit = static_cast<double>(value >> 11) * 0x1.0p-53;
    return baseSeconds * (0.5 + unit);
}

std::chrono::steady_clock::time_point nextProfileDeadline(
    std::chrono::steady_clock::time_point deadline, std::chrono::steady_clock::time_point now,
    std::chrono::steady_clock::duration interval) noexcept {
    deadline += interval;
    return now - deadline > interval ? now + interval : deadline;
}

bool profileStackContains(uintptr_t address, size_t bytes, uintptr_t begin, uintptr_t end) noexcept {
    return address >= begin && address <= end && bytes <= end - address &&
        address % alignof(uintptr_t) == 0;
}
namespace {
uintptr_t stripProfileReturnAddress(uintptr_t address) noexcept {
#if TC_MACH_PROFILER && defined(__aarch64__)
    return reinterpret_cast<uintptr_t>(ptrauth_strip(
        reinterpret_cast<void*>(address), ptrauth_key_return_address));
#else
    return address;
#endif
}
}
// Frame pointers retain original addresses; only the address used to read a
// frame is translated into the copy. Bounds always describe the readable prefix.
void walkProfileStackImpl(ProfileStack& stack, uintptr_t fp, uintptr_t begin, uintptr_t end,
    uintptr_t lr, std::span<const ProfileCodeRange> executable, const uint8_t* copy = nullptr) noexcept {
    const auto readFrame = [=](uintptr_t address, uintptr_t (&frame)[2]) noexcept {
        const auto* source = copy ? copy + (address - begin) : reinterpret_cast<const uint8_t*>(address);
        std::memcpy(frame, source, sizeof(frame));
    };
    lr = stripProfileReturnAddress(lr);
    if (lr && lr % 4 == 0 && std::any_of(executable.begin(), executable.end(),
            [=](const auto& range) { return lr >= range.begin && lr < range.end; })) {
        // Frameless arm64 leaves leave their caller in LR rather than [FP + 8].
        // Check bounds before touching the first frame, just like the walk.
        uintptr_t firstReturn = 0;
        uintptr_t frame[2];
        if (fp && profileStackContains(fp, sizeof(frame), begin, end)) {
            readFrame(fp, frame);
            firstReturn = stripProfileReturnAddress(frame[1]);
        }
        if (lr != firstReturn) {
            if (stack.count == stack.addresses.size()) stack.truncated = true;
            else {
                stack.lrSlot = stack.count;
                stack.addresses[stack.count++] = lr;
            }
        }
    }
    size_t walked = 0;
    while (fp) {
        if (walked++ == stack.addresses.size() || stack.count == stack.addresses.size() ||
            !profileStackContains(fp, 2 * sizeof(uintptr_t), begin, end)) {
            stack.truncated = true; break;
        }
        uintptr_t frame[2];
        readFrame(fp, frame);
        const uintptr_t next = frame[0];
        const uintptr_t returnAddress = stripProfileReturnAddress(frame[1]);
        if (returnAddress) stack.addresses[stack.count++] = returnAddress;
        if (!next) break;
        if (next <= fp) { stack.truncated = true; break; }
        fp = next;
    }
}

void walkProfileStack(ProfileStack& stack, uintptr_t fp, uintptr_t begin, uintptr_t end,
    uintptr_t lr, std::span<const ProfileCodeRange> executable) noexcept {
    walkProfileStackImpl(stack, fp, begin, end, lr, executable);
}

#if TC_MACH_PROFILER
size_t copyProfileMachStack(uintptr_t fp, uintptr_t begin, uintptr_t end, std::span<uint8_t> copy) noexcept {
    size_t copied = 0;
    if (begin && begin < end && fp && profileStackContains(fp, 2 * sizeof(uintptr_t), begin, end) && !copy.empty()) {
        const size_t bytes = std::min<size_t>(end - fp, copy.size());
        mach_vm_size_t actual = 0;
        // _pthread_terminate can unmap a suspended thread's stack. One
        // protected read normally; failed bulk reads retry page by page to
        // salvage only a contiguous readable prefix, never stale bytes.
        if (mach_vm_read_overwrite(mach_task_self(), fp, bytes,
                reinterpret_cast<mach_vm_address_t>(copy.data()), &actual) == KERN_SUCCESS && actual == bytes) {
            copied = bytes;
        } else {
            while (copied < bytes) {
                const size_t chunk = std::min<size_t>(bytes - copied,
                    vm_page_size - (fp + copied) % vm_page_size);
                actual = 0;
                if (mach_vm_read_overwrite(mach_task_self(), fp + copied, chunk,
                        reinterpret_cast<mach_vm_address_t>(copy.data() + copied), &actual) != KERN_SUCCESS ||
                        actual != chunk) break;
                copied += chunk;
            }
        }
    }
    return copied;
}
#endif

void captureProfileOtherContext(RawProfileSample& raw, uintptr_t pc, uintptr_t fp,
    uintptr_t lr, uintptr_t begin, uintptr_t end,
    std::span<const ProfileCodeRange> executable, std::span<uint8_t> copy) noexcept {
    if (pc) raw.addresses[raw.count++] = pc;
    if (begin && begin < end) {
#if TC_MACH_PROFILER
        const size_t copied = copyProfileMachStack(fp, begin, end, copy);
        // Even when no bytes survive, retain PC/LR and flag an unreadable FP.
        walkProfileStackImpl(raw, fp, fp, fp + copied, lr, executable, copy.data());
#else
        (void)copy;
        walkProfileStackImpl(raw, fp, begin, end, lr, executable);
#endif
    } else raw.truncated = true;
    if (!raw.count) raw.dropped = true;
}

#if TC_WIN_PROFILER
namespace {
// No C++ objects with destructors here: the body runs under SEH.
void unwindWindowsCopySeh(ProfileStack& stack, CONTEXT& context, uintptr_t begin, uintptr_t end) noexcept {
    __try {
        uintptr_t previous = context.Rsp;
        for (;;) {
            if (context.Rsp < begin || context.Rsp >= end || context.Rsp % sizeof(uintptr_t)) {
                stack.truncated = true; return;
            }
            // Frames after the leaf hold return addresses: look up RIP - 1 so a
            // call ending its function (noreturn) stays in the caller's entry.
            const bool returnAddress = stack.count > 1;
            const DWORD64 lookup = context.Rip - (returnAddress ? 1 : 0);
            DWORD64 imageBase = 0;
            const auto* function = RtlLookupFunctionEntry(lookup, &imageBase, nullptr);
            if (function) {
                void* handlerData = nullptr;
                DWORD64 establisher = 0;
                // Keep the exact PC unless it lies past the entry (the noreturn case).
                const DWORD64 control = context.Rip < imageBase + function->EndAddress ? context.Rip : lookup;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, control, const_cast<PRUNTIME_FUNCTION>(function),
                    &context, &handlerData, &establisher, nullptr);
            } else if (stack.count == 1) {
                // Leaf functions have no unwind data: the return address is at [RSP].
                context.Rip = *reinterpret_cast<const DWORD64*>(context.Rsp);
                context.Rsp += sizeof(DWORD64);
            } else {
                stack.truncated = true; return; // No unwind data mid-stack (JIT, corrupt).
            }
            if (!context.Rip) return; // Reached the thread entry.
            // The copy's last word may legitimately be consumed; anything beyond is invalid.
            if (context.Rsp <= previous || context.Rsp > end) { stack.truncated = true; return; }
            previous = context.Rsp;
            if (stack.count == stack.addresses.size()) { stack.truncated = true; return; }
            stack.addresses[stack.count++] = context.Rip;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        stack.truncated = true;
    }
}
}
void unwindProfileStackCopy(ProfileStack& stack, const void* source, uint8_t* copy,
    size_t bytes, uintptr_t originalRsp) noexcept {
    if (!source || !copy || !bytes || stack.count == 0) return;
    CONTEXT context = *static_cast<const CONTEXT*>(source);
    const uintptr_t begin = reinterpret_cast<uintptr_t>(copy);
    const auto translate = [&](DWORD64& value) {
        if (value >= originalRsp && value - originalRsp < bytes) value = value - originalRsp + begin;
    };
    // Saved frame pointers and stack-pointing nonvolatile registers.
    for (DWORD64* reg : {&context.Rax, &context.Rcx, &context.Rdx, &context.Rbx, &context.Rbp, &context.Rsi,
            &context.Rdi, &context.R8, &context.R9, &context.R10, &context.R11, &context.R12, &context.R13,
            &context.R14, &context.R15}) translate(*reg);
    context.Rsp = begin;
    auto* words = reinterpret_cast<DWORD64*>(copy);
    for (size_t i = 0; i < bytes / sizeof(DWORD64); ++i) translate(words[i]);
    unwindWindowsCopySeh(stack, context, begin, begin + bytes);
}
#endif

std::vector<uintptr_t> parseProfileFunctionStarts(std::span<const uint8_t> linkedit,
    uint64_t fileOffset, uint64_t dataOffset, uint64_t dataSize,
    uintptr_t textBegin, uintptr_t textEnd) {
    if (textBegin >= textEnd || fileOffset > UINT64_MAX - linkedit.size() || dataOffset < fileOffset ||
        dataOffset - fileOffset > linkedit.size() ||
        dataSize > linkedit.size() - (dataOffset - fileOffset)) return {};
    const auto data = linkedit.subspan(static_cast<size_t>(dataOffset - fileOffset),
        static_cast<size_t>(dataSize));
    std::vector<uintptr_t> starts;
    uintptr_t address = textBegin;
    size_t cursor = 0;
    while (cursor < data.size()) {
        uint64_t delta = 0;
        unsigned shift = 0;
        for (;;) {
            if (cursor == data.size()) return {}; // Truncated ULEB128.
            const uint8_t byte = data[cursor++];
            const uint64_t payload = byte & 0x7f;
            if (shift == 63 && payload > 1) return {}; // uint64_t overflow.
            delta |= payload << shift;
            if (!(byte & 0x80)) {
                if (shift && !payload) return {}; // Noncanonical/overlong encoding.
                break;
            }
            if (shift == 63) return {}; // More than ten bytes.
            shift += 7;
        }
        if (!delta) {
            // Zero terminates the sequence; only zero alignment padding follows.
            if (std::any_of(data.begin() + cursor, data.end(), [](uint8_t b) { return b != 0; })) return {};
            return starts;
        }
        // Subtraction avoids both accumulation and runtime-address overflow.
        if (delta >= textEnd - address) return {};
        const uintptr_t next = address + static_cast<uintptr_t>(delta);
        if (next <= address) return {};
        starts.push_back(next);
        address = next;
    }
    return {}; // Require a terminator, even if the last delta was complete.
}

std::optional<std::string_view> parseProfileIltTarget(std::string_view symbol) {
    // Raw (not undecorated) DbgHelp names carry a leading '@': "@ILT+5(target)".
    const size_t prefix = symbol.starts_with("@ILT+") ? 5 : symbol.starts_with("ILT+") ? 4 : 0;
    if (!prefix) return symbol;
    size_t cursor = prefix;
    const size_t digits = cursor;
    while (cursor < symbol.size() && symbol[cursor] >= '0' && symbol[cursor] <= '9') ++cursor;
    if (cursor == digits || cursor == symbol.size() || symbol[cursor] != '(') return std::nullopt;
    const size_t begin = ++cursor;
    size_t depth = 1;
    for (; cursor < symbol.size(); ++cursor) {
        if (symbol[cursor] == '(') ++depth;
        else if (symbol[cursor] == ')' && --depth == 0) {
            if (cursor == begin || cursor + 1 != symbol.size()) return std::nullopt;
            return symbol.substr(begin, cursor - begin);
        }
    }
    return std::nullopt;
}

std::string shortProfileName(std::string_view name) {
    // Plain C symbols, mangled names and address/module fallbacks pass through.
    if (name.find_first_of("(<") == std::string_view::npos &&
        name.find("::") == std::string_view::npos && name.find("[abi:") == std::string_view::npos)
        return std::string(name);
    std::string clean(name);
    for (const auto prefix : {std::string_view("std::__1::"), std::string_view("std::__cxx11::")}) {
        for (size_t pos = 0; (pos = clean.find(prefix, pos)) != std::string::npos; pos += 5)
            clean.replace(pos, prefix.size(), "std::");
    }
    for (size_t pos = 0; (pos = clean.find("[abi:", pos)) != std::string::npos;) {
        const auto end = clean.find(']', pos + 5);
        if (end == std::string::npos) break;
        clean.erase(pos, end - pos + 1);
    }
    const std::string_view text(clean);
    // Consume operator punctuation before treating angle brackets as templates.
    const auto operatorEnd = [&](size_t pos) {
        if (!text.substr(pos).starts_with("operator")) return pos;
        size_t begin = pos + 8;
        while (begin < text.size() && text[begin] == ' ') ++begin;
        for (const auto token : {"<=>", "<<", "<=", "->", "<", "()"})
            if (text.substr(begin).starts_with(token)) return begin + std::char_traits<char>::length(token);
        return pos;
    };
    std::string out;
    out.reserve(clean.size());
    for (size_t i = 0; i < text.size();) {
        const auto op = operatorEnd(i);
        if (op != i) { out.append(text.substr(i, op - i)); i = op; continue; }
        // A namespace label, not a parameter list: keep it readable.
        static constexpr std::string_view anonymous = "(anonymous namespace)";
        if (text.substr(i).starts_with(anonymous)) { out.append(anonymous); i += anonymous.size(); continue; }
        const char open = text[i];
        if (open == '<' || open == '(') {
            const char close = open == '<' ? '>' : ')';
            size_t end = i + 1, depth = 1;
            for (; end < text.size(); ++end) {
                const auto nestedOp = operatorEnd(end);
                if (nestedOp != end) { end = nestedOp - 1; continue; }
                if (text[end] == open) ++depth;
                else if (text[end] == close && --depth == 0) break;
            }
            if (end < text.size()) {
                out += open;
                if (open == '<' || end != i + 1) out += "…";
                out += close;
                i = end + 1;
                continue;
            }
        }
        out += text[i++];
    }
    return out;
}

ProfileResolvedFunction nameProfileFunction(uintptr_t lookup, const std::string& module,
    uintptr_t base, const std::string& symbol, uintptr_t symbolAddress, bool stub,
    std::span<const uintptr_t> functionStarts) {
    ProfileResolvedFunction result;
    result.module = module;
    const auto after = std::upper_bound(functionStarts.begin(), functionStarts.end(), lookup);
    const bool hasStart = !stub && after != functionStarts.begin();
    const bool validSymbol = symbolAddress && symbolAddress >= base && symbolAddress <= lookup;
    // No per-PC fallback: unnamed images share an image-base row. Stubs retain
    // fu2's explicit instruction rows, independent of surrounding functions.
    result.address = stub ? lookup : hasStart ? *(after - 1) : validSymbol ? symbolAddress : base;
    const bool named = !stub && !symbol.empty() && validSymbol &&
        (!hasStart || symbolAddress == result.address);
    result.knownSymbol = named;
    result.name = named ? symbol : module.substr(module.find_last_of("/\\") + 1);
    if (!named) {
        const uintptr_t offset = result.address - base;
        char hex[2 * sizeof(uintptr_t)];
        const auto converted = std::to_chars(std::begin(hex), std::end(hex), offset, 16);
        result.name += "+0x";
        result.name.append(hex, converted.ptr);
    }
    if (stub) result.name = "[stub] " + result.name;
    return result;
}

bool ProfileStackEqual::operator()(const ProfileStackEntry& a, const ProfileStackEntry& b) const noexcept {
    return a.truncated == b.truncated && a.frames == b.frames;
}
bool ProfileStackEqual::operator()(const ProfileStackEntry& a, const ProfileStackKey& b) const noexcept {
    return a.truncated == b.truncated && std::equal(a.frames.begin(), a.frames.end(), b.frames.begin(), b.frames.end());
}
const ProfileStackEntry* ProfileStacks::intern(std::vector<size_t>&& frames, bool truncated) {
    // Compute the sequence hash once. Rehash/erase use the cached hash.
    size_t hash = truncated;
    for (size_t frame : frames) hash ^= frame + size_t(0x9e3779b9) + (hash << 6) + (hash >> 2);
    const ProfileStackKey key{frames, truncated, hash};
    if (auto found = entries.find(key); found != entries.end()) {
        ++found->references;
        return &*found;
    }
    return &*entries.insert(ProfileStackEntry{std::move(frames), truncated, hash, 1}).first;
}
void ProfileStacks::release(const ProfileStackEntry* entry) noexcept {
    if (entry && --entry->references == 0) entries.erase(*entry);
}
void storeProfileSample(std::deque<ProfileSample>& samples, ProfileStacks& stacks, ProfileCapturedSample&& sample) {
    const auto* entry = sample.retired || sample.dropped ? nullptr : stacks.intern(std::move(sample.frames), sample.truncated);
    sample.stack = entry;
    try { samples.push_back(static_cast<const ProfileSample&>(sample)); }
    catch (...) { stacks.release(entry); throw; }
}
size_t profileSampleStorageBytes(const std::deque<ProfileSample>& samples, const ProfileStacks& stacks) noexcept {
    size_t bytes = samples.size() * sizeof(ProfileSample);
    // Buckets count only with entries: empty sets report 1 (libstdc++) or 8 (MSVC) buckets.
    if (!stacks.entries.empty()) bytes += stacks.entries.bucket_count() * sizeof(void*);
    for (const auto& entry : stacks.entries)
        bytes += sizeof(ProfileStackEntry) + entry.frames.capacity() * sizeof(size_t);
    return bytes;
}

void dropProfileLinkRegister(ProfileCapturedSample& sample, const ProfileStack& stack, const ProfileSymbols& symbols) {
    // Only the inserted LR is suspect; repeated FP frames represent real recursion.
    // Use the same function-start key as aggregateProfile, not cache indices or names.
    if (stack.lrSlot > 0 && stack.lrSlot < sample.frames.size() &&
        symbols.functions[sample.frames[stack.lrSlot]].address ==
            symbols.functions[sample.frames[0]].address)
        sample.frames.erase(sample.frames.begin() + stack.lrSlot);
}

void expireProfileSamples(std::deque<ProfileSample>& samples, ProfileStacks& stacks, double cutoff) {
    // Retirement/capture interleaving keeps the existing front-only expiry rule.
    while (!samples.empty() && samples.front().time < cutoff) {
        stacks.release(samples.front().stack);
        samples.pop_front();
    }
}

void clearProfileSamples(std::deque<ProfileSample>& samples, ProfileStacks& stacks) {
    samples.clear();
    stacks = {};
}

ProfileReadSnapshot countProfileSamples(const std::deque<ProfileSample>& samples,
    const ProfileSymbols& symbols, double begin, double end) {
    ProfileReadSnapshot snapshot;
    auto& out = snapshot.profile;
    out.seconds = std::max(0.0, end - begin);
    std::unordered_map<const ProfileStackEntry*, size_t> stackIndices;
    std::vector<const ProfileStackEntry*> selected;
    std::unordered_map<uint64_t, ProfileNode> nodes;
    std::unordered_map<std::string, ProfileClass> classes;
    std::unordered_map<std::string, std::unordered_set<uint64_t>> instances;
    std::unordered_set<uint64_t> retired;
    // One pass also collects deaths outside the selected subwindow.
    for (const auto& sample : samples) {
        if (sample.retired) { retired.insert(sample.id); continue; }
        if (sample.time < begin || sample.time > end) continue;
        if (sample.dropped) { ++out.dropped; continue; }
        ++out.samples;
        if (!sample.scoped) ++out.unattributed;
        if (sample.stack) {
            if (sample.stack->truncated) ++out.truncated;
            auto [it, added] = stackIndices.try_emplace(sample.stack, snapshot.stacks.size());
            if (added) {
                selected.push_back(sample.stack);
                snapshot.stacks.push_back({{}, 0});
            }
            auto& counted = snapshot.stacks[it->second];
            ++counted.samples;
            const auto phase = static_cast<size_t>(sample.phase);
            if (phase < counted.byPhase.size()) ++counted.byPhase[phase];
        }
        if (sample.type == ProfileSymbols::noType) continue;
        const auto& type = symbols.types[sample.type];
        const auto phase = static_cast<size_t>(sample.phase);
        auto& cls = classes[type];
        cls.type = type;
        ++cls.samples;
        if (phase < cls.byPhase.size()) ++cls.byPhase[phase];
        instances[type].insert(sample.id);
        auto& node = nodes[sample.id];
        node.id = sample.id;
        node.type = type;
        ++node.samples;
        if (phase < node.byPhase.size()) ++node.byPhase[phase];
    }
    for (auto& [id, node] : nodes) if (!retired.contains(id)) out.nodes.push_back(std::move(node));
    for (auto& [type, cls] : classes) {
        cls.instances = instances[type].size();
        out.classes.push_back(std::move(cls));
    }
    std::unordered_map<size_t, size_t> symbolIndices;
    for (size_t i = 0; i < selected.size(); ++i) {
        auto& frames = snapshot.stacks[i].frames;
        frames.reserve(selected[i]->frames.size());
        for (size_t index : selected[i]->frames) {
            auto [it, added] = symbolIndices.try_emplace(index, snapshot.functions.size());
            if (added) snapshot.functions.push_back(symbols.functions[index]);
            frames.push_back(it->second);
        }
    }
    return snapshot;
}

void appendProfileLifecycle(ProfileReadSnapshot& target, const ProfileReadSnapshot& source, int threadSlot) {
    const size_t phases[] = {static_cast<size_t>(ProfilePhase::Setup),
        static_cast<size_t>(ProfilePhase::Update), static_cast<size_t>(ProfilePhase::Draw),
        static_cast<size_t>(ProfilePhase::Event)};
    for (const auto& stack : source.stacks) {
        ProfileLifecycleStack row;
        if (threadSlot >= 0) row.byPhase[threadSlot] = stack.samples;
        else for (size_t slot = 0; slot < 4; ++slot) row.byPhase[slot] = stack.byPhase[phases[slot]];
        if (std::all_of(row.byPhase.begin(), row.byPhase.end(), [](auto n) { return n == 0; })) continue;
        for (size_t index : stack.frames) row.frames.push_back(source.functions[index]);
        target.lifecycleStacks.push_back(std::move(row));
    }
}

ProfileDenseFunctions::ProfileDenseFunctions(const ProfileReadSnapshot& snapshot) {
    indices.resize(snapshot.functions.size());
    std::vector<size_t> order(snapshot.functions.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    const auto key = [&](size_t i) {
        const auto& function = snapshot.functions[i];
        return std::tie(function.address, function.module, function.name);
    };
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return key(a) < key(b); });
    for (size_t index : order) {
        const auto& function = snapshot.functions[index];
        if (functions.empty() || std::tie(functions.back()->address, functions.back()->module, functions.back()->name) != key(index))
            functions.push_back(&function);
        indices[index] = static_cast<uint32_t>(functions.size() - 1);
    }
}

// Match wrappers, not arbitrary application symbols containing these words.
static bool runtimeThreadEntry(const std::string& name) {
    for (const auto* symbol : {"thread_start", "start_thread", "_pthread_start", "RtlUserThreadStart", "BaseThreadInitThunk",
            "_start", "__libc_start_main", "__libc_start_call_main", "mainCRTStartup", "WinMainCRTStartup",
            "__scrt_common_main_seh", "invoke_main", "start"}) {
        if (name == symbol || name.starts_with(std::string(symbol) + "(")) return true;
    }
    // C runtime frames only: an application overload such as clone(void*) stays eligible.
    for (const auto* symbol : {"start_wqthread", "_pthread_wqthread", "clone", "clone3"})
        if (name == symbol) return true;
    // std::thread trampolines remain eligible: template arguments identify the callable.
    for (const auto* prefix : {"std::invoke", "std::__invoke",
            "std::__1::__thread_execute", "std::__1::invoke", "std::__1::__invoke",
            "trussc::Thread::startThread", "tc::Thread::startThread"}) {
        if (name.starts_with(prefix)) return true;
    }
    return false;
}
std::shared_ptr<const std::string> profileEntrySymbol(const ProfileFunction& row, bool knownSymbol) {
    if (!knownSymbol || row.name.empty() || row.name == "[unresolved]" || row.name.starts_with("[stub] ") ||
        runtimeThreadEntry(row.name)) return {};
    return std::make_shared<const std::string>(row.name);
}
static std::string threadEntry(const ProfileThreadEntries& input,
    const std::vector<std::shared_ptr<const std::string>>& symbols) {
    // Views borrow immutable snapshot-owned names; only the winner is copied.
    std::map<std::string_view, uint64_t> votes; // Lexical tie break, independent of capture order.
    for (const auto& stack : input.stacks)
        if (stack.function != ProfileSymbols::noType) votes[*symbols[stack.function]] += stack.samples;
    std::string_view best; uint64_t count = 0;
    for (const auto& [name, samples] : votes) if (samples > count) { best = name; count = samples; }
    return std::string(best);
}
Profile aggregateProfile(const ProfileReadSnapshot& snapshot) {
    Profile out = snapshot.profile;
    for (size_t i = 0; i < snapshot.threadEntries.size(); ++i)
        out.threads[i].entry = threadEntry(snapshot.threadEntries[i], snapshot.entrySymbols);
    const ProfileDenseFunctions dense(snapshot);
    const auto executable = getExecutablePath().string();
    out.waitSamples = 0;
    std::vector<bool> appFrames;
    appFrames.reserve(dense.functions.size());
    out.functions.reserve(dense.functions.size());
    for (const auto* function : dense.functions) {
        out.functions.push_back(*function);
        out.functions.back().shortName = shortProfileName(function->name);
        out.functions.back().self = out.functions.back().total = out.functions.back().own = 0;
        out.functions.back().wait = isProfileWaitFunction(function->name);
        appFrames.push_back(isProfileAppModule(function->module, executable) &&
            profileCodeSource(function->name, function->module, false, executable) == ProfileCodeSource::app &&
            !isProfileProgramEntry(function->name));
    }
    std::vector<uint32_t> seen(dense.functions.size()), seenBelow(dense.functions.size());
    // Samples in which a function sits below (leafward of) a listed wait: the syscall
    // trampolines a wait calls, such as glibc 2.41+'s unnamed __syscall_cancel_arch.
    std::vector<uint64_t> belowWait(dense.functions.size());
    struct EdgeCount {
        uint64_t key, samples = 0;
        size_t caller, callee;
        uint32_t stamp = 0;
    };
    std::unordered_map<uint64_t, size_t> edgeIndices;
    std::vector<EdgeCount> edges;
    uint32_t stamp = 0;
    for (const auto& stack : snapshot.stacks) {
        // No limit on stack count: recycle stamps if the ordinal wraps.
        if (++stamp == 0) {
            std::fill(seen.begin(), seen.end(), 0);
            std::fill(seenBelow.begin(), seenBelow.end(), 0);
            for (auto& edge : edges) edge.stamp = 0;
            stamp = 1;
        }
        bool waiting = false;
        size_t owner = out.functions.size();
        size_t firstWait = 0;
        while (firstWait < stack.frames.size() && !out.functions[dense.indices[stack.frames[firstWait]]].wait) ++firstWait;
        for (size_t i = 0; i < firstWait && firstWait < stack.frames.size(); ++i) {
            const uint32_t index = dense.indices[stack.frames[i]];
            if (seenBelow[index] != stamp) { seenBelow[index] = stamp; belowWait[index] += stack.samples; }
        }
        for (size_t i = 0; i < stack.frames.size(); ++i) {
            const uint32_t index = dense.indices[stack.frames[i]];
            auto& fn = out.functions[index];
            waiting = waiting || fn.wait;
            if (owner == out.functions.size() && appFrames[index]) owner = index;
            if (i == 0) fn.self += stack.samples;
            if (seen[index] != stamp) {
                seen[index] = stamp;
                fn.total += stack.samples;
            }
            if (i + 1 < stack.frames.size()) {
                const uint32_t callerIndex = dense.indices[stack.frames[i + 1]];
                const uint64_t key = (uint64_t(callerIndex) << 32) | index;
                auto [it, added] = edgeIndices.try_emplace(key, edges.size());
                // Keep symbol indices until row building, so counting never
                // constructs strings.
                if (added) edges.push_back({key, 0, stack.frames[i + 1], stack.frames[i], 0});
                auto& edge = edges[it->second];
                if (edge.stamp != stamp) {
                    edge.stamp = stamp;
                    edge.samples += stack.samples;
                }
            }
        }
        if (waiting) out.waitSamples += stack.samples;
        else if (owner != out.functions.size()) out.functions[owner].own += stack.samples;
    }
    // A function seen only below waits is part of the wait (mark after counting, so the
    // listed waits alone decide waitSamples and own above).
    for (size_t i = 0; i < out.functions.size(); ++i)
        if (!out.functions[i].wait && out.functions[i].total && belowWait[i] == out.functions[i].total) out.functions[i].wait = true;
    // Dense indices order by function identity, so edges follow caller/callee key order.
    std::sort(edges.begin(), edges.end(), [](const auto& a, const auto& b) { return a.key < b.key; });
    out.edges.reserve(edges.size());
    for (const auto& edge : edges) {
        const auto& caller = out.functions[dense.indices[edge.caller]];
        const auto& callee = out.functions[dense.indices[edge.callee]];
        out.edges.push_back({caller.name, callee.name, caller.shortName, callee.shortName,
            caller.address, callee.address, edge.samples});
    }
    std::stable_sort(out.functions.begin(), out.functions.end(), [](const auto& a, const auto& b) {
        return a.self != b.self ? a.self > b.self : a.total > b.total;
    });
    std::stable_sort(out.edges.begin(), out.edges.end(), [](const auto& a, const auto& b) {
        if (a.samples != b.samples) return a.samples > b.samples;
        if (a.caller != b.caller) return a.caller < b.caller;
        return a.callee < b.callee;
    });
    // Restore the old maps' iteration order before the stable frequency sort.
    std::sort(out.nodes.begin(), out.nodes.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    std::sort(out.classes.begin(), out.classes.end(), [](const auto& a, const auto& b) { return a.type < b.type; });
    std::stable_sort(out.nodes.begin(), out.nodes.end(), [](const auto& a, const auto& b) { return a.samples > b.samples; });
    std::stable_sort(out.classes.begin(), out.classes.end(), [](const auto& a, const auto& b) { return a.samples > b.samples; });
    if (!snapshot.main) out.edges.clear();
    return out;
}
Profile aggregateProfile(const std::deque<ProfileSample>& samples, const ProfileSymbols& symbols, double begin, double end) {
    return aggregateProfile(countProfileSamples(samples, symbols, begin, end));
}

double profileCpuSeconds(const std::deque<std::pair<double, double>>& cpu, bool alive, double begin, double end) {
    if (cpu.empty()) return 0;
    const auto cumAt = [&](double t) {
        const auto after = std::upper_bound(cpu.begin(), cpu.end(), t,
            [](double time, const auto& p) { return time < p.first; });
        if (after == cpu.begin()) return cpu.front().second;
        const auto before = std::prev(after);
        if (after != cpu.end())
            return before->second + (after->second - before->second) *
                ((t - before->first) / (after->first - before->first));
        if (!alive || before == cpu.begin()) return before->second;
        const auto previous = std::prev(before);
        const double interval = before->first - previous->first;
        const double rate = interval > 0 ? (before->second - previous->second) / interval : 0;
        return before->second + std::clamp(rate, 0.0, 1.0) * (t - before->first);
    };
    return std::max(0.0, cumAt(end) - cumAt(begin));
}

} // namespace internal

namespace {
using Clock = std::chrono::steady_clock;
inline std::string currentThreadName() {
#if defined(__linux__) || defined(__APPLE__)
    char name[64]{};
    if (pthread_getname_np(pthread_self(), name, sizeof(name)) == 0) return name;
#elif defined(_WIN32)
    using GetDescription = HRESULT (WINAPI*)(HANDLE, PWSTR*);
    static const auto get = reinterpret_cast<GetDescription>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "GetThreadDescription"));
    PWSTR name = nullptr;
    if (get && SUCCEEDED(get(GetCurrentThread(), &name)) && name) {
        const int bytes = WideCharToMultiByte(CP_UTF8, 0, name, -1, nullptr, 0, nullptr, nullptr);
        std::string result;
        try {
            if (bytes > 0) {
                result.resize(bytes);
                WideCharToMultiByte(CP_UTF8, 0, name, -1, result.data(), bytes, nullptr, nullptr);
                result.pop_back();
            }
        } catch (...) { LocalFree(name); throw; }
        LocalFree(name);
        return result;
    }
#endif
    return {};
}
double profileNow() { return std::chrono::duration<double>(Clock::now().time_since_epoch()).count(); }
std::atomic<bool> profileRetaining{false};
#if TC_LINUX_PROFILER
struct LinuxProfileStatCounters {
    std::atomic<uint64_t> skipped{0}, performed{0};
};
// Nodes are published before tgkill and unlinked only with a reader grace period.
// Outstanding requests on live threads survive stop/restart, including metadata.
struct LinuxProfileTarget {
    internal::ProfileCaptureSlot slot;
    std::atomic<LinuxProfileTarget*> next{nullptr};
    pid_t tid = 0;
    int directory = -1, stat = -1;
    internal::ProfileLinuxCpuClock cpuClock;
    LinuxProfileStatCounters* statCounters = nullptr; // Stable store row; sampler writes only.
    uint64_t id = 0, incarnation = 0;
    bool main = false, observed = false;
    std::pair<double, double> lastCpu{}; // Sampler-only latest successful prefilter read.
    uintptr_t stackBegin = 0, stackEnd = 0;
    std::vector<internal::ProfileCodeRange> executable, mappings;
    std::span<const internal::ProfileCodeRange> requestExecutable, requestMappings;
    ~LinuxProfileTarget() {
        cpuClock.retire();
        if (stat >= 0) close(stat);
        if (directory >= 0) close(directory);
    }
};
struct LinuxProfileCapture {
    sem_t completion{}; // Host-owned for process lifetime, including late posts.
    bool semaphoreReady = false, installed = false;
    std::atomic<int> semaphoreError{0}; // Handler publishes errors; sampler diagnoses them.
    int signal = 0;
    pid_t pid = 0;
    unsigned nextGeneration = 0;
    LinuxProfileTarget main;
    std::atomic<LinuxProfileTarget*> targets{nullptr};
    std::atomic<unsigned> readers{0};
    std::vector<internal::ProfileCodeRange> executable, samplerExecutable;
};
static_assert(std::atomic<LinuxProfileTarget*>::is_always_lock_free);
constinit LinuxProfileCapture* linuxCapture = nullptr;
void releaseLinuxCapture() noexcept;
#endif
#if TC_WIN_PROFILER
// DbgHelp is loaded at runtime and used only on the sampler thread, after resume.
struct WinProfileSymbolizer {
    using InitializeFn = BOOL(WINAPI*)(HANDLE, PCWSTR, BOOL);
    using CleanupFn = BOOL(WINAPI*)(HANDLE);
    using OptionsFn = DWORD(WINAPI*)(DWORD);
    using GetOptionsFn = DWORD(WINAPI*)();
    using LoadModuleFn = DWORD64(WINAPI*)(HANDLE, HANDLE, PCWSTR, PCWSTR, DWORD64, DWORD, PMODLOAD_DATA, DWORD);
    using UnloadModuleFn = BOOL(WINAPI*)(HANDLE, DWORD64);
    using ModuleInfoFn = BOOL(WINAPI*)(HANDLE, DWORD64, PIMAGEHLP_MODULEW64);
    using FromAddrFn = BOOL(WINAPI*)(HANDLE, DWORD64, PDWORD64, PSYMBOL_INFOW);
    using UndecorateFn = DWORD(WINAPI*)(PCSTR, PSTR, DWORD, DWORD);
    UndecorateFn undecorate = nullptr;
    HMODULE library = nullptr;
    HANDLE process = nullptr; // Private real handle: a distinct DbgHelp session key.
    bool ready = false;
    DWORD previousOptions = 0;
    InitializeFn initialize = nullptr;
    CleanupFn cleanup = nullptr;
    OptionsFn setOptions = nullptr;
    GetOptionsFn getOptions = nullptr;
    LoadModuleFn loadModule = nullptr;
    UnloadModuleFn unloadModule = nullptr;
    ModuleInfoFn moduleInfo = nullptr;
    FromAddrFn fromAddr = nullptr;
    struct Module {
        std::string path;
        DWORD timestamp = 0, size = 0;
        bool symbols = false; // PDB loaded and matching the mapped image.
    };
    std::unordered_map<uintptr_t, Module> modules; // By image base.
};
struct WinProfileCapture {
    HANDLE thread = nullptr; // Real handle to the main thread.
    // Manual-reset stop signal: the default 15.6 ms wait granularity of
    // condition variables caps sampling near 64 Hz, so the sampler waits on a
    // high-resolution waitable timer together with this event instead.
    HANDLE stop = nullptr;
    const NT_TIB* tib = nullptr;
    uintptr_t stackBase = 0;
    // Preallocated outside the suspended window; sized to the stack reservation,
    // plus zeroed slack so a corrupt unwind cannot read past the allocation
    // (see winProfileCopySlack).
    std::vector<uint8_t> copy;
    size_t copied = 0, requiredCopy = 0;
    uintptr_t rsp = 0;
    CONTEXT context{};
    bool resumeFailed = false;
};
#endif
struct ProfileThreadData {
    uint64_t id = 0;
    std::string name;
    uint64_t native = 0, incarnation = 0;
#if TC_LINUX_PROFILER
    std::unique_ptr<LinuxProfileStatCounters> statCounters;
#endif
    std::deque<internal::ProfileSample> samples;
    // Accepted timestamps only: random-access bounds give window counts without
    // scanning stacks, including when retirement records interleave with capture.
    std::deque<double> acceptedTimes;
    std::deque<std::pair<double, double>> cpu; // (wall timestamp, cumulative OS CPU seconds).
    bool alive = true;
    // Shared interner references are process-wide; these counts belong to this row.
    std::unordered_map<const internal::ProfileStackEntry*, internal::ProfileEntryCount> liveStacks;
};
uint64_t nextProfileThreadId = 1; // Main-stage only, never reset during the process.
void storeThreadSample(ProfileThreadData& thread, internal::ProfileStacks& stacks,
    const internal::ProfileSymbols& symbols, internal::ProfileCapturedSample sample) {
    const bool accepted = !sample.dropped && !sample.retired;
    if (accepted) thread.acceptedTimes.push_back(sample.time);
    try { internal::storeProfileSample(thread.samples, stacks, std::move(sample)); }
    catch (...) { if (accepted) thread.acceptedTimes.pop_back(); throw; }
    if (accepted) {
        const auto* stack = thread.samples.back().stack;
        try {
            auto [it, added] = thread.liveStacks.try_emplace(stack);
            if (added) {
                for (auto frame = stack->frames.rbegin(); frame != stack->frames.rend(); ++frame) {
                    if (symbols.entrySymbols[*frame]) { it->second.function = *frame; break; }
                }
            }
            ++it->second.samples;
        } catch (...) {
            // Keep counts, timestamps and interner references transactional.
            thread.samples.pop_back(); stacks.release(stack); thread.acceptedTimes.pop_back(); throw;
        }
    }
}
void expireThreadSamples(ProfileThreadData& thread, internal::ProfileStacks& stacks, double cutoff) {
    // Keep one predecessor for nearest-or-earlier CPU window boundaries.
    while (thread.cpu.size() > 1 && thread.cpu[1].first <= cutoff) thread.cpu.pop_front();
    // Preserve front-only expiry for interleaved main capture/retirement records.
    while (!thread.samples.empty() && thread.samples.front().time < cutoff) {
        const auto* stack = thread.samples.front().stack;
        if (stack) {
            const auto it = thread.liveStacks.find(stack);
            if (--it->second.samples == 0) thread.liveStacks.erase(it);
        }
        stacks.release(stack);
        thread.samples.pop_front();
    }
    while (!thread.acceptedTimes.empty() && thread.acceptedTimes.front() < cutoff)
        thread.acceptedTimes.pop_front();
}
struct ProfilerState {
    std::mutex mutex;
    std::condition_variable wake;
    std::thread worker;
    std::deque<double> frameStarts; // Main-thread writes under the store lock.
    ProfileThreadData mainThread;
    std::map<uint64_t, ProfileThreadData> threads;
    internal::ProfileStacks stacks; // Same mutex and lifetime as retained samples.
    internal::ProfileStats stats; // Guarded by mutex; timing updated only after resume.
    std::vector<size_t> samplerFunctions; // Sampler indices -> shared symbol rows.
    internal::ProfileSymbols symbols; // Guarded by mutex, including reset.
    std::set<uint64_t> stoppedLiveIds; // Built once at stop, erased on retirement.
    std::atomic<bool> running{false};
    bool retainCaptureStart = false; // Guarded by mutex; one-shot capture owns this session.
    uint64_t session = 0; // Guarded by mutex; bumped by every successful start.
    double hz = 1000, window = 60, started = 0;
    std::atomic<double> stopped{0}; // Abnormal exits publish without taking the store lock.
    std::atomic<const char*> deferredWarning{nullptr}; // Published after the numeric code; no allocation.
    std::atomic<uint32_t> resumeError{0};
#if TC_MACH_PROFILER
    thread_t target = MACH_PORT_NULL;
    uintptr_t stackBegin = 0, stackEnd = 0;
    std::vector<internal::ProfileCodeRange> executable, stubs;
#endif
#if TC_WIN_PROFILER
    WinProfileCapture win;
    // Sampler thread only; mutable so the shared resolve signature stays const.
    mutable WinProfileSymbolizer dbghelp;
#endif
    void expireSamples(double cutoff) {
        if (retainCaptureStart) cutoff = std::min(cutoff, started);
        while (!frameStarts.empty() && frameStarts.front() < cutoff) frameStarts.pop_front();
        expireThreadSamples(mainThread, stacks, cutoff);
        for (auto& [id, row] : threads) expireThreadSamples(row, stacks, cutoff);
    }
    ~ProfilerState() {
        profileRetaining.store(false);
        running.store(false);
        wake.notify_all();
#if TC_WIN_PROFILER
        if (win.stop) SetEvent(win.stop);
#endif
#if TC_LINUX_PROFILER
        if (linuxCapture && linuxCapture->semaphoreReady) sem_post(&linuxCapture->completion);
#endif
        if (worker.joinable()) worker.join();
#if TC_LINUX_PROFILER
        releaseLinuxCapture();
#endif
#if TC_MACH_PROFILER
        if (target != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), target);
#endif
#if TC_WIN_PROFILER
        if (win.thread) CloseHandle(win.thread);
        if (win.stop) CloseHandle(win.stop);
#endif
    }
};
ProfilerState& profiler() { static ProfilerState state; return state; }
// Sampler only, after OS reads and outside every suspend window. Publish under
// the existing store lock; discovery owns the ordinary ~100 ms timeline cadence.
void publishProfileCpu(ProfilerState& state, uint64_t id, double time, double cpu, bool alive = true) {
    std::lock_guard lock(state.mutex);
    auto& row = id ? state.threads.at(id) : state.mainThread;
    if (time > 0) row.cpu.emplace_back(time, cpu);
    row.alive = alive;
}


// Logger listeners are application code. Refuse reentrant control calls while
// delivering diagnostics (in particular stop/start must never join this worker).
static_assert(std::atomic<double>::is_always_lock_free);
thread_local bool profileDiagnostic = false;
void warnProfileSampler(const char* reason, const char* detail = nullptr) noexcept {
    if (profileDiagnostic) return;
    profileDiagnostic = true;
    try {
        std::string message = "[Profiler] ";
        message += reason;
        if (detail) { message += ": "; message += detail; }
        getLogger().log(LogLevel::Warning, message);
    } catch (...) {
        // Preserve the reason even if allocation or an application listener fails.
        std::fputs("[Profiler] ", stderr); // log-check: allow (diagnostic fallback)
        std::fputs(reason, stderr); // log-check: allow (diagnostic fallback)
        if (detail) {
            std::fputs(": ", stderr); // log-check: allow (diagnostic fallback)
            std::fputs(detail, stderr); // log-check: allow (diagnostic fallback)
        }
        std::fputc('\n', stderr);
    }
    profileDiagnostic = false;
}
void markProfileSamplerStopped(ProfilerState& state) noexcept {
    state.stopped.store(profileNow());
    profileRetaining.store(false);
    state.running.store(false);
}
void flushProfileSamplerWarning(ProfilerState& state) {
    if (profileDiagnostic) return;
#if TC_MACH_PROFILER
    if (!pthread_main_np()) return;
#elif TC_LINUX_PROFILER
    if (syscall(SYS_gettid) != getpid()) return;
#elif TC_WIN_PROFILER
    if (!isMainThread()) return;
#endif
    // Before any store lock or join: failed-resume teardown may itself block.
    if (const char* reason = state.deferredWarning.exchange(nullptr)) {
        // The caller is outside the suspended window. Never format on the sampler
        // after an unconfirmed resume: the target could still own libc locks.
        char detail[256];
        const auto error = state.resumeError.load();
#if TC_MACH_PROFILER
        std::snprintf(detail, sizeof(detail), "kern_return_t=%u (%s)", error,
            mach_error_string(static_cast<kern_return_t>(error)));
#else
        std::snprintf(detail, sizeof(detail), "GetLastError=%u", error);
#endif
        warnProfileSampler(reason, detail);
    }
}

#if TC_NATIVE_PROFILER
void captureProfileContext(internal::RawProfileSample& raw, uintptr_t pc, uintptr_t fp,
    uintptr_t lr, uintptr_t stackBegin, uintptr_t stackEnd,
    std::span<const internal::ProfileCodeRange> executable) noexcept {
    if (pc) raw.addresses[raw.count++] = pc;
    const auto* scope = internal::currentProfileScope().load(std::memory_order_acquire);
    if (!scope) scope = internal::profileAmbientSlot.load(std::memory_order_acquire);
    if (scope && (scope == &internal::profileAmbientScope ||
        internal::profileStackContains(reinterpret_cast<uintptr_t>(scope), sizeof(*scope), stackBegin, stackEnd))) {
        raw.scoped = true;
        raw.id = scope->instanceId;
        raw.type = scope->type;
        raw.phase = scope->phase;
    }
    // x86-64 has no LR; its zero value leaves the FP-only walk unchanged.
    internal::walkProfileStack(raw, fp, stackBegin, stackEnd, lr, executable);
    if (raw.count == 0) raw.dropped = true;
}
#endif

#if TC_MACH_PROFILER
internal::ProfileMachImage readProfileImageFunctions(uintptr_t base) {
    internal::ProfileMachImage result;
    const auto* header = reinterpret_cast<const mach_header_64*>(base);
    if (!header || header->magic != MH_MAGIC_64 ||
        base > UINTPTR_MAX - sizeof(*header) ||
        header->sizeofcmds > UINTPTR_MAX - base - sizeof(*header)) return result;
    auto commands = std::span(reinterpret_cast<const uint8_t*>(header + 1), header->sizeofcmds);
    segment_command_64 text{}, linkedit{};
    linkedit_data_command functions{};
    bool hasText = false, hasLinkedit = false, hasFunctions = false;
    for (uint32_t i = 0; i < header->ncmds; ++i) {
        if (commands.size() < sizeof(load_command)) return {};
        load_command command;
        std::memcpy(&command, commands.data(), sizeof(command));
        if (command.cmdsize < sizeof(command) || command.cmdsize > commands.size()) return {};
        if (command.cmd == LC_SEGMENT_64) {
            if (command.cmdsize < sizeof(segment_command_64)) return {};
            segment_command_64 segment;
            std::memcpy(&segment, commands.data(), sizeof(segment));
            if (segment.nsects > (command.cmdsize - sizeof(segment)) / sizeof(section_64)) return {};
            if (std::strncmp(segment.segname, "__TEXT", 16) == 0) {
                if (hasText) return {};
                text = segment; hasText = true;
            } else if (std::strncmp(segment.segname, "__LINKEDIT", 16) == 0) {
                if (hasLinkedit) return {};
                linkedit = segment; hasLinkedit = true;
            }
        } else if (command.cmd == LC_FUNCTION_STARTS) {
            if (hasFunctions || command.cmdsize < sizeof(functions)) return {};
            std::memcpy(&functions, commands.data(), sizeof(functions));
            hasFunctions = true;
        }
        commands = commands.subspan(command.cmdsize);
    }
    if (!hasText || !hasLinkedit || !hasFunctions || !text.vmsize ||
        text.vmsize > UINTPTR_MAX - base || linkedit.filesize > linkedit.vmsize ||
        linkedit.vmaddr < text.vmaddr || linkedit.vmaddr - text.vmaddr > UINTPTR_MAX - base) return {};
    // vmaddr + slide, expressed relative to __TEXT to avoid signed slide overflow.
    const uintptr_t linkeditBegin = base + (linkedit.vmaddr - text.vmaddr);
    if (linkedit.vmsize > UINTPTR_MAX - linkeditBegin ||
        linkedit.fileoff > UINT64_MAX - linkedit.filesize) return {};
    result.textBegin = base;
    result.textEnd = base + text.vmsize;
    result.starts = internal::parseProfileFunctionStarts(
        {reinterpret_cast<const uint8_t*>(linkeditBegin), static_cast<size_t>(linkedit.filesize)},
        linkedit.fileoff, functions.dataoff, functions.datasize, result.textBegin, result.textEnd);
    return result;
}

struct ProfileImageRanges {
    std::vector<internal::ProfileCodeRange> executable, stubs;
};

struct MachProfileThread {
    thread_t port = MACH_PORT_NULL; // Borrowed from the owning task_threads result.
    uint64_t native = 0, incarnation = 0, id = 0;
    uintptr_t stackBegin = 0, stackEnd = 0;
    bool gone = false; // Confirmed exited after a failed resume.
    std::pair<double, double> lastCpu{}; // Keep successful per-tick reads through exit.
};
struct MachProfileDiscovery {
    thread_act_array_t ports = nullptr;
    mach_msg_type_number_t count = 0;
    std::vector<MachProfileThread> threads;
    MachProfileDiscovery() = default;
    MachProfileDiscovery(const MachProfileDiscovery&) = delete;
    MachProfileDiscovery& operator=(const MachProfileDiscovery&) = delete;
    ~MachProfileDiscovery() {
        // task_threads gives one send-right reference per entry, even for main/self.
        for (mach_msg_type_number_t i = 0; i < count; ++i)
            mach_port_deallocate(mach_task_self(), ports[i]);
        if (ports) vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(ports),
            static_cast<vm_size_t>(count) * sizeof(thread_t));
    }
    void swap(MachProfileDiscovery& other) noexcept {
        std::swap(ports, other.ports);
        std::swap(count, other.count);
        threads.swap(other.threads);
    }
};
struct MachProfileSamplerPort {
    thread_t port = mach_thread_self();
    ~MachProfileSamplerPort() { mach_port_deallocate(mach_task_self(), port); }
};

// Sampler only, outside every suspend window and store lock. Holding a send
// right pins the Mach identity, not the lifetime of its pthread or stack.
bool readMachProfileCpu(thread_t port, std::pair<double, double>& cpu, int* runState = nullptr) {
    thread_basic_info_data_t info{};
    mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
    if (thread_info(port, THREAD_BASIC_INFO, reinterpret_cast<thread_info_t>(&info), &count) == KERN_SUCCESS &&
            count >= THREAD_BASIC_INFO_COUNT) {
        cpu = {profileNow(), info.user_time.seconds + info.system_time.seconds +
            (info.user_time.microseconds + info.system_time.microseconds) * 1e-6};
        if (runState) *runState = info.run_state;
        return true;
    }
    return false;
}
void publishMachProfileCpu(ProfilerState& state, thread_t port, uint64_t id) {
    std::pair<double, double> cpu{};
    if (readMachProfileCpu(port, cpu)) publishProfileCpu(state, id, cpu.first, cpu.second);
}
void discoverMachProfileThreads(ProfilerState& state, thread_t sampler,
    MachProfileDiscovery& current, uint64_t& nextIncarnation) {
    publishMachProfileCpu(state, state.target, 0);
    MachProfileDiscovery next;
    if (const auto error = task_threads(mach_task_self(), &next.ports, &next.count); error != KERN_SUCCESS) {
        warnProfileSampler("macOS thread discovery failed; retaining previous snapshot", mach_error_string(error));
        return;
    }
    next.threads.reserve(next.count);
    for (mach_msg_type_number_t i = 0; i < next.count; ++i) {
        const thread_t port = next.ports[i];
        if (port == sampler) continue;
        thread_identifier_info_data_t identity{};
        mach_msg_type_number_t count = THREAD_IDENTIFIER_INFO_COUNT;
        if (thread_info(port, THREAD_IDENTIFIER_INFO, reinterpret_cast<thread_info_t>(&identity), &count)
                != KERN_SUCCESS || count < THREAD_IDENTIFIER_INFO_COUNT) continue;
        std::string name;
        thread_extended_info_data_t extended{};
        count = THREAD_EXTENDED_INFO_COUNT;
        if (thread_info(port, THREAD_EXTENDED_INFO, reinterpret_cast<thread_info_t>(&extended), &count)
                == KERN_SUCCESS && count >= THREAD_EXTENDED_INFO_COUNT)
            name.assign(extended.pth_name, strnlen(extended.pth_name, sizeof(extended.pth_name)));
        // This is an OS mapping, never a cast/guess of pthread_t from a port/tid.
        // A concurrent pthread exit can still invalidate this metadata snapshot.
        const pthread_t pthread = pthread_from_mach_thread_np(port);
        MachProfileThread target;
        target.port = port;
        target.native = identity.thread_id;
        if (pthread) {
            char text[64]{};
            if (pthread_getname_np(pthread, text, sizeof(text)) == 0) name = text;
            target.stackEnd = reinterpret_cast<uintptr_t>(pthread_get_stackaddr_np(pthread));
            const size_t bytes = pthread_get_stacksize_np(pthread);
            if (bytes && bytes <= target.stackEnd) target.stackBegin = target.stackEnd - bytes;
            else target.stackEnd = 0;
        } // No pthread mapping: leaf PC only, marked truncated; no guessed bounds.
        if (port == state.target) {
            std::lock_guard lock(state.mutex);
            state.mainThread.name = std::move(name);
            continue; // Main keeps its original unconditional capture and bounds.
        }
        const auto previous = std::find_if(current.threads.begin(), current.threads.end(), [&](const auto& old) {
            return old.port == port && old.native == target.native;
        });
        target.incarnation = previous != current.threads.end() ? previous->incarnation : nextIncarnation++;
        target.id = internal::registerProfileThread(target.native, target.incarnation, std::move(name));
        if (previous != current.threads.end()) target.lastCpu = previous->lastCpu;
        if (readMachProfileCpu(port, target.lastCpu))
            publishProfileCpu(state, target.id, target.lastCpu.first, target.lastCpu.second);
        next.threads.push_back(target);
    }
    for (auto& old : current.threads)
        if (std::none_of(next.threads.begin(), next.threads.end(), [&](const auto& t) { return t.id == old.id; })) {
            // A dead port may reject this read. Retain the last successful tick
            // instead of dropping it and freezing at the previous discovery.
            readMachProfileCpu(old.port, old.lastCpu);
            publishProfileCpu(state, old.id, old.lastCpu.first, old.lastCpu.second, false);
        }
    current.swap(next); // Releases old send rights/array, including exited threads.
}

bool machProfileThreadRunning(MachProfileThread& target) noexcept {
    int runState = 0;
    // Best effort: runnable/preemption and the state-change-before-suspend race
    // remain. Sleepers (and failed queries) are skipped, not dropped captures.
    return !target.gone && readMachProfileCpu(target.port, target.lastCpu, &runState) && runState == TH_STATE_RUNNING;
}
template<class Ranges> void collectProfileImageRanges(Ranges& state) {
    // Main before worker start, or sampler before suspension; never under store lock.
    state.executable.clear();
    state.stubs.clear();
    const auto count = _dyld_image_count();
    for (uint32_t i = 0; i < count; ++i) {
        const auto* header = _dyld_get_image_header(i);
        if (!header || header->magic != MH_MAGIC_64) continue;
        const auto slide = _dyld_get_image_vmaddr_slide(i);
        const auto* command = reinterpret_cast<const load_command*>(
            reinterpret_cast<const mach_header_64*>(header) + 1);
        for (uint32_t j = 0; j < header->ncmds; ++j) {
            if (command->cmd == LC_SEGMENT_64) {
                const auto* segment = reinterpret_cast<const segment_command_64*>(command);
                if (segment->initprot & VM_PROT_EXECUTE) {
                    const uintptr_t begin = segment->vmaddr + slide;
                    state.executable.push_back({begin, begin + segment->vmsize});
                    const auto* sections = reinterpret_cast<const section_64*>(segment + 1);
                    for (uint32_t k = 0; k < segment->nsects; ++k) {
                        if (std::strncmp(sections[k].sectname, "__stubs", 16) == 0 ||
                            std::strncmp(sections[k].sectname, "__auth_stubs", 16) == 0) {
                            const uintptr_t start = sections[k].addr + slide;
                            state.stubs.push_back({start, start + sections[k].size});
                        }
                    }
                }
            }
            command = reinterpret_cast<const load_command*>(
                reinterpret_cast<const char*>(command) + command->cmdsize);
        }
    }
}
struct MachProfileStackCopy {
    std::array<uint8_t, internal::machProfileStackCopyBytes> bytes{};
    uintptr_t fp = 0, lr = 0;
    size_t copied = 0;
};
void captureSuspended(thread_t target, uintptr_t stackBegin, uintptr_t stackEnd, bool main,
    internal::RawProfileSample& raw, const ProfileImageRanges& ranges, MachProfileStackCopy& copy) noexcept {
    uintptr_t pc = 0, fp = 0, lr = 0;
#if defined(__aarch64__)
    arm_thread_state64_t registers{};
    mach_msg_type_number_t count = ARM_THREAD_STATE64_COUNT;
    if (thread_get_state(target, ARM_THREAD_STATE64,
                         reinterpret_cast<thread_state_t>(&registers), &count) != KERN_SUCCESS) {
        raw.dropped = true; return;
    }
    pc = arm_thread_state64_get_pc(registers);
    fp = arm_thread_state64_get_fp(registers);
    lr = arm_thread_state64_get_lr(registers);
#else
    x86_thread_state64_t registers{};
    mach_msg_type_number_t count = x86_THREAD_STATE64_COUNT;
    if (thread_get_state(target, x86_THREAD_STATE64,
                         reinterpret_cast<thread_state_t>(&registers), &count) != KERN_SUCCESS) {
        raw.dropped = true; return;
    }
    pc = registers.__rip;
    fp = registers.__rbp;
#endif
    if (main) captureProfileContext(raw, pc, fp, lr, stackBegin, stackEnd, ranges.executable);
    else {
        if (pc) raw.addresses[raw.count++] = pc;
        copy.fp = fp; copy.lr = lr;
        copy.copied = internal::copyProfileMachStack(fp, stackBegin, stackEnd, copy.bytes);
        if (!stackBegin || stackBegin >= stackEnd) raw.truncated = true;
        if (!raw.count) raw.dropped = true;
    }
}
internal::ProfileResolvedFunction resolveProfileFunction(uintptr_t lookup, internal::ProfileSymbols& cache, const ProfileImageRanges& state) {
    if (auto hook = internal::profileMachBeforeResolveForTest.exchange(nullptr)) hook();
    Dl_info info{};
    internal::ProfileResolvedFunction result;
    if (dladdr(reinterpret_cast<void*>(lookup), &info)) {
        const uintptr_t base = reinterpret_cast<uintptr_t>(info.dli_fbase);
        const std::string module = info.dli_fname ? info.dli_fname : "";
        auto image = cache.machImages.find(base);
        if (image == cache.machImages.end()) {
            image = cache.machImages.emplace(base, readProfileImageFunctions(base)).first;
            // Once per encountered image per epoch, including rejected tables.
            const auto moduleName = module.substr(module.find_last_of("/\\") + 1);
            if (image->second.starts.empty())
                logNotice("Profiler") << moduleName << ": LC_FUNCTION_STARTS missing or rejected; nearest-symbol fallback";
            else
                logVerbose("Profiler") << moduleName << ": LC_FUNCTION_STARTS usable (" << image->second.starts.size() << " starts)";
        }
        const auto& functions = image->second;
        const std::span<const uintptr_t> starts = lookup >= functions.textBegin && lookup < functions.textEnd
            ? std::span<const uintptr_t>(functions.starts) : std::span<const uintptr_t>{};
        const bool stub = std::any_of(state.stubs.begin(), state.stubs.end(),
            [=](const auto& range) { return lookup >= range.begin && lookup < range.end; });
        result = internal::nameProfileFunction(lookup, module, base,
            info.dli_sname ? internal::demangleTypeName(info.dli_sname) : "",
            reinterpret_cast<uintptr_t>(info.dli_saddr), stub, starts);
    } else { result.address = 0; result.name = "[unresolved]"; result.knownSymbol = false; }
    return result;
}
#endif // TC_MACH_PROFILER

#if TC_LINUX_PROFILER
void linuxProfileHandler(int signal, siginfo_t* info, void* context) noexcept {
    const int savedErrno = errno;
    auto& capture = *linuxCapture; // Published before installing the lifetime handler.
    capture.readers.fetch_add(1); // seq_cst pairs with unlink + grace-period reads.
    if (signal == capture.signal && info && info->si_code == SI_TKILL && info->si_pid == capture.pid) {
        const auto tid = static_cast<pid_t>(syscall(SYS_gettid));
        for (auto* target = capture.targets.load(); target; target = target->next.load()) {
            if (target->tid != tid) continue;
            auto& slot = target->slot;
            if (slot.status.load(std::memory_order_acquire) != internal::ProfileCaptureStatus::Requested) break;
            const unsigned generation = slot.generation.load(std::memory_order_acquire);
            if (generation && slot.requestGeneration == generation) {
                const auto& registers = static_cast<ucontext_t*>(context)->uc_mcontext;
#if defined(__aarch64__)
                const uintptr_t pc = registers.pc, fp = registers.regs[29], lr = registers.regs[30], sp = registers.sp;
#else
                const uintptr_t pc = registers.gregs[REG_RIP], fp = registers.gregs[REG_RBP], lr = 0,
                    sp = registers.gregs[REG_RSP];
#endif
                if (target->main) captureProfileContext(slot.raw, pc, fp, lr,
                    target->stackBegin, target->stackEnd, target->requestExecutable);
                else {
                    uintptr_t begin = 0, end = 0;
                    // Fixed metadata prepared by the sender; no container mutation.
                    for (size_t i = 0; i < target->requestMappings.size(); ++i) {
                        const auto range = target->requestMappings[i];
                        if (sp >= range.begin && sp < range.end) { begin = range.begin; end = range.end; break; }
                    }
                    internal::captureProfileOtherContext(slot.raw, pc, fp, lr, begin, end, target->requestExecutable);
                }
            } // A canceled request is consumed without reading stack/scope metadata.
            slot.status.store(internal::ProfileCaptureStatus::Complete, std::memory_order_release);
            if (sem_post(&capture.completion) != 0) capture.semaphoreError.store(errno, std::memory_order_release);
            break;
        }
    }
    capture.readers.fetch_sub(1);
    errno = savedErrno;
}

// Opening through the pinned task directory rejects an exited incarnation even
// when its old stat FD still reports R/X. Never re-open by the numeric tid here.
bool linuxProfileTargetAlive(const LinuxProfileTarget& target) {
    const int fd = openat(target.directory, "stat", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    close(fd);
    return true;
}
bool linuxProfileThreadRunning(int fd) noexcept {
    // Bound (stat prefix): only the state after the final comm ')' is needed; leave room for termination.
    char text[4096];
    ssize_t bytes;
    do { bytes = pread(fd, text, sizeof(text) - 1, 0); } while (bytes < 0 && errno == EINTR);
    if (bytes <= 0) return false;
    text[bytes] = 0;
    const char* end = std::strrchr(text, ')');
    return end && end[1] == ' ' && end[2] == 'R'; // Best effort, includes runnable.
}
void releaseLinuxCapture() noexcept {
    if (!linuxCapture || !linuxCapture->installed) return;
    auto& capture = *linuxCapture;
    // Sender has joined. Cancel first; an already executing handler may finish.
    for (auto* t = capture.targets.load(); t; t = t->next.load()) t->slot.generation.store(0);
    while (capture.readers.load()) std::this_thread::yield();
    auto* previous = &capture.main;
    auto* target = previous->next.load();
    while (target) {
        auto* next = target->next.load();
        if (target->slot.status.load() != internal::ProfileCaptureStatus::Requested || !linuxProfileTargetAlive(*target)) {
            previous->next.store(next);
            // A handler may have read the old link before unlinking. New readers
            // see the new chain; do not destroy its node until old readers finish.
            while (capture.readers.load()) std::this_thread::yield();
            delete target;
        } else previous = target; // Live pending request: keep slot and all metadata.
        target = next;
    }
    // Never restore SIG_DFL, drain another thread, or change any signal mask.
}

bool requestLinuxCapture(LinuxProfileTarget& target) {
    auto& capture = *linuxCapture;
    auto& slot = target.slot;
    slot.raw = {};
    if (++capture.nextGeneration == 0) ++capture.nextGeneration;
    slot.requestGeneration = capture.nextGeneration;
    slot.generation.store(slot.requestGeneration, std::memory_order_release);
    slot.status.store(internal::ProfileCaptureStatus::Requested, std::memory_order_release);
    if (syscall(SYS_tgkill, capture.pid, target.tid, capture.signal) == 0) return true;
    slot.status.store(internal::ProfileCaptureStatus::Idle, std::memory_order_release);
    return false;
}

void collectLinuxProfileImageRanges(std::vector<internal::ProfileCodeRange>& ranges) {
    ranges.clear();
#if defined(__aarch64__)
    dl_iterate_phdr([](dl_phdr_info* image, size_t, void* opaque) {
        auto& ranges = *static_cast<std::vector<internal::ProfileCodeRange>*>(opaque);
        for (size_t i = 0; i < image->dlpi_phnum; ++i) {
            const auto& segment = image->dlpi_phdr[i];
            if (segment.p_type != PT_LOAD || !(segment.p_flags & PF_X) ||
                segment.p_vaddr > UINTPTR_MAX - image->dlpi_addr) continue;
            const uintptr_t address = image->dlpi_addr + segment.p_vaddr;
            if (segment.p_memsz <= UINTPTR_MAX - address)
                ranges.push_back({address, address + segment.p_memsz});
        }
        return 0;
    }, &ranges);
#endif
}

bool prepareLinuxCapture() {
    if (!linuxCapture) linuxCapture = new LinuxProfileCapture;
    auto& capture = *linuxCapture;
    auto fail = [](const char* message) { logWarning("Profiler") << message; return false; };
    if (!capture.installed) capture.signal = SIGRTMIN + 4; // Avoid the commonly used first real-time signal.
    if (capture.signal > SIGRTMAX) return fail("Linux profiler real-time signal unavailable");
    sigset_t mask, pending;
    if (pthread_sigmask(SIG_SETMASK, nullptr, &mask) != 0 || sigpending(&pending) != 0)
        return fail("could not query Linux profiler signal mask");
    if (sigismember(&mask, capture.signal) || sigismember(&pending, capture.signal))
        return fail("Linux profiler signal is blocked or pending on main thread");
    struct sigaction previous{};
    if (sigaction(capture.signal, nullptr, &previous) != 0)
        return fail("could not query Linux profiler signal disposition");
    if (capture.installed ? previous.sa_sigaction != linuxProfileHandler : previous.sa_handler != SIG_DFL)
        return fail("Linux profiler signal is already in use");
    pthread_attr_t attributes;
    if (pthread_getattr_np(pthread_self(), &attributes) != 0)
        return fail("could not query Linux main stack attributes");
    void* stack = nullptr;
    size_t bytes = 0;
    const int stackError = pthread_attr_getstack(&attributes, &stack, &bytes);
    pthread_attr_destroy(&attributes);
    const auto begin = reinterpret_cast<uintptr_t>(stack);
    if (stackError || !begin || !bytes || bytes > UINTPTR_MAX - begin)
        return fail("could not query Linux main stack range");
    capture.main.stackBegin = begin;
    capture.main.stackEnd = begin + bytes;
    if (!capture.installed) capture.pid = getpid();
    capture.main.tid = static_cast<pid_t>(syscall(SYS_gettid));
    capture.main.cpuClock.bind(capture.main.tid);
    capture.main.main = true;
    capture.targets.store(&capture.main);
    collectLinuxProfileImageRanges(capture.executable);

    if (!capture.semaphoreReady) {
        if (sem_init(&capture.completion, 0, 0) != 0) return fail("could not initialize Linux profiler semaphore");
        capture.semaphoreReady = true;
    }
    while (sem_trywait(&capture.completion) == 0 || errno == EINTR) {}
    if (errno != EAGAIN) throw std::system_error(errno, std::generic_category(), "Linux profiler semaphore drain");
    // Main may still have an outstanding canceled request. Do not rearm it.
    if (capture.main.slot.status.load() != internal::ProfileCaptureStatus::Requested)
        capture.main.executable = capture.executable;
    capture.main.requestExecutable = capture.main.executable;
    struct sigaction action{};
    action.sa_sigaction = linuxProfileHandler;
    action.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&action.sa_mask);
    if (sigaction(capture.signal, &action, nullptr) != 0) {
        capture.main.slot.generation.store(0);
        return fail("could not install Linux profiler signal handler");
    }
    capture.installed = true;
    // Main is the calling thread, so this probe completes synchronously.
    if (capture.main.slot.status.load() != internal::ProfileCaptureStatus::Requested) {
        if (!requestLinuxCapture(capture.main)) { releaseLinuxCapture(); return fail("could not signal Linux profiler main-thread probe"); }
        capture.main.slot.status.store(internal::ProfileCaptureStatus::Idle);
    }
    return true;
}

// All candidates share the tick deadline. A blocked thread cannot add a fresh
// full interval to the cost of every subsequent candidate.
void captureLinux(LinuxProfileTarget& target, internal::RawProfileSample& raw,
    Clock::time_point deadline, const std::atomic<bool>& running,
    const std::vector<internal::ProfileCodeRange>& executable,
    const std::vector<internal::ProfileCodeRange>& mappings) {
    auto& capture = *linuxCapture;
    if (const int error = capture.semaphoreError.exchange(0))
        throw std::system_error(error, std::generic_category(), "Linux profiler handler semaphore post");
    auto& slot = target.slot;
    if (slot.status.load(std::memory_order_acquire) == internal::ProfileCaptureStatus::Requested) {
        raw.dropped = true;
        return;
    }
    while (sem_trywait(&capture.completion) == 0 || errno == EINTR) {}
    if (errno != EAGAIN) throw std::system_error(errno, std::generic_category(), "Linux profiler semaphore drain");
    try {
        target.executable = executable;
        if (!target.main) target.mappings = mappings;
    } catch (const std::exception& e) { warnProfileSampler("Linux capture snapshot dropped", e.what()); raw.dropped = true; return; }
    catch (...) { warnProfileSampler("Linux capture snapshot dropped: unknown exception"); raw.dropped = true; return; }
    target.requestExecutable = target.executable;
    target.requestMappings = target.mappings;
    if (!requestLinuxCapture(target)) {
        raw.dropped = true;
        if (target.main) throw std::system_error(errno, std::generic_category(), "Linux profiler main-thread signal delivery");
        return; // An exiting worker does not stop the sampler.
    }
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline.time_since_epoch()).count();
    const timespec timeout{static_cast<time_t>(ns / 1000000000), static_cast<long>(ns % 1000000000)};
    while (slot.status.load(std::memory_order_acquire) != internal::ProfileCaptureStatus::Complete) {
        if (!running.load()) { raw.dropped = true; return; }
        if (sem_clockwait(&capture.completion, CLOCK_MONOTONIC, &timeout) != 0 && errno != EINTR) {
            raw.dropped = true;
            if (errno != ETIMEDOUT) throw std::system_error(errno, std::generic_category(), "Linux profiler semaphore wait");
            return;
        }
    }
    if (const int error = capture.semaphoreError.exchange(0))
        throw std::system_error(error, std::generic_category(), "Linux profiler handler semaphore post");
    raw = slot.raw;
    slot.status.store(internal::ProfileCaptureStatus::Idle, std::memory_order_release);
    return;
}

void collectLinuxProfileMappings(std::vector<internal::ProfileCodeRange>& mappings) {
    std::ifstream input("/proc/self/maps");
    auto next = internal::parseLinuxProfileMappings(input);
    mappings.swap(next);
}
void publishLinuxProfileCpu(ProfilerState& state, LinuxProfileTarget& target, bool alive = true) {
    if (alive) {
        timespec value{};
        if (clock_gettime(target.cpuClock.clockId, &value) == 0)
            target.lastCpu = {profileNow(), value.tv_sec + value.tv_nsec * 1e-9};
    }
    publishProfileCpu(state, target.main ? 0 : target.id, target.lastCpu.first, target.lastCpu.second, alive);
}
void discoverLinuxProfileThreads(ProfilerState& state, std::vector<LinuxProfileTarget*>& threads,
    uint64_t& nextIncarnation, std::vector<internal::ProfileCodeRange>& mappings) {
    auto& capture = *linuxCapture;
    threads.clear();
    publishLinuxProfileCpu(state, capture.main);
    auto* previous = &capture.main;
    for (auto* target = previous->next.load(); target;) {
        auto* next = target->next.load();
        int fd;
        do { fd = openat(target->directory, "stat", O_RDONLY | O_CLOEXEC); } while (fd < 0 && errno == EINTR);
        const bool gone = fd < 0 && (errno == ENOENT || errno == ESRCH);
        if (fd >= 0) close(fd);
        // Only disappearance confirms death; transient query failures retain the
        // incarnation. Reopening also rejects cached stat metadata after exit.
        if (gone) {
            publishLinuxProfileCpu(state, *target, false);
            target->slot.generation.store(0);
            while (capture.readers.load()) std::this_thread::yield();
            // The task is gone and any handler reader has finished. An undelivered
            // request died with the task, so there is no outstanding delivery.
            target->slot.status.store(internal::ProfileCaptureStatus::Idle);
            previous->next.store(next);
            // Readers that loaded the old link must leave before node/FD release.
            while (capture.readers.load()) std::this_thread::yield();
            delete target;
        } else previous = target; // Includes every live pending request.
        target = next;
    }
    DIR* directory = opendir("/proc/self/task");
    if (!directory) return;
    struct CloseDirectory { DIR* value; ~CloseDirectory() { closedir(value); } } owner{directory};
    collectLinuxProfileMappings(mappings);
    const auto sampler = static_cast<pid_t>(syscall(SYS_gettid));
    while (const auto* entry = readdir(directory)) {
        pid_t tid = 0;
        const auto* end = entry->d_name + std::strlen(entry->d_name);
        if (std::from_chars(entry->d_name, end, tid).ec != std::errc{} || tid <= 0 || tid == sampler) continue;
        LinuxProfileTarget* target = nullptr;
        for (auto* old = capture.main.next.load(); old; old = old->next.load()) {
            if (old->tid == tid && linuxProfileTargetAlive(*old)) { target = old; break; }
        }
        const int task = target ? target->directory : openat(dirfd(directory), entry->d_name, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (task < 0) continue;
        struct TaskOwner { int fd; ~TaskOwner() { if (fd >= 0) close(fd); } } taskOwner{target ? -1 : task};
        // Bound (task comm): truncate the display name to 255 bytes plus termination; identity uses the task directory.
        char name[256]{};
        const int comm = openat(task, "comm", O_RDONLY | O_CLOEXEC);
        if (comm >= 0) {
            ssize_t n;
            do { n = read(comm, name, sizeof(name) - 1); } while (n < 0 && errno == EINTR);
            close(comm);
            if (n > 0 && name[n - 1] == '\n') name[n - 1] = 0;
        }
        if (std::strcmp(name, internal::profileSamplerName) == 0) continue; // An earlier session's sampler.
        if (tid == capture.main.tid) {
            std::lock_guard lock(state.mutex);
            state.mainThread.name = name;
            continue;
        }
        if (!target) {
            auto next = std::make_unique<LinuxProfileTarget>();
            next->tid = tid;
            next->directory = task;
            taskOwner.fd = -1;
            next->stat = openat(task, "stat", O_RDONLY | O_CLOEXEC);
            if (next->stat < 0) continue;
            // Validate against the pinned directory, never a fresh numeric path.
            // A reused tid gets a new target and an unobserved clock baseline.
            if (!linuxProfileTargetAlive(*next)) continue;
            next->cpuClock.bind(tid);
            next->next.store(capture.main.next.load());
            target = next.release();
            capture.main.next.store(target);
        }
        if (!target->observed) {
            target->incarnation = nextIncarnation++;
            target->observed = true;
        }
        target->id = internal::registerProfileThread(tid, target->incarnation, name);
        {
            std::lock_guard lock(state.mutex);
            auto& counters = state.threads.at(target->id).statCounters;
            if (!counters) counters = std::make_unique<LinuxProfileStatCounters>();
            target->statCounters = counters.get();
        }
        publishLinuxProfileCpu(state, *target);
        threads.push_back(target);
    }
}

internal::ProfileResolvedFunction resolveProfileFunction(uintptr_t lookup, internal::ProfileSymbols& cache, const ProfilerState&) {
    return internal::symbolizeProfileElf(lookup, cache);
}
#endif // TC_LINUX_PROFILER

#if TC_WIN_PROFILER
// Runs under SEH with no destructors: a foreign TEB/stack can disappear on
// exit. No heap, locks, logging, loader, DbgHelp or unwind-table lookup here.
void captureWindowsSuspended(WinProfileCapture& capture, HANDLE thread, const NT_TIB* tib,
    bool main, internal::RawProfileSample& raw) noexcept {
    capture.copied = 0;
    capture.context.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
    // This also waits for the asynchronous suspension to complete.
    if (!GetThreadContext(thread, &capture.context)) { raw.dropped = true; return; }
    __try {
        const uintptr_t rsp = capture.context.Rsp;
        const auto base = reinterpret_cast<uintptr_t>(static_cast<void* const volatile&>(tib->StackBase));
        const auto limit = reinterpret_cast<uintptr_t>(static_cast<void* const volatile&>(tib->StackLimit));
        // StackLimit excludes the guard page; read both current TIB bounds.
        const size_t bytes = internal::profile_win::copyBytes(rsp, limit, base);
        if (!internal::profile_win::copyFits(bytes, capture.copy.size(), internal::winProfileCopySlack)) {
            capture.requiredCopy = std::max(capture.requiredCopy,
                internal::profile_win::copyCapacity(bytes, internal::winProfileCopySlack));
            raw.dropped = true; return;
        }
        std::memcpy(capture.copy.data(), reinterpret_cast<const void*>(rsp), bytes);
        capture.copied = bytes;
        capture.rsp = rsp;
        if (capture.context.Rip) raw.addresses[raw.count++] = capture.context.Rip;
        if (!main) return; // Never borrow the main scope/ambient slot for workers.
        const auto* scope = internal::currentProfileScope().load(std::memory_order_acquire);
        if (!scope) scope = internal::profileAmbientSlot.load(std::memory_order_acquire);
        if (scope && (scope == &internal::profileAmbientScope ||
            internal::profileStackContains(reinterpret_cast<uintptr_t>(scope), sizeof(*scope), rsp, base))) {
            raw.scoped = true;
            raw.id = scope->instanceId;
            raw.type = scope->type;
            raw.phase = scope->phase;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { raw.dropped = true; }
}

std::string narrowProfileText(const wchar_t* text, size_t length) {
    if (!length) return {};
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, text, static_cast<int>(length), nullptr, 0, nullptr, nullptr);
    std::string out(bytes > 0 ? bytes : 0, '\0');
    if (bytes > 0) WideCharToMultiByte(CP_UTF8, 0, text, static_cast<int>(length), out.data(), bytes, nullptr, nullptr);
    return out;
}

// All NT entry points and private ABI types stay in this Windows-only adapter.
// SystemProcessInformation x64 header/thread offsets live in the tested parser.
struct WinProfileNt {
    using SystemFn = LONG(NTAPI*)(ULONG, void*, ULONG, ULONG*);
    using ThreadFn = LONG(NTAPI*)(HANDLE, ULONG, void*, ULONG, ULONG*);
    using DescriptionFn = HRESULT(WINAPI*)(HANDLE, PWSTR*);
    struct BasicThread { LONG status; void* teb; HANDLE process, thread; ULONG_PTR affinity; LONG priority, basePriority; };
    static_assert(sizeof(BasicThread) == 48 && offsetof(BasicThread, teb) == 8);
    SystemFn system = nullptr;
    ThreadFn information = nullptr;
    DescriptionFn description = nullptr;
    std::vector<uint8_t> buffer;
    bool available = true;
    WinProfileNt() {
        const auto nt = GetModuleHandleW(L"ntdll.dll");
        const auto kernel = GetModuleHandleW(L"kernel32.dll");
        if (nt) {
            system = reinterpret_cast<SystemFn>(GetProcAddress(nt, "NtQuerySystemInformation"));
            information = reinterpret_cast<ThreadFn>(GetProcAddress(nt, "NtQueryInformationThread"));
        }
        if (kernel) description = reinterpret_cast<DescriptionFn>(GetProcAddress(kernel, "GetThreadDescription"));
    }
    void disable() {
        if (available) logWarning("Profiler") << "Windows NT thread-discovery adapter unavailable; profiling main only";
        available = false;
    }
    bool snapshot(std::span<const uint8_t>& rows) {
        rows = {};
        if (!available) return false;
        if (!system || !information) { disable(); return false; }
        if (buffer.empty()) buffer.resize(64 * 1024);
        for (;;) {
            ULONG used = 0;
            internal::profileWindowsNtQueries.fetch_add(1, std::memory_order_relaxed);
            const LONG status = system(5, buffer.data(), static_cast<ULONG>(buffer.size()), &used);
            if (status == static_cast<LONG>(0xc0000004UL)) { // STATUS_INFO_LENGTH_MISMATCH
                const size_t wanted = std::max(size_t(used), buffer.size() + buffer.size() / 2);
                // Bound (NT API length): snapshot byte lengths must fit ULONG before resizing/casting.
                if (wanted > std::numeric_limits<ULONG>::max()) { disable(); return false; }
                buffer.resize(wanted); // Sampler only, outside suspension.
                continue;
            }
            if (status < 0 || used > buffer.size() ||
                !internal::profile_win::processThreads({buffer.data(), used}, GetCurrentProcessId(), rows)) {
                disable(); return false;
            }
            return true;
        }
    }
    const NT_TIB* tib(HANDLE handle) const noexcept {
        BasicThread basic{};
        ULONG used = 0;
        return information(handle, 0, &basic, sizeof(basic), &used) >= 0 && used >= sizeof(basic)
            ? static_cast<const NT_TIB*>(basic.teb) : nullptr;
    }
    std::string name(HANDLE handle) const {
        PWSTR text = nullptr;
        if (!description || FAILED(description(handle, &text)) || !text) return {};
        struct FreeText { PWSTR text; ~FreeText() { LocalFree(text); } } freeText{text};
        return narrowProfileText(text, wcslen(text));
    }
};
struct WinProfileThread {
    HANDLE handle = nullptr;
    const NT_TIB* tib = nullptr;
    uint64_t native = 0, created = 0, incarnation = 0, id = 0;
    internal::profile_win::CycleCheck cycles;
    std::pair<double, double> lastCpu{}; // Latest successful tick read, published at discovery cadence.
    WinProfileThread() = default;
    WinProfileThread(const WinProfileThread&) = delete;
    WinProfileThread& operator=(const WinProfileThread&) = delete;
    WinProfileThread(WinProfileThread&& other) noexcept { swap(other); }
    ~WinProfileThread() { if (handle) CloseHandle(handle); }
    void swap(WinProfileThread& other) noexcept {
        std::swap(handle, other.handle); std::swap(tib, other.tib);
        std::swap(native, other.native); std::swap(created, other.created);
        std::swap(incarnation, other.incarnation); std::swap(id, other.id);
        std::swap(cycles, other.cycles); std::swap(lastCpu, other.lastCpu);
    }
};
// Foreign TEB metadata reads are guarded even outside suspension. A retained
// handle pins the thread object, but does not keep an exited thread's TEB alive.
size_t windowsStackReservation(const NT_TIB* tib) noexcept {
    __try {
        const auto base = reinterpret_cast<uintptr_t>(static_cast<void* const volatile&>(tib->StackBase));
        const auto limit = static_cast<void* const volatile&>(tib->StackLimit);
        MEMORY_BASIC_INFORMATION region{};
        if (VirtualQuery(limit, &region, sizeof(region)) && region.AllocationBase &&
            reinterpret_cast<uintptr_t>(region.AllocationBase) < base)
            return internal::profile_win::copyCapacity(base - reinterpret_cast<uintptr_t>(region.AllocationBase),
                internal::winProfileCopySlack);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return 0;
}
// QueryThreadCycleTime uses TSC-based accounting on current Windows x64.
// Calibrate once on the sampler, before its first observation or capture.
double windowsProfileSecondsPerCycle() {
    LARGE_INTEGER frequency{}, begin{}, end{};
    if (!QueryPerformanceFrequency(&frequency) || !QueryPerformanceCounter(&begin))
        throw std::runtime_error("Windows profiler TSC calibration failed");
    _mm_lfence();
    const auto first = __rdtsc();
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
    _mm_lfence();
    const auto last = __rdtsc();
    if (!QueryPerformanceCounter(&end) || frequency.QuadPart <= 0 ||
        end.QuadPart <= begin.QuadPart || last <= first)
        throw std::runtime_error("Windows profiler TSC calibration failed");
    return (double(end.QuadPart - begin.QuadPart) / frequency.QuadPart) / double(last - first);
}
void publishWindowsProfileCpu(ProfilerState& state, HANDLE handle, uint64_t id, double secondsPerCycle) {
    ULONG64 cycles = 0;
    if (QueryThreadCycleTime(handle, &cycles))
        publishProfileCpu(state, id, profileNow(), cycles * secondsPerCycle);
}
void discoverWindowsProfileThreads(ProfilerState& state, WinProfileNt& nt,
    std::span<const uint8_t> rows, std::vector<WinProfileThread>& current, uint64_t& nextIncarnation,
    double secondsPerCycle) {
    std::vector<WinProfileThread> next;
    next.reserve(rows.size() / internal::profile_win::threadBytes);
    size_t capacity = state.win.copy.size();
    const DWORD sampler = GetCurrentThreadId(), main = GetThreadId(state.win.thread);
    for (size_t i = 0; i < rows.size() / internal::profile_win::threadBytes; ++i) {
        const auto identity = internal::profile_win::thread(rows, i);
        // Bound (OpenThread identity): native IDs must fit the DWORD API argument.
        if (identity.tid == sampler || identity.tid > MAXDWORD) continue;
        if (identity.tid == main) {
            auto name = nt.name(state.win.thread);
            std::lock_guard lock(state.mutex);
            state.mainThread.name = std::move(name);
            continue;
        }
        WinProfileThread target;
        const auto previous = std::find_if(current.begin(), current.end(), [&](const auto& old) {
            return old.native == identity.tid && old.created == identity.created &&
                WaitForSingleObject(old.handle, 0) == WAIT_TIMEOUT;
        });
        if (previous != current.end()) target.swap(*previous);
        else {
            target.handle = OpenThread(THREAD_QUERY_INFORMATION | THREAD_GET_CONTEXT |
                THREAD_SUSPEND_RESUME | SYNCHRONIZE, FALSE, static_cast<DWORD>(identity.tid));
            if (!target.handle) continue;
            FILETIME created{}, exited{}, kernel{}, user{};
            if (!GetThreadTimes(target.handle, &created, &exited, &kernel, &user) ||
                ((uint64_t(created.dwHighDateTime) << 32) | created.dwLowDateTime) != identity.created ||
                WaitForSingleObject(target.handle, 0) != WAIT_TIMEOUT) continue;
            target.native = identity.tid; target.created = identity.created;
            target.incarnation = nextIncarnation++;
            target.tib = nt.tib(target.handle);
            if (!target.tib) continue;
        }
        capacity = std::max(capacity, windowsStackReservation(target.tib));
        target.id = internal::registerProfileThread(target.native, target.incarnation, nt.name(target.handle));
        if (target.lastCpu.first)
            publishProfileCpu(state, target.id, target.lastCpu.first, target.lastCpu.second);
        else publishWindowsProfileCpu(state, target.handle, target.id, secondsPerCycle);
        next.push_back(std::move(target));
    }
    if (capacity > state.win.copy.size()) state.win.copy.assign(capacity, 0); // Pre-touch before suspension.
    for (const auto& old : current)
        if (old.handle) publishProfileCpu(state, old.id, old.lastCpu.first, old.lastCpu.second, false);
    current.swap(next); // Close old/exited handles outside suspension and store lock.
}
bool windowsProfileThreadRunning(WinProfileThread& target, double secondsPerCycle) noexcept {
    if (WaitForSingleObject(target.handle, 0) != WAIT_TIMEOUT) return false;
    return target.cycles.running([&](uint64_t& value) noexcept {
        ULONG64 cycles = 0;
        if (!QueryThreadCycleTime(target.handle, &cycles)) return false;
        value = cycles;
        target.lastCpu = {profileNow(), cycles * secondsPerCycle};
        return true;
    });
}

struct WinImageHeader { DWORD timestamp = 0, size = 0; bool valid = false; };
// The module may unload concurrently; SEH turns a stale read into "no header".
WinImageHeader readWindowsImageHeader(uintptr_t base) noexcept {
    WinImageHeader result;
    __try {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0) return result;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return result;
        result.timestamp = nt->FileHeader.TimeDateStamp;
        result.size = nt->OptionalHeader.SizeOfImage;
        result.valid = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { result.valid = false; }
    return result;
}

// Primary function start for an address: follows chained unwind info so split
// function fragments map to the function that owns them. 0 without unwind data.
uintptr_t windowsFunctionStart(uintptr_t address, uintptr_t& imageBase) noexcept {
    uintptr_t start = 0;
    __try {
        DWORD64 base = 0;
        const RUNTIME_FUNCTION* function = RtlLookupFunctionEntry(address, &base, nullptr);
        // Bound (corrupt or cyclic unwind data): MSVC emits one chain link per split fragment.
        for (int depth = 0; function && depth < 32; ++depth) {
            const auto* info = reinterpret_cast<const uint8_t*>(base + function->UnwindData);
            if (!((info[0] >> 3) & UNW_FLAG_CHAININFO)) break;
            const size_t codes = (static_cast<size_t>(info[2]) + 1) & ~size_t(1);
            function = reinterpret_cast<const RUNTIME_FUNCTION*>(info + 4 + codes * 2);
        }
        if (function) { start = base + function->BeginAddress; imageBase = base; }
    } __except (EXCEPTION_EXECUTE_HANDLER) { start = 0; }
    return start;
}

bool initializeWindowsSymbols(WinProfileSymbolizer& dbg) {
    if (dbg.ready) return true;
    if (!dbg.library) dbg.library = LoadLibraryExW(L"dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dbg.library) return false;
    auto load = [&](auto& fn, const char* name) {
        fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(GetProcAddress(dbg.library, name));
        return fn != nullptr;
    };
    if (!load(dbg.initialize, "SymInitializeW") || !load(dbg.cleanup, "SymCleanup") ||
        !load(dbg.setOptions, "SymSetOptions") || !load(dbg.getOptions, "SymGetOptions") ||
        !load(dbg.loadModule, "SymLoadModuleExW") || !load(dbg.unloadModule, "SymUnloadModule64") ||
        !load(dbg.moduleInfo, "SymGetModuleInfoW64") || !load(dbg.fromAddr, "SymFromAddrW")) return false;
    load(dbg.undecorate, "UnDecorateSymbolName"); // Optional: ILT names fall back to stub offsets.
    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(), &dbg.process,
            PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, 0)) { dbg.process = nullptr; return false; }
    // Local symbols only: no symbol server, no _NT_SYMBOL_PATH. No SYMOPT_EXACT_SYMBOLS:
    // it also disables the export-table fallback, leaving system DLL waits unnamed.
    // Mismatched PDBs are still rejected by the module checks in windowsModule().
    // Options are process-wide in DbgHelp; restored at cleanup.
    dbg.previousOptions = dbg.getOptions();
    // No SYMOPT_UNDNAME: it also rewrites ILT thunk names and drops their
    // closing parenthesis. Names are undecorated per row with UnDecorateSymbolName.
    dbg.setOptions(SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS |
        SYMOPT_IGNORE_NT_SYMPATH | SYMOPT_IGNORE_CVREC | SYMOPT_DISABLE_SYMSRV_AUTODETECTION);
    // Bound (path buffer): longer executable paths fall back to the current directory.
    wchar_t exe[MAX_PATH * 2];
    const DWORD length = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
    std::wstring searchPath = length && length < std::size(exe) ? std::wstring(exe, length) : std::wstring();
    if (const auto slash = searchPath.find_last_of(L"\\/"); slash != std::wstring::npos) searchPath.resize(slash);
    else searchPath.clear();
    if (searchPath.empty()) searchPath = L".";
    if (!dbg.initialize(dbg.process, searchPath.c_str(), FALSE)) {
        dbg.setOptions(dbg.previousOptions);
        CloseHandle(dbg.process); dbg.process = nullptr;
        return false;
    }
    dbg.ready = true;
    return true;
}

void releaseWindowsSymbols(WinProfileSymbolizer& dbg) noexcept {
    if (dbg.ready) {
        dbg.cleanup(dbg.process);
        dbg.setOptions(dbg.previousOptions);
        dbg.ready = false;
    }
    if (dbg.process) { CloseHandle(dbg.process); dbg.process = nullptr; }
    dbg.modules.clear();
    // The library stays loaded for the process lifetime; FreeLibrary is not needed.
}

const WinProfileSymbolizer::Module* windowsModule(WinProfileSymbolizer& dbg, uintptr_t base) {
    const auto header = readWindowsImageHeader(base);
    if (!header.valid) return nullptr;
    auto it = dbg.modules.find(base);
    if (it != dbg.modules.end() && it->second.timestamp == header.timestamp && it->second.size == header.size)
        return &it->second;
    // A new image at a reused base (hot reload): replace the stale registration.
    if (it != dbg.modules.end()) {
        if (dbg.ready && it->second.symbols) dbg.unloadModule(dbg.process, base);
        dbg.modules.erase(it);
    }
    WinProfileSymbolizer::Module module;
    module.timestamp = header.timestamp;
    module.size = header.size;
    // Bound (path buffer): a longer module path keeps an empty name and no symbols.
    wchar_t path[MAX_PATH * 2];
    const DWORD length = GetModuleFileNameW(reinterpret_cast<HMODULE>(base), path, static_cast<DWORD>(std::size(path)));
    if (length && length < std::size(path)) module.path = narrowProfileText(path, length);
    if (dbg.ready && length && length < std::size(path) &&
        dbg.loadModule(dbg.process, nullptr, path, nullptr, base, header.size, nullptr, 0)) {
        IMAGEHLP_MODULEW64 info{};
        info.SizeOfStruct = sizeof(info);
        // DbgHelp reads the file on disk; reject it if that is no longer the mapped image.
        module.symbols = dbg.moduleInfo(dbg.process, base, &info) && info.TimeDateStamp == header.timestamp &&
            info.ImageSize == header.size && !info.PdbUnmatched && !info.DbgUnmatched &&
            (info.SymType == SymPdb || info.SymType == SymExport);
        if (!module.symbols) dbg.unloadModule(dbg.process, base);
    }
    return &dbg.modules.emplace(base, std::move(module)).first->second;
}

// Sampler thread only, before the store lock (DbgHelp and the loader may lock).
internal::ProfileResolvedFunction resolveProfileFunction(uintptr_t lookup, internal::ProfileSymbols&, const ProfilerState& state) {
    auto& dbg = state.dbghelp;
    uintptr_t base = 0;
    const uintptr_t start = windowsFunctionStart(lookup, base);
    if (!base) {
        HMODULE handle = nullptr;
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(lookup), &handle)) base = reinterpret_cast<uintptr_t>(handle);
    }
    if (!base) return {{"[unresolved]", {}, "", 0, 0, 0}, false};
    const auto* module = windowsModule(dbg, base);
    if (!module) return {{"[unresolved]", {}, "", 0, 0, 0}, false};
    std::string symbol;
    uintptr_t symbolAddress = 0;
    if (module->symbols) {
        // Bound (symbol name): longer names are truncated by DbgHelp.
        alignas(SYMBOL_INFOW) uint8_t buffer[sizeof(SYMBOL_INFOW) + 512 * sizeof(wchar_t)]{};
        auto* info = reinterpret_cast<SYMBOL_INFOW*>(buffer);
        info->SizeOfStruct = sizeof(SYMBOL_INFOW);
        info->MaxNameLen = 512;
        DWORD64 displacement = 0;
        if (dbg.fromAddr(dbg.process, lookup, &displacement, info) && info->NameLen) {
            symbol = narrowProfileText(info->Name, std::min<size_t>(info->NameLen, info->MaxNameLen));
            symbolAddress = static_cast<uintptr_t>(info->Address);
            // PDB private and extern "C" names are already plain: keep the input when
            // undecoration is unavailable, fails or returns it unchanged.
            const auto undecorate = [&](std::string name) {
                if (dbg.undecorate) {
                    // Reuse the existing DbgHelp symbol-name buffer and its bound.
                    auto* text = reinterpret_cast<char*>(buffer);
                    const DWORD length = dbg.undecorate(name.c_str(), text,
                        static_cast<DWORD>(sizeof(buffer)), UNDNAME_NAME_ONLY | UNDNAME_NO_PTR64);
                    if (length) name.assign(text, length);
                }
                return name;
            };
            if (symbol.starts_with("ILT+") || symbol.starts_with("@ILT+")) {
                // Keep the thunk start as row identity, never the target function.
                auto row = internal::nameProfileFunction(symbolAddress, module->path, base, "", 0, true);
                if (const auto target = internal::parseProfileIltTarget(symbol))
                    row.name = "[stub] " + undecorate(std::string(*target));
                return row;
            }
            symbol = undecorate(std::move(symbol));
        }
    }
    // The unwind-table start rejects a nearest-export guess for internal functions.
    const uintptr_t starts[1] = {start};
    return internal::nameProfileFunction(lookup, module->path, base, symbol, symbolAddress, false,
        start ? std::span<const uintptr_t>(starts) : std::span<const uintptr_t>{});
}

bool prepareWindowsCapture(WinProfileCapture& capture) {
    auto fail = [](const char* message) { logWarning("Profiler") << message; return false; };
    // A restart after a failed resume is allowed; its warning was already delivered.
    capture.resumeFailed = false;
    if (capture.thread) { CloseHandle(capture.thread); capture.thread = nullptr; }
    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &capture.thread,
            THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0)) {
        capture.thread = nullptr;
        return fail("could not open the Windows main thread for profiling");
    }
    capture.tib = reinterpret_cast<const NT_TIB*>(NtCurrentTeb());
    capture.stackBase = reinterpret_cast<uintptr_t>(capture.tib->StackBase);
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(capture.tib->StackLimit, &region, sizeof(region)) || !region.AllocationBase ||
        reinterpret_cast<uintptr_t>(region.AllocationBase) >= capture.stackBase)
        return fail("could not query the Windows main stack range");
    const size_t reserve = capture.stackBase - reinterpret_cast<uintptr_t>(region.AllocationBase);
    if (capture.copy.size() != reserve + internal::winProfileCopySlack) {
        try { capture.copy.assign(reserve + internal::winProfileCopySlack, 0); }
        catch (...) { capture.copy.clear(); return fail("could not allocate the Windows profiler stack copy"); }
    }
    if (!capture.stop) capture.stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!capture.stop || !ResetEvent(capture.stop)) return fail("could not create the Windows profiler stop event");
    capture.copied = capture.requiredCopy = 0;
    return true;
}
#endif

#if TC_NATIVE_PROFILER
#if TC_MACH_PROFILER
// Mach discovery is cheap and new pthreads report their stack bounds at once,
// so short-lived workers get full stacks; Linux and Windows keep ~100 ms.
constexpr auto machDiscoveryInterval = std::chrono::milliseconds(10);
#endif
void runProfileSampler(ProfilerState& state, const char*& stage) {
#if TC_MACH_PROFILER
    // It holds other threads suspended, so descheduling here stretches their pauses (seen up to 4.4 ms).
    if (pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0) != 0)
        warnProfileSampler("macOS sampler QoS request failed; sampling continues");
#endif
    setCurrentThreadName(internal::profileSamplerName);
    // Private to this sampler lifetime. Reset can discard store indices while
    // parsing proceeds; only fresh indices are published under the store lock.
    internal::ProfileSymbols resolvedSymbols;
    size_t resolvedBytes = 0;
#if TC_MACH_PROFILER
    ProfileImageRanges imageRanges{state.executable, state.stubs};
    uint64_t rangesEpoch = 0;
    MachProfileSamplerPort samplerPort;
    MachProfileDiscovery machThreads;
    // Preallocated and faulted in before the first suspension. The measured
    // 52-frame worker spans 14.25 KiB; 32 KiB leaves room for larger frames.
    MachProfileStackCopy stackCopy;
    uint64_t nextIncarnation = 1;
    size_t rotation = 0;
    auto nextDiscovery = Clock::now();
#elif TC_LINUX_PROFILER
    std::vector<LinuxProfileTarget*> linuxThreads;
    std::vector<internal::ProfileCodeRange> mappings;
    uint64_t nextIncarnation = 1;
    size_t rotation = 0;
    auto nextDiscovery = Clock::now();
    for (auto* t = linuxCapture->main.next.load(); t; t = t->next.load()) t->observed = false;
    auto& imageRanges = linuxCapture->samplerExecutable;
    imageRanges = linuxCapture->executable;
    // Every outstanding request owns its own immutable range snapshot.
    uint64_t rangesEpoch = 0;
#endif
    uint64_t randomState = static_cast<uint64_t>(Clock::now().time_since_epoch().count());
    const double baseSeconds = 1 / state.hz;
    const auto interval = [&] {
        return std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double>(internal::drawProfileInterval(randomState, baseSeconds)));
    };
#if TC_WIN_PROFILER
    const double secondsPerCycle = windowsProfileSecondsPerCycle();
    internal::profileWindowsSecondsPerCycleForTest.store(secondsPerCycle);
    WinProfileNt nt;
    std::vector<WinProfileThread> winThreads;
    uint64_t nextIncarnation = 1;
    size_t rotation = 0;
    auto nextDiscovery = Clock::now();
    // DbgHelp lives on this thread only; failure leaves module+offset names.
    if (!initializeWindowsSymbols(state.dbghelp))
        logWarning("Profiler") << "DbgHelp unavailable; Windows profile uses module offsets";
    struct ReleaseSymbols {
        ProfilerState& state;
        // No store lock: DbgHelp is sampler-thread-only. After a failed resume
        // the main thread may hold the loader lock, so leave DbgHelp alone.
        ~ReleaseSymbols() { if (!state.win.resumeFailed) releaseWindowsSymbols(state.dbghelp); }
    } releaseSymbols{state};
    // Condition variable waits have 15.6 ms granularity on Windows, which caps
    // sampling near 64 Hz. Falls back to a default timer before Windows 10 1803.
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!timer) timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);
    struct CloseTimer { HANDLE handle; ~CloseTimer() { if (handle) CloseHandle(handle); } } closeTimer{timer};
#endif
    // Called before capture and again after resume, outside the store lock.
    // A capture before dlclose may still resolve against replacement/missing code.
    const auto refreshImages = [&] {
        const bool changed = resolvedSymbols.refreshImages();
        if (changed) resolvedBytes = internal::profileSymbolStorageBytes(resolvedSymbols);
#if TC_MACH_PROFILER
        (void)changed;
        if (rangesEpoch != resolvedSymbols.imageEpoch) {
            collectProfileImageRanges(imageRanges);
            rangesEpoch = resolvedSymbols.imageEpoch;
        }
#elif TC_LINUX_PROFILER
        (void)changed;
        if (rangesEpoch != resolvedSymbols.imageEpoch) {
            collectLinuxProfileImageRanges(imageRanges);
            rangesEpoch = resolvedSymbols.imageEpoch;
        }
#elif TC_WIN_PROFILER
        if (changed) {
            for (const auto& [base, module] : state.dbghelp.modules)
                if (state.dbghelp.ready && module.symbols) state.dbghelp.unloadModule(state.dbghelp.process, base);
            state.dbghelp.modules.clear();
        }
#endif
    };
#if TC_MACH_PROFILER
    stage = "sampler stopped during Mach thread discovery";
    if (auto hook = internal::profileSamplerDiscoveryForTest.exchange(nullptr)) hook();
    discoverMachProfileThreads(state, samplerPort.port, machThreads, nextIncarnation);
    nextDiscovery = Clock::now() + machDiscoveryInterval;
#endif
#if TC_LINUX_PROFILER
    stage = "sampler stopped during Linux thread discovery";
    if (auto hook = internal::profileSamplerDiscoveryForTest.exchange(nullptr)) hook();
    discoverLinuxProfileThreads(state, linuxThreads, nextIncarnation, mappings);
    nextDiscovery = Clock::now() + std::chrono::milliseconds(100);
#endif
#if TC_WIN_PROFILER
    {
        stage = "sampler stopped during Windows thread discovery";
        if (auto hook = internal::profileSamplerDiscoveryForTest.exchange(nullptr)) hook();
        std::span<const uint8_t> rows;
        publishWindowsProfileCpu(state, state.win.thread, 0, secondsPerCycle);
        if (nt.snapshot(rows)) discoverWindowsProfileThreads(state, nt, rows, winThreads, nextIncarnation, secondsPerCycle);
        nextDiscovery = Clock::now() + std::chrono::milliseconds(100);
    }
#endif
    auto deadline = Clock::now() + interval();
    while (state.running.load()) {
        stage = "sampler stopped while waiting for the next tick";
#if TC_WIN_PROFILER
        if (timer) {
            const auto remaining = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - Clock::now()).count();
            if (remaining > 0) {
                LARGE_INTEGER due{};
                due.QuadPart = -std::max<long long>(1, remaining / 100); // Relative, 100 ns units.
                const HANDLE handles[2] = {state.win.stop, timer};
                if (!SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) ||
                    WaitForMultipleObjects(2, handles, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) {
                    if (!state.running.load()) break;
                    // Timer failure: fall back to the condition variable for this interval.
                    std::unique_lock lock(state.mutex);
                    if (state.wake.wait_until(lock, deadline, [&] { return !state.running.load(); })) break;
                }
            }
            if (!state.running.load()) break;
        } else
#endif
        {
            std::unique_lock lock(state.mutex);
            if (state.wake.wait_until(lock, deadline, [&] { return !state.running.load(); })) break;
        }
        stage = "sampler stopped during image refresh";
        refreshImages();
#if TC_MACH_PROFILER
        if (Clock::now() >= nextDiscovery) {
            stage = "sampler stopped during Mach thread discovery";
            if (auto hook = internal::profileSamplerDiscoveryForTest.exchange(nullptr)) hook();
            discoverMachProfileThreads(state, samplerPort.port, machThreads, nextIncarnation);
            nextDiscovery = Clock::now() + machDiscoveryInterval;
        }
        const size_t others = machThreads.threads.size();
        if (others) rotation %= others;
        // One shared tick: unconditional main first, then a rotating non-main
        // order. Never wait a new interval per target or catch up overdue ticks.
        for (size_t captureIndex = 0; captureIndex <= others && state.running.load(); ++captureIndex) {
        auto* other = captureIndex ? &machThreads.threads[(rotation + captureIndex - 1) % others] : nullptr;
        if (other && !machProfileThreadRunning(*other)) continue;
        const uint64_t selectedThread = other ? other->id : 0;
        const thread_t target = other ? other->port : state.target;
#elif TC_LINUX_PROFILER
        if (Clock::now() >= nextDiscovery) {
            stage = "sampler stopped during Linux thread discovery";
            if (auto hook = internal::profileSamplerDiscoveryForTest.exchange(nullptr)) hook();
            discoverLinuxProfileThreads(state, linuxThreads, nextIncarnation, mappings);
            nextDiscovery = Clock::now() + std::chrono::milliseconds(100);
        }
        const size_t others = linuxThreads.size();
        if (others) rotation %= others;
        const auto captureDeadline = Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(baseSeconds));
        for (size_t captureIndex = 0; captureIndex <= others && state.running.load(); ++captureIndex) {
        auto* other = captureIndex ? linuxThreads[(rotation + captureIndex - 1) % others] : nullptr;
        if (other) {
            const bool advanced = other->cpuClock.advanced();
            if (other->cpuClock.lastReadValid)
                other->lastCpu = {profileNow(), other->cpuClock.previous * 1e-9};
            if (!advanced) {
                other->statCounters->skipped.fetch_add(1, std::memory_order_relaxed);
                continue;
            }
            other->statCounters->performed.fetch_add(1, std::memory_order_relaxed);
            if (!linuxProfileThreadRunning(other->stat)) continue;
        }
        const uint64_t selectedThread = other ? other->id : 0;
#endif
#if TC_WIN_PROFILER
        {
            if (Clock::now() >= nextDiscovery) {
                stage = "sampler stopped during Windows thread discovery";
                std::span<const uint8_t> rows;
                // NT state is never used to decide whether a target is running.
                publishWindowsProfileCpu(state, state.win.thread, 0, secondsPerCycle);
                if (nt.snapshot(rows)) discoverWindowsProfileThreads(state, nt, rows, winThreads, nextIncarnation, secondsPerCycle);
                nextDiscovery = Clock::now() + std::chrono::milliseconds(100);
            }
            if (state.win.requiredCopy > state.win.copy.size())
                state.win.copy.assign(state.win.requiredCopy, 0);
        }
        const size_t others = nt.available ? winThreads.size() : 0;
        if (others) rotation %= others;
        for (size_t captureIndex = 0; captureIndex <= others && state.running.load(); ++captureIndex) {
        auto* other = captureIndex ? &winThreads[(rotation + captureIndex - 1) % others] : nullptr;
        if (other && !windowsProfileThreadRunning(*other, secondsPerCycle)) continue;
        const uint64_t selectedThread = other ? other->id : 0;
        const HANDLE target = other ? other->handle : state.win.thread;
#endif
        stage = "sampler stopped during capture";
        internal::ProfileCapturedSample sample;
        sample.time = profileNow();
        internal::RawProfileSample raw; // Initialized before suspension, no dynamic storage.
        uint64_t suspendNs = 0;
        bool resumed = false;
        const auto suspendBegin = Clock::now();
#if TC_MACH_PROFILER
        if (thread_suspend(target) == KERN_SUCCESS) {
            // No locks, allocation, logging, ObjC or symbolization in this window.
            captureSuspended(target, other ? other->stackBegin : state.stackBegin,
                other ? other->stackEnd : state.stackEnd, !other, raw, imageRanges, stackCopy);
            const auto resumeError = thread_resume(target);
            if (resumeError != KERN_SUCCESS && other && internal::profileMachThreadGone(target, resumeError)) {
                // A dead thread cannot hold locks or remain suspended. Keep this
                // tick's dropped sample, skip the stale target, refresh next tick.
                raw = {};
                raw.dropped = true;
                other->gone = true;
                nextDiscovery = Clock::time_point::min();
            } else if (resumeError != KERN_SUCCESS) {
                // Do not symbolize or take the store lock if resume failed:
                // the target may still own allocator/loader/store locks.
                // Local cache destruction still frees heap memory and can block
                // on the suspended target, leaving stopProfiling() waiting to join.
                state.resumeError.store(static_cast<uint32_t>(resumeError));
                state.deferredWarning.store("macOS sampler stopped: could not resume a target thread");
                markProfileSamplerStopped(state);
                return;
            }
            const auto suspendEnd = Clock::now(); // Target has resumed.
            resumed = resumeError == KERN_SUCCESS;
            suspendNs = std::chrono::duration_cast<std::chrono::nanoseconds>(suspendEnd - suspendBegin).count();
            if (other && resumed) {
                if (!raw.dropped && !raw.truncated)
                    internal::walkProfileStackImpl(raw, stackCopy.fp, stackCopy.fp,
                        stackCopy.fp + stackCopy.copied, stackCopy.lr, imageRanges.executable, stackCopy.bytes.data());
                if (auto hook = internal::profileMachSampleForTest.load()) hook(suspendNs, raw.count, raw.truncated);
            }
        } else raw.dropped = true;
#elif TC_WIN_PROFILER
        auto& capture = state.win;
        if (SuspendThread(target) != static_cast<DWORD>(-1)) {
            captureWindowsSuspended(capture, target, other ? other->tib : capture.tib, !other, raw);
            // ResumeThread on a thread that has already exited succeeds on Windows 11
            // (verified on device), and the stack copy is guarded by __try, so an exiting
            // thread needs no special case here: any failure is a real one.
            if (ResumeThread(target) == static_cast<DWORD>(-1)) {
                const DWORD resumeError = GetLastError();
                // The target may still own allocator/loader/store locks: no
                // symbolization, store lock or logging here; DbgHelp cleanup is skipped.
                // Local cache destruction still frees heap memory and can block
                // on the suspended target, leaving stopProfiling() waiting to join.
                capture.resumeFailed = true;
                state.resumeError.store(resumeError);
                state.deferredWarning.store("Windows sampler stopped: could not resume a target thread");
                markProfileSamplerStopped(state);
                return; // Skip the loop's final store-lock update as well.
            }
            const auto suspendEnd = Clock::now(); // Target has resumed.
            resumed = true;
            suspendNs = std::chrono::duration_cast<std::chrono::nanoseconds>(suspendEnd - suspendBegin).count();
            if (!raw.dropped && capture.copied)
                internal::unwindProfileStackCopy(raw, &capture.context, capture.copy.data(), capture.copied, capture.rsp);
            if (raw.count == 0) raw.dropped = true;
        } else raw.dropped = true;
#else
        captureLinux(other ? *other : linuxCapture->main, raw, captureDeadline,
            state.running, imageRanges, mappings);
        // A retained stat descriptor alone is not an incarnation-liveness check.
        if (other && !linuxProfileTargetAlive(*other)) continue;
        resumed = !raw.dropped;
        if (resumed) suspendNs = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - suspendBegin).count();
#endif
        try {
            refreshImages();
            sample.id = raw.id;
            sample.phase = raw.phase;
            sample.scoped = raw.scoped;
            sample.dropped = raw.dropped;
            sample.truncated = raw.truncated;
            const auto oldFunctions = resolvedSymbols.functions.size(), oldTypes = resolvedSymbols.types.size();
            const size_t resolvedType = resolvedSymbols.type(raw.type, internal::demangleTypeName);
            std::array<size_t, 256> resolvedFrames{};
            for (size_t i = 0; i < raw.count; ++i)
                resolvedFrames[i] = resolvedSymbols.function(raw.addresses[i], i != 0,
                    [&](uintptr_t lookup) { return resolveProfileFunction(lookup, resolvedSymbols,
#if TC_MACH_PROFILER
                        imageRanges
#else
                        state
#endif
                    ); });
            if (oldFunctions != resolvedSymbols.functions.size() || oldTypes != resolvedSymbols.types.size())
                resolvedBytes = internal::profileSymbolStorageBytes(resolvedSymbols);
            std::lock_guard lock(state.mutex);
            if (sample.time >= state.started) {
                if (resumed) {
                    ++state.stats.suspends;
                    state.stats.totalSuspendNs += suspendNs;
                    state.stats.maxSuspendNs = std::max(state.stats.maxSuspendNs, suspendNs);
#if TC_WIN_PROFILER
                    state.stats.maxStackCopyBytes = std::max(state.stats.maxStackCopyBytes, state.win.copied);
#endif
                }
                // Reset owns this same lock, so indices always match the tables.
                state.stats.symbolBytes = resolvedBytes;
                // Publish stable sampler indices, including across image epochs. The
                // store has no second raw-address cache to return a stale row.
                while (state.samplerFunctions.size() < resolvedSymbols.functions.size()) {
                    const auto index = state.samplerFunctions.size();
                    const auto sharedIndex = state.symbols.functions.size();
                    state.symbols.functions.push_back(resolvedSymbols.functions[index]);
                    try { state.symbols.entrySymbols.push_back(resolvedSymbols.entrySymbols[index]); }
                    catch (...) { state.symbols.functions.pop_back(); throw; }
                    try { state.samplerFunctions.push_back(sharedIndex); }
                    catch (...) { state.symbols.entrySymbols.pop_back(); state.symbols.functions.pop_back(); throw; }
                    state.symbols.accountFunction(sharedIndex);
                }
                while (state.symbols.types.size() < resolvedSymbols.types.size()) {
                    state.symbols.types.push_back(resolvedSymbols.types[state.symbols.types.size()]);
                    state.symbols.accountType(state.symbols.types.size() - 1);
                }
                sample.type = resolvedType;
                sample.frames.reserve(raw.count);
                for (size_t i = 0; i < raw.count; ++i) sample.frames.push_back(state.samplerFunctions[resolvedFrames[i]]);
                internal::dropProfileLinkRegister(sample, raw, state.symbols);
#if TC_MACH_PROFILER || TC_LINUX_PROFILER || TC_WIN_PROFILER
                auto& row = selectedThread ? state.threads.at(selectedThread) : state.mainThread;
                if (selectedThread) {
                    sample.id = 0; sample.type = internal::ProfileSymbols::noType;
                    sample.phase = ProfilePhase::Count; sample.scoped = false; sample.retired = false;
                }
                storeThreadSample(row, state.stacks, state.symbols, std::move(sample));
#else
                storeThreadSample(state.mainThread, state.stacks, state.symbols, std::move(sample));
#endif
            }
            state.expireSamples(profileNow() - state.window);
        } catch (...) {
            try { throw; }
            catch (const std::exception& e) { warnProfileSampler("sample dropped during symbolization/store", e.what()); }
            catch (...) { warnProfileSampler("sample dropped during symbolization/store: unknown exception"); }
            try {
                internal::ProfileSample missed;
                missed.time = sample.time;
                missed.dropped = true;
                std::lock_guard lock(state.mutex);
                state.expireSamples(profileNow() - state.window);
                if (missed.time >= state.started) {
#if TC_MACH_PROFILER || TC_LINUX_PROFILER || TC_WIN_PROFILER
                    auto& row = selectedThread ? state.threads.at(selectedThread) : state.mainThread;
                    row.samples.push_back(std::move(missed));
#else
                    state.mainThread.samples.push_back(std::move(missed));
#endif
                }
            } catch (const std::exception& e) { warnProfileSampler("could not store dropped sample", e.what()); }
            catch (...) { warnProfileSampler("could not store dropped sample: unknown exception"); }
        }
#if TC_MACH_PROFILER || TC_LINUX_PROFILER || TC_WIN_PROFILER
        }
        if (others) rotation = (rotation + 1) % others;
#endif
        // All backends keep cadence through small overruns. A long stall drops
        // the backlog rather than suspending repeatedly to catch up.
        deadline = internal::nextProfileDeadline(deadline, Clock::now(), interval());
    }
    stage = "sampler stopped during final store update";
    std::lock_guard lock(state.mutex);
    state.stats.symbolBytes = 0; // The sampler-owned cache is about to be freed.
}
void sampleMainThread(ProfilerState& state) noexcept {
    const char* stage = "sampler stopped during initialization";
    try { runProfileSampler(state, stage); }
    catch (const std::exception& e) {
        markProfileSamplerStopped(state);
        warnProfileSampler(stage, e.what());
    } catch (...) {
        markProfileSamplerStopped(state);
        warnProfileSampler(stage, "unknown exception");
    }
}
#endif
} // namespace

namespace internal {
#if TC_MACH_PROFILER
bool profileMachThreadGone(uint32_t port, int resumeError) noexcept {
    const auto goneError = [](kern_return_t error) {
        return error == KERN_TERMINATED || error == MACH_SEND_INVALID_DEST;
    };
    // A thread that exits during thread_resume can also kill the port mid-RPC
    // (MIG_SERVER_DIED), and one already in kernel teardown answers KERN_FAILURE.
    // Each of these only allows the thread_info check below.
    if (!goneError(resumeError) && resumeError != KERN_INVALID_ARGUMENT &&
        resumeError != MIG_SERVER_DIED && resumeError != KERN_FAILURE) return false;
    // Teardown can outlast the failed resume by a few milliseconds, with thread_info
    // still answering. A thread in teardown never returns to user code, so waiting
    // here is safe; only a thread that stays alive is treated as a real failure.
    for (int attempt = 0; attempt < 250; ++attempt) { // about 50 ms
        thread_basic_info_data_t info{};
        mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
        const auto error = thread_info(port, THREAD_BASIC_INFO, reinterpret_cast<thread_info_t>(&info), &count);
        if (goneError(error)) return true;
        // This is a retained, previously suspended thread right, so its name
        // cannot be reused for another object. With the valid BASIC_INFO flavor
        // and count above, XNU returns INVALID_ARGUMENT only when it cannot convert
        // the port to a thread (thread_info / thread_info_internal in XNU).
        // Observed on macOS 26: even after pthread_join, the defunct port can still
        // report SEND rather than DEAD_NAME. Requiring DEAD_NAME loses this race.
        if (error == KERN_INVALID_ARGUMENT) {
            mach_port_type_t type = 0;
            return mach_port_type(mach_task_self(), port, &type) == KERN_SUCCESS &&
                (type & (MACH_PORT_TYPE_SEND | MACH_PORT_TYPE_DEAD_NAME));
        }
        // The thread can also die during this thread_info RPC: ask again.
        if (error != KERN_SUCCESS && error != MIG_SERVER_DIED) return false;
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    return false;
}
#endif
#if TC_LINUX_PROFILER
bool profileLinuxThreadRunning(int fd) noexcept { return linuxProfileThreadRunning(fd); }
void ProfileLinuxCpuClock::bind(int tid) noexcept {
    // MAKE_THREAD_CPUCLOCK(tid, CPUCLOCK_SCHED); unsigned shift avoids UB.
    clockId = static_cast<clockid_t>((~static_cast<unsigned>(tid) << 3) | 6U);
    previous = 0;
    observed = false;
    active = true;
}
bool ProfileLinuxCpuClock::observe(bool success, uint64_t value) noexcept {
    if (!active) return false;
    if (!success) return true; // Conservative: stat still decides on errors.
    const bool changed = !observed || value != previous;
    previous = value;
    observed = true;
    return changed;
}
bool ProfileLinuxCpuClock::advanced() noexcept {
    lastReadValid = false;
    if (!active) return false; // Retired incarnations never issue a clock read.
    timespec value{};
    const bool success = clock_gettime(clockId, &value) == 0;
    lastReadValid = success;
    return observe(success, static_cast<uint64_t>(value.tv_sec) * 1000000000 + value.tv_nsec);
}
std::vector<ProfileCodeRange> parseLinuxProfileMappings(std::istream& input) {
    std::vector<ProfileCodeRange> next;
    std::string line;
    while (std::getline(input, line)) {
        std::istringstream row(line);
        uintptr_t begin = 0, end = 0;
        char dash = 0;
        std::string permissions;
        if (row >> std::hex >> begin >> dash >> end >> permissions && dash == '-' &&
            !permissions.empty() && permissions[0] == 'r' && begin < end) next.push_back({begin, end});
    }
    return next;
}
#endif
size_t profileStringBytes(const std::string& text) {
    // Inline string storage is already included in its containing object.
    const auto data = reinterpret_cast<uintptr_t>(text.data());
    const auto object = reinterpret_cast<uintptr_t>(&text);
    return data >= object && data < object + sizeof(text) ? 0 : text.capacity() + 1;
}
namespace {
template<class Map> size_t profileMapBytes(const Map& map) {
    // Values and bucket capacity; implementation-specific node/allocator overhead excluded.
    return map.size() * sizeof(typename Map::value_type) + map.bucket_count() * sizeof(void*);
}
}
size_t recountProfileSymbolStorageBytes(const ProfileSymbols& symbols) {
    size_t bytes = symbols.functions.capacity() * sizeof(ProfileFunction)
        + symbols.types.capacity() * sizeof(std::string)
        + profileMapBytes(symbols.lookups) + profileMapBytes(symbols.typeLookups);
    for (const auto& fn : symbols.functions)
        bytes += profileStringBytes(fn.name) + profileStringBytes(fn.module);
    bytes += symbols.entrySymbols.capacity() * sizeof(std::shared_ptr<const std::string>);
    for (const auto& entry : symbols.entrySymbols) if (entry) bytes += sizeof(std::string) + profileStringBytes(*entry);
    for (const auto& type : symbols.types) bytes += profileStringBytes(type);
#if TC_LINUX_PROFILER
    bytes += profileMapBytes(symbols.elfImages);
    for (const auto& [base, image] : symbols.elfImages) {
        bytes += image.symbols.capacity() * sizeof(ProfileElfSymbol);
        bytes += image.starts.capacity() * sizeof(uintptr_t);
        bytes += image.plt.capacity() * sizeof(ProfileElfPlt);
        bytes += image.pltNames.capacity() * sizeof(std::string);
        for (const auto& name : image.pltNames) bytes += profileStringBytes(name);
        for (const auto& plt : image.plt) bytes += plt.targets.capacity() * sizeof(size_t);
        for (const auto& symbol : image.symbols) bytes += profileStringBytes(symbol.name);
    }
#endif
#if TC_MACH_PROFILER
    bytes += profileMapBytes(symbols.machImages);
    for (const auto& [base, image] : symbols.machImages)
        bytes += image.starts.capacity() * sizeof(uintptr_t);
#endif
    return bytes;
}
#if TC_LINUX_PROFILER
size_t profileElfStorageBytes(const ProfileElfImage& image) {
    size_t bytes = image.symbols.capacity() * sizeof(ProfileElfSymbol)
        + image.starts.capacity() * sizeof(uintptr_t)
        + image.plt.capacity() * sizeof(ProfileElfPlt)
        + image.pltNames.capacity() * sizeof(std::string);
    for (const auto& name : image.pltNames) bytes += profileStringBytes(name);
    for (const auto& plt : image.plt) bytes += plt.targets.capacity() * sizeof(size_t);
    for (const auto& symbol : image.symbols) bytes += profileStringBytes(symbol.name);
    return bytes;
}
#endif
size_t profileSymbolStorageBytes(const ProfileSymbols& symbols) {
#if TC_LINUX_PROFILER
    return symbols.functions.capacity() * sizeof(ProfileFunction)
        + symbols.types.capacity() * sizeof(std::string)
        + symbols.entrySymbols.capacity() * sizeof(std::shared_ptr<const std::string>)
        + profileMapBytes(symbols.lookups) + profileMapBytes(symbols.typeLookups)
        + profileMapBytes(symbols.elfImages) + symbols.stringBytes + symbols.elfBytes;
#else
    return recountProfileSymbolStorageBytes(symbols);
#endif
}
ProfileStats getProfileStats() {
    auto& state = profiler();
    std::lock_guard lock(state.mutex);
    const double end = state.running.load() ? profileNow() : state.stopped.load();
    state.expireSamples(end - state.window);
    auto stats = state.stats;
    stats.retainedSamples = state.mainThread.samples.size(); // Includes dropped/retirement records.
    stats.retainedSampleBytes = profileSampleStorageBytes(state.mainThread.samples, state.stacks)
        + state.mainThread.acceptedTimes.size() * sizeof(double)
        + (state.mainThread.liveStacks.empty() ? 0 : profileMapBytes(state.mainThread.liveStacks));
    for (auto& [id, row] : state.threads) {
#if TC_LINUX_PROFILER
        if (row.statCounters) stats.linuxStatReads[id] = {
            row.statCounters->skipped.load(std::memory_order_relaxed),
            row.statCounters->performed.load(std::memory_order_relaxed)};
#endif
        stats.retainedSamples += row.samples.size();
        stats.retainedSampleBytes += row.samples.size() * sizeof(ProfileSample) + row.acceptedTimes.size() * sizeof(double)
            + (row.liveStacks.empty() ? 0 : profileMapBytes(row.liveStacks));
    }
    stats.symbolBytes += state.samplerFunctions.capacity() * sizeof(size_t);
    stats.symbolBytes += profileSymbolStorageBytes(state.symbols);
#if TC_MACH_PROFILER
    stats.symbolBytes += state.executable.capacity() * sizeof(ProfileCodeRange)
        + state.stubs.capacity() * sizeof(ProfileCodeRange);
#endif
    return stats;
}

void validateProfileThread(uint64_t thread) {
    auto& state = profiler();
    std::lock_guard lock(state.mutex);
    if (thread && thread != state.mainThread.id && !state.threads.contains(thread))
        throw std::invalid_argument("Unknown profiler thread ID");
}
uint64_t registerProfileThread(uint64_t native, uint64_t incarnation, std::string name) {
    auto& state = profiler();
    std::lock_guard lock(state.mutex);
    if (!state.mainThread.id) throw std::invalid_argument("No profiler run");
    for (auto& [id, row] : state.threads) {
        if (row.native == native && row.incarnation == incarnation) {
            row.name = std::move(name);
            return id;
        }
    }
    const auto id = nextProfileThreadId++;
    ProfileThreadData row;
    row.id = id; row.native = native; row.incarnation = incarnation; row.name = std::move(name);
    state.threads.emplace(id, std::move(row));
    return id;
}
void appendProfileThreadSample(uint64_t thread, ProfileCapturedSample sample,
    std::span<const ProfileFunction> functions) {
    auto& state = profiler();
    std::lock_guard lock(state.mutex);
    auto it = state.threads.find(thread);
    if (it == state.threads.end()) throw std::invalid_argument("Unknown non-main profiler thread ID");
    if (!it->second.samples.empty() && sample.time < it->second.samples.back().time)
        throw std::invalid_argument("Profiler samples must be chronological");
    for (auto& index : sample.frames) {
        if (index >= functions.size()) throw std::invalid_argument("Unknown profiler symbol index");
        const auto& fn = functions[index];
        auto found = std::find_if(state.symbols.functions.begin(), state.symbols.functions.end(), [&](const auto& f) {
            return f.address == fn.address && f.module == fn.module && f.name == fn.name;
        });
        if (found == state.symbols.functions.end()) {
            index = state.symbols.functions.size();
            auto entry = profileEntrySymbol(fn);
            state.symbols.functions.push_back(fn);
            try { state.symbols.entrySymbols.push_back(std::move(entry)); }
            catch (...) { state.symbols.functions.pop_back(); throw; }
            state.symbols.accountFunction(index);
        } else index = static_cast<size_t>(found - state.symbols.functions.begin());
    }
    sample.id = 0; sample.type = ProfileSymbols::noType;
    sample.phase = ProfilePhase::Count; sample.scoped = false; sample.retired = false;
    storeThreadSample(it->second, state.stacks, state.symbols, std::move(sample));
    const double end = state.running.load() ? profileNow() : state.stopped.load();
    expireThreadSamples(it->second, state.stacks, end - state.window);
}

void retireProfileNode(uint64_t id) noexcept {
    if (!profileRetaining.load(std::memory_order_relaxed)) return;
    auto& state = profiler();
    try {
        std::lock_guard lock(state.mutex);
        ProfileSample sample;
        if (!state.running.load()) {
            if (!state.stoppedLiveIds.erase(id)) return;
        }
        sample.time = state.running.load() ? profileNow() : state.stopped.load();
        sample.id = id;
        sample.retired = true;
        const double cutoff = sample.time - state.window;
        state.mainThread.samples.push_back(std::move(sample));
        if (state.running.load()) state.expireSamples(cutoff);
    } catch (...) {} // Node destruction must not throw.
}
} // namespace internal

bool isProfilingSupported() { return TC_NATIVE_PROFILER; }

bool startProfiling(double sampleHz, double windowSeconds) {
    if (profileDiagnostic) return false;
#if TC_NATIVE_PROFILER
#if TC_MACH_PROFILER
    const bool mainThread = pthread_main_np();
#elif TC_WIN_PROFILER
    const bool mainThread = isMainThread();
#else
    const bool mainThread = syscall(SYS_gettid) == getpid();
#endif
    if (!mainThread || !std::isfinite(sampleHz) || sampleHz <= 0 ||
        !std::isfinite(windowSeconds) || windowSeconds <= 0 ||
        0.5 / sampleHz < std::chrono::duration<double>(Clock::duration(1)).count() ||
        1.5 / sampleHz >= std::chrono::duration<double>(Clock::time_point::max() - Clock::now()).count()) return false;
    stopProfiling();
    auto& state = profiler();
#if TC_MACH_PROFILER
    if (state.target != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), state.target);
    state.target = mach_thread_self();
    state.stackEnd = reinterpret_cast<uintptr_t>(pthread_get_stackaddr_np(pthread_self()));
    state.stackBegin = state.stackEnd - pthread_get_stacksize_np(pthread_self());
    collectProfileImageRanges(state);
#elif TC_WIN_PROFILER
    try { if (!prepareWindowsCapture(state.win)) return false; }
    catch (const std::exception& e) { warnProfileSampler("could not prepare Windows profiler capture", e.what()); return false; }
    catch (...) { warnProfileSampler("could not prepare Windows profiler capture: unknown exception"); return false; }
#else
    try { if (!prepareLinuxCapture()) return false; }
    catch (const std::exception& e) { releaseLinuxCapture(); warnProfileSampler("could not prepare Linux profiler capture", e.what()); return false; }
    catch (...) { releaseLinuxCapture(); warnProfileSampler("could not prepare Linux profiler capture: unknown exception"); return false; }
#endif
    {
        std::lock_guard lock(state.mutex);
        state.mainThread = {};
        state.mainThread.id = nextProfileThreadId++;
        state.mainThread.name = currentThreadName();
        state.threads.clear();
        state.hz = sampleHz;
        state.window = windowSeconds;
        state.retainCaptureStart = false;
        ++state.session;
    }
    resetProfiling();
    state.running.store(true);
    profileRetaining.store(true);
    try { state.worker = std::thread(sampleMainThread, std::ref(state)); }
    catch (...) {
        markProfileSamplerStopped(state);
#if TC_LINUX_PROFILER
        releaseLinuxCapture();
#endif
        try { throw; }
        catch (const std::exception& e) { warnProfileSampler("could not start profiler sampler thread", e.what()); }
        catch (...) { warnProfileSampler("could not start profiler sampler thread: unknown exception"); }
        return false;
    }
    return true;
#else
    (void)sampleHz; (void)windowSeconds;
    logWarning("Profiler") << "not supported on this platform yet";
    return false;
#endif
}
void stopProfiling() {
    if (profileDiagnostic) return;
    auto& state = profiler();
    flushProfileSamplerWarning(state);
    {
        std::lock_guard lock(state.mutex);
        if (state.running.exchange(false)) state.stopped = profileNow();
    }
    state.wake.notify_all();
#if TC_LINUX_PROFILER
    if (linuxCapture && linuxCapture->semaphoreReady) sem_post(&linuxCapture->completion);
#endif
#if TC_WIN_PROFILER
    if (state.win.stop) SetEvent(state.win.stop);
#endif
    if (state.worker.joinable()) state.worker.join();
#if TC_LINUX_PROFILER
    releaseLinuxCapture();
#endif
    flushProfileSamplerWarning(state);
    std::lock_guard lock(state.mutex);
    // Join has destroyed the sampler cache, including on exceptional exits.
    // Finalize here: failed resume must never acquire the store on the sampler.
    state.stats.symbolBytes = 0;
    state.stoppedLiveIds.clear();
    // One scan per stop, rather than one full-window scan per Node destructor.
    for (const auto& sample : state.mainThread.samples)
        if (!sample.retired && sample.type != internal::ProfileSymbols::noType) state.stoppedLiveIds.insert(sample.id);
    for (const auto& sample : state.mainThread.samples)
        if (sample.retired) state.stoppedLiveIds.erase(sample.id);
    // Abnormal exits disable retirement until this stopped-session index is ready.
    profileRetaining.store(!state.stoppedLiveIds.empty());
}
void resetProfiling() {
    if (profileDiagnostic) return;
    auto& state = profiler();
    flushProfileSamplerWarning(state);
    std::lock_guard lock(state.mutex);
    state.stats = {};
#if TC_LINUX_PROFILER
    for (auto& [id, thread] : state.threads) if (thread.statCounters) {
        thread.statCounters->skipped.store(0, std::memory_order_relaxed);
        thread.statCounters->performed.store(0, std::memory_order_relaxed);
    }
#endif
    state.frameStarts.clear();
    state.mainThread.samples.clear();
    state.mainThread.acceptedTimes.clear();
    state.mainThread.cpu.clear();
    state.mainThread.liveStacks = decltype(state.mainThread.liveStacks){};
    for (auto& [id, thread] : state.threads) { thread.samples.clear(); thread.acceptedTimes.clear(); thread.cpu.clear(); thread.liveStacks = decltype(thread.liveStacks){}; }
    state.stacks = {};
    state.symbols = {};
    state.samplerFunctions.clear();
    state.stoppedLiveIds.clear();
    state.started = state.stopped = profileNow();
    profileRetaining.store(state.running.load());
}
bool isProfiling() {
    auto& state = profiler();
    flushProfileSamplerWarning(state);
    return state.running.load();
}
double internal::profileCpuTimestampForTest(uint64_t thread) {
    auto& state = profiler();
    std::lock_guard lock(state.mutex);
    const auto& cpu = state.threads.at(thread).cpu;
    return cpu.empty() ? 0 : cpu.back().first;
}
std::deque<std::pair<double, double>> internal::profileCpuPointsForTest(uint64_t thread) {
    auto& state = profiler();
    std::lock_guard lock(state.mutex);
    return (!thread || thread == state.mainThread.id ? state.mainThread : state.threads.at(thread)).cpu;
}
void internal::constructProfilerState() { (void)profiler(); }
uint64_t internal::profileSession() {
    auto& state = profiler();
    std::lock_guard lock(state.mutex);
    return state.session;
}
void internal::retainProfileCaptureStart(bool retain) {
    auto& state = profiler();
    std::lock_guard lock(state.mutex);
    state.retainCaptureStart = retain;
}
void internal::recordProfileFrame(Clock::time_point start) {
    if (!profileRetaining.load(std::memory_order_relaxed)) return;
    auto& state = profiler();
    if (!state.running.load(std::memory_order_relaxed)) return;
    std::lock_guard lock(state.mutex);
    if (start == Clock::time_point{}) start = Clock::now();
    const double time = std::chrono::duration<double>(start.time_since_epoch()).count();
    if (time < state.started) return;
    while (!state.retainCaptureStart && !state.frameStarts.empty() && state.frameStarts.front() < time - state.window)
        state.frameStarts.pop_front();
    state.frameStarts.push_back(time);
}
Profile getProfile(double seconds, uint64_t thread) { return internal::aggregateProfile(internal::snapshotProfile(seconds, thread)); }
internal::ProfileReadSnapshot internal::snapshotProfile(double seconds, uint64_t thread, bool lifecycle) {
    auto& state = profiler();
    flushProfileSamplerWarning(state);
    ProfileReadSnapshot snapshot;
    {
        std::lock_guard lock(state.mutex);
        if (thread && thread != state.mainThread.id && !state.threads.contains(thread))
            throw std::invalid_argument("Unknown profiler thread ID");
        const double end = state.running.load() ? profileNow() : state.stopped.load();
        const double window = std::isfinite(seconds) && seconds > 0 ? std::min(seconds, state.window) : state.window;
        state.expireSamples(end - state.window);
        const double begin = state.retainCaptureStart && !(std::isfinite(seconds) && seconds > 0)
            ? state.started : std::max(state.started, end - window);
        const bool main = !thread || thread == state.mainThread.id;
        const auto& selected = main ? state.mainThread : state.threads.at(thread);
        snapshot = internal::countProfileSamples(selected.samples, state.symbols, begin, end);
        snapshot.main = main;
        if (main && lifecycle) {
            internal::appendProfileLifecycle(snapshot, snapshot, -1);
            for (const auto& [id, row] : state.threads) {
                (void)id;
                internal::appendProfileLifecycle(snapshot, internal::countProfileSamples(row.samples, state.symbols, begin, end),
                    row.name == "audio" ? 4 : 5);
            }
        }
        const auto firstFrame = std::lower_bound(state.frameStarts.begin(), state.frameStarts.end(), begin);
        snapshot.profile.frames = static_cast<uint64_t>(std::upper_bound(firstFrame, state.frameStarts.end(), end) - firstFrame);
        std::unordered_map<size_t, size_t> entryIndices;
        auto addRow = [&](const ProfileThreadData& row, bool isMain) {
            if (!row.id) return;
            const auto first = std::lower_bound(row.acceptedTimes.begin(), row.acceptedTimes.end(), begin);
            const auto last = std::upper_bound(first, row.acceptedTimes.end(), end);
            snapshot.profile.threads.push_back({row.id, row.name, static_cast<uint64_t>(last - first), isMain, {}, profileCpuSeconds(row.cpu, row.alive, begin, end), isMain || row.alive});
            auto& entries = snapshot.threadEntries.emplace_back();
            entries.stacks.reserve(row.liveStacks.size());
            for (const auto& [stack, entry] : row.liveStacks) {
                if (entry.function == ProfileSymbols::noType) continue;
                auto [it, added] = entryIndices.try_emplace(entry.function, snapshot.entrySymbols.size());
                if (added) snapshot.entrySymbols.push_back(state.symbols.entrySymbols[entry.function]);
                entries.stacks.push_back({it->second, entry.samples});
            }
        };
        addRow(state.mainThread, true);
        for (const auto& [id, row] : state.threads) addRow(row, false);
        snapshot.profile.running = state.running.load();
        snapshot.profile.sampleHz = state.hz;
    }
    return snapshot;
}
Profile internal::readProfile(double seconds, const ProfileFramesVisitor& visitor) {
    auto snapshot = snapshotProfile(seconds);
    auto result = internal::aggregateProfile(snapshot);
    if (visitor) visitor(snapshot);
    return result;
}
} // namespace trussc

#else
namespace trussc {
bool isProfilingSupported() { return false; }
bool startProfiling(double, double) {
    logWarning("Profiler") << "Profiler is not available in this build; build with RelWithDebInfo (or Debug)";
    return false;
}
void stopProfiling() {}
void resetProfiling() {}
bool isProfiling() { return false; }
Profile getProfile(double, uint64_t thread) {
    if (thread) throw std::invalid_argument("Unknown profiler thread ID");
    return {};
}
} // namespace trussc
#endif // TC_PROFILER
