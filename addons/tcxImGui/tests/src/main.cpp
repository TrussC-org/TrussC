#include "../../../../core/tests/common/tcTestFailure.h"
#include "../../../../core/tests/common/tcWindowTest.h"
// =============================================================================
// tcxImGui tests - CPU behavioral test (addressed Window, no native window/GPU).
//
// Built and run by CI on every push/PR across macOS / Windows / Linux via
// examples/build_all.py --addon-tests-only (exit 0 = pass, non-zero = fail).
// Drives a real Dear ImGui context through imguiHarness.h: clicks go in as
// ImGuiIO events, and the checks read what the MCP tools read (the frame
// registry and the touched record filled by the hooks in tcImGuiHooksImpl.h).
//
// Touched record (#322): only what a value hook reports is recorded.
//   - a toggle MenuItem(bool*) in a dropdown is recorded with its new value,
//     although the menu closes on the click
//   - Selectable(bool*) and Checkbox carry their new value
//   - RadioButton(int*) reports the variable under the pressed button's label
//   - a ListBox pick is recorded under the list box label with the index, not
//     under the item picked; a custom BeginListBox list under its label
//   - menu headers, action menu items, MenuItem(bool selected) used as a
//     toggle, plain Selectables and RadioButton(bool) are not recorded
//   - a Checkbox scrolled out of view still reports its variable
//   - a list box inside a combo popup owns the picks in it
//
// Setting values (#321): tcx_imgui_input on a value widget writes the value
// through the value hook, called as the MCP server calls it (the reply waits
// for the next frame).
//   - DragFloat2 (its center is the gap between the fields), DragFloat3,
//     ColorEdit4 (0-1 floats), SliderAngle (radians), Checkbox, Combo, InputInt,
//     RadioButton, ListBox, MenuItem(bool*), Selectable(bool*): the variable
//     holds the value, and the reply carries the value read back
//   - a wrong shape or type, a widget not drawn in the next frame, and a hand
//     edit that changes the value in the same frame are errors
//   - injected values are not recorded as touched
//   - tcx_imgui_click on a composite widget is an error; text fields still type
//   - the widget returns true in the write frame, so getter/setter copies,
//     CheckboxFlags and ColorPicker3 take the value (once, without Edited); a
//     clipped Checkbox is written; a copy that ignores the return value gets
//     the verify error; disabled and read-only widgets are refused; items with
//     no variable that take no text (an action MenuItem, RadioButton(label,
//     bool), a button) are errors and are not pressed
//   - every settable widget used as a copy applied only on true takes the
//     value, whichever return it leaves by (clipped, popup open, text mode)
//   - a disabled MenuItem / Selectable and the ReadOnly flags are refused; a
//     clamp or conversion after the return is ok with the value held
//   - a frame without imgui settles the reply at once, and the value it
//     dropped is not written later; a widget that runs past the value's
//     lifetime is not written; a window that renders no frame after the write
//     gets its reply at the check deadline, ok on the read-back
//   - RadioButton(int*): each button lists its own value (buttonValue); only
//     the button whose value it is takes a value, its handler runs once;
//     another button's value is refused by the tool, and by the hook when the
//     button's value changed since it was listed
//   - the value the variable already holds changes nothing (no handler runs,
//     ok); a mixed-state CheckboxFlags still takes false and true
//   - tcxNodeInspector does not record an injected value as a hand edit
// =============================================================================

#include "imguiHarness.h"
#include "../../../../core/tests/common/tcDisplayTest.h"
#include <tcxNodeInspector.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>

using namespace std;
using harness::callTool;
using harness::check;
using harness::ImGuiHarness;
using harness::touched;
using harness::touchedJson;

static bool isValue(const nlohmann::json& e, const char* widget, const nlohmann::json& value) {
    return e.is_object() && e.value("widget", "") == widget && e.contains("value") && e["value"] == value;
}

// Visible labels preserve full IDs for disambiguation and replies.
static void testHiddenLabels() {
    ImGuiHarness h;
    tcx::imgui::resetTouched();
    int folder = 0, a = 0, b = 0, save = 0, saveAlt = 0;
    bool checked = false;
    char text[32]{};
    h.setUi([&] {
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({500, 500});
        ImGui::Begin("Hidden labels");
        if (ImGui::Button("Open folder###open-folder")) ++folder;
        if (ImGui::Button("Open###a")) ++a;
        if (ImGui::Button("Open###b")) ++b;
        if (ImGui::Button("Save")) ++save;
        if (ImGui::Button("Save###alt")) ++saveAlt;
        ImGui::Button("##hidden");
        ImGui::Button("Plain");
        ImGui::Checkbox("Enabled##enabled", &checked);
        ImGui::InputText("Name###name", text, sizeof(text));
        ImGui::End();
    });
    h.frames(3);
    auto widgets = callTool(h, "tcx_imgui_get_widgets", nlohmann::json::object())["widgets"];
    auto listed = [&](const char* id, const char* label) {
        return std::any_of(widgets.begin(), widgets.end(), [&](const auto& w) {
            return w.value("id", "") == id && w.value("label", "?") == label;
        });
    };
    check("hidden labels: listing splits triple hash", listed("Open folder###open-folder", "Open folder"));
    check("hidden labels: ID-only widget remains listed", listed("##hidden", ""));
    check("hidden labels: plain label has no extra id", std::any_of(widgets.begin(), widgets.end(), [](const auto& w) {
        return w.value("label", "") == "Plain" && !w.contains("id");
    }));
    for (const char* label : {"Open folder", "Open folder###open-folder"}) {
        auto r = callTool(h, "tcx_imgui_click", {{"label", label}});
        h.frames(4);
        check("hidden labels: click accepts visible and full label",
              r.value("status", "") == "ok" && r.value("label", "") == "Open folder" &&
              r.value("id", "") == "Open folder###open-folder");
    }
    check("hidden labels: both folder clicks run", folder == 2);
    auto r = callTool(h, "tcx_imgui_click", {{"label", "Open"}});
    check("hidden labels: ambiguous reply names both full labels", r.value("status", "") == "error" &&
          r.value("message", "").find("Ambiguous") != std::string::npos &&
          r.value("message", "").find("Open###a") != std::string::npos &&
          r.value("message", "").find("Open###b") != std::string::npos);
    r = callTool(h, "tcx_imgui_click", {{"label", "Open###b"}});
    h.frames(4);
    check("hidden labels: full label disambiguates", r.value("status", "") == "ok" && a == 0 && b == 1);
    r = callTool(h, "tcx_imgui_click", {{"label", "Save"}});
    h.frames(4);
    check("hidden labels: exact full label wins over visible text",
          r.value("status", "") == "ok" && save == 1 && saveAlt == 0);
    r = callTool(h, "tcx_imgui_checkbox", {{"label", "Enabled"}, {"value", true}});
    h.frames(4);
    check("hidden labels: checkbox reply splits double hash", checked && r.value("label", "") == "Enabled" &&
          r.value("id", "") == "Enabled##enabled");
    r = callTool(h, "tcx_imgui_checkbox", {{"label", "Enabled##enabled"}, {"value", true}});
    check("hidden labels: no-change reply preserves id", r.value("action", "") == "no_change" &&
          r.value("label", "") == "Enabled" && r.value("id", "") == "Enabled##enabled");
    auto touched = callTool(h, "tcx_imgui_get_touched", nlohmann::json::object())["widgets"];
    check("hidden labels: touched reply splits label", std::any_of(touched.begin(), touched.end(), [](const auto& w) {
        return w.value("label", "") == "Enabled" && w.value("id", "") == "Enabled##enabled";
    }));
    r = callTool(h, "tcx_imgui_input", {{"label", "Enabled"}, {"text", false}});
    check("hidden labels: deferred value reply uses resolved full label", !checked &&
          r.value("label", "") == "Enabled" && r.value("id", "") == "Enabled##enabled");
    r = callTool(h, "tcx_imgui_input", {{"label", "Name"}, {"text", "hello"}});
    h.frames(6);
    check("hidden labels: text input reply splits label", std::strcmp(text, "hello") == 0 &&
          r.value("label", "") == "Name" && r.value("id", "") == "Name###name");
}

// ---------------------------------------------------------------------------
// Menus: a toggle item reports its new state; headers and action items are
// not recorded.
// ---------------------------------------------------------------------------
static void testMenus() {
    ImGuiHarness h;
    tcx::imgui::resetTouched();

    bool showGrid = false;
    bool autosave = false;   // MenuItem(label, shortcut, bool selected) used as a toggle
    h.setUi([&] {
        if (ImGui::BeginMainMenuBar()) {
            if (ImGui::BeginMenu("File")) {
                ImGui::MenuItem("Save");
                if (ImGui::MenuItem("Autosave", nullptr, autosave)) autosave = !autosave;
                ImGui::MenuItem("No variable", nullptr, (bool*)nullptr);
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("View")) {
                ImGui::MenuItem("Show Grid", nullptr, &showGrid);
                ImGui::EndMenu();
            }
            ImGui::EndMainMenuBar();
        }
    });
    h.frames(3);

    h.click("View");
    h.frames(2);
    check("menu: View opens", h.find("Show Grid") != nullptr);
    h.click("Show Grid");
    check("menu: Show Grid toggled on, menu closed", showGrid && h.find("Show Grid") == nullptr);
    nlohmann::json grid = touchedJson("Show Grid");
    check("menu: toggle item recorded with its new value (true)", isValue(grid, "checkbox", true));
    check("menu: toggle item reported as a bool", grid.is_object() && grid.value("valueType", "") == "bool");
    check("menu: toggle item not drawn right now (visible=false)", grid.is_object() && grid.value("visible", true) == false);

    h.click("File");
    h.frames(2);
    h.click("Save");
    h.click("File");
    h.frames(2);
    h.click("Autosave");
    check("menu: bool-selected toggle flipped by the app", autosave);
    h.click("File");
    h.frames(2);
    h.click("No variable");

    check("menu: header File not recorded", touched("File") == nullptr);
    check("menu: header View not recorded", touched("View") == nullptr);
    check("menu: action item Save not recorded", touched("Save") == nullptr);
    check("menu: MenuItem(bool selected) toggle not recorded", touched("Autosave") == nullptr);
    check("menu: MenuItem(bool* = NULL) not recorded", touched("No variable") == nullptr);
    check("menu: exactly one entry", tcx::imgui::getTouched().size() == 1);

    // Reopened, the item is drawn again and keeps its value
    h.click("View");
    h.frames(2);
    grid = touchedJson("Show Grid");
    check("menu: reopened, still true and visible",
          isValue(grid, "checkbox", true) && grid.value("visible", false) == true);
    const tcx::imgui::WidgetInfo* w = h.find("Show Grid");
    check("menu: get_widgets lists the toggle item's value",
          w && w->value.kind == ImGuiTcValueKind_Bool && w->value.bytes.size() == 1 && w->value.bytes[0] == 1);
}

