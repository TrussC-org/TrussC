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
// Categorical phase colours (Classes -> Phases bar and its legend); never the failure red.
static ImVec4 phaseColor(int phase) {
    const auto& palette = theme().palette;
    const ImVec4 colors[] = {palette.accent, palette.accent2, palette.warning, palette.textDim};
    return colors[phase];
}
// One row of "[swatch] Name [N%]" cells joined by " ·"; Present only when it has a share.
static TipRow phaseLegend(const double* shares) {
    const char* names[] = {"profiler.update", "profiler.draw", "profiler.event", "profiler.gpu"};
    TipRow row;
    float x = 0;
    const int count = !shares || shares[3] >= .5 ? 4 : 3;
    for (int i = 0; i < count; ++i) {
        std::string label = text(names[i]);
        if (shares) label += " " + std::to_string(static_cast<int>(shares[i] + .5)) + "%";
        if (shares && i < count - 1) label += " ·";
        TipCell cell{label, x};
        cell.swatch = true;
        cell.color = phaseColor(i);
        x += tipCellWidth(cell) + tipTextWidth(shares ? " " : "    ");
        row.push_back(std::move(cell));
    }
    return row;
}
static void functionTooltip(const std::string& name, const projectOps::ProfileRow& function) {
    std::vector<TipRow> rows;
    for (auto& line : wrapTooltip(name + "\n" + homeShortened(function.module), 304.0f)) rows.push_back({TipCell{std::move(line)}});
    if (function.stub) rows.push_back({TipCell{"stub", 0, true}});
    if (!function.collapsed.empty()) {
        rows.push_back({TipCell{"Called via:"}});
        const size_t start = function.collapsed.size() > 8 ? function.collapsed.size() - 8 : 0;
        if (start) rows.push_back({TipCell{"… " + std::to_string(start) + " more"}});
        for (size_t i = start; i < function.collapsed.size(); ++i)
            rows.push_back({TipCell{projectOps::shortFunctionName(function.collapsed[i])}});
    }
    tooltipRows(rows);
}
void profilerPane(ProfilerPaneState& state, projectOps::RunMonitor* monitor, bool supportedTarget, const std::string& executable, const ProfilerSourceContext& source) {
    using namespace projectOps;
    state.openThreads.clear();
    if (!monitor || !supportedTarget) {
        centeredState(supportedTarget ? "profiler.no_app" : "profiler.unsupported");
        return;
    }
    auto snapshot = monitor->snapshot();
    const auto& profile = snapshot.profile;
    auto sourcePopup = [&](const std::string& type, bool allowed, const std::string& address = std::string{}, const std::string& module = std::string{}) {
        // Include every table cell in the context hit area without changing left-click behavior.
        if (const auto* table = ImGui::GetCurrentTable()) {
            const auto a = ImGui::GetItemRectMin();
            const auto b = ImGui::GetItemRectMax();
            const float padding = ImGui::GetStyle().CellPadding.y;
            if (ImGui::IsWindowHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right) &&
                ImGui::IsMouseHoveringRect(ImVec2(table->InnerClipRect.Min.x, a.y - padding),
                                         ImVec2(table->InnerClipRect.Max.x, b.y + padding))) ImGui::OpenPopup("##source");
        }
        if (!beginCompactContextMenu("##source")) return;
        SourceOpenRequest request;
        // Remove template arguments before stripping namespaces (arguments can contain ::).
        std::string name;
        int depth = 0;
        for (char c : type) {
            if (c == '<') ++depth;
            else if (c == '>' && depth) --depth;
            else if (!depth) name += c;
        }
        const auto scope = name.rfind("::");
        if (scope != std::string::npos) name = name.substr(scope + 2);
        if (allowed && source.classFiles) {
            const auto found = source.classFiles->find(name);
            if (found != source.classFiles->end()) request.files = found->second;
        }
        if (allowed && snapshot.state != MonitorSnapshot::State::Exited && !snapshot.profileLastRun) {
            request.address = address;
            request.module = module;
            request.pid = snapshot.pid;
        }
        std::optional<SourceLocations> locations = SourceLocations{};
        if (allowed && source.resolve) locations = source.resolve(std::move(request));
        const bool enabled = locations && !locations->empty() && bool(source.open);
        if (ImGui::MenuItem(source.openLabel.c_str(), nullptr, false, enabled)) source.open(*locations);
        if (!enabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("%s", text(locations ? "profiler.source_missing" : "profiler.source_loading"));
        }
        endCompactContextMenu(true);
    };
    auto classSourcePopup = [&](const std::string& type) {
        sourcePopup(type, !type.starts_with("tc::") && !type.starts_with("trussc::"));
    };
    const auto frameFps = snapshot.frameFps();
    const double idle = idleSamples(profile);
    double present = 0;
    for (const auto& row : profile.classes) present += row.byPhase[phasePresent].value_or(0);
    // busy (ms headers only): samples without the Idle and Present waits. % is the share of one core.
    const std::optional<double> busy = profile.samples ? std::optional<double>((std::max)(0.0, *profile.samples - idle - present)) : std::nullopt;
    const std::optional<double> outside = profile.unattributed ? std::optional<double>((std::max)(0.0, *profile.unattributed - (idle - phaseIdleSamples(profile)))) : std::nullopt;
    const auto functions = foldStubs(profile.functions, executable);
    // Nothing to profile until the app answers (still building or starting).
    if (snapshot.state == MonitorSnapshot::State::Connecting && !profile.samples) {
        centeredState("profiler.no_app");
        return;
    }
    if (snapshot.profileUnsupported && !profile.samples.value_or(0)) {
        // The app says why (platform, Release build); older apps give no reason.
        if (!snapshot.profileMessage.empty()) centeredText(snapshot.profileMessage.c_str());
        else centeredState("profiler.unsupported");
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
    if (smallPrimaryButton(running ? "profiler.stop" : "profiler.start", kControlScale)) {
        if (!running) state.threadOrder.clear();   // a new session starts with a fresh row order
        monitor->profileAction(running ? "stop" : "start");
    }
    if (running) {
        tooltip(text("profiler.stop_tip"));
    }
    ImGui::SameLine();
    if (button("profiler.reset", kControlScale)) monitor->profileAction("reset");
    ImGui::SameLine();
    }
    // 1, 5, 30 s: each step about 5x the last (the app keeps 30 s, see RunMonitor's windowSeconds).
    const char* windows[] = {"profiler.1s", "profiler.5s", "profiler.30s"};
    int windowIndex = state.window == 1 ? 0 : state.window == 5 ? 1 : 2;
    ImGui::PushID("range");
    segmented(windows, 3, windowIndex, kControlScale);
    ImGui::PopID();
    state.window = windowIndex == 0 ? 1 : windowIndex == 1 ? 5 : 30;
    if (snapshot.profileStoppedUnexpectedly) {
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * theme().shape.captionScale);
        ImGui::TextColored(theme().palette.warningText, "%s", text("profiler.stopped_unexpectedly"));
        ImGui::PopFont();
    }
    if (!profile.samples || (!running && *profile.samples == 0)) {
        centeredState(running ? "profiler.collecting" : "profiler.ready");
        return;
    }
    if (running && profile.seconds && *profile.seconds < .5) {
        centeredState("profiler.collecting");
        return;
    }
    if (running && *profile.samples == 0) {
        centeredState("profiler.empty");
        return;
    }
    if (lastRun) {
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * theme().shape.captionScale);
        ImGui::TextDisabled("%s", text("structure.last_run"));
        ImGui::PopFont();
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * .5f);
    }
    // Keep the control rows from touching now that there is no status line between them.
    ImGui::Dummy(ImVec2(0, 2));
    // Shown in order of usefulness (Callstack, Nodes, Classes); state.view keeps its own numbering.
    const char* views[] = {"profiler.functions", "profiler.nodes", "profiler.classes"};
    const int viewOrder[] = {2, 0, 1};
    int shownView = static_cast<int>(std::find(std::begin(viewOrder), std::end(viewOrder), state.view) - std::begin(viewOrder));
    ImGui::PushID("view");
    segmented(views, 3, shownView, kControlScale);
    ImGui::PopID();
    state.view = viewOrder[(std::clamp)(shownView, 0, 2)];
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
    if (profile.dropped.value_or(0) > 0 || profile.truncated.value_or(false)) {
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * theme().shape.captionScale);
        ImGui::TextColored(theme().palette.warningText, "%s", text("profiler.dropped"));
        ImGui::PopFont();
    }
    // Hot reload builds the app's code unoptimized with GCC/Clang (MSVC guests keep the configured
    // optimization): say so next to the numbers.
    const bool unoptimized = std::any_of(profile.functions.begin(), profile.functions.end(), [&](const ProfileRow& row) {
        if (row.module.empty() || !appModule(row.module, executable) || executableModule(row.module, executable)) return false;
        return !std::filesystem::path(row.module).filename().string().starts_with("guest.dll");
    });
    if (unoptimized) {
        ImGui::Dummy(ImVec2(0, ImGui::GetStyle().ItemSpacing.y));
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * theme().shape.captionScale);
        ImGui::PushStyleColor(ImGuiCol_Text, theme().palette.textDim);
        ImGui::TextUnformatted(text("profiler.hot_reload_o0"));
        ImGui::PopStyleColor();
        ImGui::PopFont();
        if (ImGui::IsItemHovered()) tooltip(text("profiler.hot_reload_o0_tip"));
    }
    const bool threaded = std::count_if(profile.threads.begin(), profile.threads.end(), [](const auto& thread) { return thread.samples > 0; }) >= 2;
    if (state.view == 2) {
        if (!profile.hasCallTree && !threaded) {
            centeredState("profiler.tree_loading");
            if (lastRun) ImGui::PopStyleVar();
            return;
        }
        if (profile.hasCallTree && (!state.callTreeRevision || *state.callTreeRevision != snapshot.profileRevision ||
            state.callTreeFilter != state.codeFilter || state.callTreeExecutable != executable)) {
            auto tree = prepareCallTree(profile.callTree);
            state.callTreeIdle = 0;
            for (const auto& root : tree) state.callTreeIdle += root.idle;
            state.callTree = state.codeFilter == 1 ? ownCodeTree(tree, executable) : collapseCallChains(std::move(tree), executable);
            state.callTreeRevision = snapshot.profileRevision;
            state.callTreeFilter = state.codeFilter;
            state.callTreeExecutable = executable;
        }
        if (state.callTree.empty() && !threaded) {
            centeredState(state.codeFilter == 1 ? "profiler.tree_empty_own" : "profiler.tree_empty");
            if (lastRun) ImGui::PopStyleVar();
            return;
        }
    }
    // Column 5 (Parent %) sits after %; Callstack and Nodes only (Classes rows have no parent).
    const char* columns[3][6] = {{"profiler.node", "profiler.total", "profiler.self", "profiler.percent", nullptr, "profiler.parent_percent"}, {"profiler.class", "profiler.sampled", "profiler.ms", "profiler.percent", "profiler.phases", nullptr}, {"profiler.function", "profiler.total", "profiler.self", "profiler.percent", nullptr, "profiler.parent_percent"}};
    auto phaseSamples = [&](const ProfileRow& row) -> std::optional<double> {
        if (state.view == 2) return row.self;
        if (state.phase == 0) return row.self ? std::optional<double>((std::max)(0.0, *row.self - waitingPhaseSamples(row))) : std::nullopt;
        const size_t indices[] = {0, phaseUpdate, phaseDraw, phaseEvent, phasePresent};
        return row.byPhase[indices[state.phase]];
    };
    // The table reads at the controls' size: long call paths fit and more rows show.
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * kControlScale);
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(8, 4));
    const float padding = ImGui::GetStyle().CellPadding.x * 2;
    float widths[6] = {};
    const int logicalCount = 6;
    for (int i = 1; i < logicalCount; ++i) {
        if (!columns[state.view][i]) continue;
        if (i == 5) {
            // Parent % is a quiet column: its header is set in the caption size so it does not widen it.
            ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * kControlScale * theme().shape.captionScale);
            widths[i] = ImGui::CalcTextSize(text(columns[state.view][i])).x + ImGui::GetFontSize();
            ImGui::PopFont();
        } else widths[i] = ImGui::CalcTextSize(text(columns[state.view][i])).x + ImGui::GetFontSize();
    }
    auto measure = [&](int column, const char* value) {
        widths[column] = (std::max)(widths[column], ImGui::CalcTextSize(value).x);
    };
    // % is the share of one CPU core: samples / (sampleHz x seconds), in every view and phase.
    const std::optional<double> basis = profile.sampleHz && profile.seconds ? std::optional<double>(*profile.sampleHz * *profile.seconds) : std::nullopt;
    // The Callstack rows leave out only the wait leaves they contain.
    const std::optional<double> callBusy = profile.samples ? std::optional<double>((std::max)(0.0, *profile.samples - state.callTreeIdle)) : std::nullopt;
    auto measureNumber = [&](int column, std::optional<double> value, bool percentage) {
        char buffer[64];
        const auto number = percentage ? (value ? profilePercent(*value, basis) : std::nullopt) : (value ? profileMilliseconds(*value, profile.sampleHz, profile.seconds, frameFps) : std::nullopt);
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
    } else if (state.view == 1) {
        for (const auto& row : profile.classes) {
            char buffer[64];
            if (row.instances) snprintf(buffer, sizeof(buffer), "%.0f", *row.instances);
            else snprintf(buffer, sizeof(buffer), "--");
            measure(1, buffer);
            measureNumber(2, phaseSamples(row), false);
            measureNumber(3, phaseSamples(row), true);
        }
    } else {
        std::function<void(const ProfileRow&)> measureCall = [&](const ProfileRow& row) {
            const double total = (std::max)(0.0, row.total.value_or(0) - row.idle);
            measureNumber(1, total, false);
            measureNumber(2, row.self, false);
            measureNumber(3, total > 0 ? std::optional<double>(total) : std::nullopt, true);
            for (const auto& child : row.children) measureCall(child);
        };
        for (const auto& row : state.callTree) measureCall(row);
        measureNumber(1, busy, false);
        measureNumber(1, idle, false);
        if (threaded) {
            std::map<std::string, double> totals;
            for (const auto& thread : profile.threads) {
                if (thread.samples > 0 && !thread.main) totals[profileThreadLabel(thread)] += thread.samples;
            }
            if (basis) {
                for (const auto& [label, samples] : totals) {
                    (void)label;
                    measureNumber(1, samples, false);
                    const auto share = profilePercent(samples, basis);
                    if (share) { char buffer[64]; snprintf(buffer, sizeof(buffer), "%.1f%%", *share); measure(3, buffer); }
                }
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
        for (const auto& row : profile.classes) gpu += row.byPhase[phasePresent].value_or(0);
        measureNumber(state.view == 0 ? 1 : 2, gpu, false);
        if (state.view == 0) {
            measureNumber(1, outside, false);
            measureNumber(2, gpu, false);
        }
        measureNumber(state.view == 0 ? 1 : 2, idle, false);
        measureNumber(2, idle, false);
        measureNumber(2, outside, false);
        measureNumber(3, outside, true);
    }
    // The % column carries a bar: give its number room to sit inside the bar instead of touching its ends.
    constexpr float kPercentInset = 6;
    widths[3] += kPercentInset * 2;
    // Parent % is plain faint text (no bar), whole percents; a small gap on its left sets it apart from %.
    constexpr float kParentGap = 3;
    measure(5, "100%");
    widths[5] += kParentGap;
    // Self is opt-in (right-click the header): ms and % are what most questions need.
    bool visible[6] = {true, true, state.view == 1 || state.showSelf, true, true, state.showParent && state.view != 1};
    auto requiredWidth = [&]() {
        float width = 120 + padding;
        for (int i = 1; i < logicalCount; ++i) {
            if (columns[state.view][i] && visible[i]) width += widths[i] + padding;
        }
        return width;
    };
    // Leave room for the vertical scrollbar so the columns never overflow sideways.
    const float tableWidth = ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ScrollbarSize;
    if (requiredWidth() > tableWidth) visible[state.view == 1 ? 4 : 2] = false;
    if (requiredWidth() > tableWidth) visible[5] = false;
    if (state.view == 1 && requiredWidth() > tableWidth) visible[1] = false;
    int displayToLogical[6] = {};
    int count = 0;
    for (const int i : {0, 1, 2, 3, 5, 4}) {
        if (columns[state.view][i] && visible[i]) displayToLogical[count++] = i;
    }
    ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, theme().palette.card);
    ImGui::PushStyleColor(ImGuiCol_TableBorderLight, theme().palette.divider);
    ImGui::PushID(state.view);
    // Scroll sideways only when even the trimmed columns don't fit.
    const bool scrollX = requiredWidth() > tableWidth;
    ImGuiTableFlags tableFlags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_NoSavedSettings;
    if (state.view != 2) tableFlags |= ImGuiTableFlags_Sortable;
    if (scrollX) tableFlags |= ImGuiTableFlags_ScrollX;
    if (!ImGui::BeginTable("##profile-table", count, tableFlags, ImVec2(0, 0), scrollX ? requiredWidth() : 0.0f)) {
        ImGui::PopID();
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar();
        ImGui::PopFont();
        if (lastRun) ImGui::PopStyleVar();
        return;
    }
    for (int i = 0; i < count; ++i) {
        const int logical = displayToLogical[i];
        ImGuiTableColumnFlags flags = logical == 0 ? ImGuiTableColumnFlags_WidthStretch : ImGuiTableColumnFlags_WidthFixed;
        if (state.view == 1 && logical == 2) flags |= ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortDescending;
        if (logical == 5) flags |= ImGuiTableColumnFlags_NoSort;
        ImGui::TableSetupColumn(text(columns[state.view][logical]), flags, logical == 0 ? 0 : widths[logical]);
    }
    // Rows not worth attention use a clearly fainter text than the header's textDim, so they
    // recede instead of reading as a second, slightly different black.
    ImVec4 faint = theme().palette.textDim;
    for (int c = 0; c < 3; ++c) (&faint.x)[c] += ((&theme().palette.card.x)[c] - (&faint.x)[c]) * .45f;
    ImGui::PushStyleColor(ImGuiCol_Text, theme().palette.textDim);
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    for (int i = 0; i < count; ++i) {
        const int logical = displayToLogical[i];
        ImGui::TableSetColumnIndex(i);
        if (logical > 0) {
            if (logical == 5) ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * kControlScale * theme().shape.captionScale);
            const float width = ImGui::CalcTextSize(text(columns[state.view][logical])).x + ImGui::GetFontSize();
            if (logical == 5) ImGui::PopFont();
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (std::max)(0.0f, ImGui::GetContentRegionAvail().x - width));
        }
        if (logical == 5) {
            // Smaller header, on the same baseline as its neighbours.
            const float fullHeight = ImGui::GetTextLineHeight();
            ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * kControlScale * theme().shape.captionScale);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (fullHeight - ImGui::GetTextLineHeight()) * .8f);
            ImGui::PushStyleColor(ImGuiCol_Text, faint);
        }
        ImGui::TableHeader(text(columns[state.view][logical]));
        if (logical == 5) {
            ImGui::PopStyleColor();
            ImGui::PopFont();
        }
        if (ImGui::IsItemHovered()) {
            const char* tip = logical == 5 ? "profiler.parent_percent_tip" : logical == 1 && state.view != 1 ? "profiler.total_tip" : logical == 2 && state.view != 1 ? "profiler.self_tip" :
                logical == 2 ? "profiler.ms_tip" : logical == 3 ? "profiler.percent_tip" : state.view == 1 && logical == 1 ? "profiler.sampled_tip" : nullptr;
            if (tip && state.view == 1 && logical == 1) {
                char sampled[96];
                snprintf(sampled, sizeof(sampled), text(tip), text(windows[windowIndex]));
                tooltip(sampled);
            } else if (tip) tooltip(text(tip));
            else if (state.view == 1 && logical == 4) tooltipRows({phaseLegend(nullptr)});
        }
        if (state.view != 1 && ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##profile-columns");
    }
    ImGui::PopStyleColor();
    // After the header's dim text colour, so the items read like other menus.
    if (const bool open = beginCompactContextMenu("##profile-columns", false)) {
        ImGui::MenuItem(text("profiler.show_self"), nullptr, &state.showSelf);
        ImGui::MenuItem(text("profiler.show_parent"), nullptr, &state.showParent);
        endCompactContextMenu(open);
    }
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, faint);
    auto numeric = [&](std::optional<double> value, bool = false) {
        if (!value) { ImGui::TextDisabled("--"); return; }
        auto ms = profileMilliseconds(*value, profile.sampleHz, profile.seconds, frameFps);
        char buffer[32];
        if (ms) snprintf(buffer, sizeof(buffer), "%.2f", *ms);
        else snprintf(buffer, sizeof(buffer), "--");
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (std::max)(0.0f, ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(buffer).x));
        ImGui::TextUnformatted(buffer);
    };
    // The bar lives in the % column: the full cell is 100 % of one core (a faint track shows
    // that length); its color says how much of a frame the row costs.
    auto percent = [&](std::optional<double> value, bool bar = false) {
        auto p = value ? profilePercent(*value, basis) : std::nullopt;
        if (bar && p) {
            const auto start = ImGui::GetCursorScreenPos();
            const float full = ImGui::GetContentRegionAvail().x;
            const float height = ImGui::GetTextLineHeight();
            auto* draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(start, ImVec2(start.x + full, start.y + height), ImGui::GetColorU32(alpha(theme().palette.textDim, .08f)), 3.0f);
            const auto ms = profileMilliseconds(*value, profile.sampleHz, profile.seconds, frameFps);
            const double framePercent = ms && frameFps ? *ms * *frameFps / 10 : 0;
            const auto color = framePercent >= 25 ? alpha(theme().palette.failure, .45f) : framePercent >= 10 ? alpha(theme().palette.warning, .45f) : alpha(theme().palette.accent, .25f);
            const float width = full * static_cast<float>((std::clamp)(*p / 100.0, 0.0, 1.0));
            if (width > 0) draw->AddRectFilled(start, ImVec2(start.x + width, start.y + height), ImGui::GetColorU32(color), 3.0f);
        }
        char buffer[32];
        if (p) snprintf(buffer, sizeof(buffer), "%.1f%%", *p);
        else snprintf(buffer, sizeof(buffer), "--");
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (std::max)(0.0f, ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(buffer).x - kPercentInset));
        ImGui::TextUnformatted(buffer);
    };
    // Parent %: this row's time over its parent row's (same units on both sides); no bar, fainter text.
    auto parentShare = [&](std::optional<double> value, std::optional<double> parent, bool dimRow = false) {
        if (!visible[5]) return;
        ImGui::TableNextColumn();
        char buffer[32];
        if (value && parent && *parent > 0) snprintf(buffer, sizeof(buffer), "%.0f%%", *value / *parent * 100);
        else snprintf(buffer, sizeof(buffer), "--");
        ImGui::PushStyleColor(ImGuiCol_Text, dimRow ? faint : theme().palette.textDim);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (std::max)(0.0f, ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(buffer).x));
        ImGui::TextUnformatted(buffer);
        ImGui::PopStyleColor();
    };
    if (state.view == 0) {
        std::function<double(const ProfileRow&)> phaseTotal = [&](const ProfileRow& row) {
            double total = phaseSamples(row).value_or(0);
            for (const auto& child : row.children) total += phaseTotal(child);
            return total;
        };
        std::function<void(const ProfileRow&, int, bool, std::optional<double>)> drawNode = [&](const ProfileRow& row, int depth, bool hottest, std::optional<double> parentTotal) {
            if (!state.typeFilter.empty() && row.type != state.typeFilter) {
                for (const auto& child : row.children) drawNode(child, depth + 1, false, std::nullopt);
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
            classSourcePopup(row.type);
            const auto total = std::optional<double>(phaseTotal(row));
            const auto self = phaseSamples(row);
            ImGui::TableNextColumn(); numeric(total);
            if (visible[2]) {
                ImGui::TableNextColumn();
                numeric(self);
            }
            ImGui::TableNextColumn(); percent(total, true);
            parentShare(total, parentTotal);
            if (open) {
                auto children = row.children;
                std::stable_sort(children.begin(), children.end(), [](const auto& a, const auto& b) { return a.total.value_or(0) > b.total.value_or(0); });
                for (size_t i = 0; i < children.size(); ++i) drawNode(children[i], depth + 1, hottest && i == 0, total);
                ImGui::TreePop();
            }
            ImGui::PopID();
        };
        for (const auto& root : snapshot.profileTree) drawNode(root, 0, true, std::nullopt);
        if (state.phase == 0) {
            double gpu = 0;
            for (const auto& row : profile.classes) gpu += row.byPhase[phasePresent].value_or(0);
            ImGui::PushStyleColor(ImGuiCol_Text, faint);
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextDisabled("%s", text("profiler.gpu_row"));
            if (ImGui::IsItemHovered()) tooltip(text("profiler.gpu_tip"));
            ImGui::TableNextColumn(); numeric(gpu);
            if (visible[2]) {
                ImGui::TableNextColumn();
                numeric(gpu);
            }
            ImGui::TableNextColumn(); percent(std::nullopt);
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
    } else if (state.view == 2) {
        auto busyTime = [](const ProfileRow& row) { return (std::max)(0.0, row.total.value_or(0) - row.idle); };
        auto hottestIndex = [&](const std::vector<ProfileRow>& rows) {
            size_t best = rows.size();
            for (size_t i = 0; i < rows.size(); ++i)
                if (rows[i].name != "(other)" && (best == rows.size() || busyTime(rows[i]) > busyTime(rows[best]))) best = i;
            return best;
        };
        // timeScale turns a thread's samples into its OS-measured CPU time (1 on Main).
        std::function<void(const ProfileRow&, int, size_t, bool, double, std::optional<double>)> drawCall = [&](const ProfileRow& row, int depth, size_t index, bool hottest, double timeScale, std::optional<double> parentTime) {
            const bool other = row.name == "(other)" && row.module.empty();
            const double total = busyTime(row);
            const bool app = profileSource(row, executable) == ProfileSource::app;
            const bool dim = other || !app || isIdleFunction(row.name) || total == 0;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::PushID(row.address.c_str());
            ImGui::PushID(static_cast<int>(index));
            if (dim) ImGui::PushStyleColor(ImGuiCol_Text, faint);
            if (hottest && !other && (state.codeFilter == 1 ? depth < 2 : true)) ImGui::SetNextItemOpen(true, ImGuiCond_Once);
            const std::string fullTitle = row.name.empty() ? std::filesystem::path(row.module).filename().string() + " + " + row.address : row.name;
            // shortFunctionName would read "(other)" as an empty name with arguments.
            std::string title = other ? row.name : shortFunctionName(fullTitle);
            const std::string suffix = row.collapsed.empty() ? "" : " +" + std::to_string(row.collapsed.size());
            const float available = (std::max)(0.0f, ImGui::GetContentRegionAvail().x - ImGui::GetTreeNodeToLabelSpacing() - ImGui::CalcTextSize(suffix.c_str()).x);
            if (ImGui::CalcTextSize(title.c_str()).x > available) {
                while (!title.empty() && ImGui::CalcTextSize((title + "…").c_str()).x > available) {
                    size_t end = title.size() - 1;
                    while (end > 0 && (static_cast<unsigned char>(title[end]) & 0xc0) == 0x80) --end;
                    title.resize(end);
                }
                title += "…";
            }
            const bool open = ImGui::TreeNodeEx("##call", row.children.empty() ? ImGuiTreeNodeFlags_Leaf : 0, "%s", title.c_str());
            if (ImGui::IsItemHovered()) {
                if (other) tooltip(text("profiler.other_tip"));
                else functionTooltip(fullTitle, row);
            }
            if (ImGui::IsItemClicked()) ImGui::SetClipboardText(row.name.c_str());
            if (!suffix.empty()) {
                const auto end = ImGui::GetItemRectMin();
                const float x = end.x + ImGui::GetTreeNodeToLabelSpacing() + ImGui::CalcTextSize(title.c_str()).x;
                ImGui::GetWindowDrawList()->AddText(ImVec2(x, end.y), ImGui::GetColorU32(faint), suffix.c_str());
            }
            sourcePopup(classQualifier(row.name), app && !other, row.address, row.module);
            ImGui::TableNextColumn(); numeric(total * timeScale);
            if (visible[2]) { ImGui::TableNextColumn(); numeric(row.self ? std::optional<double>(*row.self * timeScale) : std::nullopt); }
            ImGui::TableNextColumn(); percent(total > 0 && !isIdleFunction(row.name) ? std::optional<double>(total * timeScale) : std::nullopt, true);
            if (dim) ImGui::PopStyleColor();
            parentShare(total > 0 && !isIdleFunction(row.name) ? std::optional<double>(total * timeScale) : std::nullopt, parentTime, dim);
            if (open) {
                const size_t best = hottestIndex(row.children);
                for (size_t i = 0; i < row.children.size(); ++i)
                    drawCall(row.children[i], depth + 1, i, hottest && i == best && (state.codeFilter == 1 || !app), timeScale, total * timeScale);
                ImGui::TreePop();
            }
            ImGui::PopID();
            ImGui::PopID();
        };
        // parentTime: the thread row's value the roots are a share of (Main's callBusy).
        auto drawMain = [&](std::optional<double> parentTime) {
            if (!profile.hasCallTree || state.callTree.empty()) {
                ImGui::TableNextRow(); ImGui::TableNextColumn();
                ImGui::TextDisabled("%s", text(!profile.hasCallTree ? "profiler.tree_loading" : state.codeFilter == 1 ? "profiler.tree_empty_own" : "profiler.tree_empty"));
                return;
            }
            const size_t best = hottestIndex(state.callTree);
            for (size_t i = 0; i < state.callTree.size(); ++i) drawCall(state.callTree[i], 0, i, i == best, 1.0, parentTime);
            if (state.codeFilter == 1) {
                // Under a thread row the footer lines up with the children's labels, not their arrows.
                if (threaded) ImGui::Indent(ImGui::GetTreeNodeToLabelSpacing());
                double roots = 0;
                for (const auto& row : state.callTree) roots += busyTime(row);
                const double remainder = callBusy.value_or(0) - roots;
                ImGui::PushStyleColor(ImGuiCol_Text, faint);
                if (remainder > 0) {
                    ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextDisabled("%s", text("profiler.not_your_code"));
                    if (ImGui::IsItemHovered()) tooltip(text("profiler.not_your_code_tip"));
                    ImGui::TableNextColumn(); numeric(remainder);
                    if (visible[2]) { ImGui::TableNextColumn(); numeric(remainder); }
                    ImGui::TableNextColumn(); percent(remainder);
                    parentShare(remainder, parentTime, true);
                }
                ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextDisabled("%s", text("profiler.idle"));
                if (ImGui::IsItemHovered()) tooltip(text("profiler.idle_tip"));
                ImGui::TableNextColumn(); numeric(state.callTreeIdle);
                if (visible[2]) { ImGui::TableNextColumn(); numeric(state.callTreeIdle); }
                ImGui::TableNextColumn(); percent(std::nullopt);
                ImGui::PopStyleColor();
                if (threaded) ImGui::Unindent(ImGui::GetTreeNodeToLabelSpacing());
            }
        };
        if (!threaded) drawMain(callBusy);
        else {
            // samples: the row's time in sample units. Other threads use the OS-measured CPU time when core
            // sends it (cpuSeconds × sampleHz), so short or bursty threads don't depend on sampling luck.
            struct Group {
                std::string label; bool main = false; double samples = 0; double sampled = 0;
                std::optional<double> cpuSeconds = 0.0; size_t exited = 0; std::vector<const ProfileThread*> members;
            };
            std::vector<Group> groups;
            for (const auto& thread : profile.threads) {
                if (thread.samples <= 0 && thread.cpuSeconds.value_or(0) <= 0) continue;
                const auto label = profileThreadLabel(thread);
                auto it = std::find_if(groups.begin(), groups.end(), [&](const Group& group) { return !thread.main && !group.main && group.label == label; });
                if (it == groups.end()) { groups.push_back({label, thread.main}); it = std::prev(groups.end()); }
                it->members.push_back(&thread);
                it->sampled += thread.samples;
                it->cpuSeconds = it->cpuSeconds && thread.cpuSeconds ? std::optional<double>(*it->cpuSeconds + *thread.cpuSeconds) : std::nullopt;
                if (thread.alive && !*thread.alive) ++it->exited;
            }
            for (auto& group : groups) {
                if (group.main) group.samples = callBusy.value_or(group.sampled);
                else group.samples = group.cpuSeconds && profile.sampleHz ? *group.cpuSeconds * *profile.sampleHz : group.sampled;
            }
            // Rows keep the place they first got (by samples then), so they don't jump under the
            // pointer on every refresh; new threads are appended.
            std::stable_sort(groups.begin(), groups.end(), [](const Group& a, const Group& b) { return a.samples > b.samples; });
            for (const auto& group : groups)
                if (!group.main && std::find(state.threadOrder.begin(), state.threadOrder.end(), group.label) == state.threadOrder.end())
                    state.threadOrder.push_back(group.label);
            auto rank = [&](const Group& group) {
                if (group.main) return -1;
                return static_cast<int>(std::find(state.threadOrder.begin(), state.threadOrder.end(), group.label) - state.threadOrder.begin());
            };
            std::stable_sort(groups.begin(), groups.end(), [&](const Group& a, const Group& b) { return rank(a) < rank(b); });
            auto drawGroup = [&](const Group& group) {
                ImGui::PushID(group.main ? "main-thread" : group.label.c_str());
                ImGui::TableNextRow(); ImGui::TableNextColumn();
                if (group.main) ImGui::SetNextItemOpen(true, ImGuiCond_Once);
                const std::string label = group.label + (group.members.size() > 1 ? " ×" + std::to_string(group.members.size()) : "");
                // Every member exited: still shown (its time counts), but faint.
                const bool gone = !group.main && group.exited == group.members.size();
                if (gone) ImGui::PushStyleColor(ImGuiCol_Text, faint);
                const bool open = ImGui::TreeNodeEx("##thread", 0, "%s", label.c_str());
                if (gone) ImGui::PopStyleColor();
                if (ImGui::IsItemHovered()) {
                    std::string tip = text("profiler.thread_share_tip");
                    std::string ids;
                    for (size_t i = 0; i < group.members.size() && i < 6; ++i) ids += (i ? ", " : "") + group.members[i]->id;
                    if (group.members.size() > 6) ids += ", …";
                    tip += "\n" + (group.members.size() > 1 ? std::to_string(group.members.size()) + " threads · ids " : std::string("id ")) + ids;
                    if (group.main && group.cpuSeconds && profile.seconds && *profile.seconds > 0) {
                        char cpu[96];
                        snprintf(cpu, sizeof(cpu), text("profiler.thread_cpu"), *group.cpuSeconds / *profile.seconds * 100);
                        tip += "\n" + std::string(cpu);
                    }
                    if (group.exited) {
                        char exited[96];
                        snprintf(exited, sizeof(exited), text("profiler.thread_exited"), static_cast<int>(group.exited));
                        tip += "\n" + std::string(exited);
                    }
                    tooltip(tip);
                }
                ImGui::TableNextColumn(); numeric(group.samples);
                if (visible[2]) ImGui::TableNextColumn();
                ImGui::TableNextColumn(); percent(group.samples, true);
                if (open) {
                    if (group.main) { ImGui::PushID(group.members.front()->id.c_str()); drawMain(group.samples); ImGui::PopID(); }
                    else {
                        bool loading = false;
                        std::vector<ProfileRow> roots;
                        for (const auto* member : group.members) {
                            state.openThreads.push_back(member->id);
                            const auto found = snapshot.profileThreadViews.find(member->id);
                            if (found == snapshot.profileThreadViews.end() || !found->second.hasCallTree) { loading = true; continue; }
                            auto& cache = state.threadTrees[member->id];
                            if (!cache.revision || *cache.revision != snapshot.profileRevision || cache.filter != state.codeFilter || cache.executable != executable) {
                                cache.roots = prepareCallTree(found->second.callTree);
                                cache.revision = snapshot.profileRevision; cache.filter = state.codeFilter; cache.executable = executable;
                            }
                            roots.insert(roots.end(), cache.roots.begin(), cache.roots.end());
                        }
                        if (loading) { ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextDisabled("%s", text("profiler.tree_loading")); }
                        else {
                            roots = prepareCallTree(std::move(roots));
                            // The tree comes from its own read; timeScale maps its samples onto the row's.
                            double treeBusy = 0;
                            for (const auto& root : roots) treeBusy += (std::max)(0.0, root.total.value_or(0) - root.idle);
                            // Function time = the thread's CPU time × its share of the thread's samples.
                            const double timeScale = group.cpuSeconds && treeBusy > 0 ? group.samples / treeBusy : 1.0;
                            roots = state.codeFilter == 1 ? ownCodeTree(roots, executable) : collapseCallChains(std::move(roots), executable);
                            if (roots.empty()) { ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextDisabled("%s", text(state.codeFilter == 1 ? "profiler.tree_empty_own" : "profiler.tree_empty")); }
                            ImGui::PushID(group.members.front()->id.c_str());
                            const size_t best = hottestIndex(roots);
                            for (size_t i = 0; i < roots.size(); ++i) drawCall(roots[i], 0, i, i == best, timeScale, group.samples);
                            ImGui::PopID();
                        }
                    }
                    ImGui::TreePop();
                }
                ImGui::PopID();
            };
            // The whole app first: its CPU as a share of one core (can pass 100 % on several cores).
            // OS-measured CPU time when every thread has it, else the rows' own sums.
            {
                bool measured = true;
                double cpu = 0;
                for (const auto& thread : profile.threads) {
                    if (!thread.cpuSeconds) { measured = false; break; }
                    cpu += *thread.cpuSeconds;
                }
                double total = 0;
                if (measured && profile.sampleHz) total = cpu * *profile.sampleHz;
                else for (const auto& group : groups) total += group.samples;
                ImGui::TableNextRow(); ImGui::TableNextColumn();
                ImGui::TreeNodeEx("##all-threads", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen, "%s", text("profiler.all_threads"));
                if (ImGui::IsItemHovered()) tooltip(text("profiler.all_threads_tip"));
                ImGui::TableNextColumn();
                if (visible[2]) ImGui::TableNextColumn();
                ImGui::TableNextColumn(); percent(total, true);
            }
            std::vector<const Group*> quiet;
            for (const auto& group : groups) {
                const auto share = profilePercent(group.samples, basis);
                // In above 1 %, out below 0.5 %: a thread near the line doesn't flicker between the lists.
                if (share && *share >= 1.0) state.loudThreads.insert(group.label);
                else if (!share || *share < 0.5) state.loudThreads.erase(group.label);
                if (!group.main && !state.loudThreads.count(group.label)) quiet.push_back(&group);
                else drawGroup(group);
            }
            if (!quiet.empty()) {
                size_t quietCount = 0;
                for (const auto* group : quiet) quietCount += group->members.size();
                char label[128]; snprintf(label, sizeof(label), text("profiler.quiet_threads"), static_cast<int>(quietCount));
                ImGui::TableNextRow(); ImGui::TableNextColumn();
                if (ImGui::TreeNodeEx("##quiet-threads", 0, "%s", label)) {
                    for (const auto* group : quiet) drawGroup(*group);
                    ImGui::TreePop();
                }
            }
            std::erase_if(state.threadTrees, [&](const auto& item) {
                return std::none_of(profile.threads.begin(), profile.threads.end(), [&](const auto& thread) { return thread.id == item.first; });
            });
        }
    } else {
        const int view = state.view;
        auto rows = profile.classes;
        if (auto* sort = ImGui::TableGetSortSpecs(); sort && sort->SpecsCount) {
            const auto spec = sort->Specs[0];
            const int sortColumn = displayToLogical[spec.ColumnIndex];
            std::stable_sort(rows.begin(), rows.end(), [&](const ProfileRow& a, const ProfileRow& b) {
                int comparison = 0;
                if (sortColumn == 0) comparison = a.type.compare(b.type);
                else {
                    auto value = [&](const ProfileRow& row) {
                        if (sortColumn == 1) return row.instances.value_or(-1);
                        return phaseSamples(row).value_or(-1);
                    };
                    comparison = value(a) < value(b) ? -1 : value(a) > value(b) ? 1 : 0;
                }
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
        for (const auto& row : rows) {
            const bool outsideCode = view == 1 && row.id == "outside-code";
            if (outsideCode && !outsideCaption) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn(); ImGui::TextDisabled("%s", text("profiler.outside_code"));
                outsideCaption = true;
            }
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            std::string title = row.type;
            const std::string fullTitle = title;
            const float available = ImGui::GetContentRegionAvail().x - 16.0f;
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
            // The label alone is not unique: the same type can sit in both lists, and long names
            // truncate to the same text. Scope the row by section and type.
            ImGui::PushID(outsideCode ? "outside" : "class");
            ImGui::PushID(row.type.c_str());
            const bool rowClicked = ImGui::Selectable(title.c_str(), false, ImGuiSelectableFlags_SpanAllColumns);
            ImGui::PopID();
            ImGui::PopID();
            if (rowClicked) {
                if (view == 1) {
                    state.selected = row.type;
                    if (!state.expandedClasses.erase(row.type)) state.expandedClasses.insert(row.type);
                }
            }
            if (ImGui::IsItemHovered()) {
                if (outsideCode) tooltip(text("profiler.outside_code_tip"));
                else if (truncated) tooltip(fullTitle);
            }
            ImGui::PushID(row.type.c_str());
            classSourcePopup(row.type);
            ImGui::PopID();
            if (visible[1]) {
                ImGui::TableNextColumn();
                if (view == 1) {
                    char countText[32];
                    if (row.instances) snprintf(countText, sizeof(countText), "%.0f", *row.instances);
                    else snprintf(countText, sizeof(countText), "--");
                    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (std::max)(0.0f, ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(countText).x));
                    ImGui::TextUnformatted(countText);
                }
            }
            ImGui::TableNextColumn(); numeric(phaseSamples(row));
            ImGui::TableNextColumn(); percent(phaseSamples(row), true);
            if (view == 1 && visible[4]) {
                ImGui::TableNextColumn();
                const size_t indices[] = {phaseUpdate, phaseDraw, phaseEvent, phasePresent};
                const auto start = ImGui::GetCursorScreenPos();
                const float width = ImGui::GetContentRegionAvail().x;
                const double total = row.self.value_or(0);
                float x = start.x;
                if (total > 0) {
                    for (int i = 0; i < 4; ++i) {
                        const float part = width * static_cast<float>(row.byPhase[indices[i]].value_or(0) / total);
                        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(x, start.y + 4), ImVec2(x + part, start.y + 10), ImGui::GetColorU32(phaseColor(i)));
                        x += part;
                    }
                }
                ImGui::Dummy(ImVec2(width, ImGui::GetTextLineHeight()));
                if (total > 0 && ImGui::IsItemHovered()) {
                    double shares[4];
                    for (int i = 0; i < 4; ++i) shares[i] = 100.0 * row.byPhase[indices[i]].value_or(0) / total;
                    tooltipRows({phaseLegend(shares)});
                }
            }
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
                    ImGui::PushID(static_cast<int>(i));
                    classSourcePopup(row.type);
                    ImGui::PopID();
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
            for (const auto& row : profile.classes) gpu += row.byPhase[phasePresent].value_or(0);
            ImGui::PushStyleColor(ImGuiCol_Text, faint);
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextDisabled("%s", text("profiler.gpu_row"));
            if (ImGui::IsItemHovered()) tooltip(text("profiler.gpu_tip"));
            if (visible[1]) ImGui::TableNextColumn();
            ImGui::TableNextColumn(); numeric(gpu);
            ImGui::TableNextColumn(); percent(std::nullopt);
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
    ImGui::PopFont();
    if (lastRun) ImGui::PopStyleVar();
}
}
