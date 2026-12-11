// =============================================================================
// sokol バックエンド実装 (macOS / Metal)
// =============================================================================

#define SOKOL_NO_ENTRY  // main() を自分で定義するため

#if defined(__GNUC__) || defined(__clang__)
#  pragma GCC diagnostic push
#  pragma GCC diagnostic ignored "-Wunused-variable"
#  pragma GCC diagnostic ignored "-Wunused-function"
#  pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif

// tc_app.h is the self-contained sapp_* implementation on macOS
// (window bootstrap, run loop, events, multi-window API).

#define SOKOL_IMPL
#include "sokol_log.h"
#define SOKOL_APP_TC_IMPL
#include "tc/app/backend/tc_app.h"
#include "../tcNativeWindowEvent.h"
#include "sokol_gfx.h"
#include "sokol_glue.h"
#include "util/sokol_gl_tc.h"
#include "util/sokol_memtrack.h"
#include "../metal/tcShadowAllocation.h"

#if defined(__GNUC__) || defined(__clang__)
#  pragma GCC diagnostic pop
#endif