// ---------------------------------------------------------------------------
// A panel of pick widgets
// ---------------------------------------------------------------------------
static void testPanel() {
    ImGuiHarness h;
    tcx::imgui::resetTouched();

    bool enabled = false, pinned = false, flagRadio = false;
    int mode = 0, fruit = 1, color = 0;
    static const char* fruits[] = {"Apple", "Banana", "Cherry"};
    static const char* colors[] = {"Red", "Green", "Blue"};
    h.setUi([&] {
        ImGui::SetNextWindowPos(ImVec2(10, 30));
        ImGui::SetNextWindowSize(ImVec2(500, 700));
        ImGui::Begin("Params");
        ImGui::Checkbox("enabled", &enabled);
        ImGui::Selectable("pinned", &pinned);
        ImGui::Selectable("plain");
        ImGui::RadioButton("Mode A", &mode, 0);
        ImGui::SameLine();
        ImGui::RadioButton("Mode B", &mode, 1);
        if (ImGui::RadioButton("flag radio", flagRadio)) flagRadio = !flagRadio;
        ImGui::ListBox("fruit", &fruit, fruits, 3);
        if (ImGui::BeginListBox("custom list", ImVec2(0, 80))) {
            for (int i = 0; i < 3; i++) {
                if (ImGui::Selectable(colors[i], color == i)) color = i;
            }
            ImGui::EndListBox();
        }
        ImGui::End();
    });
    h.frames(3);

    h.click("enabled");
    check("checkbox: toggled", enabled);
    check("checkbox: recorded with its value (true)", isValue(touchedJson("enabled"), "checkbox", true));

    h.click("pinned");
    check("selectable(bool*): toggled", pinned);
    check("selectable(bool*): recorded with its new value (true)", isValue(touchedJson("pinned"), "checkbox", true));

    h.click("plain");
    check("selectable: plain Selectable not recorded", touched("plain") == nullptr);

    h.click("Mode B");
    check("radio: mode set to 1", mode == 1);
    nlohmann::json modeB = touchedJson("Mode B");
    check("radio: pressed button recorded with the variable (1)", isValue(modeB, "radio", 1));
    check("radio: reported as an int", modeB.is_object() && modeB.value("valueType", "") == "int");
    check("radio: button not pressed not recorded", touched("Mode A") == nullptr);

    h.click("flag radio");
    check("radio: RadioButton(bool) toggled by the app", flagRadio);
    check("radio: RadioButton(bool) not recorded", touched("flag radio") == nullptr);

    h.click("Apple");
    check("listbox: fruit set to 0", fruit == 0);
    nlohmann::json lb = touchedJson("fruit");
    check("listbox: recorded under its label with the index (0)", isValue(lb, "listbox", 0));
    check("listbox: in the panel's window",
          lb.is_object() && lb.value("window", "") == "Params" && lb.value("visible", false) == true);
    check("listbox: item picked not recorded", touched("Apple") == nullptr);
    const tcx::imgui::WidgetInfo* w = h.find("fruit");
    check("listbox: get_widgets lists it under its label with the index",
          w && w->windowName == "Params" && w->value.kind == ImGuiTcValueKind_ListBox &&
          w->value.bytes.size() == 4 && w->value.bytes[0] == 0);

    h.click("Green");
    check("custom listbox: color set to 1", color == 1);
    nlohmann::json custom = touchedJson("custom list");
    check("custom listbox: recorded under its label, without a value",
          custom.is_object() && custom.value("widget", "") == "listbox" && !custom.contains("value") &&
          custom.value("window", "") == "Params");
    check("custom listbox: item picked not recorded", touched("Green") == nullptr);
    check("custom listbox: get_widgets lists it under its label", h.find("custom list") != nullptr);

    check("panel: exactly the value widgets recorded", tcx::imgui::getTouched().size() == 5);
}

// ---------------------------------------------------------------------------
// A Checkbox scrolled out of view still reports the variable
// ---------------------------------------------------------------------------
static void testClippedCheckbox() {
    ImGuiHarness h;
    tcx::imgui::resetTouched();

    bool pushDown = false, farBox = false, nearBox = false;
    h.setUi([&] {
        ImGui::SetNextWindowPos(ImVec2(10, 30));
        ImGui::SetNextWindowSize(ImVec2(300, 200));
        ImGui::Begin("Scroll");
        ImGui::Checkbox("near", &nearBox);
        if (pushDown) ImGui::Dummy(ImVec2(10, 1000));
        ImGui::Checkbox("far", &farBox);
        ImGui::End();
    });
    h.frames(3);
    h.click("far");
    check("clipped checkbox: toggled on by hand", farBox && isValue(touchedJson("far"), "checkbox", true));
    h.click("near");   // move the nav focus off "far": ImGui never clips the focused item

    pushDown = true;   // now below the window's bottom edge: clipped
    h.frames(2);
    farBox = false;       // changed from code while clipped
    h.frames(2);
    const tcx::imgui::WidgetInfo* w = h.find("far");
    check("clipped checkbox: listed with its value",
          w && w->value.kind == ImGuiTcValueKind_Bool && w->value.bytes.size() == 1 && w->value.bytes[0] == 0);
    check("clipped checkbox: touched entry follows the variable", isValue(touchedJson("far"), "checkbox", false));
}

// ---------------------------------------------------------------------------
// A custom list box inside a custom combo's popup owns its picks
// ---------------------------------------------------------------------------
static void testListBoxInCombo() {
    ImGuiHarness h;
    tcx::imgui::resetTouched();

    int shape = 0;
    static const char* shapes[] = {"Square", "Circle", "Star"};
    h.setUi([&] {
        ImGui::SetNextWindowPos(ImVec2(10, 30));
        ImGui::SetNextWindowSize(ImVec2(400, 300));
        ImGui::Begin("Shapes");
        if (ImGui::BeginCombo("shape", shapes[shape])) {
            if (ImGui::BeginListBox("shape list", ImVec2(0, 80))) {
                for (int i = 0; i < 3; i++) {
                    if (ImGui::Selectable(shapes[i], shape == i)) shape = i;
                }
                ImGui::EndListBox();
            }
            ImGui::EndCombo();
        }
        ImGui::End();
    });
    h.frames(3);
    h.click("shape");
    h.frames(2);
    check("listbox in combo: popup open", h.find("Circle") != nullptr);
    h.click("Circle");
    check("listbox in combo: picked", shape == 1);
    check("listbox in combo: recorded under the list box", touched("shape list") != nullptr);
    check("listbox in combo: not recorded under the combo", touched("shape") == nullptr);
}

// ---------------------------------------------------------------------------
// Entry/exit value comparisons and popup routing (#345).
// ---------------------------------------------------------------------------
static void testUnchangedPicksAndComboPreview() {
    ImGuiHarness h;
    tcx::imgui::resetTouched();
    int quality = 0, fruit = 0;
    bool showCombo = true, hideOnPick = false;
    bool pickFrameHasText = true;
    static const char* qualities[] = {"Low", "Medium", "High"};
    static const char* fruits[] = {"Apple", "Banana", "Cherry"};
    h.setUi([&] {
        ImGui::SetNextWindowPos(ImVec2(10, 30));
        ImGui::SetNextWindowSize(ImVec2(500, 500));
        ImGui::Begin("Picks");
        if (showCombo && ImGui::Combo("quality", &quality, qualities, 3)) {
            auto& cs = tcx::imgui::detail::contexts()[h.context()];
            pickFrameHasText = cs.currentFrame[cs.currentIdMap.at(ImGui::GetID("quality"))].value.hasText;
            if (hideOnPick) showCombo = false;
        }
        ImGui::ListBox("fruit", &fruit, fruits, 3);
        ImGui::End();
    });
    h.frames(3);
    h.click("quality");
    h.click("Low");
    check("combo: current item re-picked, nothing recorded",
          quality == 0 && tcx::imgui::getTouched().empty());
    h.click("Apple");
    check("listbox: current item re-picked, nothing recorded",
          fruit == 0 && tcx::imgui::getTouched().empty());
    h.click("Banana");
    check("listbox: new pick recorded", fruit == 1 && isValue(touchedJson("fruit"), "listbox", 1));
    h.click("quality");
    h.click("Medium");
    check("combo: new pick recorded", quality == 1 && isValue(touchedJson("quality"), "combo", 1));
    check("combo: pick frame does not pair index with old preview", !pickFrameHasText);
    const auto* w = h.find("quality");
    check("combo: next frame restores the matching item",
          w && w->value.hasText && w->value.text == "Medium" && touchedJson("quality").value("item", "") == "Medium");
    hideOnPick = true;
    pickFrameHasText = true;   // reset so the check below covers the second pick
    h.click("quality");
    h.click("High");
    const auto entry = touchedJson("quality");
    check("combo: touched combo hidden after pick keeps new index",
          quality == 2 && !showCombo && h.find("quality") == nullptr && isValue(entry, "combo", 2));
    check("combo: hidden after pick retains no stale item", !pickFrameHasText && !entry.contains("item"));
}

static void testCustomFilters() {
    // Both custom openers route picks, but an InputText belongs to itself.
    for (bool listBox : {false, true}) {
        ImGuiHarness h;
        tcx::imgui::resetTouched();
        char filter[32] = "";
        bool picked = false;
        const char* label = listBox ? "filtered list" : "filtered combo";
        h.setUi([&] {
            ImGui::SetNextWindowPos(ImVec2(10, 30));
            ImGui::SetNextWindowSize(ImVec2(500, 500));
            ImGui::Begin("Filter");
            bool open = listBox ? ImGui::BeginListBox(label, ImVec2(300, 150)) : ImGui::BeginCombo(label, "Choose");
            if (open) {
                ImGui::InputText("##Filter", filter, sizeof(filter));
                if (ImGui::Selectable("Pick me")) picked = true;
                if (listBox) ImGui::EndListBox(); else ImGui::EndCombo();
            }
            ImGui::End();
        });
        h.frames(3);
        if (!listBox) h.click(label);
        check(string(label) + ": filter visible", h.click("##Filter"));
        ImGui::GetIO().AddInputCharactersUTF8("ab");
        h.frames(2);
        check(string(label) + ": filter typing recorded alone",
              strcmp(filter, "ab") == 0 && touched("##Filter") && !touched(label) && tcx::imgui::getTouched().size() == 1);
        if (!listBox) {
            ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, true);
            h.frame();
            ImGui::GetIO().AddKeyEvent(ImGuiKey_Escape, false);
            h.frame();
            h.clickAt(ImVec2(450, 400)); // close even if Escape only deactivated the input
            check("filtered combo: closed without a touched combo", !h.find("##Filter") && !touched(label));
            h.click(label);
        }
        h.click("Pick me");
        // A custom list box reports its opener before the pick; redraw for its value kind.
        h.frame();
        check(string(label) + ": Selectable pick routes to owner", picked && touched(label) && !touched("Pick me"));
    }
}

