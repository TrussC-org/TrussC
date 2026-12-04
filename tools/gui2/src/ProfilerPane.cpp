#include "ProfilerPane.h"
#include "../../src/ClassGraph.h"
#include <TrussC.h>
#include <tcxImGui.h>
#include <imgui/imgui_internal.h>
#include "Card.h"
#include "PaneWidgets.h"
#include "Buttons.h"
#include <filesystem>
#include <algorithm>
#include <functional>
#include <map>

namespace gui2 {
// The pane's controls (START, ranges, views, phases) sit a size below the Hub's buttons.
constexpr float kControlScale = .8f;
static const char* sourceLabel(projectOps::ProfileSource source) {
    const char* keys[] = {"profiler.source_app", "profiler.source_trussc", "profiler.source_addon", "profiler.source_library", "profiler.source_system"};
    return text(keys[static_cast<int>(source)]);
}
static void functionTooltip(const std::string& name, const projectOps::ProfileRow& function) {
    std::vector<TipRow> rows;
    for (auto& line : wrapTooltip(name + "\n" + function.module, 304.0f)) rows.push_back({TipCell{std::move(line)}});
    if (function.stub) rows.push_back({TipCell{"stub", 0, true}});
    tooltipRows(rows);
}
void profilerPane(ProfilerPaneState& state, projectOps::RunMonitor* monitor, bool supportedTarget, const std::string& executable) {
    using namespace projectOps;
    if (!monitor || !supportedTarget) {
        centeredState(supportedTarget ? "profiler.no_app" : "profiler.unsupported");
        return;
    }
    auto snapshot = monitor->snapshot();
    const auto& profile = snapshot.profile;
    const double idle = idleSamples(profile);
    const std::optional<double> busy = profile.samples ? std::optional<double>(*profile.samples - idle) : std::nullopt;
    const std::optional<double> outside = profile.unattributed ? std::optional<double>(*profile.unattributed - idle) : std::nullopt;
    const auto functions = foldStubs(profile.functions, executable);
    // Nothing to profile until the app answers (still building or starting).
    if (snapshot.state == MonitorSnapshot::State::Connecting && !profile.samples) {
        centeredState("profiler.no_app");
        return;
    }
    if (snapshot.profileUnsupported && !profile.samples.value_or(0)) {
        centeredState("profiler.unsupported");
        return;
    }
    const bool connected = snapshot.state == MonitorSnapshot::State::Connected;
    const bool running = connected && !snapshot.profileLastRun && profile.running.value_or(false);
    const bool hasData = profile.samples.value_or(0) > 0;
    const bool lastRun = !connected || snapshot.profileLastRun;
    if (!connected && !hasData && snapshot.state != MonitorSnapshot::State::Connecting) {
        centeredState(snapshot.state == MonitorSnapshot::State::Exited ? "profiler.no_app" : "profiler.lost");
        return;
    }
    if (connected) {
    if (running) ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x + 8, ImGui::GetStyle().FramePadding.y));
    if (smallPrimaryButton(running ? "profiler.stop" : "profiler.start", kControlScale)) monitor->profileAction(running ? "stop" : "start");
    if (running) {
        ImGui::PopStyleVar();
        const auto a = ImGui::GetItemRectMin();
        const auto b = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(a.x + 9, (a.y + b.y) * .5f), 3, ImGui::GetColorU32(theme().palette.failure));
    }
    ImGui::SameLine();
    if (button("profiler.reset", kControlScale)) monitor->profileAction("reset");
    ImGui::SameLine();
    }
    const char* windows[] = {"profiler.5s", "profiler.30s", "profiler.60s"};
    int windowIndex = state.window == 5 ? 0 : state.window == 30 ? 1 : 2;
    ImGui::PushID("range");
    segmented(windows, 3, windowIndex, kControlScale);
    ImGui::PopID();
    state.window = windowIndex == 0 ? 5 : windowIndex == 1 ? 30 : 60;
    char status[128] = {};
    if (!running && profile.samples && *profile.samples > 0) snprintf(status, sizeof(status), "%s", text("profiler.stopped"));
    if (status[0]) {
        const float end = ImGui::GetItemRectMax().x;
        const float right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
        const float width = ImGui::CalcTextSize(status).x;
        if (end + ImGui::GetStyle().ItemSpacing.x + width <= right) ImGui::SameLine(right - width - ImGui::GetWindowPos().x);
        ImGui::TextDisabled("%s", status);
    }
    if (!profile.samples || (!running && *profile.samples == 0)) {
        centeredState(running ? "profiler.collecting" : "profiler.ready");
        return;
    }
    if (running && profile.seconds && *profile.seconds < 1) {
        centeredState("profiler.collecting");
        return;
    }
    if (running && *profile.samples == 0) {
        centeredState("profiler.empty");
        return;
    }
    if (lastRun) {
        ImGui::TextDisabled("%s", text("structure.last_run"));
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * .5f);
    }
    // Keep the control rows from touching now that there is no status line between them.
    ImGui::Dummy(ImVec2(0, 2));
    const char* views[] = {"profiler.nodes", "profiler.classes", "profiler.functions"};
    ImGui::PushID("view");
    segmented(views, 3, state.view, kControlScale);
    ImGui::PopID();
    const char* phases[] = {"profiler.all", "profiler.update", "profiler.draw", "profiler.event", "profiler.gpu"};
    const float right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
    if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + segmentedWidth(phases, 5, kControlScale) <= right) ImGui::SameLine();
    else ImGui::Dummy(ImVec2(0, 2));
    ImGui::BeginDisabled(state.view == 2);
    ImGui::PushID("phase");
    segmented(phases, 5, state.phase, kControlScale);
    ImGui::PopID();
    ImGui::EndDisabled();
    if (state.view == 2) {
        const char* filters[] = {"profiler.all", "profiler.my_code"};
        if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + segmentedWidth(filters, 2, kControlScale) <= right) ImGui::SameLine();
        else ImGui::Dummy(ImVec2(0, 2));
        ImGui::PushID("code-filter");
        segmented(filters, 2, state.codeFilter, kControlScale);
        ImGui::PopID();
    }
    if (state.view == 0 && !state.typeFilter.empty()) {
        ImGui::Dummy(ImVec2(0, ImGui::GetStyle().ItemSpacing.y + 4));
        const std::string label = std::string(text("profiler.type")) + state.typeFilter;
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const ImVec2 labelSize = ImGui::CalcTextSize(label.c_str());
        const ImVec2 closeSize = ImGui::CalcTextSize("×");
        const float pad = 8;
        const float height = labelSize.y + 8;
        const float width = labelSize.x + closeSize.x + pad * 3;
        ImGui::GetWindowDrawList()->AddRectFilled(start, ImVec2(start.x + width, start.y + height), ImGui::GetColorU32(theme().palette.buttonHovered), height * .5f);
        ImGui::GetWindowDrawList()->AddText(ImVec2(start.x + pad, start.y + 4), ImGui::GetColorU32(theme().palette.text), label.c_str());
        ImGui::SetCursorScreenPos(ImVec2(start.x + pad * 2 + labelSize.x, start.y + 4));
        if (ImGui::InvisibleButton("##clear-type", closeSize)) state.typeFilter.clear();
        if (ImGui::IsItemHovered()) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            tooltip("Clear filter");
        }
        ImGui::GetWindowDrawList()->AddText(ImVec2(start.x + pad * 2 + labelSize.x, start.y + 4), ImGui::GetColorU32(theme().palette.text), "×");
        ImGui::SetCursorScreenPos(ImVec2(start.x, start.y + height));
        ImGui::Dummy(ImVec2(width, 0));
    }
    ImGui::Dummy(ImVec2(0, 8));
    if (profile.dropped.value_or(0) > 0 || profile.truncated.value_or(false)) ImGui::TextColored(theme().palette.warningText, "%s", text("profiler.dropped"));
    const char* columns[3][5] = {{"profiler.node", "profiler.total", "profiler.self", "profiler.percent", nullptr}, {"profiler.class", "profiler.count", "profiler.ms", "profiler.percent", "profiler.phases"}, {"profiler.function", "profiler.source", "profiler.self", "profiler.total", "profiler.percent"}};
    auto phaseSamples = [&](const ProfileRow& row) -> std::optional<double> {
        if (state.view == 2) return row.self;
        if (state.phase == 0) return row.self ? std::optional<double>((std::max)(0.0, *row.self - row.byPhase[5].value_or(0))) : std::nullopt;
        const int indices[] = {0, 1, 2, 3, 5};
        return row.byPhase[indices[state.phase]];
    };
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(8, 4));
    const float padding = ImGui::GetStyle().CellPadding.x * 2;
    float widths[5] = {};
    const int logicalCount = state.view == 0 ? 4 : 5;
    for (int i = 1; i < logicalCount; ++i) {
        widths[i] = ImGui::CalcTextSize(text(columns[state.view][i])).x + ImGui::GetFontSize();
    }
    auto measure = [&](int column, const char* value) {
        widths[column] = (std::max)(widths[column], ImGui::CalcTextSize(value).x);
    };
    auto measureNumber = [&](int column, std::optional<double> value, bool percentage) {
        char buffer[64];
        const auto number = percentage ? (value ? profilePercent(*value, busy) : std::nullopt) : (value ? profileMilliseconds(*value, profile.sampleHz, profile.seconds, snapshot.averageFps) : std::nullopt);
        if (number) snprintf(buffer, sizeof(buffer), percentage ? "%.1f%%" : "%.2f", *number);
        else snprintf(buffer, sizeof(buffer), "--");
        measure(column, buffer);
    };
    std::function<double(const ProfileRow&)> measureNode = [&](const ProfileRow& row) {
        double total = phaseSamples(row).value_or(0);
        for (const auto& child : row.children) total += measureNode(child);
        measureNumber(1, total, false);
        measureNumber(2, phaseSamples(row), false);
        measureNumber(3, total, true);
        return total;
    };
    if (state.view == 0) {
        for (const auto& row : snapshot.profileTree) measureNode(row);
    } else {
        const auto& rows = state.view == 1 ? profile.classes : functions;
        for (const auto& row : rows) {
            if (state.view == 1) {
                char buffer[64];
                if (row.instances) snprintf(buffer, sizeof(buffer), "%.0f", *row.instances);
                else snprintf(buffer, sizeof(buffer), "--");
                measure(1, buffer);
                measureNumber(2, phaseSamples(row), false);
                measureNumber(3, phaseSamples(row), true);
            } else {
                measure(1, sourceLabel(profileSource(row, executable)));
                measureNumber(2, row.self, false);
                measureNumber(3, row.total, false);
                measureNumber(4, isIdleFunction(row.name) ? std::nullopt : row.self, true);
            }
        }
    }
    if (state.view == 1) {
        for (const auto& function : functions) {
            measureNumber(2, function.total, false);
            measureNumber(3, function.total, true);
        }
    }
    if (state.view != 2) {
        double gpu = 0;
        for (const auto& row : profile.classes) gpu += row.byPhase[5].value_or(0);
        measureNumber(state.view == 0 ? 1 : 2, gpu, false);
        if (state.view == 0) {
            measureNumber(1, outside, false);
            measureNumber(2, gpu, false);
        }
        measureNumber(state.view == 0 ? 1 : 2, idle, false);
        measureNumber(2, idle, false);
        measureNumber(2, outside, false);
        measureNumber(3, gpu, true);
        measureNumber(3, outside, true);
    }
    bool visible[5] = {true, true, true, true, true};
    auto requiredWidth = [&]() {
        float width = 120 + padding;
        for (int i = 1; i < logicalCount; ++i) {
            if (visible[i]) width += widths[i] + padding;
        }
        return width;
    };
    // Leave room for the vertical scrollbar so the columns never overflow sideways.
    const float tableWidth = ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ScrollbarSize;
    if (requiredWidth() > tableWidth) visible[state.view == 1 ? 4 : state.view == 0 ? 2 : 1] = false;
    if (state.view == 1 && requiredWidth() > tableWidth) visible[1] = false;
    int displayToLogical[5] = {};
    int count = 0;
    for (int i = 0; i < logicalCount; ++i) {
        if (visible[i]) displayToLogical[count++] = i;
    }
    ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, theme().palette.card);
    ImGui::PushStyleColor(ImGuiCol_TableBorderLight, theme().palette.divider);
    ImGui::PushID(state.view);
    // Scroll sideways only when even the trimmed columns don't fit.
    const bool scrollX = requiredWidth() > tableWidth;
    ImGuiTableFlags tableFlags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_Sortable | ImGuiTableFlags_NoSavedSettings;
    if (scrollX) tableFlags |= ImGuiTableFlags_ScrollX;
    if (!ImGui::BeginTable("##profile-table", count, tableFlags, ImVec2(0, 0), scrollX ? requiredWidth() : 0.0f)) {
        ImGui::PopID();
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar();
        if (lastRun) ImGui::PopStyleVar();
        return;
    }
    for (int i = 0; i < count; ++i) {
        const int logical = displayToLogical[i];
        ImGuiTableColumnFlags flags = logical == 0 ? ImGuiTableColumnFlags_WidthStretch : ImGuiTableColumnFlags_WidthFixed;
        if ((state.view == 1 && logical == 2) || (state.view == 2 && logical == 2)) flags |= ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortDescending;
        ImGui::TableSetupColumn(text(columns[state.view][logical]), flags, logical == 0 ? 0 : widths[logical]);
    }
    ImGui::PushStyleColor(ImGuiCol_Text, theme().palette.textDim);
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    for (int i = 0; i < count; ++i) {
        const int logical = displayToLogical[i];
        ImGui::TableSetColumnIndex(i);
        if (logical > 0 && !(state.view == 2 && logical == 1)) {
            const float width = ImGui::CalcTextSize(text(columns[state.view][logical])).x + ImGui::GetFontSize();
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (std::max)(0.0f, ImGui::GetContentRegionAvail().x - width));
        }
        ImGui::TableHeader(text(columns[state.view][logical]));
    }
    ImGui::PopStyleColor();
    // Rows not worth attention use a clearly fainter text than the header's textDim, so they
    // recede instead of reading as a second, slightly different black.
    ImVec4 faint = theme().palette.textDim;
    for (int c = 0; c < 3; ++c) (&faint.x)[c] += ((&theme().palette.card.x)[c] - (&faint.x)[c]) * .45f;
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, faint);
    auto numeric = [&](std::optional<double> value, bool = false) {
        if (!value) { ImGui::TextDisabled("--"); return; }
        auto ms = profileMilliseconds(*value, profile.sampleHz, profile.seconds, snapshot.averageFps);
        char buffer[32];
        if (ms) snprintf(buffer, sizeof(buffer), "%.2f", *ms);
        else snprintf(buffer, sizeof(buffer), "--");
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (std::max)(0.0f, ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(buffer).x));
        ImGui::TextUnformatted(buffer);
        if (state.view != 1) {
            char tip[128];
            snprintf(tip, sizeof(tip), text("profiler.samples"), *value);
            tooltip(tip);
        }
    };
    // The bar lives in the % column: the full cell is 100 % of busy time (a faint track shows
    // that length); its color says how much of a frame the row costs.
    auto percent = [&](std::optional<double> value, bool bar = false) {
        auto p = value ? profilePercent(*value, busy) : std::nullopt;
        if (bar && p) {
            const auto start = ImGui::GetCursorScreenPos();
            const float full = ImGui::GetContentRegionAvail().x;
            const float height = ImGui::GetTextLineHeight();
            auto* draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(start, ImVec2(start.x + full, start.y + height), ImGui::GetColorU32(alpha(theme().palette.textDim, .08f)), 3.0f);
            const auto ms = profileMilliseconds(*value, profile.sampleHz, profile.seconds, snapshot.averageFps);
            const double framePercent = ms && snapshot.averageFps ? *ms * *snapshot.averageFps / 10 : 0;
            const auto color = framePercent >= 25 ? alpha(theme().palette.failure, .45f) : framePercent >= 10 ? alpha(theme().palette.warning, .45f) : alpha(theme().palette.accent, .25f);
            const float width = full * static_cast<float>((std::clamp)(*p / 100.0, 0.0, 1.0));
            if (width > 0) draw->AddRectFilled(start, ImVec2(start.x + width, start.y + height), ImGui::GetColorU32(color), 3.0f);
        }
        char buffer[32];
        if (p) snprintf(buffer, sizeof(buffer), "%.1f%%", *p);
        else snprintf(buffer, sizeof(buffer), "--");
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (std::max)(0.0f, ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(buffer).x));
        ImGui::TextUnformatted(buffer);
        if (value && state.view != 1) {
            char tip[128];
            snprintf(tip, sizeof(tip), text("profiler.samples"), *value);
            tooltip(tip);
        }
    };
    if (state.view == 0) {
        std::function<double(const ProfileRow&)> phaseTotal = [&](const ProfileRow& row) {
            double total = phaseSamples(row).value_or(0);
            for (const auto& child : row.children) total += phaseTotal(child);
            return total;
        };
        std::function<void(const ProfileRow&, int, bool)> drawNode = [&](const ProfileRow& row, int depth, bool hottest) {
            if (!state.typeFilter.empty() && row.type != state.typeFilter) {
                for (const auto& child : row.children) drawNode(child, depth + 1, false);
                return;
            }
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::PushID(row.id.c_str());
            if (hottest && depth < 3) ImGui::SetNextItemOpen(true, ImGuiCond_Once);
            // Named Nodes (Node::setName) read by name; the rest by type and id.
            std::string type = row.type;
            if (type.rfind("trussc::", 0) == 0) type = "tc::" + type.substr(8);
            const std::string nodeTitle = row.name.empty() ? type + " #" + row.id : row.name + "  ·  " + type;
            const bool truncated = ImGui::CalcTextSize(nodeTitle.c_str()).x + ImGui::GetTreeNodeToLabelSpacing() > ImGui::GetContentRegionAvail().x;
            const bool open = ImGui::TreeNodeEx(nodeTitle.c_str(), row.children.empty() ? ImGuiTreeNodeFlags_Leaf : 0);
            if (truncated && ImGui::IsItemHovered()) tooltip(nodeTitle);
            if (ImGui::IsItemClicked() && !lastRun) { state.selected = row.id; monitor->selectProfileNode(row.id); }
            // The clicked Node is also selected in the app (tc_select_node); mark it with a soft tint
            // so the row stays readable.
            if (state.selected == row.id) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32(theme().palette.accentSoft));
            const auto total = std::optional<double>(phaseTotal(row));
            const auto self = phaseSamples(row);
            ImGui::TableNextColumn(); numeric(total);
            if (visible[2]) {
                ImGui::TableNextColumn();
                numeric(self);
            }
            ImGui::TableNextColumn(); percent(total, true);
            if (open) {
                auto children = row.children;
                std::stable_sort(children.begin(), children.end(), [](const auto& a, const auto& b) { return a.total.value_or(0) > b.total.value_or(0); });
                for (size_t i = 0; i < children.size(); ++i) drawNode(children[i], depth + 1, hottest && i == 0);
                ImGui::TreePop();
            }
            ImGui::PopID();
        };
        for (const auto& root : snapshot.profileTree) drawNode(root, 0, true);
        if (state.phase == 0) {
            double gpu = 0;
            for (const auto& row : profile.classes) gpu += row.byPhase[5].value_or(0);
            ImGui::PushStyleColor(ImGuiCol_Text, faint);
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextDisabled("%s", text("profiler.gpu_row"));
            if (ImGui::IsItemHovered()) tooltip(text("profiler.gpu_tip"));
            ImGui::TableNextColumn(); numeric(gpu);
            if (visible[2]) {
                ImGui::TableNextColumn();
                numeric(gpu);
            }
            ImGui::TableNextColumn(); percent(gpu);
            ImGui::PopStyleColor();
        }
        if (profile.unattributed && state.phase == 0) {
            ImGui::PushStyleColor(ImGuiCol_Text, faint);
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextDisabled("%s", text("profiler.no_node"));
            if (ImGui::IsItemHovered()) tooltip(text("profiler.no_node_tip"));
            ImGui::TableNextColumn(); numeric(outside);
            if (visible[2]) {
                ImGui::TableNextColumn();
                numeric(outside);
            }
            ImGui::TableNextColumn(); percent(outside);
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextDisabled("%s", text("profiler.idle"));
            if (ImGui::IsItemHovered()) tooltip(text("profiler.idle_tip"));
            ImGui::TableNextColumn(); numeric(idle);
            if (visible[2]) { ImGui::TableNextColumn(); numeric(idle); }
            ImGui::TableNextColumn(); percent(std::nullopt);
            ImGui::PopStyleColor();
        }
    } else {
        const int view = state.view;
        auto rows = view == 1 ? profile.classes : functions;
        if (view == 2 && state.codeFilter == 1) {
            std::erase_if(rows, [&](const ProfileRow& row) { return profileSource(row, executable) != ProfileSource::app; });
        }
        if (auto* sort = ImGui::TableGetSortSpecs(); sort && sort->SpecsCount) {
            const auto spec = sort->Specs[0];
            const int sortColumn = displayToLogical[spec.ColumnIndex];
            std::stable_sort(rows.begin(), rows.end(), [&](const ProfileRow& a, const ProfileRow& b) {
                int comparison = 0;
                if (sortColumn == 0) comparison = (view == 1 ? a.type : a.name).compare(view == 1 ? b.type : b.name);
                else if (view == 2 && sortColumn == 1) {
                    const auto as = profileSource(a, executable), bs = profileSource(b, executable);
                    comparison = as < bs ? -1 : as > bs ? 1 : a.name.compare(b.name);
                }
                else {
                    auto value = [&](const ProfileRow& row) {
                        if (view == 1 && sortColumn == 1) return row.instances.value_or(-1);
                        if (view == 2 && sortColumn == 3) return row.total.value_or(-1);
                        return phaseSamples(row).value_or(-1);
                    };
                    comparison = value(a) < value(b) ? -1 : value(a) > value(b) ? 1 : 0;
                }
                if (comparison == 0 && view == 2 && sortColumn == 2) comparison = a.total.value_or(0) < b.total.value_or(0) ? -1 : a.total.value_or(0) > b.total.value_or(0) ? 1 : 0;
                return spec.SortDirection == ImGuiSortDirection_Descending ? comparison > 0 : comparison < 0;
            });
        }
        size_t outsideMore = 0;
        if (view == 1 && state.phase == 0) {
            std::map<std::string, ProfileRow> groups;
            std::set<std::string> appQualifiers;
            auto unqualified = [](const std::string& type) {
                const auto scope = type.rfind("::");
                return scope == std::string::npos ? type : type.substr(scope + 2);
            };
            for (const auto& function : functions) {
                const auto qualifier = classQualifier(function.name);
                if (qualifier.empty()) continue;
                const bool node = std::any_of(profile.classes.begin(), profile.classes.end(), [&](const auto& row) {
                    // Normalize template arguments and namespace aliases through the same parser.
                    const auto type = classQualifier(row.type + "::__profile_method()");
                    return type == qualifier || unqualified(type) == unqualified(qualifier);
                });
                if (node || function.total.value_or(0) <= 0) continue;
                auto& group = groups[qualifier];
                group.type = qualifier;
                group.id = "outside-code";
                // Inclusive: the busiest method with what it calls (Botanical::collect spends most of its
                // time in TrussC and std), so rows may overlap each other and their calling Node.
                group.self = (std::max)(group.self.value_or(0), function.total.value_or(0));
                if (profileSource(function, executable) == ProfileSource::app) appQualifiers.insert(qualifier);
            }
            std::vector<ProfileRow> ownCode;
            for (auto& [qualifier, group] : groups) if (appQualifiers.count(qualifier)) ownCode.push_back(std::move(group));
            std::stable_sort(ownCode.begin(), ownCode.end(), [](const auto& a, const auto& b) { return a.self.value_or(0) > b.self.value_or(0); });
            outsideMore = ownCode.size() > 12 ? ownCode.size() - 12 : 0;
            if (ownCode.size() > 12) ownCode.resize(12);
            rows.insert(rows.end(), ownCode.begin(), ownCode.end());
        }
        bool outsideCaption = false;
        size_t shown = 0;
        std::map<std::string, size_t> nameCounts;
        for (const auto& row : rows) {
            if (view == 2 && shown++ >= 50) break;
            const bool outsideCode = view == 1 && row.id == "outside-code";
            if (outsideCode && !outsideCaption) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::TextDisabled("%s", text("profiler.outside_code"));
                outsideCaption = true;
            }
            ImGui::TableNextRow();
            const bool dim = view == 2 && (profileSource(row, executable) != ProfileSource::app || isIdleFunction(row.name));
            if (dim) ImGui::PushStyleColor(ImGuiCol_Text, faint);
            ImGui::TableNextColumn();
            std::string title = view == 1 ? row.type : row.name;
            if (view == 2 && title.empty()) title = std::filesystem::path(row.module).filename().string() + " + " + row.address;
            const std::string fullTitle = title;
            if (view == 2) {
                title = shortFunctionName(title);
                const size_t count = ++nameCounts[title];
                if (count > 1) title += " #" + std::to_string(count);
            }
            const float available = ImGui::GetContentRegionAvail().x - (view == 1 ? 16.0f : 0.0f);
            const bool truncated = ImGui::CalcTextSize(title.c_str()).x > available;
            if (truncated) {
                while (!title.empty() && ImGui::CalcTextSize((title + "…").c_str()).x > available) {
                    size_t end = title.size() - 1;
                    while (end > 0 && (static_cast<unsigned char>(title[end]) & 0xc0) == 0x80) --end;
                    title.resize(end);
                }
                title += "…";
            }
            if (view == 1) {
                const auto pos = ImGui::GetCursorScreenPos();
                const ImVec2 c(pos.x + 5, pos.y + ImGui::GetTextLineHeight() * .5f);
                const float r = 4;
                const auto color = ImGui::GetColorU32(theme().palette.textDim);
                if (state.expandedClasses.count(row.type)) ImGui::GetWindowDrawList()->AddTriangleFilled(ImVec2(c.x - r, c.y - r * .6f), ImVec2(c.x + r, c.y - r * .6f), ImVec2(c.x, c.y + r * .7f), color);
                else ImGui::GetWindowDrawList()->AddTriangleFilled(ImVec2(c.x - r * .6f, c.y - r), ImVec2(c.x - r * .6f, c.y + r), ImVec2(c.x + r * .7f, c.y), color);
                title = "    " + title;
            }
            if (view == 1 && state.selected == row.type) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32(theme().palette.accentSoft));
            if (ImGui::Selectable(title.c_str(), false, ImGuiSelectableFlags_SpanAllColumns)) {
                if (view == 1) {
                    state.selected = row.type;
                    if (!state.expandedClasses.erase(row.type)) state.expandedClasses.insert(row.type);
                }
                else ImGui::SetClipboardText(row.name.c_str());
            }
            if (ImGui::IsItemHovered()) {
                if (outsideCode) tooltip(text("profiler.outside_code_tip"));
                else if (view == 2) functionTooltip(fullTitle, row);
                else if (truncated) tooltip(fullTitle);
            }
            if (visible[1]) {
                ImGui::TableNextColumn();
                if (view == 1) {
                    char countText[32];
                    if (row.instances) snprintf(countText, sizeof(countText), "%.0f", *row.instances);
                    else snprintf(countText, sizeof(countText), "--");
                    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (std::max)(0.0f, ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(countText).x));
                    ImGui::TextUnformatted(countText);
                } else {
                    ImGui::TextUnformatted(sourceLabel(profileSource(row, executable)));
                    if (ImGui::IsItemHovered()) tooltip(row.module);
                }
            }
            ImGui::TableNextColumn(); numeric(phaseSamples(row));
            ImGui::TableNextColumn();
            if (view == 1) percent(phaseSamples(row), true); else numeric(row.total);
            if (view == 2 && visible[4]) {
                ImGui::TableNextColumn(); percent(isIdleFunction(row.name) ? std::nullopt : row.self, true);
            }
            if (view == 1 && visible[4]) {
                ImGui::TableNextColumn();
                const int indices[] = {1, 2, 3, 5};
                const ImVec4 colors[] = {theme().palette.accent, theme().palette.warningText, theme().palette.failure, theme().palette.textDim};
                const auto start = ImGui::GetCursorScreenPos();
                const float width = ImGui::GetContentRegionAvail().x;
                const double total = row.self.value_or(0);
                float x = start.x;
                if (total > 0) {
                    for (int i = 0; i < 4; ++i) {
                        const float part = width * static_cast<float>(row.byPhase[indices[i]].value_or(0) / total);
                        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(x, start.y + 4), ImVec2(x + part, start.y + 10), ImGui::GetColorU32(colors[i]));
                        x += part;
                    }
                }
                ImGui::Dummy(ImVec2(width, ImGui::GetTextLineHeight()));
            }
            if (dim) ImGui::PopStyleColor();
            if (view == 1 && state.expandedClasses.count(row.type)) {
                std::vector<std::pair<const ProfileRow*, std::string>> methods;
                for (const auto& function : functions) {
                    std::string method;
                    if (outsideCode) {
                        if (classQualifier(function.name) == row.type) methods.emplace_back(&function, function.name);
                    } else if (classMethodName(row.type, function.name, method)) methods.emplace_back(&function, method);
                }
                std::stable_sort(methods.begin(), methods.end(), [](const auto& a, const auto& b) { return a.first->total.value_or(0) > b.first->total.value_or(0); });
                const size_t limit = state.expandedMethods.count(row.type) ? methods.size() : (std::min)(methods.size(), size_t(12));
                ImGui::PushID(row.type.c_str());
                if (methods.empty()) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::Indent(32);
                    ImGui::TextDisabled("%s", text("profiler.no_methods"));
                    ImGui::Unindent(32);
                }
                std::map<std::string, size_t> methodCounts;
                for (size_t i = 0; i < limit; ++i) {
                    const auto& function = *methods[i].first;
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::Indent(32);
                    if (state.phase != 0) ImGui::PushStyleColor(ImGuiCol_Text, faint);
                    const std::string fullMethod = methods[i].second;
                    std::string method = shortFunctionName(fullMethod);
                    const size_t count = ++methodCounts[method];
                    if (count > 1) method += " #" + std::to_string(count);
                    const float methodRoom = ImGui::GetContentRegionAvail().x;
                    const bool methodTruncated = ImGui::CalcTextSize(method.c_str()).x > methodRoom;
                    if (methodTruncated) {
                        while (!method.empty() && ImGui::CalcTextSize((method + "…").c_str()).x > methodRoom) {
                            size_t end = method.size() - 1;
                            while (end > 0 && (static_cast<unsigned char>(method[end]) & 0xc0) == 0x80) --end;
                            method.resize(end);
                        }
                        method += "…";
                    }
                    ImGui::TextUnformatted(method.c_str());
                    if (ImGui::IsItemHovered() && (methodTruncated || function.stub)) functionTooltip(fullMethod, function);
                    ImGui::Unindent(32);
                    if (visible[1]) ImGui::TableNextColumn();
                    ImGui::TableNextColumn();
                    numeric(function.total);
                    ImGui::TableNextColumn();
                    percent(function.total, true);
                    if (state.phase != 0) ImGui::PopStyleColor();
                }
                if (limit < methods.size()) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::Indent(32);
                    ImGui::PushStyleColor(ImGuiCol_Text, faint);
                    const std::string more = "+" + std::to_string(methods.size() - limit) + text("profiler.more");
                    if (ImGui::Selectable(more.c_str(), false, ImGuiSelectableFlags_SpanAllColumns)) state.expandedMethods.insert(row.type);
                    ImGui::PopStyleColor();
                    ImGui::Unindent(32);
                }
                if (!outsideCode) {
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::Indent(32);
                    ImGui::PushStyleColor(ImGuiCol_Text, theme().palette.accent);
                    char nodes[64];
                    snprintf(nodes, sizeof(nodes), text(row.instances.value_or(0) == 1 ? "profiler.show_node" : "profiler.show_nodes"), row.instances.value_or(0));
                    if (ImGui::Selectable(nodes, false, ImGuiSelectableFlags_SpanAllColumns)) {
                        state.typeFilter = row.type;
                        state.view = 0;
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    ImGui::PopStyleColor();
                    ImGui::Unindent(32);
                }
                ImGui::PopID();
            }
        }
        if (outsideMore) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextDisabled("+%zu%s", outsideMore, text("profiler.more"));
        }
        if (view == 1 && state.phase == 0) {
            double gpu = 0;
            for (const auto& row : profile.classes) gpu += row.byPhase[5].value_or(0);
            ImGui::PushStyleColor(ImGuiCol_Text, faint);
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextDisabled("%s", text("profiler.gpu_row"));
            if (ImGui::IsItemHovered()) tooltip(text("profiler.gpu_tip"));
            if (visible[1]) ImGui::TableNextColumn();
            ImGui::TableNextColumn(); numeric(gpu);
            ImGui::TableNextColumn(); percent(gpu);
            ImGui::PopStyleColor();
        }
        // Busy samples outside any Node, followed by the excluded idle samples.
        if (view == 1 && profile.unattributed && state.phase == 0) {
            ImGui::PushStyleColor(ImGuiCol_Text, faint);
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextDisabled("%s", text("profiler.no_node"));
            if (ImGui::IsItemHovered()) tooltip(text("profiler.no_node_tip"));
            if (visible[1]) ImGui::TableNextColumn();
            ImGui::TableNextColumn(); numeric(outside);
            ImGui::TableNextColumn(); percent(outside);
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextDisabled("%s", text("profiler.idle"));
            if (ImGui::IsItemHovered()) tooltip(text("profiler.idle_tip"));
            if (visible[1]) ImGui::TableNextColumn();
            ImGui::TableNextColumn(); numeric(idle);
            ImGui::TableNextColumn(); percent(std::nullopt);
            ImGui::PopStyleColor();
        }
    }
    ImGui::PopStyleColor(); // faint TextDisabled
    ImGui::EndTable();
    ImGui::PopID();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();
    if (lastRun) ImGui::PopStyleVar();
}
}
