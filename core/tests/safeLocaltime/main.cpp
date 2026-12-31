#include <tc/utils/tcTime.h>

#include <array>
#include <atomic>
#include <cstdio>
#include <limits>
#include <vector>

namespace {
bool sameCalendar(const std::tm& a, const std::tm& b) {
    return a.tm_sec == b.tm_sec && a.tm_min == b.tm_min &&
           a.tm_hour == b.tm_hour && a.tm_mday == b.tm_mday &&
           a.tm_mon == b.tm_mon && a.tm_year == b.tm_year &&
           a.tm_wday == b.tm_wday && a.tm_yday == b.tm_yday &&
           a.tm_isdst == b.tm_isdst;
}
int failures = 0;
void check(const char* name, bool ok) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++failures;
}
} // namespace

int main() {
    const std::array<std::time_t, 4> times{0, 946684800, 1705328975, 2145916800};
    std::array<std::tm, times.size()> expected{};
    for (std::size_t i = 0; i < times.size(); ++i) {
#ifdef _WIN32
        check("reference conversion", localtime_s(&expected[i], &times[i]) == 0);
#else
        check("reference conversion", localtime_r(&times[i], &expected[i]) != nullptr);
#endif
        check("fixed timestamp", sameCalendar(trussc::internal::safeLocaltime(&times[i]), expected[i]));
    }
#ifndef _WIN32
    // Deterministic regression: conversion must not alter localtime's storage.
    const std::tm* shared = std::localtime(&times[0]);
    if (shared != nullptr) {
        const auto saved = *shared;
        (void)trussc::internal::safeLocaltime(&times[1]);
        check("preserves localtime shared storage", sameCalendar(*shared, saved));
    } else {
        check("localtime reference", false);
    }
    const auto unrepresentable = (std::numeric_limits<std::time_t>::max)();
    std::tm probe{};
    if (localtime_r(&unrepresentable, &probe) == nullptr) {
        check("failed conversion returns zero calendar",
              sameCalendar(trussc::internal::safeLocaltime(&unrepresentable), std::tm{}));
    } else {
        std::puts("SKIP time_t maximum is representable on this platform");
    }
#endif
    std::atomic<bool> start{false};
    std::atomic<bool> correct{true};
    std::vector<std::thread> workers;
    for (std::size_t worker = 0; worker < 8; ++worker) {
        workers.emplace_back([&, worker] {
            while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
            for (std::size_t iteration = 0; iteration < 10000; ++iteration) {
                const auto i = (worker + iteration) % times.size();
                if (!sameCalendar(trussc::internal::safeLocaltime(&times[i]), expected[i])) {
                    correct.store(false, std::memory_order_relaxed);
                }
                if (trussc::getTimestampString("%Y-%m-%d %H:%M:%S").empty()) {
                    correct.store(false, std::memory_order_relaxed);
                }
            }
        });
    }
    start.store(true, std::memory_order_release);
    for (auto& worker : workers) worker.join();
    check("concurrent conversions and timestamp formatting", correct.load());
    return failures ? 1 : 0;
}