static void testColorDropAndLargeDrag() {
    ImGuiHarness h;
    tcx::imgui::resetTouched();
    const float payload[] = {0.8f, 0.2f, 0.4f, 0.6f};
    float color[] = {0.1f, 0.3f, 0.5f, 1.0f};
    double values[8] = {};
    ImVec2 source, target, lastComponent;
    bool delivered = false;
    h.setUi([&] {
        ImGui::SetNextWindowPos(ImVec2(10, 30));
        ImGui::SetNextWindowSize(ImVec2(850, 500));
        ImGui::Begin("Drag and drop");
        ImGui::Button("Color source");
        source = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()).GetCenter();
        if (ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload(IMGUI_PAYLOAD_TYPE_COLOR_4F, payload, sizeof(payload));
            ImGui::TextUnformatted("Color");
            ImGui::EndDragDropSource();
        }
        if (ImGui::ColorEdit4("tint", color, ImGuiColorEditFlags_NoInputs)) delivered = true;
        target = ImVec2(ImGui::GetItemRectMin().x + 8, ImGui::GetItemRectMin().y + 8);
        ImGui::SetNextItemWidth(720);
        ImVec2 start = ImGui::GetCursorScreenPos();
        ImGui::DragScalarN("many doubles", ImGuiDataType_Double, values, 8, 1.0f);
        lastComponent = ImVec2(start.x + 690, start.y + ImGui::GetFrameHeight() * 0.5f);
        ImGui::End();
    });
    h.frames(3);
    h.mouseMove(source);
    h.mouseButton(true);
    h.mouseMove(ImVec2(source.x + 20, source.y));
    h.mouseMove(target);
    h.frame(); // target accepts the payload before delivery
    h.mouseButton(false);
    h.frame();
    check("color drop: payload delivered into the variable", delivered && memcmp(color, payload, sizeof(color)) == 0);
    const auto* tint = touched("tint");
    check("color drop: untouched ColorEdit4 recorded",
          tint && tint->value.bytes.size() == sizeof(color) &&
          memcmp(tint->value.bytes.data(), payload, sizeof(color)) == 0 &&
          isValue(touchedJson("tint"), "color", nlohmann::json::array({0.8, 0.2, 0.4, 0.6})));
    h.mouseMove(lastComponent);
    h.mouseButton(true);
    h.mouseMove(ImVec2(lastComponent.x + 30, lastComponent.y));
    h.mouseMove(ImVec2(lastComponent.x + 60, lastComponent.y));
    h.mouseButton(false);
    const auto* entry = touched("many doubles");
    check("DragScalarN: eighth double changed by dragging", values[7] != 0.0);
    check("DragScalarN: all eight doubles recorded",
          entry && entry->value.components == 8 && entry->value.bytes.size() == sizeof(values) &&
          memcmp(entry->value.bytes.data(), values, sizeof(values)) == 0);
}

static void testSnapshotPairingAndRouting() {
    ImGuiHarness h;
    tcx::imgui::resetTouched();
    bool checked = false, disableDuringCall = false;
    int selection = 0;
    // A getter may submit another value widget while the enclosing Combo or
    // ListBox is active. Its ItemInfo runs with that inner snapshot on top.
    struct GetterData { bool* checked; bool* disable; } data{&checked, &disableDuringCall};
    auto getter = [](void* ptr, int index) -> const char* {
        auto& d = *static_cast<GetterData*>(ptr);
        if (*d.disable) tcx::imgui::disableCollection();
        if (index == 0 && (ImGui::GetCurrentContext()->BeginComboDepth > 0 ||
                          (ImGui::GetCurrentWindow()->Flags & ImGuiWindowFlags_ChildWindow)))
            ImGui::Checkbox("nested option", d.checked);
        return index == 0 ? "First" : "Second";
    };
    bool listBox = false;
    h.setUi([&] {
        ImGui::SetNextWindowPos(ImVec2(10, 30));
        ImGui::SetNextWindowSize(ImVec2(500, 500));
        ImGui::Begin("Nested snapshots");
        if (listBox) ImGui::ListBox("owner", &selection, getter, &data, 2);
        else ImGui::Combo("owner", &selection, getter, &data, 2);
        ImGui::End();
    });
    h.frames(3);
    h.click("owner");
    h.click("nested option");
    check("snapshot search: inner value does not touch plain Combo",
          checked && touched("nested option") && !touched("owner") && selection == 0);
    h.clickAt(ImVec2(450, 400));
    listBox = true;
    checked = false;
    tcx::imgui::resetTouched();
    h.frames(3);
    h.click("nested option");
    check("snapshot search: inner value does not touch plain ListBox",
          checked && touched("nested option") && !touched("owner") && selection == 0);
    auto& cs = tcx::imgui::detail::contexts()[h.context()];
    check("snapshot stack: nested scopes all popped", cs.valueSnapshotDepth == 0);
    const auto* storage = cs.valueSnapshots[0].bytes.data();
    h.frame();
    check("snapshot stack: byte storage reused across frames", storage == cs.valueSnapshots[0].bytes.data());
    disableDuringCall = true;
    h.frame();
    check("snapshot stack: disabled during call still pops", cs.valueSnapshotDepth == 0);
    disableDuringCall = false;
    tcx::imgui::enableCollection();
    h.frame();
    check("snapshot stack: re-enabled collection stays paired", cs.valueSnapshotDepth == 0);
}

// ---------------------------------------------------------------------------
// tcx_imgui_input writes values through the value hook (#321)
// ---------------------------------------------------------------------------
static nlohmann::json input(ImGuiHarness& h, const string& label, const string& text, bool* deferred = nullptr) {
    return callTool(h, "tcx_imgui_input", {{"label", label}, {"text", text}}, deferred);
}

static bool isOk(const nlohmann::json& r) { return r.is_object() && r.value("status", "") == "ok"; }
static bool isError(const nlohmann::json& r) { return r.is_object() && r.value("status", "") == "error"; }

// SliderAngle input uses the variable's radians, like both reporting tools (#325).
static void testSliderAngleInput() {
    ImGuiHarness h;
    tcx::imgui::resetTouched();
    float heading = 0;
    int changes = 0;
    string displayed;
    h.setUi([&] {
        ImGui::SetNextWindowPos(ImVec2(10, 10));
        ImGui::SetNextWindowSize(ImVec2(400, 150));
        ImGui::Begin("Angles");
        ImGui::LogToBuffer();
        if (ImGui::SliderAngle("heading", &heading)) ++changes;
        displayed = h.context()->LogBuffer.c_str();
        ImGui::LogFinish();
        ImGui::End();
    });
    h.frames(3);

    auto angleEntry = [&](const char* tool) {
        const auto reply = callTool(h, tool, nlohmann::json::object());
        if (reply.contains("widgets")) {
            for (const auto& entry : reply["widgets"]) {
                if (entry.value("label", "") == "heading") return entry;
            }
        }
        return nlohmann::json::object();
    };
    auto reportsRadians = [](const nlohmann::json& entry, float expected) {
        return entry.is_object() && entry.value("widget", "") == "slider_angle" &&
               entry.value("unit", "") == "rad" && entry.contains("value") &&
               entry["value"].is_number() && entry["value"].get<float>() == expected;
    };

    for (float radians : {0.0f, 0.7854f, 1.5708f, -tc::TAU / 3, tc::TAU}) {
        heading = radians;
        h.frame();
        auto entry = angleEntry("tcx_imgui_get_widgets");
        check("angle: get_widgets reports the variable in radians", reportsRadians(entry, radians));
        const int before = changes;
        auto reply = input(h, "heading", entry.value("value", nlohmann::json()).dump());
        check("angle: writing the reported value back leaves it exactly unchanged",
              isOk(reply) && reportsRadians(reply, radians) && heading == radians && changes == before);
    }

    const float quarterTurn = tc::TAU / 4;
    auto reply = input(h, "heading", nlohmann::json(quarterTurn).dump());
    check("angle: TAU/4 input and reply are radians",
          isOk(reply) && heading == quarterTurn && reportsRadians(reply, quarterTurn));
    check("angle: the unchanged widget format displays 90 deg",
          displayed.find("90 deg") != string::npos);

    // Read a real hand edit through get_touched, then write that value back.
    check("angle: widget available for a hand edit", h.click("heading"));
    const float edited = heading;
    auto entry = angleEntry("tcx_imgui_get_touched");
    check("angle: get_touched reports the hand edit in radians", reportsRadians(entry, edited));
    const int before = changes;
    reply = input(h, "heading", entry.value("value", nlohmann::json()).dump());
    check("angle: writing the touched value back leaves it exactly unchanged",
          isOk(reply) && reportsRadians(reply, edited) && heading == edited && changes == before);

    for (const char* text : {"abc", "", "nan", "inf", "-inf", "1e999", "1e39", "1.5junk", "1 2"}) {
        bool deferred = false;
        reply = input(h, "heading", text, &deferred);
        check(string("angle: invalid input returns status/error and message: ") + text,
              isError(reply) && reply.contains("message") && reply["message"].is_string() &&
              !reply["message"].get<string>().empty() && !deferred);
        h.frame();
        check("angle: invalid input leaves the variable unchanged", heading == edited && changes == before);
    }
}

