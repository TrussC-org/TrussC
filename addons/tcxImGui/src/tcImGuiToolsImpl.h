#pragma once

// Included only by the platform TU that compiles Dear ImGui.
#include "tcImGuiTools.h"

namespace tcx::imgui {

namespace detail {
ToolContext::ToolContext(ImGuiContext* ctx) : previous_(ImGui::GetCurrentContext()) {
    if (ctx) ImGui::SetCurrentContext(ctx);
}
void ToolContext::restore() { ImGui::SetCurrentContext(previous_); }
} // namespace detail

std::vector<TouchedSource>& touchedSources() {
    static std::vector<TouchedSource> sources;
    return sources;
}

void addTouchedSource(const std::string& key,
                             std::function<nlohmann::json()> get,
                             std::function<void()> reset) {
    for (auto& s : touchedSources()) {
        if (s.key == key) { s.get = std::move(get); s.reset = std::move(reset); return; }
    }
    touchedSources().push_back({key, std::move(get), std::move(reset)});
}

int64_t windowIdFor(ImGuiContext* ctx) {
    auto& contexts = detail::contexts();
    auto it = contexts.find(ctx);
    if (it == contexts.end() || !it->second.owner) return -1;
    const void* owner = it->second.owner;
    for (trussc::Window* w : trussc::internal::openWindows())
        if (owner == static_cast<const void*>(&trussc::internal::WindowRequestAccess::context(*w)))
            return trussc::internal::WindowRequestAccess::creationId(*w);
    return -1;
}

namespace {
std::string visibleLabel(const std::string& label) {
    return label.substr(0, label.find("##"));
}

// withContext() changes only ImGui's context. Address the owning core Window
// explicitly, using the same lookup as the tool's windowId response.
void requestWidgetRedraw(ImGuiContext* ctx) {
    const auto windowId = windowIdFor(ctx);
    for (trussc::Window* w : trussc::internal::openWindows()) {
        if (trussc::internal::WindowRequestAccess::creationId(*w) != windowId) continue;
        auto& loop = trussc::internal::WindowRequestAccess::context(*w).loop;
        loop.redrawCount = std::max(loop.redrawCount, 1);
        return;
    }
}
} // namespace

std::vector<std::pair<int64_t, ImGuiContext*>> orderedContexts() {
    std::vector<std::pair<int64_t, ImGuiContext*>> out;
    for (auto& [ctx, cs] : detail::contexts()) out.emplace_back(windowIdFor(ctx), ctx);
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        return a.first != b.first ? uint64_t(a.first) < uint64_t(b.first) : a.second < b.second;
    });
    return out;
}

WidgetRef findWidget(const std::string& label,
                            const std::string& window,
                            int64_t windowId,
                            std::string& outError) {
    if (windowId < 0) {
        auto windows = trussc::internal::openWindows();
        if (windows.size() != 1) {
            outError = "Specify a positive windowId from tc_list_windows; omission requires exactly one open Window";
            return {};
        }
        windowId = trussc::internal::WindowRequestAccess::creationId(*windows.front());
    }
    // An exact full label wins, so "Open" still finds a plain "Open" button
    // next to "Open###b"; otherwise match the visible text.
    std::vector<WidgetRef> found, visible;
    for (auto& [wid, ctx] : orderedContexts()) {
        if (windowId >= 0 && wid != windowId) continue;
        for (auto& w : detail::contexts()[ctx].lastFrame) {
            if (!window.empty() && w.windowName != window) continue;
            if (w.label == label) found.push_back({&w, ctx});
            else if (visibleLabel(w.label) == label) visible.push_back({&w, ctx});
        }
    }
    if (found.empty()) found = visible;

    if (found.empty()) {
        outError = "Widget '" + label + "' not found";
        if (!window.empty()) outError += " in window '" + window + "'";
        if (windowId >= 0) outError += " in windowId " + std::to_string(windowId);
        return {};
    }
    if (found.size() > 1) {
        outError = "Ambiguous label '" + label + "' found in: ";
        for (size_t i = 0; i < found.size(); i++) {
            if (i) outError += ", ";
            outError += "'" + found[i].widget->label + "' in '" + found[i].widget->windowName + "' (windowId " +
                        std::to_string(windowIdFor(found[i].ctx)) + ")";
        }
        outError += ". Specify the full label with ##id, 'window', or 'windowId' across OS windows.";
        return {};
    }
    return found[0];
}

void clickWidget(const WidgetInfo& w) {
    auto& io = ImGui::GetIO();
    auto center = w.rect.GetCenter();
    io.AddMousePosEvent(center.x, center.y);
    io.AddMouseButtonEvent(0, true);
    io.AddMouseButtonEvent(0, false);
}

