#pragma once
#include "../tcAppearance.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>

namespace trussc::internal {
// Linux's first native answer can be queried before main-thread delivery.
class PendingAppearance {
public:
    struct Delivery {
        bool changed;
        bool applyWindows;
    };
    void reset() {
        std::lock_guard lock(mutex_);
        pending_ = true;
        delivered_ = false;
        gaveUp_ = false;
        answer_ = Appearance::Light;
    }
    void publish(Appearance answer) {
        {
            std::lock_guard lock(mutex_);
            answer_ = answer;
            pending_ = false;
        }
        ready_.notify_all();
    }
    void wait(std::atomic<Appearance>& cache) {
        std::unique_lock lock(mutex_);
        // Only the first early query waits; later ones return the provisional value at once.
        if (pending_ && gaveUp_) return;
        if (!ready_.wait_for(lock, std::chrono::milliseconds(300), [this] { return !pending_; })) {
            gaveUp_ = true;
            return;
        }
        // A late query must never overwrite a subsequent system change.
        if (!delivered_) cache.store(answer_);
    }
    Delivery deliver(Appearance answer, bool first, std::atomic<Appearance>& cache) {
        std::lock_guard lock(mutex_);
        const bool changed = cache.exchange(answer) != answer;
        const bool force = first && !delivered_;
        if (first) delivered_ = true;
        return {changed, changed || force};
    }
private:
    std::mutex mutex_;
    std::condition_variable ready_;
    bool pending_ = true;
    bool delivered_ = false;
    bool gaveUp_ = false;
    Appearance answer_ = Appearance::Light;
};
} // namespace trussc::internal