static void testValueInput() {
    ImGuiHarness h;
    tcx::imgui::resetTouched();

    float v2[2] = {1, 2};
    float v3[3] = {1, 2, 3};
    float tint[4] = {1, 1, 1, 1};
    float angle = 0;
    bool flag = false, showGrid = false, pinned = false;
    int quality = 0, mode = 0, fruit = 1, count = 5;
    unsigned char level = 3;
    float extra = 0;
    bool drawExtra = true;
    char name[64] = "old";
    static const char* qualities[] = {"Low", "Medium", "High"};
    static const char* fruits[] = {"Apple", "Banana", "Cherry"};
    h.setUi([&] {
        ImGui::SetNextWindowPos(ImVec2(10, 10));
        ImGui::SetNextWindowSize(ImVec2(600, 740));
        ImGui::Begin("Values");
        ImGui::SetNextItemWidth(200);
        ImGui::DragFloat2("##v2", v2);
        ImGui::DragFloat3("position", v3);
        ImGui::ColorEdit4("tint", tint);
        ImGui::SliderAngle("angle", &angle);
        ImGui::Checkbox("flag", &flag);
        ImGui::Combo("quality", &quality, qualities, 3);
        ImGui::InputInt("count", &count);
        ImGui::DragScalar("level", ImGuiDataType_U8, &level);
        ImGui::RadioButton("Mode A", &mode, 0);
        ImGui::SameLine();
        ImGui::RadioButton("Mode B", &mode, 1);
        ImGui::ListBox("fruit", &fruit, fruits, 3);
        ImGui::MenuItem("Show Grid", nullptr, &showGrid);
        ImGui::Selectable("pinned", &pinned);
        ImGui::InputText("name", name, sizeof(name));
        if (drawExtra) ImGui::SliderFloat("extra", &extra, 0, 1);
        ImGui::End();
    });
    h.frames(3);

    // The DragFloat2 of the issue: its center is the gap between the fields.
    const tcx::imgui::WidgetInfo* w = h.find("##v2");
    if (w) {
        const float mid = w->rect.GetCenter().x;
        const float fieldW = (200 - ImGui::GetStyle().ItemInnerSpacing.x) / 2;
        check("setup: DragFloat2 center is in the gap between its fields",
              mid > w->rect.Min.x + fieldW && mid < w->rect.Min.x + fieldW + ImGui::GetStyle().ItemInnerSpacing.x);
    } else {
        check("setup: DragFloat2 listed", false);
    }

    bool deferred = false;
    int frames = 0;
    nlohmann::json r = callTool(h, "tcx_imgui_input", {{"label", "##v2"}, {"text", "[5, 6.5]"}}, &deferred, &frames);
    check("input: DragFloat2 set, reply after the write frame and the check frame",
          isOk(r) && deferred && frames == 2 && v2[0] == 5 && v2[1] == 6.5f);
    check("input: reply carries the value read back", r.is_object() && r.contains("value") && r["value"] == nlohmann::json({5, 6.5}));

    r = input(h, "position", "[0.5, -1, 2.25]");
    check("input: DragFloat3 set", isOk(r) && v3[0] == 0.5f && v3[1] == -1 && v3[2] == 2.25f);

    r = input(h, "tint", "[0.25, 0.5, 0.75, 0.125]");
    check("input: ColorEdit4 set as 0-1 floats",
          isOk(r) && tint[0] == 0.25f && tint[1] == 0.5f && tint[2] == 0.75f && tint[3] == 0.125f);

    r = input(h, "angle", "1.5");
    check("input: SliderAngle set in radians", isOk(r) && angle == 1.5f);

    r = input(h, "flag", "true");
    check("input: Checkbox set", isOk(r) && flag);

    r = input(h, "quality", "2");
    check("input: Combo set by index", isOk(r) && quality == 2);
    h.frame();
    w = h.find("quality");
    check("input: Combo shows the new item", w && w->value.hasText && w->value.text == "High");

    r = input(h, "count", "42");
    check("input: InputInt set", isOk(r) && count == 42);

    r = input(h, "Mode B", "1");
    check("input: RadioButton sets the group's variable to its own value",
          isOk(r) && mode == 1 && r.value("buttonValue", -1) == 1);

    r = input(h, "fruit", "2");
    check("input: ListBox set by index", isOk(r) && fruit == 2);

    r = input(h, "Show Grid", "true");
    check("input: MenuItem(bool*) set", isOk(r) && showGrid);

    r = input(h, "pinned", "true");
    check("input: Selectable(bool*) set", isOk(r) && pinned);

    // Injected values are not edits through the widget
    h.frame();
    check("input: injected values not recorded as touched", tcx::imgui::getTouched().empty());

    // Shape and type errors: nothing is written, and the reply says so
    r = input(h, "position", "[1, 2]");
    check("error: DragFloat3 given 2 values", isError(r) && v3[0] == 0.5f);
    r = input(h, "position", "7");
    check("error: DragFloat3 given a single number", isError(r) && v3[0] == 0.5f);
    r = input(h, "tint", "[1, \"x\", 0, 1]");
    check("error: ColorEdit4 given a string element", isError(r) && tint[0] == 0.25f);
    r = input(h, "flag", "0");
    check("error: Checkbox given a number", isError(r) && flag);
    r = input(h, "quality", "1.5");
    check("error: Combo given a fraction", isError(r) && quality == 2);
    r = input(h, "level", "300");
    check("error: uint8 drag given 300 (out of the type's range)", isError(r) && level == 3);
    r = input(h, "angle", "1e39");
    check("error: float given a number past FLT_MAX", isError(r) && angle == 1.5f);
    r = input(h, "angle", "fast");
    check("error: text that is not JSON", isError(r) && angle == 1.5f);
    r = input(h, "level", "200");
    check("input: uint8 drag set (no clamp to the widget's range)", isOk(r) && level == 200);

    // Not drawn in the frame after the call: error, and nothing is written later
    drawExtra = false;
    r = input(h, "extra", "0.75");
    check("error: widget not drawn in the next frame", isError(r) && extra == 0);
    drawExtra = true;
    h.frames(2);
    check("error: the dropped value is not written when the widget is drawn again", extra == 0);

    // Read back: a hand click on the checkbox in the same frame flips the
    // value just written, and the tool reports it instead of ok.
    flag = false;
    h.frames(2);
    w = h.find("flag");
    if (w) {
        h.mouseMove(w->rect.GetCenter());
        h.mouseButton(true);
        ImGui::SetCurrentContext(h.context());
        ImGui::GetIO().AddMouseButtonEvent(0, false);   // lands in the frame of the call
        r = input(h, "flag", "true");
        check("read-back: changed by a click in the same frame is an error", isError(r) && !flag);
        check("read-back: error carries the value the variable holds",
              r.is_object() && r.contains("value") && r["value"] == false);
    } else {
        check("read-back: checkbox listed", false);
    }

    // tcx_imgui_click on a composite widget
    r = callTool(h, "tcx_imgui_click", {{"label", "position"}});
    check("click: composite DragFloat3 is an error", isError(r));
    r = callTool(h, "tcx_imgui_click", {{"label", "##v2"}});
    check("click: composite DragFloat2 is an error", isError(r));
    r = callTool(h, "tcx_imgui_click", {{"label", "tint"}});
    check("click: composite ColorEdit4 is an error", isError(r));
    h.frames(2);
    check("click: nothing changed", v3[0] == 0.5f && v2[0] == 5 && tint[0] == 0.25f);
    r = callTool(h, "tcx_imgui_click", {{"label", "pinned"}});
    h.frames(4);
    check("click: a single widget is still clicked", isOk(r) && !pinned);

    // Text fields are still typed into
    r = input(h, "name", "hello", &deferred);
    h.frames(12);
    check("text: typed, answered at once", isOk(r) && !deferred && std::strcmp(name, "hello") == 0);
}

// ---------------------------------------------------------------------------
// The widget returns true in the frame a value is written (#321 decision),
// the next frame checks the variable kept it, and disabled / read-only widgets
// are refused.
// ---------------------------------------------------------------------------
struct FakeNode {
    float x = 0;
    float getX() const { return x; }
    void setX(float v) { x = v; }
};

static void testValueInputReturnsTrue() {
    ImGuiHarness h;
    tcx::imgui::resetTouched();

    FakeNode node;
    unsigned int bits = 0;
    float pick[3] = {1, 1, 1};
    float counted = 0;
    int count = 0;
    bool editedSeen = false, farBox = false, boolRadio = false;
    int presses = 0;
    float model = 2;              // copied into `ignored` every frame, the return value ignored
    float disabledV = 1, readOnlyV = 1;
    h.setUi([&] {
        ImGui::SetNextWindowPos(ImVec2(10, 10));
        ImGui::SetNextWindowSize(ImVec2(600, 740));
        ImGui::Begin("Copies");
        float x = node.getX();
        if (ImGui::DragFloat("node x", &x)) node.setX(x);
        ImGui::CheckboxFlags("bit 2", &bits, 4u);
        ImGui::ColorPicker3("picker", pick);
        if (ImGui::DragFloat("counted", &counted)) {
            ++count;
            editedSeen |= ImGui::IsItemEdited();
        }
        float ignored = model;
        ImGui::DragFloat("ignored", &ignored);
        ImGui::BeginDisabled();
        ImGui::DragFloat("disabled", &disabledV);
        ImGui::EndDisabled();
        ImGui::InputFloat("read only", &readOnlyV, 0, 0, "%.3f", ImGuiInputTextFlags_ReadOnly);
        ImGui::MenuItem("action");
        if (ImGui::RadioButton("bool radio", boolRadio)) boolRadio = !boolRadio;
        if (ImGui::Button("press")) ++presses;
        ImGui::End();

        ImGui::SetNextWindowPos(ImVec2(620, 10));
        ImGui::SetNextWindowSize(ImVec2(300, 200));
        ImGui::Begin("Far");
        ImGui::Dummy(ImVec2(10, 1000));
        ImGui::Checkbox("far", &farBox);   // below the window's bottom edge: clipped
        ImGui::End();
    });
    h.frames(3);

    nlohmann::json r = input(h, "node x", "3.5");
    check("returns true: getter/setter copy takes the value", isOk(r) && node.x == 3.5f);

    r = input(h, "bit 2", "true");
    check("returns true: CheckboxFlags sets the bit", isOk(r) && bits == 4u);

    r = input(h, "picker", "[0.25, 0.5, 0.75]");
    check("returns true: ColorPicker3 set", isOk(r) && pick[0] == 0.25f && pick[1] == 0.5f && pick[2] == 0.75f);

    r = input(h, "counted", "7");
    h.frames(3);
    check("returns true: exactly once per injection", isOk(r) && counted == 7 && count == 1);
    check("returns true: IsItemEdited() not set", !editedSeen);

    const tcx::imgui::WidgetInfo* w = h.find("far");
    check("clipped checkbox: listed with a bool value", w && w->value.kind == ImGuiTcValueKind_Bool);
    r = input(h, "far", "true");
    check("clipped checkbox: written", isOk(r) && farBox);

    r = input(h, "ignored", "5");
    check("verify: a copy that ignores the return value is an error",
          isError(r) && r.value("message", "").find("cannot be set from MCP") != std::string::npos);
    check("verify: the error carries the value the variable went back to",
          r.is_object() && r.contains("value") && r["value"] == 2);

    r = input(h, "disabled", "5");
    check("refused: widget inside BeginDisabled()",
          isError(r) && disabledV == 1 && r.value("message", "").find("disabled") != std::string::npos);
    r = input(h, "read only", "5");
    check("refused: read-only InputFloat",
          isError(r) && readOnlyV == 1 && r.value("message", "").find("read-only") != std::string::npos);

    r = input(h, "action", "true");
    check("no variable: an action MenuItem is an error, not typed into",
          isError(r) && r.value("message", "").find("use tcx_imgui_click") != std::string::npos);
    r = input(h, "bool radio", "true");
    h.frames(3);
    check("no variable: RadioButton(label, bool) is an error, not pressed",
          isError(r) && !boolRadio && r.value("message", "").find("no variable") != std::string::npos);
    r = input(h, "press", "1");
    h.frames(3);
    check("no variable: a button is an error pointing at tcx_imgui_click, not pressed",
          isError(r) && presses == 0 &&
          r.value("message", "").find("has no value to set; to press it, use tcx_imgui_click") != std::string::npos);

    h.frame();
    check("returns true: injected values not recorded as touched", tcx::imgui::getTouched().empty());
}

