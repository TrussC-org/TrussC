#include "tcBuildInfo.h"
#include "tcBuildInfoData.h"

namespace trussc {
namespace detail {

BuildInfoData& buildInfoData() {
    static BuildInfoData data = {"unknown", "unknown", "unknown", 0, 0, 0, 0, 0, 0, 0};
    return data;
}

} // namespace detail

const char* BuildInfo::date() { return detail::buildInfoData().date; }
const char* BuildInfo::time() { return detail::buildInfoData().time; }
const char* BuildInfo::dateTime() { return detail::buildInfoData().dateTime; }
int64_t BuildInfo::timestamp() { return detail::buildInfoData().timestamp; }
int BuildInfo::year() { return detail::buildInfoData().year; }
int BuildInfo::month() { return detail::buildInfoData().month; }
int BuildInfo::day() { return detail::buildInfoData().day; }
int BuildInfo::hour() { return detail::buildInfoData().hour; }
int BuildInfo::minute() { return detail::buildInfoData().minute; }
int BuildInfo::second() { return detail::buildInfoData().second; }

} // namespace trussc
