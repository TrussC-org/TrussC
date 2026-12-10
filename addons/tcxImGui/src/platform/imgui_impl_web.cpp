// =============================================================================
// imgui_impl.cpp - Dear ImGui + sokol_imgui 実装 (Emscripten/Web)
// =============================================================================

// sokol ヘッダー（sokol_imgui.h より先に必要）
#include "tc/app/backend/tc_app.h"
#include "sokol/sokol_gfx.h"
#include "sokol/sokol_log.h"

// ImGui コア実装
#include "imgui/imgui.cpp"
#include "imgui/imgui_draw.cpp"
#include "imgui/imgui_tables.cpp"
#include "imgui/imgui_widgets.cpp"
#include "imgui/imgui_demo.cpp"

// Keep ImGui's MSVC formatting aliases from renaming later std:: calls.
#undef snprintf
#undef vsnprintf

// After the #undefs: imgui_stdlib pulls in <string>, and std::snprintf must
// not be declared while ImGui's MSVC snprintf alias is active.
#include "imgui/imgui_stdlib.cpp"

// sokol_imgui 実装
#include "tcImGuiTargetImpl.h"

// Test Engine hook implementations (provides ImGuiTestEngineHook_* functions)
#include "tcImGuiHooksImpl.h"

// Public addon API implementation (after the backend on every platform).
#include "tcxImGuiImpl.h"
