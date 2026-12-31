#pragma once

#include "tc/utils/tcAnnotations.h"

#include <string>
#include <vector>

namespace trussc {

// Open a URL with its OS handler, allowing only http and https by default.
// Return true when the platform accepts the request.
bool launchBrowser(const std::string& url);

// Scheme names are case-insensitive and omit ':'. There is no wildcard.
TC_LUA_SKIP bool launchBrowser(const std::string& url, const std::vector<std::string>& schemes);

} // namespace trussc

namespace tc = trussc;