// ---------------------------------------------------------------------------
// Every settable widget used as a copy the app applies only when the widget
// returns true (`T c = model; if (Widget(&c)) model = c;`): the model takes
// the injected value, whichever return the widget leaves by.
// ---------------------------------------------------------------------------
static void testCopyOnReturn() {
    ImGuiHarness h;
    tcx::imgui::resetTouched();

    float drag3M[3] = {0, 0, 0}, slider2M[2] = {0, 0}, colorM[4] = {1, 1, 1, 1}, picker4M[4] = {1, 1, 1, 1};
    float sliderM = 0, angleM = 0, vsliderM = 0, inputFloatM = 0, tempDragM = 0, tempSliderM = 0;
    int inputStepM = 0, inputEnterM = 0, input2M[2] = {0, 0}, comboM = 0, comboOpenM = 0, listM = 0,
        listClippedM = 0, radioM = 0;
    bool selM = false, menuM = false, farM = false, nearM = false;
    bool clipList = false;
    static const char* items[] = {"Zero", "One", "Two"};
    // Copy `model` into a local, run the widget on it, copy it back on true
    #define COPY_ON_TRUE(model, call) \
        do { auto c = model; if (call) model = c; } while (0)
    #define COPY_ARRAY_ON_TRUE(model, call) \
        do { decltype(model) c; std::memcpy(c, model, sizeof(c)); if (call) std::memcpy(model, c, sizeof(c)); } while (0)
    h.setUi([&] {
        ImGui::SetNextWindowPos(ImVec2(10, 10));
        ImGui::SetNextWindowSize(ImVec2(600, 740));
        ImGui::Begin("Copies");
        COPY_ARRAY_ON_TRUE(drag3M, ImGui::DragFloat3("c drag3", c));
        COPY_ON_TRUE(sliderM, ImGui::SliderFloat("c slider", &c, 0, 10));
        COPY_ARRAY_ON_TRUE(slider2M, ImGui::SliderFloat2("c slider2", c, 0, 10));
        COPY_ON_TRUE(angleM, ImGui::SliderAngle("c angle", &c));
        COPY_ON_TRUE(vsliderM, ImGui::VSliderFloat("c vslider", ImVec2(20, 60), &c, 0, 10));
        COPY_ON_TRUE(inputStepM, ImGui::InputInt("c input step", &c));
        COPY_ON_TRUE(inputFloatM, ImGui::InputFloat("c input float", &c));
        COPY_ON_TRUE(inputEnterM, ImGui::InputInt("c input enter", &c, 1, 100, ImGuiInputTextFlags_EnterReturnsTrue));
        COPY_ARRAY_ON_TRUE(input2M, ImGui::InputInt2("c input2", c));
        COPY_ARRAY_ON_TRUE(colorM, ImGui::ColorEdit4("c color", c));
        COPY_ON_TRUE(comboM, ImGui::Combo("c combo", &c, items, 3));
        COPY_ON_TRUE(comboOpenM, ImGui::Combo("c combo open", &c, items, 3));
        COPY_ON_TRUE(listM, ImGui::ListBox("c list", &c, items, 3));
        COPY_ON_TRUE(radioM, ImGui::RadioButton("c radio", &c, 1));
        COPY_ON_TRUE(selM, ImGui::Selectable("c selectable", &c));
        COPY_ON_TRUE(menuM, ImGui::MenuItem("c menu item", nullptr, &c));
        COPY_ON_TRUE(tempDragM, ImGui::DragFloat("c temp drag", &c));
        COPY_ON_TRUE(tempSliderM, ImGui::SliderFloat("c temp slider", &c, 0, 10));
        ImGui::End();

        ImGui::SetNextWindowPos(ImVec2(620, 10));
        ImGui::SetNextWindowSize(ImVec2(300, 400));
        ImGui::Begin("Big");
        COPY_ARRAY_ON_TRUE(picker4M, ImGui::ColorPicker4("c picker4", c));
        ImGui::End();

        ImGui::SetNextWindowPos(ImVec2(620, 420));
        ImGui::SetNextWindowSize(ImVec2(300, 200));
        ImGui::Begin("Far");
        ImGui::Checkbox("c near", &nearM);
        // Scrolled out of view once clipList is set (listed while visible)
        ImGui::Dummy(ImVec2(10, clipList ? 1000.0f : 1.0f));
        COPY_ON_TRUE(listClippedM, ImGui::ListBox("c list clipped", &c, items, 3));
        ImGui::Dummy(ImVec2(10, 1000));
        COPY_ON_TRUE(farM, ImGui::Checkbox("c far", &c));   // below the window's bottom edge: clipped
        ImGui::End();
    });
    #undef COPY_ON_TRUE
    #undef COPY_ARRAY_ON_TRUE
    h.frames(3);

    nlohmann::json r = input(h, "c drag3", "[1, 2, 3]");
    check("copy on true: DragFloat3", isOk(r) && drag3M[0] == 1 && drag3M[1] == 2 && drag3M[2] == 3);
    r = input(h, "c slider", "2.5");
    check("copy on true: SliderFloat", isOk(r) && sliderM == 2.5f);
    r = input(h, "c slider2", "[3, 4]");
    check("copy on true: SliderFloat2", isOk(r) && slider2M[0] == 3 && slider2M[1] == 4);
    r = input(h, "c angle", "0.5");
    check("copy on true: SliderAngle", isOk(r) && angleM == 0.5f);
    r = input(h, "c vslider", "6");
    check("copy on true: VSliderFloat", isOk(r) && vsliderM == 6);
    r = input(h, "c input step", "7");
    check("copy on true: InputInt with step buttons", isOk(r) && inputStepM == 7);
    r = input(h, "c input float", "1.25");
    check("copy on true: InputFloat without step", isOk(r) && inputFloatM == 1.25f);
    r = input(h, "c input enter", "9");
    check("copy on true: InputInt with EnterReturnsTrue", isOk(r) && inputEnterM == 9);
    r = input(h, "c input2", "[5, 6]");
    check("copy on true: InputInt2", isOk(r) && input2M[0] == 5 && input2M[1] == 6);
    r = input(h, "c color", "[0.25, 0.5, 0.75, 1]");
    check("copy on true: ColorEdit4", isOk(r) && colorM[0] == 0.25f && colorM[2] == 0.75f);
    r = input(h, "c picker4", "[0.5, 0.25, 0.125, 0.5]");
    check("copy on true: ColorPicker4", isOk(r) && picker4M[0] == 0.5f && picker4M[3] == 0.5f);
    r = input(h, "c combo", "2");
    check("copy on true: Combo, popup closed", isOk(r) && comboM == 2);
    r = input(h, "c list", "1");
    check("copy on true: ListBox", isOk(r) && listM == 1);
    r = input(h, "c radio", "1");
    check("copy on true: RadioButton(int*)", isOk(r) && radioM == 1);
    r = input(h, "c selectable", "true");
    check("copy on true: Selectable(bool*)", isOk(r) && selM);
    r = input(h, "c menu item", "true");
    check("copy on true: MenuItem(bool*)", isOk(r) && menuM);
    // ImGui never clips the nav-focused item: move the focus off "c far" first
    h.click("c near");
    const tcx::imgui::WidgetInfo* farW = h.find("c far");
    check("setup: \"c far\" is clipped and not focused",
          farW && farW->rect.Min.y > 768 && h.context()->NavId != farW->id);
    r = input(h, "c far", "true");
    check("copy on true: clipped Checkbox", isOk(r) && farM);

    clipList = true;   // listed in the last frame, clipped from the next one on
    r = input(h, "c list clipped", "2");
    check("copy on true: clipped ListBox", isOk(r) && listClippedM == 2);

    // Combo with its popup open
    if (h.click("c combo open")) {
        h.frames(2);
        check("setup: combo popup open", h.context()->OpenPopupStack.Size == 1);
        r = input(h, "c combo open", "1");
        check("copy on true: Combo, popup open", isOk(r) && comboOpenM == 1);
    } else {
        check("setup: combo listed", false);
    }
    h.clickAt(ImVec2(5, 5));   // close the popup
    h.frames(2);

    // Drag / Slider in Ctrl+Click text input mode
    auto ctrlClick = [&](const char* label) {
        const tcx::imgui::WidgetInfo* w = h.find(label);
        if (!w) return false;
        // As tcx_imgui_input's typing does: with ConfigMacOSXBehaviors (macOS)
        // imgui swaps Cmd and Ctrl, and Ctrl+click becomes a right click
        ImGui::SetCurrentContext(h.context());
        const ImGuiKey mod = ImGui::GetIO().ConfigMacOSXBehaviors ? ImGuiMod_Super : ImGuiMod_Ctrl;
        ImGui::GetIO().AddKeyEvent(mod, true);
        h.clickAt(w->rect.GetCenter());
        ImGui::SetCurrentContext(h.context());
        ImGui::GetIO().AddKeyEvent(mod, false);
        h.frame();
        return ImGui::GetCurrentContext()->TempInputId != 0;
    };
    check("setup: DragFloat in text input mode", ctrlClick("c temp drag"));
    r = input(h, "c temp drag", "4");
    check("copy on true: DragFloat in text input mode", isOk(r) && tempDragM == 4);
    h.clickAt(ImVec2(5, 5));
    h.frames(2);
    check("setup: SliderFloat in text input mode", ctrlClick("c temp slider"));
    r = input(h, "c temp slider", "3");
    check("copy on true: SliderFloat in text input mode", isOk(r) && tempSliderM == 3);
    h.clickAt(ImVec2(5, 5));
    h.frames(2);
}

