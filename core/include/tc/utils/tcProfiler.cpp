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
#include <charconv>
#include <cstring>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_OSX && (defined(__aarch64__) || defined(__x86_64__))
#define TC_MACH_PROFILER 1
#include <mach/mach.h>
#include <mach/thread_status.h>
#include <pthread.h>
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

namespace trussc {
namespace internal {
namespace { constinit std::atomic<const ProfileScope*> profileScopeSlot{nullptr}; }
std::atomic<const ProfileScope*>& currentProfileScope() noexcept { return profileScopeSlot; }

double drawProfileInterval(uint64_t& state, double baseSeconds) noexcept {
    uint64_t value = (state += UINT64_C(0x9e3779b97f4a7c15));
    value = (value ^ (value >> 30)) * UINT64_C(0xbf58476d1ce4e5b9);
    value = (value ^ (value >> 27)) * UINT64_C(0x94d049bb133111eb);
    value ^= value >> 31;
    const double unit = static_cast<double>(value >> 11) * 0x1.0p-53;
    return baseSeconds * (0.5 + unit);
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
void walkProfileStack(ProfileStack& stack, uintptr_t fp, uintptr_t begin, uintptr_t end,
    uintptr_t lr, std::span<const ProfileCodeRange> executable) noexcept {
    lr = stripProfileReturnAddress(lr);
    if (lr && lr % 4 == 0 && std::any_of(executable.begin(), executable.end(),
            [=](const auto& range) { return lr >= range.begin && lr < range.end; })) {
        // Frameless arm64 leaves leave their caller in LR rather than [FP + 8].
        // Check bounds before touching the first frame, just like the walk.
        uintptr_t firstReturn = 0;
        if (fp && profileStackContains(fp, 2 * sizeof(uintptr_t), begin, end))
            firstReturn = stripProfileReturnAddress(reinterpret_cast<const uintptr_t*>(fp)[1]);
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
        const auto* frame = reinterpret_cast<const uintptr_t*>(fp);
        const uintptr_t next = frame[0];
        const uintptr_t returnAddress = stripProfileReturnAddress(frame[1]);
        if (returnAddress) stack.addresses[stack.count++] = returnAddress;
        if (!next) break;
        if (next <= fp) { stack.truncated = true; break; }
        fp = next;
    }
}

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

ProfileFunction nameProfileFunction(uintptr_t lookup, const std::string& module,
    uintptr_t base, const std::string& symbol, uintptr_t symbolAddress, bool stub,
    std::span<const uintptr_t> functionStarts) {
    ProfileFunction result;
    result.module = module;
    const auto after = std::upper_bound(functionStarts.begin(), functionStarts.end(), lookup);
    const bool hasStart = !stub && after != functionStarts.begin();
    const bool validSymbol = symbolAddress && symbolAddress >= base && symbolAddress <= lookup;
    // No per-PC fallback: unnamed images share an image-base row. Stubs retain
    // fu2's explicit instruction rows, independent of surrounding functions.
    result.address = stub ? lookup : hasStart ? *(after - 1) : validSymbol ? symbolAddress : base;
    const bool named = !stub && !symbol.empty() && validSymbol &&
        (!hasStart || symbolAddress == result.address);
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
    // A default empty unordered_set may report one sentinel bucket without allocation.
    if (stacks.entries.bucket_count() > 1) bytes += stacks.entries.bucket_count() * sizeof(void*);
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
        if (sample.stack) {
            if (sample.stack->truncated) ++out.truncated;
            auto [it, added] = stackIndices.try_emplace(sample.stack, snapshot.stacks.size());
            if (added) {
                selected.push_back(sample.stack);
                snapshot.stacks.push_back({{}, 0});
            }
            ++snapshot.stacks[it->second].samples;
        }
        if (sample.type == ProfileSymbols::noType) continue;
        const auto& type = symbols.types[sample.type];
        const auto phase = static_cast<size_t>(sample.phase);
        auto& cls = classes[type];
        cls.type = type;
        ++cls.samples;
        ++cls.byPhase[phase];
        instances[type].insert(sample.id);
        auto& node = nodes[sample.id];
        node.id = sample.id;
        node.type = type;
        ++node.samples;
        ++node.byPhase[phase];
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

Profile aggregateProfile(const ProfileReadSnapshot& snapshot) {
    Profile out = snapshot.profile;
    std::map<uintptr_t, ProfileFunction> functions;
    using EdgeKey = std::pair<uintptr_t, uintptr_t>;
    std::map<EdgeKey, ProfileEdge> edges;
    for (const auto& stack : snapshot.stacks) {
        std::set<uintptr_t> seen;
        std::set<EdgeKey> seenEdges;
        for (size_t i = 0; i < stack.frames.size(); ++i) {
            const auto& frame = snapshot.functions[stack.frames[i]];
            auto [it, added] = functions.try_emplace(frame.address, frame);
            auto& fn = it->second;
            if (added) fn.self = fn.total = 0;
            if (i == 0) fn.self += stack.samples;
            if (seen.insert(frame.address).second) fn.total += stack.samples;
            if (i + 1 < stack.frames.size()) {
                const auto& caller = snapshot.functions[stack.frames[i + 1]];
                const EdgeKey key{caller.address, frame.address};
                if (seenEdges.insert(key).second) {
                    auto [edge, inserted] = edges.try_emplace(key,
                        ProfileEdge{caller.name, frame.name, caller.address, frame.address, 0});
                    edge->second.samples += stack.samples;
                }
            }
        }
    }
    for (auto& [address, fn] : functions) out.functions.push_back(std::move(fn));
    for (auto& [key, edge] : edges) out.edges.push_back(std::move(edge));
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
    return out;
}
Profile aggregateProfile(const std::deque<ProfileSample>& samples, const ProfileSymbols& symbols, double begin, double end) {
    return aggregateProfile(countProfileSamples(samples, symbols, begin, end));
}

} // namespace internal

namespace {
using Clock = std::chrono::steady_clock;
double profileNow() { return std::chrono::duration<double>(Clock::now().time_since_epoch()).count(); }
std::atomic<bool> profileRetaining{false};
#if TC_MACH_PROFILER
struct ProfileImageFunctions {
    uintptr_t textBegin = 0, textEnd = 0;
    std::vector<uintptr_t> starts;
};
#endif
struct ProfilerState {
    std::mutex mutex;
    std::condition_variable wake;
    std::thread worker;
    std::deque<internal::ProfileSample> samples;
    internal::ProfileStacks stacks; // Same mutex and lifetime as retained samples.
    internal::ProfileStats stats; // Guarded by mutex; timing updated only after resume.
    internal::ProfileSymbols symbols; // Guarded by mutex, including reset.
    std::set<uint64_t> stoppedLiveIds; // Built once at stop, erased on retirement.
    std::atomic<bool> running{false};
    double hz = 1000, window = 60, started = 0, stopped = 0;
#if TC_MACH_PROFILER
    thread_t target = MACH_PORT_NULL;
    uintptr_t stackBegin = 0, stackEnd = 0;
    std::vector<internal::ProfileCodeRange> executable, stubs;
    std::unordered_map<uintptr_t, ProfileImageFunctions> imageFunctions;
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
ProfileImageFunctions readProfileImageFunctions(uintptr_t base) {
    ProfileImageFunctions result;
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

void collectProfileImageRanges(ProfilerState& state) {
    // Snapshot on the main thread before starting the worker. No dyld calls or
    // allocation while suspended. Restart profiling after loading new images.
    state.executable.clear();
    state.stubs.clear();
    state.imageFunctions.clear();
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
struct RawProfileSample : internal::ProfileStack {
    uint64_t id = 0;
    const std::type_info* type = nullptr;
    ProfilePhase phase = ProfilePhase::None;
    bool dropped = false;
};
void captureSuspended(const ProfilerState& state, RawProfileSample& raw) {
    uintptr_t pc = 0, fp = 0, lr = 0;
#if defined(__aarch64__)
    arm_thread_state64_t registers{};
    mach_msg_type_number_t count = ARM_THREAD_STATE64_COUNT;
    if (thread_get_state(state.target, ARM_THREAD_STATE64,
                         reinterpret_cast<thread_state_t>(&registers), &count) != KERN_SUCCESS) {
        raw.dropped = true; return;
    }
    pc = arm_thread_state64_get_pc(registers);
    fp = arm_thread_state64_get_fp(registers);
    lr = arm_thread_state64_get_lr(registers);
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
    // x86-64 has no LR; its zero value leaves the FP-only walk unchanged.
    internal::walkProfileStack(raw, fp, state.stackBegin, state.stackEnd, lr, state.executable);
    if (raw.count == 0) raw.dropped = true;
}
ProfileFunction symbolize(uintptr_t lookup, ProfilerState& state) {
    Dl_info info{};
    ProfileFunction result;
    if (dladdr(reinterpret_cast<void*>(lookup), &info)) {
        const uintptr_t base = reinterpret_cast<uintptr_t>(info.dli_fbase);
        const std::string module = info.dli_fname ? info.dli_fname : "";
        auto image = state.imageFunctions.find(base);
        if (image == state.imageFunctions.end()) {
            image = state.imageFunctions.emplace(base, readProfileImageFunctions(base)).first;
            // Once per encountered image per session, including rejected tables.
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
    } else { result.address = 0; result.name = "[unresolved]"; }
    return result;
}
void sampleMainThread(ProfilerState& state) {
    uint64_t randomState = static_cast<uint64_t>(Clock::now().time_since_epoch().count());
    const double baseSeconds = 1 / state.hz;
    const auto interval = [&] {
        return std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double>(internal::drawProfileInterval(randomState, baseSeconds)));
    };
    auto deadline = Clock::now() + interval();
    while (state.running.load()) {
        {
            std::unique_lock lock(state.mutex);
            if (state.wake.wait_until(lock, deadline, [&] { return !state.running.load(); })) break;
        }
        internal::ProfileCapturedSample sample;
        sample.time = profileNow();
        RawProfileSample raw; // Initialized before suspension, no dynamic storage.
        uint64_t suspendNs = 0;
        bool resumed = false;
        const auto suspendBegin = Clock::now();
        if (thread_suspend(state.target) == KERN_SUCCESS) {
            // No locks, allocation, logging, ObjC or symbolization in this window.
            captureSuspended(state, raw);
            if (thread_resume(state.target) != KERN_SUCCESS) {
                // Do not symbolize or take the store lock if resume failed:
                // the target may still own allocator/loader/store locks.
                state.running.store(false);
                return;
            }
            const auto suspendEnd = Clock::now(); // Target has resumed.
            resumed = true;
            suspendNs = std::chrono::duration_cast<std::chrono::nanoseconds>(suspendEnd - suspendBegin).count();
        } else raw.dropped = true;
        try {
            sample.id = raw.id;
            sample.phase = raw.phase;
            sample.dropped = raw.dropped;
            sample.truncated = raw.truncated;
            std::lock_guard lock(state.mutex);
            if (sample.time >= state.started) {
                if (resumed) {
                    ++state.stats.suspends;
                    state.stats.totalSuspendNs += suspendNs;
                    state.stats.maxSuspendNs = std::max(state.stats.maxSuspendNs, suspendNs);
                }
                // RTTI/loader work happens only on cache misses, after resume.
                // Reset owns this same lock, so indices always match the tables.
                sample.type = state.symbols.type(raw.type, internal::demangleTypeName);
                sample.frames.reserve(raw.count);
                for (size_t i = 0; i < raw.count; ++i)
                    sample.frames.push_back(state.symbols.function(raw.addresses[i], i != 0,
                        [&](uintptr_t lookup) { return symbolize(lookup, state); }));
                internal::dropProfileLinkRegister(sample, raw, state.symbols);
                internal::storeProfileSample(state.samples, state.stacks, std::move(sample));
            }
            internal::expireProfileSamples(state.samples, state.stacks, profileNow() - state.window);
        } catch (...) {
            try {
                internal::ProfileSample missed;
                missed.time = sample.time;
                missed.dropped = true;
                std::lock_guard lock(state.mutex);
                internal::expireProfileSamples(state.samples, state.stacks, profileNow() - state.window);
                if (missed.time >= state.started) state.samples.push_back(std::move(missed));
            } catch (...) {} // Even the failure record can run out of memory.
        }
        // Skip missed deadlines rather than suspending repeatedly to catch up.
        deadline += interval();
        const auto now = Clock::now();
        if (deadline <= now) deadline = now + interval();
    }
}
#endif
} // namespace

namespace internal {
namespace {
size_t profileStringBytes(const std::string& text) {
    // Inline string storage is already included in its containing object.
    const auto data = reinterpret_cast<uintptr_t>(text.data());
    const auto object = reinterpret_cast<uintptr_t>(&text);
    return data >= object && data < object + sizeof(text) ? 0 : text.capacity() + 1;
}
template<class Map> size_t profileMapBytes(const Map& map) {
    // Values and bucket capacity; implementation-specific node/allocator overhead excluded.
    return map.size() * sizeof(typename Map::value_type) + map.bucket_count() * sizeof(void*);
}
}
ProfileStats getProfileStats() {
    auto& state = profiler();
    std::lock_guard lock(state.mutex);
    const double end = state.running.load() ? profileNow() : state.stopped;
    expireProfileSamples(state.samples, state.stacks, end - state.window);
    auto stats = state.stats;
    stats.retainedSamples = state.samples.size(); // Includes dropped/retirement records.
    stats.retainedSampleBytes = profileSampleStorageBytes(state.samples, state.stacks);
    const auto& symbols = state.symbols;
    stats.symbolBytes = symbols.functions.capacity() * sizeof(ProfileFunction)
        + symbols.types.capacity() * sizeof(std::string)
        + profileMapBytes(symbols.lookups) + profileMapBytes(symbols.typeLookups);
    for (const auto& fn : symbols.functions)
        stats.symbolBytes += profileStringBytes(fn.name) + profileStringBytes(fn.module);
    for (const auto& type : symbols.types) stats.symbolBytes += profileStringBytes(type);
#if TC_MACH_PROFILER
    stats.symbolBytes += state.executable.capacity() * sizeof(ProfileCodeRange)
        + state.stubs.capacity() * sizeof(ProfileCodeRange) + profileMapBytes(state.imageFunctions);
    for (const auto& [base, image] : state.imageFunctions)
        stats.symbolBytes += image.starts.capacity() * sizeof(uintptr_t);
#endif
    return stats;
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
        sample.time = state.running.load() ? profileNow() : state.stopped;
        sample.id = id;
        sample.retired = true;
        const double cutoff = sample.time - state.window;
        state.samples.push_back(std::move(sample));
        if (state.running.load()) expireProfileSamples(state.samples, state.stacks, cutoff);
    } catch (...) {} // Node destruction must not throw.
}
} // namespace internal

bool startProfiling(double sampleHz, double windowSeconds) {
#if TC_MACH_PROFILER
    if (!pthread_main_np() || !std::isfinite(sampleHz) || sampleHz <= 0 ||
        !std::isfinite(windowSeconds) || windowSeconds <= 0 ||
        0.5 / sampleHz < std::chrono::duration<double>(Clock::duration(1)).count() ||
        1.5 / sampleHz >= std::chrono::duration<double>(Clock::time_point::max() - Clock::now()).count()) return false;
    stopProfiling();
    auto& state = profiler();
    if (state.target != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), state.target);
    state.target = mach_thread_self();
    state.stackEnd = reinterpret_cast<uintptr_t>(pthread_get_stackaddr_np(pthread_self()));
    state.stackBegin = state.stackEnd - pthread_get_stacksize_np(pthread_self());
    collectProfileImageRanges(state);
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
    state.stats = {};
    internal::clearProfileSamples(state.samples, state.stacks);
    state.symbols = {};
    state.stoppedLiveIds.clear();
    state.started = state.stopped = profileNow();
    profileRetaining.store(state.running.load());
}
bool isProfiling() { return profiler().running.load(); }
Profile getProfile(double seconds) { return internal::readProfile(seconds); }
Profile internal::readProfile(double seconds, const ProfileFramesVisitor& visitor) {
    auto& state = profiler();
    ProfileReadSnapshot snapshot;
    {
        std::lock_guard lock(state.mutex);
        const double end = state.running.load() ? profileNow() : state.stopped;
        const double window = std::isfinite(seconds) && seconds > 0 ? std::min(seconds, state.window) : state.window;
        internal::expireProfileSamples(state.samples, state.stacks, end - state.window);
        const double begin = std::max(state.started, end - window);
        snapshot = internal::countProfileSamples(state.samples, state.symbols, begin, end);
        snapshot.profile.running = state.running.load();
        snapshot.profile.sampleHz = state.hz;
    }
    auto result = internal::aggregateProfile(snapshot);
    if (visitor) visitor(snapshot);
    return result;
}
} // namespace trussc