void inputText(const WidgetInfo& w, const std::string& text) {
    auto* ctx = ImGui::GetCurrentContext();
    const auto firstEvent = ctx->InputEventsNextEventId;
    auto& io = ImGui::GetIO();
    auto center = w.rect.GetCenter();
    // ImGui's shortcut modifier is internal-Ctrl. With ConfigMacOSXBehaviors,
    // AddKeyEvent swaps Cmd<->Ctrl, so submit Super to land on internal Ctrl.
    // (Submitting Ctrl there would become internal Super, and Super+LeftClick
    // gets aliased into a right click.)
    ImGuiKey mod = io.ConfigMacOSXBehaviors ? ImGuiMod_Super : ImGuiMod_Ctrl;
    // Ctrl+Click: focuses text inputs, and turns slider/drag widgets into a
    // temp text input (a plain click would just jump the slider value).
    // The modifier must be down DURING the click for temp input activation.
    io.AddMousePosEvent(center.x, center.y);
    io.AddKeyEvent(mod, true);
    io.AddMouseButtonEvent(0, true);
    io.AddMouseButtonEvent(0, false);
    // Select all (shortcut+A) while the modifier is still held
    io.AddKeyEvent(ImGuiKey_A, true);
    io.AddKeyEvent(ImGuiKey_A, false);
    io.AddKeyEvent(mod, false);
    // Delete selection
    io.AddKeyEvent(ImGuiKey_Delete, true);
    io.AddKeyEvent(ImGuiKey_Delete, false);
    // Type text
    io.AddInputCharactersUTF8(text.c_str());
    // Commit: applies slider/drag temp input; deactivates InputText
    io.AddKeyEvent(ImGuiKey_Enter, true);
    io.AddKeyEvent(ImGuiKey_Enter, false);
    const ImU32 count = ctx->InputEventsNextEventId - firstEvent;
    if (count) {
        detail::PendingText pending{firstEvent, count,
                                    detail::now() + detail::kPendingValueLifetime};
        // Record only actual down/up pairs. If native input already held a
        // key/button, Add*Event emits no down and cancellation must not release it.
        // At most five downs are injected, so this scans only this request's
        // events a constant number of times, independent of earlier requests.
        const int begin = ctx->InputEventsQueue.Size - int(count);
        for (int i = begin; i < ctx->InputEventsQueue.Size; ++i) {
            const auto& down = ctx->InputEventsQueue[i];
            if (!((down.Type == ImGuiInputEventType_Key && down.Key.Down) ||
                  (down.Type == ImGuiInputEventType_MouseButton && down.MouseButton.Down))) continue;
            for (int j = i + 1; j < ctx->InputEventsQueue.Size; ++j) {
                const auto& up = ctx->InputEventsQueue[j];
                if (up.Type != down.Type) continue;
                if ((up.Type == ImGuiInputEventType_Key && !up.Key.Down && up.Key.Key == down.Key.Key) ||
                    (up.Type == ImGuiInputEventType_MouseButton && !up.MouseButton.Down &&
                     up.MouseButton.Button == down.MouseButton.Button)) {
                    IM_ASSERT(pending.releaseCount < IM_ARRAYSIZE(pending.releases));
                    pending.releases[pending.releaseCount++] = {down.EventId, up.EventId};
                    break;
                }
            }
        }
        detail::contexts()[ctx].pendingText.push_back(pending);
    }
}

std::string classifyWidget(ImGuiItemStatusFlags flags) {
    if (flags & ImGuiItemStatusFlags_Checkable) return "checkbox";
    if (flags & ImGuiItemStatusFlags_Inputable)  return "input";
    if (flags & ImGuiItemStatusFlags_Openable)   return "tree";
    return "button";
}