// ---------------------------------------------------------------------------
// Refusals the widget decides for itself, and what the app does with the
// value after the widget returned (#321 audit).
// ---------------------------------------------------------------------------
static void testRefusalsAndAdjust() {
    ImGuiHarness h;
    tcx::imgui::resetTouched();

    bool autosave = false, selDisabled = false;
    int saved = 0, selRuns = 0;
    float roSlider = 1, roItem = 1, roPicker[4] = {1, 1, 1, 1};
    int clamped = 5;
    float quantized = 0;
    h.setUi([&] {
        ImGui::SetNextWindowPos(ImVec2(10, 10));
        ImGui::SetNextWindowSize(ImVec2(600, 740));
        ImGui::Begin("Refusals");
        {
            bool c = autosave;
            if (ImGui::MenuItem("autosave", nullptr, &c, false)) { autosave = c; ++saved; }
        }
        {
            bool c = selDisabled;
            if (ImGui::Selectable("selectable disabled", &c, ImGuiSelectableFlags_Disabled)) { selDisabled = c; ++selRuns; }
        }
        ImGui::DragFloat("slider flag read only", &roSlider, 1, 0, 0, "%.3f", ImGuiSliderFlags_ReadOnly);
        ImGui::PushItemFlag(ImGuiItemFlags_ReadOnly, true);
        ImGui::SliderFloat("item flag read only", &roItem, 0, 10);
        ImGui::PopItemFlag();
        ImGui::GetCurrentContext()->NextItemData.ItemFlagsSet |= ImGuiItemFlags_ReadOnly;
        ImGui::ColorPicker4("picker read only", roPicker);
        if (ImGui::DragInt("clamped", &clamped)) clamped = std::max(clamped, 1);
        if (ImGui::DragFloat("quantized", &quantized)) quantized = std::round(quantized * 4) / 4;
        ImGui::End();
    });
    h.frames(3);

    nlohmann::json r = input(h, "autosave", "true");
    check("refused: MenuItem(bool*) with enabled = false",
          isError(r) && !autosave && saved == 0 && r.value("message", "").find("disabled") != std::string::npos);
    r = input(h, "selectable disabled", "true");
    check("refused: Selectable(bool*) with ImGuiSelectableFlags_Disabled",
          isError(r) && !selDisabled && selRuns == 0 && r.value("message", "").find("disabled") != std::string::npos);
    r = input(h, "slider flag read only", "5");
    check("refused: ImGuiSliderFlags_ReadOnly",
          isError(r) && roSlider == 1 && r.value("message", "").find("read-only") != std::string::npos);
    r = input(h, "item flag read only", "5");
    check("refused: PushItemFlag(ImGuiItemFlags_ReadOnly)",
          isError(r) && roItem == 1 && r.value("message", "").find("read-only") != std::string::npos);
    r = input(h, "picker read only", "[0, 0, 0, 1]");
    check("refused: ColorPicker4 with the ReadOnly flag set for the next item",
          isError(r) && roPicker[0] == 1 && r.value("message", "").find("read-only") != std::string::npos);

    // The app clamps the value it takes: ok, with what the variable holds
    r = input(h, "clamped", "0");
    check("adjusted: a clamp after the return is ok, not the revert error",
          isOk(r) && clamped == 1 && r.contains("message") && r.value("value", -1) == 1);
    r = input(h, "quantized", "0.3");
    check("adjusted: a conversion after the return is ok with the value held",
          isOk(r) && quantized == 0.25f && r.contains("value") && r["value"] == 0.25);
    // ... but the old value back is still the revert error
    r = input(h, "clamped", "-3");
    check("reverted: a clamp back to the old value is the revert error", isError(r) && clamped == 1);
}

// ---------------------------------------------------------------------------
// The reply when the app draws no imgui in the frame after the write or the
// call (a value that hides the GUI): answered in that frame, not by the core
// timeout. And a widget that runs too late for the reply is not written.
// ---------------------------------------------------------------------------
static void testFramesWithoutImGui() {
    ImGuiHarness h;
    tcx::imgui::resetTouched();

    bool showGui = true, rendering = true;
    float late = 0, slow = 0;
    int slowRuns = 0;
    h.setImGuiWhen([&] { return showGui; });
    h.setRenderWhen([&] { return rendering; });
    h.setUi([&] {
        ImGui::SetNextWindowPos(ImVec2(10, 10));
        ImGui::SetNextWindowSize(ImVec2(400, 300));
        ImGui::Begin("Panel");
        ImGui::Checkbox("Show GUI", &showGui);
        ImGui::DragFloat("late", &late);
        if (ImGui::DragFloat("slow", &slow)) ++slowRuns;
        ImGui::End();
    });
    h.frames(3);

    int frames = 0;
    nlohmann::json r = callTool(h, "tcx_imgui_input", {{"label", "Show GUI"}, {"text", "false"}}, nullptr, &frames);
    check("no imgui next frame: the write that hid the GUI is ok after two frames",
          isOk(r) && !showGui && frames == 2);

    r = callTool(h, "tcx_imgui_input", {{"label", "late"}, {"text", "7"}}, nullptr, &frames);
    check("no imgui next frame: a call while the GUI is hidden is answered at once as not drawn",
          isError(r) && late == 0 && frames == 1 && r.value("message", "").find("not drawn") != std::string::npos);
    // Shown again (by the app, not by the dropped value): "late" runs again
    // and keeps its own value
    showGui = true;
    h.frames(3);
    check("no imgui next frame: the dropped value is not written when the widget runs again",
          late == 0 && tcx::imgui::detail::contexts()[h.context()].pendingValues.empty());

    // Past the value's lifetime before the widget runs: not written
    r = callTool(h, "tcx_imgui_input", {{"label", "late"}, {"text", "3"}}, nullptr, &frames, 10, [](int i) {
        if (i == 0) std::this_thread::sleep_for(tcx::imgui::detail::kPendingValueLifetime + std::chrono::milliseconds(100));
    });
    check("expired: a widget that runs after the lifetime is not written",
          isError(r) && late == 0 && r.value("message", "").find("too late") != std::string::npos);

    // The window renders no frame after the write frame (very slow, or it
    // stopped): the value is settled on its read-back at return from the Runtime
    // maintenance, 4 s after the call (the clock is advanced before
    // frame 3), not left to the core's 5 s timeout and its generic error.
    namespace d = tcx::imgui::detail;
    r = callTool(h, "tcx_imgui_input", {{"label", "slow"}, {"text", "4"}}, nullptr, &frames, 10, [&](int i) {
        if (i == 1) rendering = false;
        if (i == 3) d::clockSkew += d::kValueCheckDeadline;
    });
    check("slow window: written value settled ok at the check deadline, not by the core timeout",
          isOk(r) && slow == 4 && slowRuns == 1 && frames == 4 && r.value("value", 0.0) == 4);
    d::clockSkew = {};
    rendering = true;
    h.frames(2);
}

// ---------------------------------------------------------------------------
// RadioButton(int*): true from a button means the variable holds that
// button's value, so a value is set through the button whose value it is.
// ---------------------------------------------------------------------------
static void testRadioButtons() {
    ImGuiHarness h;
    tcx::imgui::resetTouched();

    int mode = 0, runsA = 0, runsB = 0, runsC = 0, valueC = 2;
    h.setUi([&] {
        ImGui::SetNextWindowPos(ImVec2(10, 10));
        ImGui::SetNextWindowSize(ImVec2(600, 300));
        ImGui::Begin("Modes");
        if (ImGui::RadioButton("Mode A", &mode, 0)) ++runsA;
        ImGui::SameLine();
        if (ImGui::RadioButton("Mode B", &mode, 1)) ++runsB;
        ImGui::SameLine();
        if (ImGui::RadioButton("Mode C", &mode, valueC)) ++runsC;
        ImGui::End();
    });
    h.frames(3);

    nlohmann::json widgets = callTool(h, "tcx_imgui_get_widgets", nlohmann::json::object());
    nlohmann::json listedC;
    for (auto& e : widgets.value("widgets", nlohmann::json::array())) {
        if (e.value("label", "") == "Mode C") listedC = e;
    }
    check("radio: get_widgets lists each button's own value",
          isValue(listedC, "radio", 0) && listedC.value("buttonValue", -1) == 2);

    nlohmann::json r = input(h, "Mode C", "2");
    h.frames(2);
    check("radio: the matching button's handler runs once",
          isOk(r) && mode == 2 && runsC == 1 && runsA == 0 && runsB == 0);

    bool deferred = true;
    r = input(h, "Mode A", "1", &deferred);
    h.frames(2);
    check("radio: another button's value is refused at once, nothing written",
          isError(r) && !deferred && mode == 2 && runsA == 0 && runsB == 0 && runsC == 1);
    check("radio: the refusal names this button's value and the button to target",
          r.value("message", "").find("this button's value is 0") != std::string::npos &&
          r.value("message", "").find("target the button whose value is 1") != std::string::npos);

    // The button's value changed after it was listed: the value hook refuses it
    mode = 1;   // set by the app
    h.frames(2);
    r = callTool(h, "tcx_imgui_input", {{"label", "Mode C"}, {"text", "2"}}, nullptr, nullptr, 10, [&](int i) {
        if (i == 0) valueC = 5;   // listed with 2, runs as the button for 5
    });
    check("radio: a button whose value changed since it was listed is refused by the hook",
          isError(r) && mode == 1 && runsC == 1 &&
          r.value("message", "").find("this button's value is 5") != std::string::npos);
    valueC = 2;
    h.frames(2);
}

// ---------------------------------------------------------------------------
// A value the variable already holds changes nothing: the widget does not
// return true, so toggle handlers do not run. A mixed-state CheckboxFlags
// holds neither value and is still set.
// ---------------------------------------------------------------------------
static void testCurrentValue() {
    ImGuiHarness h;
    tcx::imgui::resetTouched();

    bool fullscreen = false;
    int toggles = 0, drags = 0, radios = 0, mode = 1;
    float speed = 3;
    unsigned int bits = 1;   // flags_value 3: only one of its bits set (mixed)
    h.setUi([&] {
        ImGui::SetNextWindowPos(ImVec2(10, 10));
        ImGui::SetNextWindowSize(ImVec2(600, 300));
        ImGui::Begin("Current");
        {
            bool c = fullscreen;
            if (ImGui::MenuItem("Fullscreen", nullptr, &c)) { fullscreen = c; ++toggles; }
        }
        if (ImGui::DragFloat("speed", &speed)) ++drags;
        if (ImGui::RadioButton("mode one", &mode, 1)) ++radios;
        ImGui::CheckboxFlags("mixed", &bits, 3u);
        ImGui::End();
    });
    h.frames(3);

    nlohmann::json r = input(h, "Fullscreen", "false");
    h.frames(2);
    check("current value: a toggle MenuItem set to its value runs no handler",
          isOk(r) && !fullscreen && toggles == 0 && r["value"] == false);
    r = input(h, "speed", "3");
    h.frames(2);
    check("current value: a drag set to its value does not return true", isOk(r) && speed == 3 && drags == 0);
    r = input(h, "mode one", "1");
    h.frames(2);
    check("current value: the radio button already selected does not return true",
          isOk(r) && mode == 1 && radios == 0);

    r = input(h, "mixed", "false");
    check("mixed CheckboxFlags: false clears its bits", isOk(r) && bits == 0);
    bits = 1;
    h.frames(2);
    r = input(h, "mixed", "true");
    check("mixed CheckboxFlags: true sets its bits", isOk(r) && bits == 3);
    r = input(h, "mixed", "true");
    check("mixed CheckboxFlags: set again, no change", isOk(r) && bits == 3);
}

