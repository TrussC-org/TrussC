#include "StructurePane.h"
#include "LifecycleStrip.h"
#include "../StructureOverview.h"
#include <array>
#include <TrussC.h>
#include <tcxImGui.h>
#include "PaneWidgets.h"
#include "Buttons.h"
#include "Tooltip.h"
#include "../GraphLayout.h"
#include <imgui/imgui_internal.h>
#include <algorithm>
#include <cmath>
#include <cctype>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <cstdio>

namespace gui2 {
namespace {
constexpr float kMinZoom = 0.05f;
constexpr float kMinTextPx = 11.0f;
float canvasFont(float px) { return std::round(px * 2.0f) * 0.5f; }
struct Box {
    std::string name, full, path, badge, group;
    std::vector<std::string> files; // Files view: every file in the box, opened together on click.
    bool framework = false, dashed = false, folder = false;
    int instances = -1;
    bool common = false, unreached = false;
    int includers = 0;
    std::string sharedReason, sharedIncludes;
    int area = -1;
    std::optional<double> ms;
    projectOps::LifecycleDeclarations declared;
    std::array<projectOps::LifecycleWeight, projectOps::lifecycleCount> weights{};
};
std::string boxBadge(const Box& box, bool classes, bool profileCurrent) {
    if (!classes) return box.badge;
    if (box.instances <= 0) return {};
    std::string badge = "×" + std::to_string(box.instances);
    if (profileCurrent) {
        char timing[48];
        snprintf(timing, sizeof(timing), " · %.2f ms", box.ms.value_or(0));
        badge += timing;
    }
    return badge;
}
std::string sourceClassName(const std::string& type) {
    std::string name;
    int depth = 0;
    for (char c : type) {
        if (c == '<') ++depth;
        else if (c == '>' && depth > 0) --depth;
        else if (depth == 0) name += c;
    }
    const auto scope = name.rfind("::");
    return scope == std::string::npos ? name : name.substr(scope + 2);
}
const char* lifecycleNames[] = {"Setup", "Update", "Draw", "Events", "Audio", "Threads"};
ImVec4 lifecycleColor(size_t slot) {
    const auto& p = theme().palette;
    const ImVec4 colors[] = {p.success, p.accent, p.phaseDraw, p.phaseEvent, p.accent2, p.textDim};
    return colors[slot];
}
ImVec4 faded(ImVec4 c, float alpha) { c.w *= alpha; return c; }
void dashedLine(ImDrawList* draw, ImVec2 a, ImVec2 b, ImU32 color) {
    const float dx = b.x - a.x, dy = b.y - a.y;
    const float length = std::sqrt(dx * dx + dy * dy);
    if (length <= 0) return;
    for (float t = 0; t < length; t += 8) {
        const float end = (std::min)(t + 4, length);
        draw->AddLine(ImVec2(a.x + dx * t / length, a.y + dy * t / length), ImVec2(a.x + dx * end / length, a.y + dy * end / length), color);
    }
}
void dashedRoundedRect(ImDrawList* draw, ImVec2 a, ImVec2 b, float radius, ImU32 color) {
    draw->PathRect(a, b, radius);
    const std::vector<ImVec2> path(draw->_Path.Data, draw->_Path.Data + draw->_Path.Size);
    draw->PathClear();
    float distance = 0;
    for (size_t i = 0; i < path.size(); ++i) {
        const auto start = path[i];
        const auto end = path[(i + 1) % path.size()];
        const float dx = end.x - start.x;
        const float dy = end.y - start.y;
        const float length = std::sqrt(dx * dx + dy * dy);
        float offset = 0;
        while (offset < length) {
            const float phase = std::fmod(distance, 8.0f);
            const float step = (std::min)(length - offset, (phase < 4 ? 4 : 8) - phase);
            if (phase < 4) {
                draw->AddLine(ImVec2(start.x + dx * offset / length, start.y + dy * offset / length),
                    ImVec2(start.x + dx * (offset + step) / length, start.y + dy * (offset + step) / length), color);
            }
            offset += step;
            distance += step;
        }
    }
    draw->PathClear();
}

}
void structurePane(StructurePaneState& state, const projectOps::MonitorSnapshot* monitor,
    const projectOps::IncludeGraph& files, const std::map<std::string, std::vector<std::string>>& classFiles, const projectOps::ClassLifecycle& lifecycle, bool hasBuild,
    std::uint64_t sourceRevision, const projectOps::ClassSourceDetails& details, const std::vector<std::string>& addons,
    const std::function<void(const std::string&)>& selectNode,
    const std::function<void(const std::string&, int)>& openFile,
    const std::function<void(const std::string&)>& showProfiler) {
    using namespace projectOps;
    if (!state.initialized) {
        // Files by default; Nodes only when there is no build to read files from but a live app.
        state.view = !hasBuild && monitor && monitor->state != MonitorSnapshot::State::Exited ? kStructureClasses : kStructureFiles;
        state.initialized = true;
    }
    state.updateClassLinksDefault(monitor);
    const int previous = state.view;
    const char* views[] = {"structure.files", "structure.classes", "structure.overview"};
    segmented(views, 3, state.view);
    if (previous != state.view) { state.fit = true; state.selected.clear(); }
    if (state.view == kStructureOverview) {
        const auto& rows = state.overview.get(files, classFiles, lifecycle, details, addons, monitor, sourceRevision);
        ImGui::SameLine();
        if (button("structure.copy_text")) ImGui::SetClipboardText(projectOps::overviewText(rows).c_str());
        ImGui::BeginChild("##structure-overview");
        if (rows.empty()) ImGui::TextDisabled("No overview data available.");
        if (ImGui::BeginTable("##overview-rows", 2, ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, ImGui::CalcTextSize("Threads").x + ImGui::GetStyle().ItemSpacing.x);
            ImGui::TableSetupColumn("Content", ImGuiTableColumnFlags_WidthStretch);
            int id = 0;
            for (const auto& row : rows) {
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                // The Notice row sits last but stands out while it exists.
                if (row.attention) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32(gui2::alpha(theme().palette.warningSoft, .6f)));
                ImGui::TextColored(row.attention ? theme().palette.warningText : theme().palette.textDim, "%s", row.label.c_str());
                ImGui::TableNextColumn();
                const float startX = ImGui::GetCursorPosX();
                bool first = true;
                for (const auto& part : row.parts) {
                    const float width = ImGui::CalcTextSize(part.text.c_str()).x;
                    if (!first && ImGui::GetCursorPosX() + width > ImGui::GetWindowContentRegionMax().x)
                        ImGui::NewLine();
                    if (ImGui::GetCursorPosX() < startX) ImGui::SetCursorPosX(startX);
                    ImGui::PushID(id++);
                    const bool clickable = !part.file.empty() || !part.node.empty();
                    ImGui::PushTextWrapPos(ImGui::GetWindowContentRegionMax().x);
                    ImGui::TextColored(clickable ? theme().palette.accentText : row.attention ? theme().palette.warningText : theme().palette.text, "%s", part.text.c_str());
                    ImGui::PopTextWrapPos();
                    if (!row.threadDetails.empty()) tooltip(row.threadDetails);
                    else if (clickable) tooltip(part.node.empty() ? part.file : text("structure.select_live_node"));
                    if (clickable && ImGui::IsItemHovered()) {
                        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                        // Selecting a live node is a click; opening a source is a double click,
                        // as in the Files and Nodes graphs.
                        if (!part.node.empty()) { if (ImGui::IsItemClicked()) selectNode(part.node); }
                        else if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) openFile(part.file, part.line);
                    }
                    ImGui::PopID();
                    ImGui::SameLine(0, 0);
                    first = false;
                }
                ImGui::NewLine();
                ImGui::Spacing();
            }
            ImGui::EndTable();
        }
        ImGui::EndChild();
        return;
    }
    const bool classes = state.view == kStructureClasses;
    const ClassGraph emptyGraph;
    const auto& graph = monitor ? (state.showFramework ? monitor->classGraphFramework : monitor->classGraph) : emptyGraph;
    auto common = classes ? std::vector<bool>{} : commonFileBoxes(files);
    const auto crossArea = classes ? std::vector<std::vector<std::string>>{} : crossAreaFileBoxes(files, common);
    for (size_t i = 0; i < crossArea.size(); ++i) {
        if (!crossArea[i].empty()) common[i] = true;
    }
    const auto ownership = classes ? FileOwnership{} : fileOwnership(files, common);
    if (!classes && files.status == IncludeGraph::Status::ok) {
        for (const auto& frame : ownership.frames) {
            const auto& path = files.boxes[frame.owner].relPath;
            if (state.knownFileAreas.insert(path).second) state.collapsedFileAreas.insert(path);
        }
    }
    if (classes) {
        ImGui::SameLine();
        if (checkbox("structure.show_framework", &state.showFramework, ImGui::GetFrameHeight())) state.fit = true;
        ImGui::SameLine();
        const char* links[] = {"structure.inheritance_links", "structure.contains_links"};
        const float fitReserve = ImGui::CalcTextSize(text("structure.fit")).x + ImGui::GetStyle().FramePadding.x * 2 + ImGui::GetStyle().ItemSpacing.x;
        if (ImGui::GetContentRegionAvail().x < segmentedWidth(links, 2) + fitReserve) ImGui::NewLine();
        const int previousLinks = state.classLinks;
        if (segmented(links, 2, state.classLinks)) state.pickClassLinks(state.classLinks);
        if (previousLinks != state.classLinks) state.fit = true;
    } else {
        ImGui::SameLine();
        if (checkbox("structure.all_links", &state.allLinks, ImGui::GetFrameHeight())) state.fit = true;
        ImGui::SameLine();
        const bool all = !ownership.frames.empty() && std::all_of(ownership.frames.begin(), ownership.frames.end(), [&](const auto& frame) {
            return !state.collapsedFileAreas.count(files.boxes[frame.owner].relPath);
        });
        if (button(all ? "structure.collapse_all" : "structure.expand_all")) {
            for (const auto& frame : ownership.frames) {
                const auto& path = files.boxes[frame.owner].relPath;
                if (all) state.collapsedFileAreas.insert(path);
                else state.collapsedFileAreas.erase(path);
            }
            state.fit = true;
        }
    }
    // Right-aligned outlined pill, sized like the profiler's Reset.
    pushMono(gui2::buttonScale, true);
    const float fitWidth = ImGui::CalcTextSize(text("structure.fit")).x + ImGui::GetStyle().FramePadding.x * 2 + 2;
    ImGui::PopFont();
    ImGui::SameLine((std::max)(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - fitWidth));
    if (button("structure.fit")) { state.fit = true; state.fitAll = true; }
    const bool inheritance = monitor && graph.inheritanceAvailable;
    // No caption lines: the pictures explain themselves. Only actionable warnings show.
    if (classes && monitor && !inheritance && monitor->classGraphRevision) ImGui::TextDisabled("%s", text("structure.inheritance"));
    else if (files.possiblyStale) ImGui::TextColored(theme().palette.warningText, "%s", text("structure.stale_line"));
    std::vector<int> ownerFrame(files.boxes.size(), -1);
    std::vector<bool> collapsed(ownership.frames.size(), false);
    for (int i = 0; i < static_cast<int>(ownership.frames.size()); ++i) {
        const int owner = ownership.frames[i].owner;
        ownerFrame[owner] = i;
        collapsed[i] = state.collapsedFileAreas.count(files.boxes[owner].relPath) > 0;
    }
    const auto shortcuts = classes ? std::vector<bool>{} : shortcutFileEdges(files, common);
    const int commonCount = static_cast<int>(std::count(common.begin(), common.end(), true));
    if (classes && !state.selected.empty() && monitor) {
        std::string chain = state.selected;
        auto current = std::find_if(graph.nodes.begin(), graph.nodes.end(), [&](const ClassNode& n) { return n.type == state.selected; });
        std::set<int> visited;
        if (current != graph.nodes.end()) {
            int index = static_cast<int>(current - graph.nodes.begin());
            chain = current->displayName;
            while (visited.insert(index).second) {
                auto edge = std::find_if(graph.edges.begin(), graph.edges.end(), [&](const auto& e) { return e.second == index && !visited.count(e.first); });
                if (edge == graph.edges.end()) break;
                index = edge->first;
                chain += " → " + graph.nodes[index].displayName;
            }
        }
        ImGui::TextUnformatted(chain.c_str());
        ImGui::SameLine();
        if (button("structure.show_profiler")) showProfiler(state.selected);
    }
    for (size_t slot = 0; slot < lifecycleCount; ++slot) {
        const float itemWidth = 15 + ImGui::CalcTextSize(lifecycleNames[slot]).x;
        if (slot && ImGui::GetItemRectMax().x + itemWidth + ImGui::GetStyle().ItemSpacing.x <= ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x) ImGui::SameLine();
        const auto swatch = ImGui::GetCursorScreenPos();
        const float width = 12, height = 6;
        const float top = swatch.y + (ImGui::GetTextLineHeight() - height) * .5f;
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(swatch.x, top),
            ImVec2(swatch.x + width, top + height), ImGui::GetColorU32(lifecycleColor(slot)), 3);
        ImGui::Dummy(ImVec2(width, ImGui::GetTextLineHeight()));
        ImGui::SameLine(0, 3);
        ImGui::TextColored(slot >= lifecycleAudio ? theme().palette.textSubtle : theme().palette.textDim, "%s", lifecycleNames[slot]);
    }
    if (classes) {
        ImGui::TextColored(theme().palette.accent2, "→ Contains ×N");
        ImGui::SameLine();
        ImGui::TextDisabled("— Inheritance");
    }
    ImGui::BeginChild("##structure-canvas", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (classes && (!monitor || (monitor->classGraphRevision == 0 && !monitor->classGraphUnsupported))) {
        centeredState("structure.no_app");
        ImGui::EndChild();
        return;
    }
    if (classes && monitor->classGraphUnsupported) {
        centeredState("structure.unsupported");
        ImGui::EndChild();
        return;
    }
    if (!classes && files.status != IncludeGraph::Status::ok) {
        centeredState(files.status == IncludeGraph::Status::notBuilt ? "structure.not_built" : "structure.not_available");
        ImGui::EndChild();
        return;
    }
    const bool containsOnly = classes && state.classLinks == 1;
    const auto& containmentNodes = graph.containmentNodes;
    std::vector<Box> original;
    std::vector<std::pair<int, int>> originalEdges;
    std::vector<bool> conditions;
    if (classes) {
        for (const auto& node : graph.nodes) {
            Box b;
            b.name = node.displayName;
            b.full = node.type;
            b.framework = node.framework;
            if (!b.framework) {
                const auto name = sourceClassName(node.type.empty() ? node.displayName : node.type);
                const auto found = classFiles.find(name);
                if (found != classFiles.end()) b.files = found->second;
            }
            b.instances = node.instances;
            b.dashed = !node.framework && node.instances == 0;
            original.push_back(b);
        }
        if (inheritance && !containsOnly) originalEdges = graph.edges;
        conditions.resize(originalEdges.size(), false);
    } else {
        for (size_t index = 0; index < files.boxes.size(); ++index) {
            const auto& node = files.boxes[index];
            Box b;
            b.name = node.name;
            b.full = node.name;
            b.path = node.relPath;
            if (index < files.boxFiles.size()) b.files = files.boxFiles[index];
            b.framework = node.framework;
            b.common = common[index];
            b.unreached = ownership.unreached[index];
            b.area = ownerFrame[index];
            std::set<int> includers;
            for (const auto& edge : files.edges) {
                if (edge.to == static_cast<int>(index) && edge.from >= 0 && edge.from < static_cast<int>(files.boxes.size()) && !files.boxes[edge.from].framework && edge.from != edge.to) includers.insert(edge.from);
            }
            b.includers = static_cast<int>(includers.size());
            if (!crossArea[index].empty()) {
                b.sharedReason = "Used from " + std::to_string(crossArea[index].size()) + " areas: ";
                for (size_t i = 0; i < crossArea[index].size(); ++i) {
                    if (i > 0) b.sharedReason += ", ";
                    b.sharedReason += crossArea[index][i];
                }
            } else if (b.common) b.sharedReason = "Included directly by " + std::to_string(b.includers) + " " + text(b.includers == 1 ? "structure.file" : "structure.files_count");
            // The box shows only its name and, for a folded area, "+N"; file kinds, shared
            // includes and includer counts live in the tooltip so boxes stay narrow.
            std::set<int> sharedIncludees;
            for (const auto& edge : files.edges) if (edge.from == static_cast<int>(index) && edge.to >= 0 && edge.to < static_cast<int>(crossArea.size()) && !crossArea[edge.to].empty()) sharedIncludees.insert(edge.to);
            if (!sharedIncludees.empty()) {
                char badge[64];
                snprintf(badge, sizeof(badge), text("structure.shared_badge"), static_cast<int>(sharedIncludees.size()));
                b.sharedIncludes = badge;
            }
            if (b.area >= 0 && collapsed[b.area]) b.badge = "+" + std::to_string(ownership.frames[b.area].members.size() - 1);
            original.push_back(b);
        }
        for (const auto& e : files.edges) { originalEdges.emplace_back(e.from, e.to); conditions.push_back(e.conditional); }
    }
    const bool showLifecycle = monitor && !monitor->profileLastRun && lifecycleHasSamples(monitor->profile);
    // Class evidence is scanned off the UI thread. Files union the classes they contain,
    // and each profiler row is counted once even if a class has several source files.
    for (auto& box : original) {
        std::vector<std::string> matchedTypes;
        for (const auto& [name, declarations] : lifecycle) {
            bool matches = classes ? sourceClassName(box.full) == name : false;
            const auto found = classFiles.find(name);
            if (!classes && found != classFiles.end()) {
                for (const auto& file : found->second)
                    if (file == box.path || std::find(box.files.begin(), box.files.end(), file) != box.files.end()) matches = true;
            }
            if (!matches) continue;
            for (size_t slot = 0; slot < lifecycleCount; ++slot)
                for (const auto& file : declarations[slot])
                    if (std::find(box.declared[slot].begin(), box.declared[slot].end(), file) == box.declared[slot].end()) box.declared[slot].push_back(file);
        }
        if (monitor) {
            // Only source-discovered app classes are eligible, including classes without
            // lifecycle overrides. Never credit framework boxes, even when shown.
            for (const auto& [name, sourceFiles] : classFiles) {
                bool matches = classes && !box.framework && sourceClassName(box.full) == name;
                if (!classes) for (const auto& file : sourceFiles)
                    if (file == box.path || std::find(box.files.begin(), box.files.end(), file) != box.files.end()) matches = true;
                if (!matches) continue;
                if (classes || monitor->profile.hasLifecycleStacks) matchedTypes.push_back(classes ? box.full : name);
                else for (const auto& row : monitor->profile.classes)
                    if (sourceClassName(row.type) == name) matchedTypes.push_back(row.type);
            }
            if (monitor->state == MonitorSnapshot::State::Connected && !monitor->profileUnsupported && !monitor->profileLastRun)
                box.weights = state.lifecycleWeights.get(monitor->profile, monitor->pid, monitor->profileRevision, matchedTypes);
            // The box's ms uses the strip's basis (inclusive of calls, per frame: update + draw +
            // events), so a filled strip never sits next to "0.00 ms". Read from the per-snapshot
            // weight cache, never recomputed per frame.
            if (classes && monitor->profile.running.value_or(false)) {
                double samples = 0;
                bool available = false;
                for (size_t slot : {size_t(lifecycleUpdate), size_t(lifecycleDraw), size_t(lifecycleEvents)}) {
                    available |= box.weights[slot].available;
                    samples += box.weights[slot].samples;
                }
                if (available) box.ms = profileMilliseconds(samples, monitor->profile.sampleHz, monitor->profile.seconds, monitor->frameFps());
            }
        }
    }
    // Fold memberships and labels are prepared with the live graph.
    std::vector<Box> boxes;
    std::vector<int> mapping(original.size(), -1);
    std::map<std::string, int> groupIndex;
    for (int i = 0; i < (int)original.size(); ++i) {
        if (containsOnly && !containmentNodes.count(i)) continue;
        const std::string emptyKey;
        const auto& key = classes && !containsOnly && i < static_cast<int>(graph.foldKeys.size()) ? graph.foldKeys[i] : emptyKey;
        if (key.empty() || state.expanded.count(key)) { mapping[i] = (int)boxes.size(); boxes.push_back(original[i]); continue; }
        if (!groupIndex.count(key)) {
            Box b;
            b.folder = true;
            b.group = key;
            b.name = classes ? graph.foldLabels.at(key) + text("structure.more") : key.substr(7) + "/";
            b.full = b.name;
            groupIndex[key] = (int)boxes.size();
            boxes.push_back(b);
        }
        mapping[i] = groupIndex[key];
    }
    std::map<std::pair<int, int>, bool> merged;
    std::map<std::pair<int, int>, bool> mergedShortcuts;
    for (size_t i = 0; i < originalEdges.size(); ++i) {
        const auto e = originalEdges[i];
        if (e.first < 0 || e.second < 0 || e.first >= (int)mapping.size() || e.second >= (int)mapping.size()) continue;
        const auto key = std::make_pair(mapping[e.first], mapping[e.second]);
        if (key.first == key.second) continue;
        auto inserted = merged.emplace(key, conditions[i]);
        if (!inserted.second) inserted.first->second = inserted.first->second && conditions[i];
        const bool shortcut = !classes && !state.allLinks && shortcuts[i];
        auto insertedShortcut = mergedShortcuts.emplace(key, shortcut);
        if (!insertedShortcut.second) insertedShortcut.first->second = insertedShortcut.first->second && shortcut;
    }
    std::vector<std::pair<int, int>> edges;
    std::vector<bool> conditional;
    std::vector<bool> hiddenShortcuts;
    for (const auto& e : merged) {
        edges.push_back(e.first);
        conditional.push_back(e.second);
        hiddenShortcuts.push_back(mergedShortcuts.at(e.first));
    }
    const bool profileCurrent = classes && monitor->profile.running.value_or(false);
    const float textBand = showLifecycle ? 20.0f : 22.0f; // Box rows the name is centred in.
    std::vector<Size> sizes;
    for (const auto& b : boxes) {
        const std::string number = boxBadge(b, classes, profileCurrent);
        float width = ImGui::CalcTextSize(b.name.c_str()).x + ImGui::CalcTextSize(number.c_str()).x + (b.area >= 0 ? 42 : 28);
        // The strip row under the name exists only while profile samples do.
        float height = showLifecycle ? 28 : 22;
        // Size never depends on zoom: a zoom-dependent size feeds back into fit and oscillates.
        const float cap = !classes && b.area >= 0 && collapsed[b.area] ? 260.0f : 220.0f;
        width = (std::max)(72.0f, (std::min)(cap, width));
        sizes.push_back({width, height, b.name});
    }
    std::vector<Size> graphSizes;
    std::vector<int> graphIndex(boxes.size(), -1);
    std::vector<int> graphBoxes;
    for (int i = 0; i < static_cast<int>(boxes.size()); ++i) {
        if (boxes[i].common || boxes[i].unreached) continue;
        graphIndex[i] = static_cast<int>(graphSizes.size());
        graphBoxes.push_back(i);
        graphSizes.push_back(sizes[i]);
    }
    std::vector<std::pair<int, int>> graphEdges;
    int hiddenLinks = 0;
    for (size_t i = 0; i < edges.size(); ++i) {
        if (hiddenShortcuts[i]) continue;
        const auto& edge = edges[i];
        if (!boxes[edge.first].common && !boxes[edge.second].common) graphEdges.emplace_back(graphIndex[edge.first], graphIndex[edge.second]);
    }
    for (const auto& edge : originalEdges) {
        if (edge.first >= 0 && edge.second >= 0 && edge.first < static_cast<int>(original.size()) && edge.second < static_cast<int>(original.size()) && original[edge.first].common && !original[edge.second].common) ++hiddenLinks;
    }
    // Contains uses ownership depth alone; Inheritance uses only base-class edges.
    if (containsOnly) for (const auto& edge : graph.contains) {
        const int source = graphIndex[mapping[edge.from]], target = graphIndex[mapping[edge.to]];
        if (source != target) graphEdges.emplace_back(source, target);
    }
    GraphLayout layout;
    FileAreaLayout areas;
    std::vector<bool> visible(boxes.size(), true);
    if (classes) {
        const auto graphLayout = layoutLayered(graphSizes, graphEdges, 44,
            containsOnly ? 44 : 12);
        layout.size = graphLayout.size;
        layout.size.w += 32; // Space for containment arrowheads and count labels.
        layout.boxes.resize(boxes.size());
        for (size_t i = 0; i < graphBoxes.size(); ++i) layout.boxes[graphBoxes[i]] = graphLayout.boxes[i];
    } else {
        std::vector<std::pair<int, int>> areaEdges;
        for (size_t i = 0; i < edges.size(); ++i) if (!hiddenShortcuts[i]) areaEdges.push_back(edges[i]);
        std::vector<std::pair<int, int>> headerEdges;
        for (const auto& edge : files.edges) if (edge.fromHeader) headerEdges.emplace_back(edge.from, edge.to);
        areas = layoutFileAreas(sizes, areaEdges, ownership, common, collapsed, ImGui::GetFontSize() * theme().shape.captionScale, headerEdges);
        layout = areas.graph;
        for (int i = 0; i < static_cast<int>(boxes.size()); ++i) visible[i] = areas.representative[i] == i;
        std::map<std::pair<int, int>, std::pair<bool, bool>> routed;
        for (size_t i = 0; i < edges.size(); ++i) {
            const auto edge = std::make_pair(areas.representative[edges[i].first], areas.representative[edges[i].second]);
            if (edge.first == edge.second) continue;
            auto [it, inserted] = routed.emplace(edge, std::make_pair(conditional[i], hiddenShortcuts[i]));
            if (!inserted) {
                it->second.first = it->second.first && conditional[i];
                it->second.second = it->second.second && hiddenShortcuts[i];
            }
        }
        edges.clear();
        conditional.clear();
        hiddenShortcuts.clear();
        for (const auto& [edge, flags] : routed) {
            edges.push_back(edge);
            conditional.push_back(flags.first);
            hiddenShortcuts.push_back(flags.second);
        }
    }
    char caption[128];
    snprintf(caption, sizeof(caption), text(commonCount == 1 ? "structure.shared_shelf_file" : "structure.shared_shelf_files"), commonCount);
    std::string shelfCaption = caption;
    if (hiddenLinks) shelfCaption += " · " + std::to_string(hiddenLinks) + " " + text(hiddenLinks == 1 ? "structure.hidden_link" : "structure.hidden_links");
    const float shelfWidth = layout.size.w;
    const float shelfY = layout.size.h + (graphBoxes.empty() ? 0 : 44);
    std::vector<int> sharedNodes;
    for (int i = 0; i < static_cast<int>(boxes.size()); ++i) {
        if (boxes[i].common) sharedNodes.push_back(i);
    }
    layoutFileShelf(layout, sizes, sharedNodes, ImGui::CalcTextSize(shelfCaption.c_str()).x, shelfY, shelfWidth);
    const int unreachedCount = static_cast<int>(std::count(ownership.unreached.begin(), ownership.unreached.end(), true));
    snprintf(caption, sizeof(caption), text(unreachedCount == 1 ? "structure.unreached_file" : "structure.unreached_files"), unreachedCount);
    const std::string unreachedCaption = caption;
    const float unreachedY = layout.size.h + (layout.size.h > 0 ? 44 : 0);
    std::vector<int> unreachedNodes;
    for (int i = 0; i < static_cast<int>(boxes.size()); ++i) {
        if (boxes[i].unreached) unreachedNodes.push_back(i);
    }
    layoutFileShelf(layout, sizes, unreachedNodes, ImGui::CalcTextSize(unreachedCaption.c_str()).x, unreachedY, shelfWidth);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 available = ImGui::GetContentRegionAvail();
    if (std::abs(available.x - state.canvasWidth) > 1) {
        if (state.canvasWidth > 0) state.fit = true;
        state.canvasWidth = available.x;
    }
    // New data can widen boxes (ms badges, expanded sections): refit unless the user panned or zoomed.
    if (state.autoFit && std::abs(layout.size.w - state.layoutWidth) > 1) state.fit = true;
    state.layoutWidth = layout.size.w;
    if (state.fit && layout.size.w > 0) {
        const float widthZoom = (available.x - 24) / layout.size.w;
        const float heightZoom = layout.size.h > 0 ? (available.y - 24) / layout.size.h : 1.0f;
        state.zoom = (std::min)(1.0f, (std::max)(kMinZoom, state.fitAll ? (std::min)(widthZoom, heightZoom) : widthZoom));
        state.x = (std::max)(12.0f, (available.x - layout.size.w * state.zoom) * .5f);
        state.y = 12;
        state.fit = false;
        state.fitAll = false;
        state.autoFit = true;
    }
    if (!state.anchorPath.empty()) {
        for (size_t i = 0; i < boxes.size(); ++i) {
            if (boxes[i].path != state.anchorPath || i >= layout.boxes.size()) continue;
            state.x = state.anchorX - layout.boxes[i].x * state.zoom;
            state.y = state.anchorY - layout.boxes[i].y * state.zoom;
            break;
        }
        state.anchorPath.clear();
    }
    ImGui::InvisibleButton("##canvas-input", available, ImGuiButtonFlags_MouseButtonLeft);
    const bool canvasHover = ImGui::IsItemHovered();
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    // Wheel / two-finger scroll pans in both axes; Cmd/Ctrl + wheel zooms around the cursor.
    // Windows precision touchpads and browsers deliver a pinch as Ctrl + wheel, so it zooms too.
    const auto& io = ImGui::GetIO();
    if (canvasHover && (io.MouseWheel != 0 || io.MouseWheelH != 0)) {
        if (io.KeyCtrl || io.KeySuper) {
            const float old = state.zoom;
            state.zoom = (std::max)(kMinZoom, (std::min)(2.0f, old * std::pow(1.1f, io.MouseWheel)));
            state.x = mouse.x - origin.x - (mouse.x - origin.x - state.x) * state.zoom / old;
            state.y = mouse.y - origin.y - (mouse.y - origin.y - state.y) * state.zoom / old;
        } else {
            // A third of ImGui's window scroll step: a trackpad sends many small deltas and the
            // full step overshoots on the canvas.
            const float step = 5 * ImGui::GetFontSize() / 3;
            state.x += io.MouseWheelH * step;
            state.y += io.MouseWheel * step;
        }
        state.autoFit = false;
    }
    int hovered = -1;
    auto position = [&](float x, float y) { return ImVec2(origin.x + state.x + x * state.zoom, origin.y + state.y + y * state.zoom); };
    for (int i = 0; i < (int)boxes.size(); ++i) {
        if (!visible[i]) continue;
        const auto& r = layout.boxes[i];
        const auto a = position(r.x, r.y);
        const auto b = position(r.x + r.w, r.y + r.h);
        if (canvasHover && mouse.x >= a.x && mouse.x <= b.x && mouse.y >= a.y && mouse.y <= b.y) hovered = i;
    }
    if (canvasHover && hovered < 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) { state.x += ImGui::GetIO().MouseDelta.x; state.y += ImGui::GetIO().MouseDelta.y; state.autoFit = false; }
    // Single click selects (and expands folders / toggles file areas); double click opens the
    // source in the editor, so browsing the graph never launches the editor by accident.
    const bool doubleClicked = canvasHover && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
    if (doubleClicked && hovered < 0) { state.fit = true; state.fitAll = true; }
    else if (canvasHover && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (hovered < 0) state.selected.clear();
        else if (boxes[hovered].folder) { state.expanded.insert(boxes[hovered].group); state.autoFit = false; }
        else {
            const auto& box = boxes[hovered];
            const auto& rect = layout.boxes[hovered];
            const auto top = position(rect.x, rect.y);
            const bool onAreaToggle = !classes && box.area >= 0 && mouse.x < top.x + 25 * state.zoom;
            if (onAreaToggle) {
                if (!state.collapsedFileAreas.erase(box.path)) state.collapsedFileAreas.insert(box.path);
                state.anchorPath = box.path;
                state.anchorX = state.x + rect.x * state.zoom;
                state.anchorY = state.y + rect.y * state.zoom;
                state.autoFit = false;
            }
            if (classes) state.selected = box.full;
            if (doubleClicked && !onAreaToggle && !box.framework) {
                if (!box.files.empty()) for (const auto& file : box.files) openFile(file, 0);
                else if (!box.path.empty()) openFile(box.path, 0);
            }
        }
    }
    const int focus = hovered;
    std::set<int> lit;
    if (focus >= 0) {
        lit.insert(focus);
        if (!classes) {
            for (const auto& [from, to] : edges) {
                if (from == focus) lit.insert(to);
                if (to == focus) lit.insert(from);
            }
        }
        for (int direction = 0; classes && direction < 2 && !boxes[focus].common; ++direction) {
            std::vector<int> pending{focus};
            std::set<int> seen{focus};
            while (!pending.empty()) {
                int node = pending.back();
                pending.pop_back();
                for (const auto& e : edges) {
                    if (boxes[e.first].common || boxes[e.second].common) continue;
                    int next = direction == 0 && e.first == node ? e.second : direction == 1 && e.second == node ? e.first : -1;
                    if (next >= 0 && seen.insert(next).second) { lit.insert(next); pending.push_back(next); }
                }
            }
        }
    }
    if (focus >= 0) {
        for (const auto& edge : edges) {
            if (boxes[focus].common && edge.second == focus) lit.insert(edge.first);
            if (!boxes[focus].common && edge.first == focus && boxes[edge.second].common) lit.insert(edge.second);
        }
    }
    if (containsOnly && monitor->classGraphLive && focus >= 0)
        for (const auto& edge : graph.contains) {
            const int source = mapping[edge.from], target = mapping[edge.to];
            if (source == focus) lit.insert(target);
            if (target == focus) lit.insert(source);
        }
    auto* draw = ImGui::GetWindowDrawList();
    const ImVec2 clipMin = draw->GetClipRectMin(), clipMax = draw->GetClipRectMax();
    auto onCanvas = [&](ImVec2 a, ImVec2 b) {
        return b.x >= (std::max)(origin.x, clipMin.x) && a.x <= (std::min)(origin.x + available.x, clipMax.x)
            && b.y >= (std::max)(origin.y, clipMin.y) && a.y <= (std::min)(origin.y + available.y, clipMax.y);
    };
    auto measure = [&](float size, const char* text) { return ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0, text).x; };
    int hoveredFrame = -1;
    if (!classes && canvasHover && hovered < 0) {
        for (int depth = 0; depth < 2; ++depth) {
            for (int i = 0; i < static_cast<int>(areas.frames.size()); ++i) {
                if (!areas.frameVisible[i] || (ownership.frames[i].parent >= 0 ? 1 : 0) != depth) continue;
                const auto& rect = areas.frames[i];
                const auto a = position(rect.x, rect.y);
                const auto b = position(rect.x + rect.w, rect.y + rect.h);
                if (mouse.x >= a.x && mouse.x <= b.x && mouse.y >= a.y && mouse.y <= b.y) hoveredFrame = i;
            }
        }
    }
    // Overlay title patches and text after edges so links cannot cross the captions.
    ImDrawListSplitter titleLayers;
    titleLayers.Split(draw, 2);
    for (int depth = 0; depth < 2; ++depth) {
        for (int i = 0; i < static_cast<int>(areas.frames.size()); ++i) {
            if (!areas.frameVisible[i] || (ownership.frames[i].parent >= 0 ? 1 : 0) != depth) continue;
            const auto& rect = areas.frames[i];
            auto a = position(rect.x, rect.y);
            const auto b = position(rect.x + rect.w, rect.y + rect.h);
            const auto& palette = theme().palette;
            // When the owner sits inside its frame, hang the frame from the owner's vertical
            // centre: the owner becomes the group's title and the caption is redundant.
            const auto& ownerRect = layout.boxes[ownership.frames[i].owner];
            const bool ownerTitled = ownerRect.x >= rect.x && ownerRect.x + ownerRect.w <= rect.x + rect.w &&
                ownerRect.y >= rect.y && ownerRect.y + ownerRect.h <= rect.y + rect.h;
            if (ownerTitled) a.y = position(0, ownerRect.y + ownerRect.h * .5f).y;
            const float opacity = focus >= 0 ? .35f : 1.0f;
            draw->AddRectFilled(a, b, ImGui::GetColorU32(palette.card), corner(8) * state.zoom);
            if (depth == 0) draw->AddRectFilled(a, b, ImGui::GetColorU32(faded(palette.accent, .04f * opacity)), corner(8) * state.zoom);
            draw->AddRect(a, b, ImGui::GetColorU32(faded(hoveredFrame == i ? palette.accent : palette.divider, opacity)), corner(8) * state.zoom);
            titleLayers.SetCurrentChannel(draw, 1);
            const auto& owner = boxes[ownership.frames[i].owner];
            const std::string title = owner.name + text("structure.only") + std::to_string(ownership.frames[i].members.size()) + " " + text(ownership.frames[i].members.size() == 1 ? "structure.file" : "structure.files_count");
            const float height = canvasFont(ImGui::GetFontSize() * theme().shape.captionScale * state.zoom);
            const auto titlePos = position(rect.x + 10, rect.y);
            const ImVec2 textPos(titlePos.x, titlePos.y - height * .5f);
            if (!ownerTitled && height >= kMinTextPx && onCanvas(ImVec2(a.x, textPos.y), ImVec2(b.x, textPos.y + height))) {
                const float width = measure(height, title.c_str());
                draw->AddRectFilled(ImVec2(textPos.x - 3 * state.zoom, textPos.y), ImVec2(textPos.x + width + 3 * state.zoom, textPos.y + height), ImGui::GetColorU32(palette.card));
                if (depth == 0) draw->AddRectFilled(ImVec2(textPos.x - 3 * state.zoom, textPos.y), ImVec2(textPos.x + width + 3 * state.zoom, textPos.y + height), ImGui::GetColorU32(faded(palette.accent, .04f * opacity)));
                draw->AddText(ImGui::GetFont(), height, textPos, ImGui::GetColorU32(faded(palette.textDim, opacity)), title.c_str());
                tooltipForRect("area:" + owner.path, textPos, ImVec2(textPos.x + width, textPos.y + height), "Files only reachable through " + owner.name + ": nothing outside this box includes them.");
            }
            titleLayers.SetCurrentChannel(draw, 0);
        }
    }
    for (const auto& cycle : areas.cycles) {
        const auto& rect = cycle.rect;
        const float opacity = focus >= 0 ? .35f : 1.0f;
        dashedRoundedRect(draw, position(rect.x, rect.y), position(rect.x + rect.w, rect.y + rect.h),
            8 * state.zoom, ImGui::GetColorU32(faded(cycle.headerCycle ? theme().palette.warning : theme().palette.textDim, .6f * opacity)));
        titleLayers.SetCurrentChannel(draw, 1);
        const float font = canvasFont(ImGui::GetFontSize() * theme().shape.captionScale * state.zoom);
        const auto anchor = position(rect.x + 10, rect.y);
        const ImVec2 titlePos(anchor.x, anchor.y - font * .5f);
        if (font >= kMinTextPx && onCanvas(ImVec2(position(rect.x, rect.y).x, titlePos.y), ImVec2(position(rect.x + rect.w, rect.y).x, titlePos.y + font))) {
            const char* cycleTitle = text(cycle.headerCycle ? "structure.header_cycle" : "structure.source_cycle");
            const float width = measure(font, cycleTitle);
            draw->AddRectFilled(ImVec2(titlePos.x - 3 * state.zoom, titlePos.y), ImVec2(titlePos.x + width + 3 * state.zoom, titlePos.y + font), ImGui::GetColorU32(theme().palette.card));
            if (cycle.scope >= 0 && ownership.frames[cycle.scope].parent < 0) draw->AddRectFilled(ImVec2(titlePos.x - 3 * state.zoom, titlePos.y), ImVec2(titlePos.x + width + 3 * state.zoom, titlePos.y + font), ImGui::GetColorU32(faded(theme().palette.accent, .04f * opacity)));
            draw->AddText(ImGui::GetFont(), font, titlePos, ImGui::GetColorU32(faded(theme().palette.textDim, opacity)), cycleTitle);
        }
        titleLayers.SetCurrentChannel(draw, 0);
    }
    const float shelfFont = canvasFont(ImGui::GetFontSize() * state.zoom);
    auto drawShelfCaption = [&](float y, const std::string& caption) {
        const auto pos = position(0, y + (28 - ImGui::GetFontSize()) * .5f);
        if (shelfFont >= kMinTextPx && onCanvas(pos, ImVec2(position(layout.size.w, 0).x, pos.y + shelfFont)))
            draw->AddText(ImGui::GetFont(), shelfFont, pos, ImGui::GetColorU32(theme().palette.textDim), caption.c_str());
    };
    if (commonCount) drawShelfCaption(shelfY, shelfCaption);
    if (unreachedCount) drawShelfCaption(unreachedY, unreachedCaption);
    areas.graph = layout;
    const float liveAlpha = classes && !monitor->classGraphLive ? .5f : 1.0f;
    for (size_t i = 0; i < edges.size(); ++i) {
        const auto& edge = edges[i];
        if (classes && state.classLinks == 1) continue;
        if (!classes && focus >= 0) {
            if (edge.first != focus && edge.second != focus) continue;
        } else {
            if (hiddenShortcuts[i] && (focus < 0 || (edge.first != focus && edge.second != focus))) continue;
            if ((boxes[edge.first].common || boxes[edge.second].common || boxes[edge.first].unreached || boxes[edge.second].unreached) && !(focus >= 0 && boxes[focus].common && edge.second == focus)) continue;
            if (focus >= 0 && boxes[focus].common && edge.second != focus) continue;
        }
        const auto& from = layout.boxes[edges[i].first];
        const auto& to = layout.boxes[edges[i].second];
        auto a = position(from.x + from.w * .5f, from.y + from.h);
        auto b = position(to.x + to.w * .5f, to.y);
        const float alpha = classes ? liveAlpha * (focus >= 0 && (!lit.count(edges[i].first) || !lit.count(edges[i].second)) ? .35f : 1.0f) : 1.0f;
        const ImU32 color = ImGui::GetColorU32(faded(theme().palette.cardBorder, alpha));
        bool mutualCycle = false;
        if (!classes && std::find(edges.begin(), edges.end(), std::make_pair(edge.second, edge.first)) != edges.end()) {
            for (const auto& cycle : areas.cycles) {
                bool hasFrom = false, hasTo = false;
                for (const auto& unit : cycle.units) for (int member : unit.members) {
                    hasFrom |= member == edge.first;
                    hasTo |= member == edge.second;
                }
                mutualCycle |= hasFrom && hasTo;
            }
        }
        if (mutualCycle) {
            if (edge.first > edge.second) continue;
            const bool right = from.x < to.x;
            a = position(from.x + (right ? from.w : 0), from.y + from.h * .5f);
            b = position(to.x + (right ? 0 : to.w), to.y + to.h * .5f);
            draw->AddLine(a, b, color);
            const float r = 4 * state.zoom;
            const float sign = right ? 1.0f : -1.0f;
            draw->AddTriangleFilled(a, ImVec2(a.x + sign * r, a.y - r), ImVec2(a.x + sign * r, a.y + r), color);
            draw->AddTriangleFilled(b, ImVec2(b.x - sign * r, b.y - r), ImVec2(b.x - sign * r, b.y + r), color);
            continue;
        }
        float mid = (a.y + b.y) * .5f;
        if (!classes) {
            const auto route = routeFileEdge(areas, edge.first, edge.second);
            a = position(route.ax, route.ay);
            b = position(route.bx, route.by);
            mid = position(0, route.midY).y;
        }
        // Cubic segments of the link. A link that climbs (e.g. from the unreached shelf) still
        // leaves the bottom of its source and enters the top of its target: it dips below the
        // source, rises beside it, overshoots the target and drops into it.
        std::vector<std::array<ImVec2, 4>> segments;
        if (a.y < b.y) segments.push_back({a, ImVec2(a.x, mid), ImVec2(b.x, mid), b});
        else {
            const float d = 16 * state.zoom;
            const float sourceHalf = from.w * .5f * state.zoom, targetHalf = to.w * .5f * state.zoom;
            float side = (a.x + b.x) * .5f;
            // Rise clear of both boxes when they overlap horizontally.
            if (std::abs(a.x - b.x) < sourceHalf + targetHalf)
                side = b.x >= a.x ? (std::max)(a.x + sourceHalf, b.x + targetHalf) + d : (std::min)(a.x - sourceHalf, b.x - targetHalf) - d;
            const float middle = (a.y + b.y) * .5f;
            segments.push_back({a, ImVec2(a.x, a.y + d * 2), ImVec2(side, a.y + d * 2), ImVec2(side, middle)});
            segments.push_back({ImVec2(side, middle), ImVec2(side, b.y - d * 2), ImVec2(b.x, b.y - d * 2), b});
        }
        for (const auto& c : segments) {
            if (!conditional[i]) { draw->AddBezierCubic(c[0], c[1], c[2], c[3], color, 1); continue; }
            ImVec2 last = c[0];
            for (int j = 1; j <= 24; ++j) {
                const float t = j / 24.0f, u = 1 - t;
                ImVec2 p(u*u*u*c[0].x + 3*u*u*t*c[1].x + 3*u*t*t*c[2].x + t*t*t*c[3].x,
                         u*u*u*c[0].y + 3*u*u*t*c[1].y + 3*u*t*t*c[2].y + t*t*t*c[3].y);
                if (j % 2) draw->AddLine(last, p, color);
                last = p;
            }
        }
    }
    if (containsOnly && monitor->classGraphLive) {
        const bool sameLayout = state.containmentLayout.size() == layout.boxes.size() &&
            std::equal(layout.boxes.begin(), layout.boxes.end(), state.containmentLayout.begin(), [](const auto& a, const auto& b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; });
        if (!sameLayout || state.containmentRevision != monitor->classGraphRevision || state.containmentFramework != state.showFramework || state.containmentPid != monitor->pid) {
            state.containmentLayout = layout.boxes;
            state.containmentRevision = monitor->classGraphRevision;
            state.containmentPid = monitor->pid;
            state.containmentFramework = state.showFramework;
            state.containmentPaths.clear();
            for (const auto& edge : graph.contains)
                state.containmentPaths.push_back(routeContainmentPath(layout.boxes, mapping[edge.from], mapping[edge.to], edge.port, edge.ports));
        }
        const auto color = ImGui::GetColorU32(theme().palette.accent2);
        for (size_t i = 0; i < graph.contains.size(); ++i) {
            const auto& edge = graph.contains[i];
            const auto& path = state.containmentPaths[i];
            if (path.empty()) continue;
            const auto b = position(path.back().first, path.back().second);
            bool hit = false;
            for (size_t j = 1; j < path.size(); ++j) {
                const auto a = position(path[j - 1].first, path[j - 1].second);
                const auto end = position(path[j].first, path[j].second);
                draw->AddLine(a, end, color, 2);
                const auto closest = ImLineClosestPoint(a, end, mouse);
                const float dx = closest.x - mouse.x, dy = closest.y - mouse.y;
                hit |= dx*dx + dy*dy <= 25;
            }
            const float arrow = 5 * state.zoom;
            draw->AddTriangleFilled(b, ImVec2(b.x - arrow, b.y - arrow), ImVec2(b.x + arrow, b.y - arrow), color);
            const auto& label = edge.label;
            const auto& target = layout.boxes[mapping[edge.to]];
            // Match graph text zoom and fit within this port's lane. Labels on
            // distinct incoming edges cannot overlap, even at compact widths.
            const float pitch = target.w / (edge.ports + 1);
            const float font = canvasFont(std::min(ImGui::GetFontSize(),
                (pitch - 8) * ImGui::GetFontSize() / ImGui::CalcTextSize(label.c_str()).x) * state.zoom);
            if (font >= kMinTextPx) {
                titleLayers.SetCurrentChannel(draw, 1);
                const ImVec2 labelAt(b.x + 4 * state.zoom, b.y - 8 * state.zoom - font);
                const auto labelSize = ImGui::GetFont()->CalcTextSizeA(font, FLT_MAX, 0, label.c_str());
                draw->AddRectFilled(ImVec2(labelAt.x - 1, labelAt.y), ImVec2(labelAt.x + labelSize.x + 1, labelAt.y + labelSize.y), ImGui::GetColorU32(theme().palette.card));
                draw->AddText(ImGui::GetFont(), font, labelAt, color, label.c_str());
                titleLayers.SetCurrentChannel(draw, 0);
                hit |= mouse.x >= labelAt.x && mouse.x <= labelAt.x + labelSize.x && mouse.y >= labelAt.y && mouse.y <= labelAt.y + labelSize.y;
            }
            // Lines are hit-tested above; anchor the themed tip on a small rect at the mouse.
            if (canvasHover && hovered < 0 && hit)
                tooltipForRect("contains:" + edge.tooltip, ImVec2(mouse.x - 5, mouse.y - 5), ImVec2(mouse.x + 5, mouse.y + 5), edge.tooltip);
        }
    }
    for (int i = 0; i < (int)boxes.size(); ++i) {
        if (!visible[i]) continue;
        const auto& box = boxes[i];
        const auto& rect = layout.boxes[i];
        const auto a = position(rect.x, rect.y);
        const auto b = position(rect.x + rect.w, rect.y + rect.h);
        const float opacity = liveAlpha * (focus >= 0 && !lit.count(i) ? .35f : 1.0f);
        if (!box.framework) draw->AddRectFilled(a, b, ImGui::GetColorU32(faded(theme().palette.card, opacity)), corner(6) * state.zoom);
        if (box.ms && monitor->frameFps()) {
            const double pct = *box.ms * *monitor->frameFps() / 10;
            auto color = pct >= 25 ? theme().palette.failure : pct >= 10 ? theme().palette.warning : theme().palette.accent;
            draw->AddRectFilled(a, b, ImGui::GetColorU32(faded(color, opacity * (pct >= 10 ? .35f : .15f))), corner(6) * state.zoom);
        }
        const ImU32 border = ImGui::GetColorU32(faded(box.framework ? theme().palette.cardBorder : theme().palette.accent, opacity));
        if (box.dashed) {
            dashedLine(draw, a, ImVec2(b.x, a.y), border);
            dashedLine(draw, ImVec2(b.x, a.y), b, border);
            dashedLine(draw, b, ImVec2(a.x, b.y), border);
            dashedLine(draw, ImVec2(a.x, b.y), a, border);
        } else draw->AddRect(a, b, border, corner(6) * state.zoom);
        const ImVec2 stripA(a.x + 6 * state.zoom, b.y - 8 * state.zoom);
        const ImVec2 stripB(b.x - 6 * state.zoom, b.y - 2 * state.zoom);
        const float gap = state.zoom;
        const float slotWidth = (stripB.x - stripA.x - gap * (lifecycleCount - 1)) / static_cast<float>(lifecycleCount);
        if (showLifecycle && 6 * state.zoom >= 3) for (size_t slot = 0; slot < lifecycleCount; ++slot) {
            const auto& weight = box.weights[slot];
            const ImVec2 start(stripA.x + slot * (slotWidth + gap), stripA.y);
            const ImVec2 end(start.x + slotWidth, stripB.y);
            const float rounding = 3 * state.zoom;
            const float baseAlpha = lifecycleDeclarationAlpha(!box.declared[slot].empty(),
                box.framework || box.common, theme().palette.light);
            if (baseAlpha > 0)
                draw->AddRectFilled(start, end, ImGui::GetColorU32(faded(lifecycleColor(slot), opacity * baseAlpha)), rounding);
            if (weight.available && weight.share > 0) {
                const float width = lifecycleFillWidth(weight.share, slotWidth, state.zoom);
                draw->AddRectFilled(start, ImVec2(start.x + width, end.y), ImGui::GetColorU32(faded(lifecycleColor(slot), opacity)), rounding);
            }
        }
        // Names stay readable at any zoom: below kMinTextPx the size is floored and the
        // name elides to the box width instead of disappearing.
        const float font = (std::max)(kMinTextPx, canvasFont(ImGui::GetFontSize() * state.zoom));
        const float y = a.y + (textBand * state.zoom - font) * .5f;
        const bool textVisible = onCanvas(ImVec2(a.x, y), ImVec2(b.x, y + font));
        if (textVisible) {
            std::string badge = boxBadge(box, classes, profileCurrent);
            float badgeWidth = measure(font, badge.c_str());
            const float availableName = (rect.w - (box.area >= 0 ? 34 : 20)) * state.zoom;
            std::string name = box.name;
            // The name wins over the badge: drop badge parts from the front (type, shared)
            // and keep the last one (area size) longest.
            while (!badge.empty() && measure(font, name.c_str()) + badgeWidth > availableName) {
                const auto split = badge.find(" · ");
                badge = split == std::string::npos ? std::string() : badge.substr(split + 4);
                badgeWidth = measure(font, badge.c_str());
            }
            const float nameRoom = availableName - badgeWidth;
            const bool fits = measure(font, name.c_str()) <= nameRoom;
            while (!fits && !name.empty() && measure(font, (name + "…").c_str()) > nameRoom) {
                size_t end = name.size() - 1;
                while (end > 0 && (static_cast<unsigned char>(name[end]) & 0xc0) == 0x80) --end;
                name.resize(end);
            }
            const bool elided = name != box.name;
            if (elided) name += "…";
            draw->AddText(ImGui::GetFont(), font, ImVec2(a.x + (box.area >= 0 ? 24 : 10) * state.zoom, y), ImGui::GetColorU32(faded(box.framework ? theme().palette.textDim : theme().palette.text, opacity)), name.c_str());
            if (!badge.empty()) draw->AddText(ImGui::GetFont(), font, ImVec2(b.x - badgeWidth - 8 * state.zoom, y), ImGui::GetColorU32(faded(theme().palette.textDim, opacity)), badge.c_str());
        }
        if (box.area >= 0) {
            // Drawn triangle: the Hub font has no arrow glyphs.
            const ImU32 chevronColor = ImGui::GetColorU32(faded(theme().palette.textDim, opacity));
            const ImVec2 c(a.x + 13 * state.zoom, (a.y + b.y) * .5f); // Box centre, with or without the strip row.
            const float r = 4 * state.zoom;
            if (r * 2 >= 2 && !collapsed[box.area]) draw->AddTriangleFilled(ImVec2(c.x - r, c.y - r * .6f), ImVec2(c.x + r, c.y - r * .6f), ImVec2(c.x, c.y + r * .7f), chevronColor);
            else if (r * 2 >= 2) draw->AddTriangleFilled(ImVec2(c.x - r * .6f, c.y - r), ImVec2(c.x - r * .6f, c.y + r), ImVec2(c.x + r * .7f, c.y), chevronColor);
        }
    }
    titleLayers.Merge(draw);
    if (classes && !monitor->classGraphLive) draw->AddText(ImGui::GetFont(), ImGui::GetFontSize() * theme().shape.captionScale, ImVec2(origin.x + 8, origin.y + 8), ImGui::GetColorU32(theme().palette.textDim), text("structure.last_run"));
    if (hovered >= 0) {
        const auto& box = boxes[hovered];
        const auto& rect = layout.boxes[hovered];
        std::string tip = box.full;
        if (classes && box.instances > 0) tip += "  ×" + std::to_string(box.instances);
        if (box.files.empty() && !box.path.empty()) tip += "\n" + box.path;
        for (const auto& file : box.files) tip += "\n" + file;
        if (box.common) tip += "\n" + box.sharedReason;
        if (!box.sharedIncludes.empty()) tip += "\n" + box.sharedIncludes;
        const std::string declarationNote = showLifecycle ? "Declared = found in the source scan; may not be called." : "";
        if (showLifecycle) {
            for (size_t slot = 0; slot < lifecycleCount; ++slot) {
                const auto& weight = box.weights[slot];
                const bool declared = !box.declared[slot].empty();
                if (weight.available && weight.share > 0) {
                    char timing[128];
                    std::string phase = lifecycleNames[slot];
                    std::transform(phase.begin(), phase.end(), phase.begin(), [](unsigned char c) { return std::tolower(c); });
                    snprintf(timing, sizeof(timing), "\n%s   %.1f%% of %s time", lifecycleNames[slot], weight.share * 100, phase.c_str());
                    tip += timing;
                    if (!declared) tip += " (measured through calls)";
                    const auto ms = monitor ? profileMilliseconds(weight.samples, monitor->profile.sampleHz,
                        monitor->profile.seconds, monitor->frameFps()) : std::nullopt;
                    if (ms) {
                        snprintf(timing, sizeof(timing), " · %.2f ms/frame", *ms);
                        tip += timing;
                    }
                } else if (declared) {
                    tip += "\n" + std::string(lifecycleNames[slot]) + (slot >= lifecycleAudio ? "  declared (no phase timing)" : "  declared");
                }
            }
            tip += "\n" + declarationNote;
            if (!monitor || !monitor->profile.running.value_or(false)) tip += "\nStart the profiler for timing.";
        }
        tooltipForRect((classes ? "class:" : "file:") + box.full, position(rect.x, rect.y),
            position(rect.x + rect.w, rect.y + rect.h), tip, declarationNote);
    }
    ImGui::EndChild();
}
}