namespace detail {
double shortestFloat(float f) {
    if (!std::isfinite(f)) return (double)f;
    char buf[32];
    for (int prec = 6; prec <= 9; ++prec) {
        std::snprintf(buf, sizeof(buf), "%.*g", prec, (double)f);
        if (std::strtof(buf, nullptr) == f) break;
    }
    return std::strtod(buf, nullptr);
}
const char* dataTypeName(ImGuiDataType t) {
    switch (t) {
    case ImGuiDataType_S8:     return "int8";
    case ImGuiDataType_U8:     return "uint8";
    case ImGuiDataType_S16:    return "int16";
    case ImGuiDataType_U16:    return "uint16";
    case ImGuiDataType_S32:    return "int";
    case ImGuiDataType_U32:    return "uint";
    case ImGuiDataType_S64:    return "int64";
    case ImGuiDataType_U64:    return "uint64";
    case ImGuiDataType_Float:  return "float";
    case ImGuiDataType_Double: return "double";
    case ImGuiDataType_Bool:   return "bool";
    default:                   return "unknown";
    }
}
nlohmann::json scalarToJson(ImGuiDataType t, const unsigned char* p) {
    auto read = [p](auto v) { std::memcpy(&v, p, sizeof(v)); return v; };
    switch (t) {
    case ImGuiDataType_S8:     return read(int8_t{});
    case ImGuiDataType_U8:     return read(uint8_t{});
    case ImGuiDataType_S16:    return read(int16_t{});
    case ImGuiDataType_U16:    return read(uint16_t{});
    case ImGuiDataType_S32:    return read(int32_t{});
    case ImGuiDataType_U32:    return read(uint32_t{});
    case ImGuiDataType_S64:    return read(int64_t{});
    case ImGuiDataType_U64:    return read(uint64_t{});
    case ImGuiDataType_Float:  return shortestFloat(read(float{}));
    case ImGuiDataType_Double: return read(double{});
    case ImGuiDataType_Bool:   return read(bool{});
    default:                   return nullptr;
    }
}
nlohmann::json componentsToJson(const WidgetValue& v) {
    const size_t size = ImGui::DataTypeGetInfo(v.dataType)->Size;
    if (v.components == 1) return scalarToJson(v.dataType, v.bytes.data());
    nlohmann::json arr = nlohmann::json::array();
    for (int i = 0; i < v.components; i++) arr.push_back(scalarToJson(v.dataType, v.bytes.data() + size * i));
    return arr;
}
void addValueFields(nlohmann::json& e, const WidgetValue& v) {
    switch (v.kind) {
    case ImGuiTcValueKind_Drag:
    case ImGuiTcValueKind_Slider:
    case ImGuiTcValueKind_Input:
        e["widget"] = v.kind == ImGuiTcValueKind_Drag ? "drag" : v.kind == ImGuiTcValueKind_Slider ? "slider" : "input";
        e["valueType"] = dataTypeName(v.dataType);
        e["value"] = componentsToJson(v);
        return;
    case ImGuiTcValueKind_SliderAngle:
        e["widget"] = "slider_angle";   // displayed in degrees; the variable is radians
        e["valueType"] = "float";
        e["value"] = componentsToJson(v);
        e["unit"] = "rad";
        return;
    case ImGuiTcValueKind_Color:
        e["widget"] = "color";
        e["valueType"] = "color";
        e["value"] = componentsToJson(v);   // the variable as is: [r,g,b] or [r,g,b,a], 0-1
        e["colorSpace"] = v.hsv ? "hsv" : "rgb";
        return;
    case ImGuiTcValueKind_Combo:
        e["widget"] = "combo";
        e["valueType"] = "int";
        e["value"] = componentsToJson(v);   // index of the selected item
        if (v.hasText) e["item"] = v.text;
        return;
    case ImGuiTcValueKind_ComboPreview:
        e["widget"] = "combo";              // custom BeginCombo: only the item shown is known
        if (v.hasText) e["item"] = v.text;
        return;
    case ImGuiTcValueKind_Text:
        e["widget"] = "text";
        e["valueType"] = "string";
        if (v.password) e["password"] = true;   // never reported
        else            e["value"] = v.text;
        if (v.truncated) e["truncated"] = true;
        return;
    case ImGuiTcValueKind_Bool:
        e["widget"] = "checkbox";           // Checkbox, MenuItem(bool*), Selectable(bool*)
        e["valueType"] = "bool";
        e["value"] = componentsToJson(v);
        return;
    case ImGuiTcValueKind_Radio:
        e["widget"] = "radio";
        e["valueType"] = "int";
        e["value"] = componentsToJson(v);   // the variable the button group sets
        e["buttonValue"] = v.buttonValue;   // this button's value (v_button): what pressing it sets
        return;
    case ImGuiTcValueKind_ListBox:
        e["widget"] = "listbox";
        e["valueType"] = "int";
        e["value"] = componentsToJson(v);   // index of the selected item
        return;
    case ImGuiTcValueKind_ListBoxBegin:
        e["widget"] = "listbox";            // custom BeginListBox: no value known
        return;
    default:
        return;
    }
}
nlohmann::json rectToJson(const ImRect& r) {
    return {{"x", (int)r.Min.x}, {"y", (int)r.Min.y},
            {"w", (int)(r.Max.x - r.Min.x)}, {"h", (int)(r.Max.y - r.Min.y)}};
}
bool drawnLastFrame(const TouchedWidget& t) {
    if (!t.ctx) return false;
    auto& contexts = detail::contexts();
    auto cit = contexts.find(t.ctx);
    if (cit == contexts.end()) return false;
    auto it = cit->second.lastIdMap.find(t.id);
    return it != cit->second.lastIdMap.end() && !cit->second.lastFrame[it->second].label.empty();
}
nlohmann::json touchedWidgetsJson() {
    nlohmann::json arr = nlohmann::json::array();
    for (auto& t : detail::touched()) {
        nlohmann::json e = {{"label", visibleLabel(t.label)}, {"window", t.windowName}};
        if (e["label"] != t.label) e["id"] = t.label;
        int64_t wid = t.ctx ? windowIdFor(t.ctx) : -1;
        e["windowId"] = wid >= 0 ? nlohmann::json(wid) : nlohmann::json(nullptr);
        addValueFields(e, t.value);
        e["visible"] = drawnLastFrame(t);
        arr.push_back(std::move(e));
    }
    return arr;
}
bool isComposite(const WidgetValue& v) {
    if (v.kind == ImGuiTcValueKind_Color) return true;
    return (v.kind == ImGuiTcValueKind_Drag || v.kind == ImGuiTcValueKind_Slider ||
            v.kind == ImGuiTcValueKind_Input) && v.components > 1;
}
const char* kindName(int kind) {
    switch (kind) {
    case ImGuiTcValueKind_Drag:        return "drag";
    case ImGuiTcValueKind_Slider:      return "slider";
    case ImGuiTcValueKind_SliderAngle: return "slider_angle";
    case ImGuiTcValueKind_Input:       return "input";
    case ImGuiTcValueKind_Color:       return "color";
    case ImGuiTcValueKind_Combo:       return "combo";
    case ImGuiTcValueKind_Bool:        return "checkbox";
    case ImGuiTcValueKind_Radio:       return "radio";
    case ImGuiTcValueKind_ListBox:     return "listbox";
    default:                           return "widget";
    }
}
std::string expectedValue(const WidgetValue& v) {
    const std::string n = std::to_string(v.components);
    switch (v.kind) {
    case ImGuiTcValueKind_Bool:        return "true or false";
    case ImGuiTcValueKind_Combo:
    case ImGuiTcValueKind_ListBox:     return "the index of an item (an integer)";
    case ImGuiTcValueKind_Radio:       return "this button's value, " + std::to_string(v.buttonValue) + " (buttonValue)";
    case ImGuiTcValueKind_SliderAngle: return "a number, in radians";
    case ImGuiTcValueKind_Color:
        return "an array of " + n + " numbers, 0-1 (" + (v.hsv ? "[h, s, v" : "[r, g, b") +
               (v.components == 4 ? ", a])" : "])");
    default:
        if (v.components == 1) return std::string("a number (") + dataTypeName(v.dataType) + ")";
        return "an array of " + n + " numbers (" + dataTypeName(v.dataType) + ")";
    }
}
bool jsonToScalar(const nlohmann::json& v, ImGuiDataType t, unsigned char* out, std::string& err) {
    if (t == ImGuiDataType_Bool) {
        if (!v.is_boolean()) { err = "not true or false"; return false; }
        bool b = v.get<bool>();
        std::memcpy(out, &b, sizeof(b));
        return true;
    }
    if (!v.is_number()) { err = "not a number"; return false; }
    switch (t) {
    case ImGuiDataType_Float: {
        double d = v.get<double>();
        // Bound (abi): external MCP values must fit the destination numeric width. Overflow returns an out-of-range error.
        if (std::fabs(d) > (double)std::numeric_limits<float>::max()) { err = "out of range"; return false; }
        float f = (float)d;
        std::memcpy(out, &f, sizeof(f));
        return true;
    }
    case ImGuiDataType_Double: { double d = v.get<double>(); std::memcpy(out, &d, sizeof(d)); return true; }
    case ImGuiDataType_S8:     return jsonToInt<int8_t>(v, out, err);
    case ImGuiDataType_U8:     return jsonToInt<uint8_t>(v, out, err);
    case ImGuiDataType_S16:    return jsonToInt<int16_t>(v, out, err);
    case ImGuiDataType_U16:    return jsonToInt<uint16_t>(v, out, err);
    case ImGuiDataType_S32:    return jsonToInt<int32_t>(v, out, err);
    case ImGuiDataType_U32:    return jsonToInt<uint32_t>(v, out, err);
    case ImGuiDataType_S64:    return jsonToInt<int64_t>(v, out, err);
    case ImGuiDataType_U64:    return jsonToInt<uint64_t>(v, out, err);
    default:                   err = "unsupported type"; return false;
    }
}
bool valueToBytes(const WidgetValue& w, const nlohmann::json& v,
                         std::vector<unsigned char>& out, std::string& err) {
    const size_t size = ImGui::DataTypeGetInfo(w.dataType)->Size;
    out.assign(size * (size_t)w.components, 0);
    if (w.components == 1) {
        if (!jsonToScalar(v, w.dataType, out.data(), err)) { err = v.dump() + ": " + err; return false; }
        return true;
    }
    if (!v.is_array() || v.size() != (size_t)w.components) {
        err = v.is_array() ? std::to_string(v.size()) + " values, not " + std::to_string(w.components)
                           : v.dump() + " is not an array";
        return false;
    }
    for (int i = 0; i < w.components; i++) {
        if (!jsonToScalar(v[(size_t)i], w.dataType, out.data() + size * (size_t)i, err)) {
            err = "element " + std::to_string(i) + " (" + v[(size_t)i].dump() + "): " + err;
            return false;
        }
    }
    return true;
}
std::string otherButtonMessage(const std::string& label, int buttonValue, int wanted) {
    return "'" + label + "': this button's value is " + std::to_string(buttonValue) + "; to set " +
           std::to_string(wanted) + ", target the button whose value is " + std::to_string(wanted) +
           " (buttonValue in tcx_imgui_get_widgets). Nothing was written";
}
nlohmann::json injectionResult(ImGuiContext* ctx, const std::shared_ptr<PendingValue>& p,
                                      const std::string& label, const std::string& window) {
    using State = PendingValue::State;
    nlohmann::json r = {{"label", visibleLabel(label)}, {"window", window}};
    if (r["label"] != label) r["id"] = label;
    int64_t wid = windowIdFor(ctx);
    r["windowId"] = wid >= 0 ? nlohmann::json(wid) : nlohmann::json(nullptr);
    auto error = [&](const std::string& message) {
        r["status"] = "error";
        r["message"] = message;
        return r;
    };
    switch (p->state) {
    case State::Applied:
        r["status"] = "ok";
        addValueFields(r, p->readBack);   // read back from the variable
        return r;
    case State::Adjusted:
        r["status"] = "ok";
        r["message"] = "'" + label + "' took the value, and the app changed it in the next frame (a clamp, "
                       "or a conversion in its setter?). value = what the variable holds now";
        addValueFields(r, p->readBack);
        return r;
    case State::Changed:
        addValueFields(r, p->readBack);
        return error("The value was written, but '" + label + "' changed it again in the same frame "
                     "(a hand edit at the same time?). value = what the variable holds now");
    case State::Reverted:
        addValueFields(r, p->readBack);
        return error("The value was written and '" + label + "' returned true, but in the next frame "
                     "its variable held its old value again (value = that value). The app ignores the "
                     "widget's return value and copies its own value into the variable every frame, or "
                     "it turned the value back (a clamp to the old value?); if it is the former, this "
                     "widget cannot be set from MCP: change the value in the app instead");
    case State::Disabled:
        return error("'" + label + "' is disabled (inside BeginDisabled(), a disabled MenuItem or "
                     "Selectable). Nothing was written");
    case State::Expired:
        return error("'" + label + "' ran only more than " + std::to_string(kPendingValueLifetime.count()) +
                     " s after the call (a window that renders very slowly, e.g. Window::setFps below "
                     "0.5?), too late to be written and checked before the reply. Nothing was written");
    case State::ReadOnly:
        return error("'" + label + "' is read-only. Nothing was written");
    case State::ShapeChanged:
        return error("'" + label + "' no longer takes this kind of value (it changed since it was listed). "
                     "Read tcx_imgui_get_widgets again. Nothing was written");
    case State::Superseded:
        return error("Superseded by a later tcx_imgui_input on '" + label + "'. Nothing was written");
    case State::OtherButton: {
        int wanted = 0;
        std::memcpy(&wanted, p->bytes.data(), sizeof(wanted));
        addValueFields(r, p->readBack);   // the variable as it is, and this button's value
        return error(otherButtonMessage(label, p->readBack.buttonValue, wanted));
    }
    default:
        return error("'" + label + "' was not drawn in the frame after the call (collapsed header, "
                     "closed or hidden window?). Nothing was written");
    }
}
} // namespace detail

