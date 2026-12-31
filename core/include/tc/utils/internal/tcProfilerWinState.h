#pragma once
// Private Windows x64 NT wire layout. Kept independent of Windows headers so
// malformed snapshots and stack-copy arithmetic can be tested on every host.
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
struct Thread { uint64_t tid, created; };
inline Thread thread(std::span<const uint8_t> rows, size_t index) noexcept {
    const auto row = rows.subspan(index * threadBytes, threadBytes);
    return {read<uint64_t>(row, 48), read<uint64_t>(row, 16)};
}
// Retained with the handle/creation identity across discovery refreshes. Reads
// happen before suspension; an error never authorizes a capture. Injectable so
// the actual gate, including read failures, is exercised on every host.
struct CycleCheck {
    uint64_t previous = 0;
    bool observed = false;
    template<class Read> bool running(Read&& readCycles) noexcept {
        uint64_t c0 = 0, c1 = 0;
        if (!readCycles(c0)) return false;
        const bool unchanged = observed && c0 == previous;
        previous = c0;
        observed = true;
        if (unchanged || !readCycles(c1)) return false;
        previous = c1;
        return c1 > c0;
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
