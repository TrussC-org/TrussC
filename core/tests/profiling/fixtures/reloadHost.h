#pragma once

// Exercise the host inline entry without making this test a host/guest app.
#define TC_HOT_RELOAD_BUILD
#include "tc/app/tcHotReloadHost.h"
#undef TC_HOT_RELOAD_BUILD