// ---------------------------------------------------------------------------
// tcxNodeInspector records its own touched list from the widget's return
// value: an injected value is applied but not recorded as a hand edit.
// ---------------------------------------------------------------------------
static void testInspectorRecord() {
    ImGuiHarness h;
    tcx::imgui::resetTouched();

    float radius = 1;
    bool visible = false;
    std::vector<std::string> recorded;
    h.setUi([&] {
        ImGui::SetNextWindowPos(ImVec2(10, 10));
        ImGui::SetNextWindowSize(ImVec2(400, 300));
        ImGui::Begin("Inspector");
        tcx::nodeinspector::Reflector r;
        r.visit("radius", radius);
        r.visit("visible", visible);
        for (auto& e : r.edited) recorded.push_back(e);
        ImGui::End();
    });
    h.frames(3);

    nlohmann::json r = input(h, "radius", "10");
    check("inspector: injected value applied", isOk(r) && radius == 10);
    check("inspector: injected value not recorded as an edit", recorded.empty());
    h.click("visible");
    check("inspector: a hand click is still recorded",
          visible && std::find(recorded.begin(), recorded.end(), "visible") != recorded.end());
}

// A truncated capture must not split a valid code point (#324).
static void testUtf8Capture() {
    using tcx::imgui::WidgetValue;
    const size_t cap = WidgetValue::kMaxTextBytes;
    auto capture = [](std::string text, size_t expectedSize, bool truncated) {
        char* data = text.data();
        ImGuiTcItemValue item{};
        item.Kind = ImGuiTcValueKind_Text;
        item.Data = &data;
        WidgetValue value;
        tcx::imgui::detail::captureValue(value, item, nullptr);
        bool validUtf8 = true;
        try { (void)nlohmann::json(value.text).dump(); }
        catch (const nlohmann::json::type_error&) { validUtf8 = false; }
        check("text capture: valid UTF-8 and exact prefix at boundary",
              validUtf8 && value.hasText && value.truncated == truncated &&
              value.text == text.substr(0, expectedSize));
    };
    std::string cjk;
    while (cjk.size() <= cap) cjk += "日";
    capture(cjk, cap - cap % 3, true);
    for (const std::string& cp : {std::string("é"), std::string("日"), std::string("😀")}) {
        for (size_t split = 1; split < cp.size(); ++split)
            capture(std::string(cap - split, 'a') + cp, cap - split, true);
        // The mandated ImGui helper also respects ImWchar's range: a 16-bit
        // build drops a complete non-BMP character at the cut, still valid UTF-8.
        const size_t boundarySize = cp.size() == 4 && IM_UNICODE_CODEPOINT_MAX < 0x1F600
            ? cap - cp.size() : cap;
        capture(std::string(cap - cp.size(), 'a') + cp + "x", boundarySize, true);
    }
    capture(std::string(cap, 'a'), cap, false);
    capture("日本語 😀", std::string("日本語 😀").size(), false);
}