void registerImGuiTools() {
    using json = nlohmann::json;

    // Idempotent: safe to call from tcx::imgui::setup() and/or the app. Keyed on the
    // tools actually being registered, not a one-shot flag: after a hot reload
    // the host removes what the old guest registered (#227), and the new guest
    // must be able to register them again.
    if (trussc::mcp::hasTool("tcx_imgui_get_widgets")) return;

    // Activate collection
    enableCollection();

    // tcx_imgui_get_widgets — list all widgets
    trussc::mcp::tool("tcx_imgui_get_widgets", "List the ImGui widgets drawn in the last frame of every window running imgui: label, window (ImGui panel), windowId (OS window as tc_list_windows numbers it), type, rect, and for value widgets the current value (widget, valueType, value — floats at full precision; colors as the variable holds them, 0-1, with colorSpace; SliderAngle in radians; RadioButton(int*): value = the group's variable, buttonValue = the value this button sets). touched = changed by hand since startup / tcx_imgui_reset_touched")
        .level(trussc::mcp::ToolLevel::ReadOnly)
        .arg<std::string>("window", "Filter by ImGui window (panel) name (optional, omit for all)", false)
        .arg<int64_t>("windowId", "Filter by OS window id from tc_list_windows (optional)", false)
        .bind(std::function<json(const json&)>([](const json& args) -> json {
            std::string window = args.value("window", "");
            int64_t windowId = (args.contains("windowId") && args.at("windowId").is_number())
                         ? args.at("windowId").get<int64_t>() : -1;
            if (args.contains("windowId") && windowId <= 0) {
                json ids = json::array();
                for (auto* w : trussc::internal::openWindows()) ids.push_back(trussc::internal::WindowRequestAccess::creationId(*w));
                return json{{"status", "error"}, {"message", "windowId must be a positive ID from tc_list_windows"}, {"windows", std::move(ids)}};
            }
            json widgets = json::array();

            for (auto& [wid, ctx] : orderedContexts()) {
                if (windowId >= 0 && wid != windowId) continue;
                for (auto& w : detail::contexts()[ctx].lastFrame) {
                    // Skip widgets with empty labels
                    if (w.label.empty()) continue;

                    // Filter by window if specified
                    if (!window.empty() && w.windowName != window) continue;

                    json entry = {
                        {"label", visibleLabel(w.label)},
                        {"window", w.windowName},
                        {"windowId", wid},
                        {"type", classifyWidget(w.statusFlags)},
                        {"rect", detail::rectToJson(w.rect)}
                    };

                    if (entry["label"] != w.label) entry["id"] = w.label;

                    // Add checked state if checkbox
                    if (w.statusFlags & ImGuiItemStatusFlags_Checkable) {
                        entry["checked"] = (bool)(w.statusFlags & ImGuiItemStatusFlags_Checked);
                    }
                    // Add opened state if tree
                    if (w.statusFlags & ImGuiItemStatusFlags_Openable) {
                        entry["opened"] = (bool)(w.statusFlags & ImGuiItemStatusFlags_Opened);
                    }

                    detail::addValueFields(entry, w.value);
                    entry["touched"] = detail::findTouched(ctx, w.id) != nullptr;

                    widgets.push_back(entry);
                }
            }

            return json{{"widgets", widgets}, {"count", (int)widgets.size()}};
        }));

    // tcx_imgui_get_touched — everything changed by hand
    trussc::mcp::tool("tcx_imgui_get_touched", "Values the user changed by hand (dragging, typing, clicking a widget) since startup or the last tcx_imgui_reset_touched, with their current value. widgets: the ImGui value widgets changed (sliders, drags, inputs, colors, combos, text fields, Checkbox, MenuItem/Selectable with a bool*, RadioButton with an int*, ListBox — the list box under its own label with the index), same fields as tcx_imgui_get_widgets; one that is not drawn right now (collapsed, closed) keeps its last known value with visible=false. Items that change no variable are not recorded: buttons, menu headers, action menu items, MenuItem(label, shortcut, bool selected) even when used as a toggle, plain Selectables, RadioButton(label, bool). Other keys come from addons that keep their own record (inspector: tcxNodeInspector edits per node — node type/name/id, mod, member path, value in tc_get_node_tree encoding). Values set from code, by tc_set_node_members or by tcx_imgui_input on a value widget are not recorded (text typed by tcx_imgui_input and clicks by tcx_imgui_click are). Read-only")
        .level(trussc::mcp::ToolLevel::ReadOnly)
        .bind(std::function<json()>([]() -> json {
            json result = {{"status", "ok"}};
            json widgets = detail::touchedWidgetsJson();
            size_t count = widgets.size();
            result["widgets"] = std::move(widgets);
            for (auto& s : touchedSources()) {
                json items = s.get ? s.get() : json::array();
                count += items.is_array() ? items.size() : 0;
                result[s.key] = std::move(items);
            }
            result["count"] = count;
            return result;
        }));

    // tcx_imgui_reset_touched — forget the record (does not change any value)
    trussc::mcp::tool("tcx_imgui_reset_touched", "Clear the record read by tcx_imgui_get_touched (ImGui widgets and addon records such as the inspector's). Values are not changed. Typical use: after copying the values into code")
        .level(trussc::mcp::ToolLevel::Control)
        .bind(std::function<json()>([]() -> json {
            size_t cleared = detail::touched().size();
            resetTouched();
            for (auto& s : touchedSources()) {
                if (s.reset) s.reset();
            }
            return json{{"status", "ok"}, {"clearedWidgets", cleared}};
        }));

    // tcx_imgui_click — click a widget by label
    trussc::mcp::tool("tcx_imgui_click", "Click an ImGui widget by label. A composite widget (DragFloat3, SliderInt2, InputFloat4, ColorEdit4, ColorPicker4, ...) returns an error: a click would hit one of its parts; set its value with tcx_imgui_input")
        .level(trussc::mcp::ToolLevel::Control)
        .arg<std::string>("label", "Widget label text: visible text; the full label with ##id also works")
        .arg<std::string>("window", "ImGui window (panel) name (optional, required if label is ambiguous)", false)
        .arg<int64_t>("windowId", "Positive native Window ID from tc_list_windows; omission requires exactly one open Window", false)
        .bind(std::function<json(const json&)>([](const json& args) -> json {
            std::string label = args.at("label").get<std::string>();
            std::string window = args.value("window", "");
            int64_t windowId = (args.contains("windowId") && args.at("windowId").is_number())
                         ? args.at("windowId").get<int64_t>() : -1;
            if (args.contains("windowId") && windowId <= 0) {
                json ids = json::array();
                for (auto* w : trussc::internal::openWindows()) ids.push_back(trussc::internal::WindowRequestAccess::creationId(*w));
                return json{{"status", "error"}, {"message", "windowId must be a positive ID from tc_list_windows"}, {"windows", std::move(ids)}};
            }
            std::string error;

            WidgetRef ref = findWidget(label, window, windowId, error);
            if (!ref.widget) {
                json ids = json::array();
                for (auto* w : trussc::internal::openWindows()) ids.push_back(trussc::internal::WindowRequestAccess::creationId(*w));
                return json{{"status", "error"}, {"message", error}, {"windows", std::move(ids)}};
            }
            const WidgetValue& v = ref.widget->value;
            if (detail::isComposite(v)) {
                return json{{"status", "error"},
                            {"message", "'" + label + "' is a composite widget (" + detail::kindName(v.kind) + ", " +
                                        std::to_string(v.components) + " components): a click at its centre "
                                        "would hit one of its parts, or a gap. Set its value with tcx_imgui_input: " +
                                        detail::expectedValue(v)}};
            }

            withContext(ref.ctx, [&] { clickWidget(*ref.widget); });
            requestWidgetRedraw(ref.ctx);
            json result{
                {"status", "ok"},
                {"label", visibleLabel(ref.widget->label)},
                {"window", ref.widget->windowName},
                {"windowId", windowIdFor(ref.ctx)}
            };
            if (result["label"] != ref.widget->label) result["id"] = ref.widget->label;
            return result;
        }));

    // tcx_imgui_input — set the value of a widget: value widgets through the
    // value hook, text fields by typing
    trussc::mcp::tool("tcx_imgui_input", "Set the value of an ImGui widget. For widgets that hold a value (and text fields); buttons and other items without a variable are pressed with tcx_imgui_click. Value widgets (slider, drag, number input, SliderAngle, color, checkbox, combo, radio, list box, MenuItem/Selectable with a bool*; composites such as DragFloat3 and ColorEdit4 included): text is the value as JSON, in the form tcx_imgui_get_widgets / tcx_imgui_get_touched report (the variable's form) — a number; an array for a composite ([x, y, z]; colors [r, g, b(, a)] as floats 0-1, raw HSV with colorSpace hsv); true/false for a bool; the item index for Combo/ListBox; for a RadioButton(int*), that button's own value (buttonValue in tcx_imgui_get_widgets): target the button whose value you want, another value is refused; radians for SliderAngle. It is written into the app's variable on the widget's next frame, and the widget returns true in that frame (so if (ImGui::DragFloat(\"x\", &x)) node->setX(x); and recompute-on-change code run once; the Edited flag is not set), unless the variable already held the value (then nothing changes and the reply is ok). status ok (with the value read back) means the variable held it at the widget's return and still held it in the next frame; if the app changed it by then (a clamp, a converting setter), ok with a message and the value it holds; if the widget is not drawn in that next frame, or its window renders no frame until 4 s after the call, the read-back at return stands. Errors (nothing written): wrong shape or type (component count, not a number, out of the type's range), the widget not drawn in the frame after the call (collapsed, closed or hidden), disabled (BeginDisabled, a disabled MenuItem/Selectable) or read-only, a RadioButton given another button's value, no variable (a button, an action MenuItem, RadioButton(label, bool): press it with tcx_imgui_click), the widget running more than 2 s after the call (a window rendering slower than one frame per 2 s). Errors after the write: a hand edit in the same frame; the old value back in the next frame (app code that ignores the return value and copies its own value in every frame: such a widget cannot be set from MCP). No clamping to the widget's min/max. Not recorded in tcx_imgui_get_touched. Text fields (InputText): text replaces the text, typed as keystrokes")
        .level(trussc::mcp::ToolLevel::Control)
        .arg<std::string>("label", "Widget label: visible text; the full label with ##id also works")
        .arg<std::string>("text", "Value widgets: the reported variable value as JSON (5, 0.25, [1, 2, 3], true, an index); SliderAngle takes radians, although it displays degrees. Text fields: the replacement text")
        .arg<std::string>("window", "ImGui window (panel) name (optional)", false)
        .arg<int64_t>("windowId", "Positive native Window ID from tc_list_windows; omission requires exactly one open Window", false)
        .bind(std::function<json(const json&)>([](const json& args) -> json {
            std::string label = args.at("label").get<std::string>();
            std::string window = args.value("window", "");
            int64_t windowId = (args.contains("windowId") && args.at("windowId").is_number())
                         ? args.at("windowId").get<int64_t>() : -1;
            if (args.contains("windowId") && windowId <= 0) {
                json ids = json::array();
                for (auto* w : trussc::internal::openWindows()) ids.push_back(trussc::internal::WindowRequestAccess::creationId(*w));
                return json{{"status", "error"}, {"message", "windowId must be a positive ID from tc_list_windows"}, {"windows", std::move(ids)}};
            }
            std::string error;

            WidgetRef ref = findWidget(label, window, windowId, error);
            if (!ref.widget) {
                json ids = json::array();
                for (auto* w : trussc::internal::openWindows()) ids.push_back(trussc::internal::WindowRequestAccess::creationId(*w));
                return json{{"status", "error"}, {"message", error}, {"windows", std::move(ids)}};
            }
            const WidgetInfo& w = *ref.widget;

            // A value widget: queue the value for the value hook, which writes
            // it through the widget's variable on its next frame. The reply
            // waits for that frame. SliderAngle's hook takes radians directly;
            // only its inner SliderFloat uses degrees for display.
            if (detail::isWritableKind(w.value.kind)) {
                const json& arg = args.at("text");
                json value = arg.is_string() ? json::parse(arg.get<std::string>(), nullptr, false) : arg;
                std::vector<unsigned char> bytes;
                if (value.is_discarded() || !detail::valueToBytes(w.value, value, bytes, error)) {
                    return json{{"status", "error"},
                                {"message", "'" + label + "' (" + detail::kindName(w.value.kind) + ") takes " +
                                            detail::expectedValue(w.value) + " as JSON; got " +
                                            (value.is_discarded() ? arg.dump() : error) + ". Nothing was written"}};
                }
                // A RadioButton(int*) sets only its own value (the value hook
                // checks it again when the button runs)
                if (w.value.kind == ImGuiTcValueKind_Radio) {
                    int wanted = 0;
                    std::memcpy(&wanted, bytes.data(), sizeof(wanted));
                    if (wanted != w.value.buttonValue) {
                        json r = {{"status", "error"}, {"label", visibleLabel(w.label)}, {"window", w.windowName},
                                  {"windowId", windowIdFor(ref.ctx)}};
                        if (r["label"] != w.label) r["id"] = w.label;
                        detail::addValueFields(r, w.value);
                        r["message"] = detail::otherButtonMessage(label, w.value.buttonValue, wanted);
                        return r;
                    }
                }
                // The reply is produced when the hooks know the outcome (the
                // end of the frame after the call, or of the one after the
                // write). The pending value itself is the deferral's target:
                // no window drains it; its onDone does.
                ImGuiContext* ctx = ref.ctx;
                auto pending = detail::queueValue(ctx, w.id, w.value.kind, w.value.dataType, w.value.components,
                                                  std::move(bytes), detail::kPendingValueLifetime,
                                                  detail::kValueCheckDeadline, nullptr);
                requestWidgetRedraw(ctx);
                const void* token = pending.get();
                pending->onDone = [token]() { trussc::mcp::internal::drainDeferredResponses(token); };
                std::string panel = w.windowName;
                label = w.label; // Preserve the full label for the deferred reply.
                trussc::mcp::deferToolResultUntilAfterFrame([ctx, pending, label, panel]() -> json {
                    return detail::injectionResult(ctx, pending, label, panel);
                }, token);
                return json::object();   // the deferred result replaces this
            }
            // An item with no variable that takes no text: a button,
            // RadioButton(label, bool active), an action MenuItem,
            // MenuItem(label, shortcut, bool selected), a plain Selectable, a
            // tree node. Nothing to write, and the Ctrl+Click of typing would
            // press it. (Inputable = takes text. Checkable does not tell:
            // RadioButton(label, bool) is not checkable, a MenuItem always is.)
            if (w.value.kind == 0 && !(w.statusFlags & ImGuiItemStatusFlags_Inputable)) {
                return json{{"status", "error"},
                            {"message", "'" + label + "' reports no variable and takes no text (a button, "
                                        "RadioButton(label, bool active), an action MenuItem or MenuItem(label, "
                                        "shortcut, bool selected), a plain Selectable, a tree node): it has no value "
                                        "to set; to press it, use tcx_imgui_click"}};
            }
            // A custom BeginCombo / BeginListBox reports no variable to write.
            if (w.value.kind == ImGuiTcValueKind_ComboPreview || w.value.kind == ImGuiTcValueKind_ListBoxBegin) {
                return json{{"status", "error"},
                            {"message", "'" + label + "' is a custom " +
                                        (w.value.kind == ImGuiTcValueKind_ListBoxBegin ? "list box" : "combo") +
                                        " (BeginCombo / BeginListBox): it has no variable to set. "
                                        "Pick an item by clicking it with tcx_imgui_click (open a combo first)"}};
            }

            std::string text = args.at("text").is_string() ? args.at("text").get<std::string>()
                                                            : args.at("text").dump();
            withContext(ref.ctx, [&] { inputText(*ref.widget, text); });
            requestWidgetRedraw(ref.ctx);
            json result{
                {"status", "ok"},
                {"label", visibleLabel(ref.widget->label)},
                {"text", text},
                {"window", ref.widget->windowName},
                {"windowId", windowIdFor(ref.ctx)}
            };
            if (result["label"] != ref.widget->label) result["id"] = ref.widget->label;
            return result;
        }));

    // tcx_imgui_checkbox — toggle or set a checkbox
    trussc::mcp::tool("tcx_imgui_checkbox", "Toggle an ImGui checkbox")
        .level(trussc::mcp::ToolLevel::Control)
        .arg<std::string>("label", "Checkbox label: visible text; the full label with ##id also works")
        .arg<bool>("value", "Desired state (true/false)", false)
        .arg<std::string>("window", "ImGui window (panel) name (optional)", false)
        .arg<int64_t>("windowId", "Positive native Window ID from tc_list_windows; omission requires exactly one open Window", false)
        .bind(std::function<json(const json&)>([](const json& args) -> json {
            std::string label = args.at("label").get<std::string>();
            std::string window = args.value("window", "");
            int64_t windowId = (args.contains("windowId") && args.at("windowId").is_number())
                         ? args.at("windowId").get<int64_t>() : -1;
            if (args.contains("windowId") && windowId <= 0) {
                json ids = json::array();
                for (auto* w : trussc::internal::openWindows()) ids.push_back(trussc::internal::WindowRequestAccess::creationId(*w));
                return json{{"status", "error"}, {"message", "windowId must be a positive ID from tc_list_windows"}, {"windows", std::move(ids)}};
            }
            std::string error;

            WidgetRef ref = findWidget(label, window, windowId, error);
            if (!ref.widget) {
                json ids = json::array();
                for (auto* w : trussc::internal::openWindows()) ids.push_back(trussc::internal::WindowRequestAccess::creationId(*w));
                return json{{"status", "error"}, {"message", error}, {"windows", std::move(ids)}};
            }
            const WidgetInfo* w = ref.widget;

            // If value is specified, only click if current state differs
            if (args.contains("value") && (w->statusFlags & ImGuiItemStatusFlags_Checkable)) {
                bool desired = args.at("value").get<bool>();
                bool current = (w->statusFlags & ImGuiItemStatusFlags_Checked) != 0;
                if (desired == current) {
                    json result{
                        {"status", "ok"},
                        {"label", visibleLabel(w->label)},
                        {"checked", current},
                        {"action", "no_change"}
                    };
                    if (result["label"] != w->label) result["id"] = w->label;
                    return result;
                }
            }

            withContext(ref.ctx, [&] { clickWidget(*w); });
            requestWidgetRedraw(ref.ctx);

            bool wasChecked = (w->statusFlags & ImGuiItemStatusFlags_Checked) != 0;
            json result{
                {"status", "ok"},
                {"label", visibleLabel(w->label)},
                {"checked", !wasChecked},
                {"window", w->windowName},
                {"windowId", windowIdFor(ref.ctx)}
            };
            if (result["label"] != w->label) result["id"] = w->label;
            return result;
        }));

    trussc::logNotice() << "[MCP] ImGui tools registered (tcx_imgui_get_widgets, tcx_imgui_get_touched, tcx_imgui_reset_touched, tcx_imgui_click, tcx_imgui_input, tcx_imgui_checkbox)";
}

} // namespace tcx::imgui
