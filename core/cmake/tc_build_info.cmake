# Run at build time, not configure time. One clock sample keeps every field
# consistent even across a second/day/year boundary.
string(TIMESTAMP stamp "%Y;%m;%d;%H;%M;%S;%s")
set(parts ${stamp})
list(GET parts 0 year)
list(GET parts 1 month)
list(GET parts 2 day)
list(GET parts 3 hour)
list(GET parts 4 minute)
list(GET parts 5 second)
list(GET parts 6 unix)
set(date "${year}-${month}-${day}")
set(time "${hour}:${minute}:${second}")
foreach(component year month day hour minute second)
    math(EXPR ${component} "${${component}}")
endforeach()
# file(CONFIGURE) writes only if the content changed (including same-second
# builds). It also creates parent directories and works on every generator.
file(CONFIGURE OUTPUT "${OUTPUT}" CONTENT [=[
#include "impl/tcBuildInfoData.h"

namespace {
struct SetBuildInfo {
    SetBuildInfo() {
        trussc::detail::buildInfoData() = {
            "@date@", "@time@", "@date@ @time@", @unix@LL,
            @year@, @month@, @day@, @hour@, @minute@, @second@
        };
    }
} setBuildInfo;
} // namespace
]=] @ONLY)
