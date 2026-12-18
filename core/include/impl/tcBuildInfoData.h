#pragma once

#include <cstdint>

namespace trussc {
namespace detail {

// Internal storage shared by the core accessors and the generated app source.
struct BuildInfoData {
    const char* date;
    const char* time;
    const char* dateTime;
    int64_t timestamp;
    int year, month, day, hour, minute, second;
};

BuildInfoData& buildInfoData();

} // namespace detail
} // namespace trussc