// The addon registers independently of the grant, with both queries ReadOnly
// and every mutating tool Control. Exercise through the production dispatcher.
static void testToolLevels() {
    using namespace tc;
    tcx::imgui::registerImGuiTools();
    const std::vector<std::string> queries = {"tcx_imgui_get_widgets", "tcx_imgui_get_touched"};
    const std::vector<std::string> controls = {"tcx_imgui_reset_touched", "tcx_imgui_click",
                                              "tcx_imgui_input", "tcx_imgui_checkbox"};
    for (auto grant : {mcp::ToolLevel::Public, mcp::ToolLevel::ReadOnly, mcp::ToolLevel::Control}) {
        mcp::setToolLevel(grant);
        const auto list = nlohmann::json::parse(mcp::internal::Server::instance().processMessage(
            nlohmann::json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/list"}}.dump()));
        auto listed = [&](const std::string& name) {
            for (const auto& tool : list["result"]["tools"]) if (tool["name"] == name) return true;
            return false;
        };
        for (const auto& name : queries)
            check("ImGui query exposure follows ReadOnly", listed(name) == (grant >= mcp::ToolLevel::ReadOnly));
        for (const auto& name : controls) {
            check("ImGui control exposure follows Control", listed(name) == (grant >= mcp::ToolLevel::Control));
            if (grant == mcp::ToolLevel::Control) continue; // Existing widget tests exercise successful calls.
            const auto reply = nlohmann::json::parse(mcp::internal::Server::instance().processMessage(
                nlohmann::json{{"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/call"},
                              {"params", {{"name", name}, {"arguments", nlohmann::json::object()}}}}.dump()));
            check("ImGui hidden control call rejected before arguments", reply["result"].value("isError", false) &&
                reply["result"]["content"][0]["text"].get<std::string>().find("requires Control") != std::string::npos);
        }
    }
}

static void testPendingTextCompaction() {
    namespace d = tcx::imgui::detail;
    for (bool wrap : {false, true}) {
        ImGuiHarness h;
        auto* ctx = h.context();
        if (wrap) ctx->InputEventsNextEventId = UINT32_MAX - 8;
        auto& cs = d::contexts()[ctx];
        tcx::imgui::WidgetInfo widget;
        widget.rect = ImRect({0, 0}, {20, 20});
        auto& io = ImGui::GetIO();
        io.AddKeyEvent(ImGuiKey_F1, true);
        tcx::imgui::inputText(widget, "first");
        io.AddFocusEvent(false);
        tcx::imgui::inputText(widget, "second");
        io.AddFocusEvent(true);
        tcx::imgui::inputText(widget, "third");
        io.AddKeyEvent(ImGuiKey_F1, false);
        const auto requests = cs.pendingText;
        std::vector<ImU32> expected, native;
        for (const auto& event : ctx->InputEventsQueue) {
            if (!requests[0].contains(event.EventId) && !requests[2].contains(event.EventId))
                expected.push_back(event.EventId);
            if (std::none_of(requests.begin(), requests.end(), [&](const auto& p) {
                return p.contains(event.EventId);
            })) native.push_back(event.EventId);
        }
        cs.pendingText[0].deadline = cs.pendingText[2].deadline = d::now();
        d::settlePendingText(ctx, cs);
        std::vector<ImU32> actual;
        for (const auto& event : ctx->InputEventsQueue) actual.push_back(event.EventId);
        check("text compaction: mixed deadlines preserve survivor and native event order",
            actual == expected && cs.pendingText.size() == 1 &&
            cs.pendingText[0].firstEvent == requests[1].firstEvent);
        d::settlePendingText(ctx, cs, true);
        actual.clear();
        for (const auto& event : ctx->InputEventsQueue) actual.push_back(event.EventId);
        check("text compaction: later cancellation removes only remaining tool events",
            actual == native && cs.pendingText.empty());
        ctx->InputEventsQueue.clear();
        tcx::imgui::inputText(widget, "consumed");
        const int consumed = ctx->InputEventsQueue.Size;
        tcx::imgui::inputText(widget, "queued");
        const auto survivor = cs.pendingText.back();
        ctx->InputEventsQueue.erase(ctx->InputEventsQueue.begin(), ctx->InputEventsQueue.begin() + consumed);
        d::settlePendingText(ctx, cs);
        check("text compaction: consumed prefix leaves later request queued",
            cs.pendingText.size() == 1 && cs.pendingText[0].firstEvent == survivor.firstEvent);
        d::settlePendingText(ctx, cs, true);
    }
}

static void testPendingValueIndex() {
    namespace d = tcx::imgui::detail;
    using State = d::PendingValue::State;
    ImGuiHarness h;
    bool value = false;
    h.setUi([&] {
        ImGui::Begin("Indexed edits");
        ImGui::Checkbox("value", &value);
        ImGui::End();
    });
    h.frames(3);
    const auto widget = *h.find("value");
    auto& cs = d::contexts().at(h.context());
    std::vector<int> callbacks;
    bool removedBeforeCallback = true;
    auto queue = [&](ImGuiID id, bool wanted, int token) {
        std::vector<unsigned char> bytes;
        std::string error;
        d::valueToBytes(widget.value, wanted, bytes, error);
        return d::queueValue(h.context(), id, widget.value.kind, widget.value.dataType,
            widget.value.components, std::move(bytes), d::kPendingValueLifetime,
            d::kValueCheckDeadline, [&, token] {
                callbacks.push_back(token);
                removedBeforeCallback &= cs.pendingValues.empty() && cs.pendingValueIndex.empty();
            });
    };
    auto first = queue(widget.id, true, 1);
    auto second = queue(widget.id, true, 2);
    check("indexed edits: supersession defers callbacks and retains ordered records",
        first->state == State::Superseded && second->state == State::Queued &&
        callbacks.empty() && cs.pendingValues.size() == 2 && cs.pendingValueIndex.size() == 1);
    // Keep another ID queued while compacting the superseded prefix.
    auto other = queue(widget.id + 1, false, 3);
    d::finishPendingValues(cs, h.context()->FrameCount);
    check("indexed edits: partial compaction preserves survivors and callback order",
        callbacks == std::vector<int>{1} && cs.pendingValues ==
        std::vector<std::shared_ptr<d::PendingValue>>{second, other} && cs.pendingValueIndex.size() == 2);
    callbacks.clear();
    h.frame();
    check("indexed edits: write keeps verification indexed and settles missing widget",
        value && second->state == State::Verify && other->state == State::NotDrawn &&
        callbacks == std::vector<int>{3} && cs.pendingValueIndex.size() == 1);
    callbacks.clear();
    auto newer = queue(widget.id, false, 4);
    auto newest = queue(widget.id, false, 5);
    check("indexed edits: new queue supersedes only Queued, preserving older verification",
        second->state == State::Verify && newer->state == State::Superseded &&
        newest->state == State::Queued && cs.pendingValueIndex.size() == 2);
    h.frame();
    check("indexed edits: older verification precedes newer write with ordered replies",
        !value && second->state == State::Applied && newest->state == State::Verify &&
        callbacks == std::vector<int>({2, 4}) && cs.pendingValueIndex.size() == 1);
    callbacks.clear();
    removedBeforeCallback = true;
    h.frame();
    check("indexed edits: finished records and index removed before callback",
        newest->state == State::Applied && callbacks == std::vector<int>{5} && removedBeforeCallback);
    callbacks.clear();
    auto expired = queue(widget.id, true, 6);
    d::clockSkew += d::kPendingValueLifetime;
    d::settleOverdueValues(h.context());
    auto replacement = queue(widget.id, true, 7);
    check("indexed edits: deadline removes index before admitting the same ID again",
        expired->state == State::Expired && replacement->state == State::Queued &&
        callbacks == std::vector<int>{6} && cs.pendingValueIndex.size() == 1);
    d::clockSkew = {};
    callbacks.clear();
    d::finishPendingValues(cs, h.context()->FrameCount, true);
    auto reentrant = queue(widget.id, true, 8);
    std::shared_ptr<d::PendingValue> fromCallback;
    reentrant->onDone = [&] { fromCallback = queue(widget.id, false, 9); };
    d::finishPendingValues(cs, h.context()->FrameCount, true);
    check("indexed edits: callbacks can queue the same ID after compaction",
        fromCallback && fromCallback->state == State::Queued &&
        cs.pendingValues.size() == 1 && cs.pendingValueIndex.size() == 1);
    d::finishPendingValues(cs, h.context()->FrameCount, true);
    auto* extra = ImGui::CreateContext();
    int tornDown = 0;
    auto doomed = d::queueValue(extra, widget.id, widget.value.kind, widget.value.dataType,
        widget.value.components, second->bytes, d::kPendingValueLifetime,
        d::kValueCheckDeadline, [&] { ++tornDown; });
    auto surviving = queue(widget.id, true, 10);
    tcx::imgui::forgetContext(extra);
    ImGui::DestroyContext(extra);
    check("indexed edits: teardown settles its index without affecting another context",
        tornDown == 1 && doomed->state == State::NotDrawn && !d::contexts().count(extra) &&
        surviving->state == State::Queued && cs.pendingValueIndex.size() == 1);
    d::finishPendingValues(cs, h.context()->FrameCount, true);
}

// Use the real event-driven draw decision, with CPU ImGui frames in place
// of GPU rendering. No mouse tool or external event wakes the receiver.
static void testEventDrivenTools() {
    using namespace tc::internal;
    ImGuiHarness h;
    int count = 0;
    bool enabled = false;
    char text[64]{};
    float value = 0;
    h.setUi([&] {
        ImGui::SetNextWindowPos({10, 10});
        ImGui::SetNextWindowSize({400, 250});
        ImGui::Begin("Event driven");
        if (ImGui::Button("Count")) ++count;
        ImGui::Checkbox("Enabled", &enabled);
        ImGui::InputText("Text", text, sizeof(text));
        ImGui::DragFloat("Value", &value);
        ImGui::End();
    });
    h.frames(3); // establish widget geometry before going idle
    tc::setFps(tc::EVENT_DRIVEN);
    auto& loop = currentWindowContext().loop;
    auto poll = [&] {
        if (!mainLoopShouldDraw(std::chrono::steady_clock::now())) return;
        --loop.redrawCount;
        h.frame();
        // tcx::imgui::Manager::end() keeps trickled input moving after the first draw.
        if (!h.context()->InputEventsQueue.empty()) tc::redraw();
    };
    loop.redrawCount = 0;
    check("event driven: idle before MCP click", !mainLoopShouldDraw(std::chrono::steady_clock::now()));
    nlohmann::json result;
    const auto ownerId = tcx::imgui::windowIdFor(h.context());
    {
        tcCoreTest::WindowFixture ambient(1731);
        auto& ambientLoop = currentWindowContext().loop;
        ambientLoop.redrawCount = 0;
        result = callTool(h, "tcx_imgui_click", {{"label", "Count"}, {"windowId", ownerId}});
        check("event driven: click leaves ambient Window idle", ambientLoop.redrawCount == 0);
    }
    check("event driven: click accepted before action", result.value("status", "") == "ok" && count == 0);
    check("event driven: click requests one draw", loop.redrawCount == 1);
    for (int i = 0; i < 32; ++i) poll();
    check("event driven: label click alone runs action once", count == 1);

    loop.redrawCount = 0;
    callTool(h, "tcx_imgui_checkbox", {{"label", "Enabled"}});
    check("event driven: checkbox requests one draw", loop.redrawCount == 1);
    for (int i = 0; i < 32; ++i) poll();
    check("event driven: checkbox applies without external input", enabled);

    loop.redrawCount = 0;
    callTool(h, "tcx_imgui_input", {{"label", "Text"}, {"text", "hello"}});
    check("event driven: text input requests one draw", loop.redrawCount == 1);
    for (int i = 0; i < 32; ++i) poll();
    check("event driven: text applies without external input", std::strcmp(text, "hello") == 0);

    loop.redrawCount = 0;
    // The existing deferred-result driver supplies verification frames; check
    // that the tool itself requests its first draw before that driver runs.
    int firstRequest = 0;
    callTool(h, "tcx_imgui_input", {{"label", "Value"}, {"text", "2"}},
             nullptr, nullptr, 10, [&](int frame) {
                 if (frame == 0) firstRequest = loop.redrawCount;
             });
    check("event driven: value injection requests one draw", firstRequest == 1 && value == 2);
    tc::setFps(tc::VSYNC);
}

// Runs separately from the CPU harness with --input-injection and a display.
namespace {
int injectionFailures = 0;
bool injectionFinished = false;
void injectionCheck(const char* name, bool ok) {
    check(name, ok);
    if (!ok) ++injectionFailures;
}
// Display counterpart to the CPU scheduler test. Independent updates only
// observe progress; they never request redraws after the MCP call.
struct EventDrivenClickApp : tc::App {
    int count = 0, frames = 0, polls = 0;
    bool sent = false;
    void setup() override {
        tc::setIndependentFps(tc::VSYNC, tc::EVENT_DRIVEN);
        tcx::imgui::setup();
        ImGui::GetIO().IniFilename = nullptr;
        tc::mcp::setToolLevel(tc::mcp::ToolLevel::Control);
    }
    void update() override {
        if (frames < 3) return;
        if (!sent) {
            // Allow no input tools except the label click under test.
            nlohmann::json req = {{"jsonrpc", "2.0"}, {"id", 1731}, {"method", "tools/call"},
                {"params", {{"name", "tcx_imgui_click"}, {"arguments", {{"label", "Count"}}}}}};
            auto reply = nlohmann::json::parse(tc::mcp::internal::Server::instance().processMessage(req.dump()));
            auto result = nlohmann::json::parse(reply["result"]["content"][0]["text"].get<std::string>());
            injectionCheck("live event driven: click accepted at count zero", result.value("status", "") == "ok" && count == 0);
            sent = true;
        }
        if (++polls == 64) {
            injectionCheck("live event driven: label click alone runs once", count == 1);
            injectionFinished = true;
            tc::exitApp();
        }
    }
    void draw() override {
        if (!tcx::imgui::begin()) {
            injectionCheck("live event driven: ImGui begins", false);
            tc::exitApp();
            return;
        }
        ImGui::SetNextWindowPos({10, 10});
        ImGui::SetNextWindowSize({400, 200});
        ImGui::Begin("Event driven");
        if (ImGui::Button("Count")) ++count;
        ImGui::End();
        tcx::imgui::end();
        if (++frames < 3) tc::redraw(); // bootstrap only
    }
};
struct InjectionApp : tc::App {
    char text[64]{};
    int frame = 0, appChars = 0, beforeChars = 0;
    tc::EventListener before;
    void setup() override {
        tcx::imgui::setup();
        ImGui::GetIO().IniFilename = nullptr;
        before = getWindow()->events().charInput.listen([this](tc::CharEventArgs&) { ++beforeChars; });
    }
    void charInput(const tc::CharEventArgs&) override { ++appChars; }
    void draw() override {
        if (!tcx::imgui::begin()) {
            injectionCheck("ImGui frame begins", false);
            tc::exitApp();
            return;
        }
        ImGui::SetNextWindowPos({10, 10});
        ImGui::SetNextWindowSize({400, 200});
        ImGui::Begin("Input injection");
        if (frame == 0) ImGui::SetKeyboardFocusHere();
        ImGui::InputText("Text", text, sizeof(text));
        ImGui::End();
        tcx::imgui::end();
        auto* context = ImGui::GetCurrentContext();
        auto send = [&](uint32_t codepoint, tc::InputModifiers mods = {}) {
            injectionCheck("live character accepted", getWindow()->injectInput(tc::InputEvent::charInput(codepoint, mods), "widget"));
        };
        if (frame == 0) {
            send(1);
            injectionCheck("uncaptured typed character reaches App", appChars == 1 && beforeChars == 1);
            appChars = 0;
            beforeChars = 0;
        }
        if (frame == 2) {
            injectionCheck("InputText captures keyboard", ImGui::GetIO().WantCaptureKeyboard);
            send('A');
            send(U'é');
            std::vector<unsigned int> queued;
            for (const auto& e : context->InputEventsQueue)
                if (e.Type == ImGuiInputEventType_Text) queued.push_back(e.Text.Char);
            injectionCheck("text queue once and in order", queued == std::vector<unsigned int>{'A', U'é'});
            injectionCheck("captured typed char stops before App", appChars == 0 && beforeChars == 0);
        }
        if (frame == 3) {
            injectionCheck("widget gets ASCII and non-ASCII in order", std::strcmp(text, "Aé") == 0);
            injectionCheck("key press accepted", getWindow()->injectInput(tc::InputEvent::keyPressed('B')));
            getWindow()->injectInput(tc::InputEvent::keyReleased('B'));
            send(1);
            send(127);
            send('C', {.ctrl = true});
            send('D', {.alt = true});
            send('E', {.super = true});
            int queuedText = 0;
            for (const auto& e : context->InputEventsQueue) queuedText += e.Type == ImGuiInputEventType_Text;
            injectionCheck("key and filtered characters queue no text", queuedText == 0);
        }
        if (frame == 5) {
            injectionCheck("text arrives only once and filtering is unchanged", std::strcmp(text, "Aé") == 0);
            injectionCheck("capture still stops all typed characters", appChars == 0 && beforeChars == 0);
            injectionFinished = true;
            tc::exitApp();
        }
        ++frame;
    }
};
}

int main(int argc, char** argv) {
    if (argc == 2 && std::strcmp(argv[1], "--event-driven-click") == 0) {
        tc::WindowSettings settings;
        settings.setSize(480, 320);
        settings.setHighDpi(false);
        settings.setSwapInterval(0);
        return tcCoreTest::runDisplayTest<EventDrivenClickApp>(settings, injectionFailures, [] {
            injectionCheck("event-driven click checkpoints completed", injectionFinished);
        });
    }
    if (argc == 2 && std::strcmp(argv[1], "--input-injection") == 0) {
        tc::WindowSettings settings;
        settings.setSize(480, 320);
        settings.setHighDpi(false);
        settings.setSwapInterval(0);
        return tcCoreTest::runDisplayTest<InjectionApp>(settings, injectionFailures, [] {
            injectionCheck("input injection frame checkpoints completed", injectionFinished);
        });
    }

    tcCoreTest::WindowFixture receiver;
    testToolLevels();
    tc::mcp::setToolLevel(tc::mcp::ToolLevel::Control);
    testEventDrivenTools();
    testHiddenLabels();
    testUtf8Capture();
    testMenus();
    testPanel();
    testClippedCheckbox();
    testListBoxInCombo();
    testUnchangedPicksAndComboPreview();
    testCustomFilters();
    testColorDropAndLargeDrag();
    testSnapshotPairingAndRouting();
    testSliderAngleInput();
    testValueInput();
    testValueInputReturnsTrue();
    testCopyOnReturn();
    testRefusalsAndAdjust();
    testFramesWithoutImGui();
    testRadioButtons();
    testCurrentValue();
    testInspectorRecord();
    testPendingValueIndex();
    testPendingTextCompaction();
    return harness::summary();
}
