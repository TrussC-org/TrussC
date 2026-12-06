#pragma once
// Private Windows x64 NT wire layout. Kept independent of Windows headers so
// malformed snapshots and stack-copy arithmetic can be tested on every host.
#include <algorithm>
#include <vector>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace trussc::internal {
namespace profile_win {
inline constexpr size_t processHeaderBytes = 256, threadBytes = 80;
template<class T> T read(std::span<const uint8_t> bytes, size_t offset) noexcept {
    T value{};
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    return value;
}
// SystemProcessInformation (class 5), native x64 layout only. Validate every
// record before forming spans; no alignment assumptions about the input buffer.
inline bool processThreads(std::span<const uint8_t> bytes, uint64_t pid,
    std::span<const uint8_t>& threads) noexcept {
    threads = {};
    while (bytes.size() >= processHeaderBytes) {
        const auto next = read<uint32_t>(bytes, 0);
        const size_t length = next ? next : bytes.size();
        if (length < processHeaderBytes || length > bytes.size() || (next && next % 8)) return false;
        const auto count = read<uint32_t>(bytes, 4);
        if (count > (length - processHeaderBytes) / threadBytes) return false;
        if (read<uint64_t>(bytes, 80) == pid) {
            threads = bytes.subspan(processHeaderBytes, size_t(count) * threadBytes);
            return true;
        }
        if (!next) break;
        bytes = bytes.subspan(next);
    }
    return false;
}
struct Thread { uint64_t tid, created; uint32_t state; };
inline Thread thread(std::span<const uint8_t> rows, size_t index) noexcept {
    const auto row = rows.subspan(index * threadBytes, threadBytes);
    return {read<uint64_t>(row, 48), read<uint64_t>(row, 16), read<uint32_t>(row, 68)};
}
inline bool running(uint32_t state) noexcept { return state == 1 || state == 2; } // Ready / Running
// Rebuilt once per snapshot, before any target is suspended. Retain capacity
// across ticks and sort full identities so a reused native ID cannot match an
// earlier incarnation. Every snapshot row remains eligible for lookup.
class ThreadLookup {
    std::vector<Thread> entries;
    static bool before(const Thread& a, const Thread& b) noexcept {
        return a.tid < b.tid || (a.tid == b.tid && a.created < b.created);
    }
public:
    void update(std::span<const uint8_t> rows) {
        entries.clear();
        entries.reserve(rows.size() / threadBytes);
        for (size_t i = 0; i < rows.size() / threadBytes; ++i) entries.push_back(thread(rows, i));
        std::sort(entries.begin(), entries.end(), before);
    }
    bool running(uint64_t tid, uint64_t created) const noexcept {
        const Thread key{tid, created, 0};
        const auto row = std::lower_bound(entries.begin(), entries.end(), key, before);
        return row != entries.end() && row->tid == tid && row->created == created &&
            profile_win::running(row->state);
    }
};
inline size_t copyBytes(uintptr_t rsp, uintptr_t limit, uintptr_t base) noexcept {
    return rsp % sizeof(uint64_t) == 0 && limit <= rsp && rsp < base ? base - rsp : 0;
}
inline bool copyFits(size_t bytes, size_t capacity, size_t slack) noexcept {
    return bytes && capacity > slack && bytes <= capacity - slack;
}
inline size_t copyCapacity(size_t reservation, size_t slack) noexcept {
    return reservation && reservation <= SIZE_MAX - slack ? reservation + slack : 0;
}
} // namespace profile_win
} // namespace trussc::internal
