#include "tcBuildInfo.h"
#include "../../common/tcCoreTest.h"

#include <cstdio>
#include <cstring>

namespace {
using B = trussc::BuildInfo;
} // namespace

TC_CORE_TEST_MAIN() {
    // The executable may run in a different time zone from the build machine.
    // Check the recorded local fields against each other, not runtime localtime.
    if (B::year() <= 0 || B::month() < 1 || B::month() > 12 ||
        B::day() < 1 || B::day() > 31 || B::hour() < 0 || B::hour() > 23 ||
        B::minute() < 0 || B::minute() > 59 || B::second() < 0 || B::second() > 60 ||
        B::timestamp() < 0) return 1;
    char date[64], time[64], dateTime[128];
    std::snprintf(date, sizeof(date), "%04d-%02d-%02d", B::year(), B::month(), B::day());
    std::snprintf(time, sizeof(time), "%02d:%02d:%02d", B::hour(), B::minute(), B::second());
    std::snprintf(dateTime, sizeof(dateTime), "%s %s", date, time);
    const bool ok = std::strcmp(B::date(), date) == 0 &&
        std::strcmp(B::time(), time) == 0 && std::strcmp(B::dateTime(), dateTime) == 0;
    std::printf("buildInfo: %s (%lld): %s\n", B::dateTime(),
        static_cast<long long>(B::timestamp()), ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
