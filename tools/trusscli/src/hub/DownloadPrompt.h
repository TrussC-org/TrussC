#pragma once

#include "../EmscriptenDownload.h"
#include <optional>
#include <cstdio>
#include <condition_variable>
#include <charconv>
#include <mutex>
#include <string>
#include <vector>

namespace gui2 {
// CMake SHOW_PROGRESS reports each artifact separately. A later artifact may
// start at zero again; never present this as an overall installed-size ratio.
inline int sdkDownloadPercent(const std::string& line) {
    const auto start = line.find("[download ");
    if (start == std::string::npos) return -1;
    const char* first = line.data() + start + 10;
    int value = -1;
    const auto parsed = std::from_chars(first, line.data() + line.size(), value);
    return parsed.ec == std::errc{} && parsed.ptr != line.data() + line.size() &&
        *parsed.ptr == '%' && value >= 0 && value <= 100 ? value : -1;
}

struct SdkProgress {
    bool unpacking = false;
    int archive = 1, count = 1, percent = 0;
    bool update(const std::string& line) {
        const auto start = line.find("-- ");
        if (start == std::string::npos) return false;
        int index = 0, total = 0, end = 0;
        const char* status = line.c_str() + start + 3;
        const bool unpack = std::sscanf(status, "Unpacking Emscripten SDK (%d of %d):%n", &index, &total, &end) == 2 && end > 0;
        if (!unpack) {
            end = 0;
            if (std::sscanf(status, "Downloading Emscripten SDK (%d of %d):%n", &index, &total, &end) != 2 || end == 0) return false;
        }
        if (index < 1 || total < index) return false;
        unpacking = unpack;
        archive = index;
        count = total;
        percent = 0;
        return true;
    }
};
inline std::string sdkDownloadSize(const emscriptenSdk::DownloadInfo& info) {
    return std::to_string((info.downloadBytes + 500000) / 1000000) + " MB";
}

// One worker asks while the UI stays responsive. All state crosses the thread
// boundary under the mutex; Stop/close also answers the pending request.
class DownloadPrompt {
public:
    bool request(const emscriptenSdk::DownloadInfo& items) {
        std::unique_lock<std::mutex> lock(mutex_);
        if (cancelled_) return false;
        items_ = items;
        pending_ = true;
        answered_ = false;
        changed_.wait(lock, [&] { return answered_; });
        pending_ = false;
        items_.reset();
        return approved_;
    }
    std::optional<emscriptenSdk::DownloadInfo> pending() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return pending_ ? items_ : std::nullopt;
    }
    void answer(bool approved) {
        std::lock_guard<std::mutex> lock(mutex_);
        approved_ = approved && !cancelled_;
        answered_ = true;
        pending_ = false;
        changed_.notify_all();
    }
    void cancel() {
        std::lock_guard<std::mutex> lock(mutex_);
        cancelled_ = true;
        approved_ = false;
        answered_ = true;
        pending_ = false;
        changed_.notify_all();
    }
    void reset() {
        std::lock_guard<std::mutex> lock(mutex_);
        items_.reset();
        pending_ = answered_ = approved_ = cancelled_ = false;
    }
private:
    mutable std::mutex mutex_;
    std::condition_variable changed_;
    std::optional<emscriptenSdk::DownloadInfo> items_;
    bool pending_ = false, answered_ = false, approved_ = false, cancelled_ = false;
};
} // namespace gui2
