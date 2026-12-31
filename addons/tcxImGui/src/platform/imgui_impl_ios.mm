// =============================================================================
// imgui_impl.mm - Dear ImGui + sokol_imgui implementation (iOS)
// =============================================================================

// sokol headers (required before sokol_imgui.h)
#include "tc/app/backend/tc_app.h"
#include "sokol/sokol_gfx.h"
#include "sokol/sokol_log.h"

// ImGui core implementation
#include "imgui/imgui.cpp"
#include "imgui/imgui_draw.cpp"
#include "imgui/imgui_tables.cpp"
#include "imgui/imgui_widgets.cpp"
#include "imgui/imgui_demo.cpp"
#include "imgui/imgui_stdlib.cpp"

// TrussC ImGui test engine hooks (must be before sokol_imgui)
#include "tcImGuiHooksImpl.h"

// sokol_imgui implementation
#include "tcImGuiTargetImpl.h"

// Public addon API implementation (after the backend on every platform).
#include "tcxImGuiImpl.h"
