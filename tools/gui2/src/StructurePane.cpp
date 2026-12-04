#include "StructurePane.h"
#include <TrussC.h>
#include <tcxImGui.h>
#include "PaneWidgets.h"
#include "Buttons.h"
#include "../../src/GraphLayout.h"
#include <imgui/imgui_internal.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <cstdio>

namespace gui2 {
namespace {
constexpr float kMinZoom = 0.05f;
constexpr float kMinTextPx = 3.0f;
float canvasFont(float px) { return std::round(px * 2.0f) * 0.5f; }
struct Box {
    std::string name, full, path, badge, group;
    bool framework = false, dashed = false, folder = false;
    int instances = -1;
    bool common = false, unreached = false;
    int includers = 0;
    std::string sharedReason;
    int area = -1;
    std::optional<double> ms;
    std::vector<std::string> methods, methodFullNames, members;
    std::string instance;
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
    const projectOps::IncludeGraph& files, bool hasBuild,
    const std::function<void(const std::string&)>& openFile,
    const std::function<void(const std::string&)>& showProfiler) {
    using namespace projectOps;
    if (!state.initialized) {
        state.view = (!monitor || monitor->state == MonitorSnapshot::State::Exited) && hasBuild ? 1 : 0;
        state.initialized = true;
    }
    const int previous = state.view;
    const char* views[] = {"structure.classes", "structure.files"};
    segmented(views, 2, state.view);
    if (previous != state.view) { state.fit = true; state.selected.clear(); }
    const bool classes = state.view == 0;
    const auto graph = monitor ? parseClassGraph(monitor->classGraphReply, {state.showFramework}) : ClassGraph{};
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
        const bool all = !graph.nodes.empty() && std::all_of(graph.nodes.begin(), graph.nodes.end(), [&](const auto& node) { return state.expandedClasses.count(node.type); });
        if (button(all ? "structure.collapse_all" : "structure.expand_all")) {
            if (all) state.expandedClasses.clear();
            else for (const auto& node : graph.nodes) state.expandedClasses.insert(node.type);
            state.fit = true;
        }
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
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * .9f);
    const float fitWidth = ImGui::CalcTextSize(text("structure.fit")).x + ImGui::GetStyle().FramePadding.x * 2 + 2;
    ImGui::PopFont();
    ImGui::SameLine((std::max)(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - fitWidth));
    if (button("structure.fit")) { state.fit = true; state.fitAll = true; }
    const bool inheritance = monitor && graph.inheritanceAvailable;
    ImGui::TextDisabled("%s", text(classes ? (monitor && !inheritance && monitor->classGraphRevision ? "structure.inheritance" : "structure.class_caption") : "structure.file_caption"));
    std::vector<int> ownerFrame(files.boxes.size(), -1);
    std::vector<bool> collapsed(ownership.frames.size(), false);
    for (int i = 0; i < static_cast<int>(ownership.frames.size()); ++i) {
        const int owner = ownership.frames[i].owner;
        ownerFrame[owner] = i;
        collapsed[i] = state.collapsedFileAreas.count(files.boxes[owner].relPath) > 0;
    }
    if (!ownership.frames.empty()) {
        ImGui::SameLine(0, 0);
        ImGui::TextDisabled(" · %d %s", static_cast<int>(ownership.frames.size()), text(ownership.frames.size() == 1 ? "structure.area" : "structure.areas"));
    }
    const auto shortcuts = classes ? std::vector<bool>{} : shortcutFileEdges(files, common);
    const int shortcutCount = state.allLinks ? 0 : static_cast<int>(std::count(shortcuts.begin(), shortcuts.end(), true));
    const int commonCount = static_cast<int>(std::count(common.begin(), common.end(), true));
    if (commonCount > 0) {
        ImGui::SameLine(0, 0);
        ImGui::TextDisabled(" · %d %s", commonCount, text(commonCount == 1 ? "structure.shared_file" : "structure.shared_files"));
    }
    if (shortcutCount > 0) {
        ImGui::SameLine(0, 0);
        ImGui::TextDisabled(" · %d %s", shortcutCount, text(shortcutCount == 1 ? "structure.shortcut_link" : "structure.shortcut_links"));
    }
    if (!classes && files.possiblyStale) {
        ImGui::SameLine(0, 0);
        ImGui::TextColored(theme().palette.warningText, "%s", text("structure.stale"));
    }
    if (!classes && files.unresolvedIncludes > 0) {
        ImGui::SameLine(0, 0);
        ImGui::TextDisabled(text(files.unresolvedIncludes == 1 ? "structure.unresolved_one" : "structure.unresolved"), files.unresolvedIncludes);
    }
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
    const ImVec2 captionEnd(ImGui::GetItemRectMax().x, ImGui::GetItemRectMin().y);
    auto* captionDraw = ImGui::GetWindowDrawList();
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
    std::vector<Box> original;
    std::vector<std::pair<int, int>> originalEdges;
    std::vector<bool> conditions;
    if (classes) {
        for (const auto& node : graph.nodes) {
            Box b;
            b.name = node.displayName;
            b.full = node.type;
            b.framework = node.framework;
            b.instances = node.instances;
            b.dashed = !node.framework && node.instances == 0;
            if (monitor->profile.running.value_or(false)) {
                for (const auto& row : monitor->profile.classes) if (row.type == node.type && row.self) {
                    const double samples = (std::max)(0.0, *row.self - row.byPhase[5].value_or(0));
                    b.ms = profileMilliseconds(samples, monitor->profile.sampleHz, monitor->profile.seconds, monitor->averageFps);
                    break;
                }
            }
            if (state.expandedClasses.count(node.type)) {
                std::vector<std::pair<double, std::string>> methods;
                for (const auto& row : monitor->profile.functions) {
                    std::string name;
                    if (!classMethodName(node.type, row.name, name)) continue;
                    std::string line = name;
                    if (monitor->profile.running.value_or(false)) {
                        auto total = profileMilliseconds(row.total.value_or(0), monitor->profile.sampleHz, monitor->profile.seconds, monitor->averageFps);
                        auto self = profileMilliseconds(row.self.value_or(0), monitor->profile.sampleHz, monitor->profile.seconds, monitor->averageFps);
                        if (total && self) {
                            char value[80];
                            snprintf(value, sizeof(value), "  %.2f / %.2f ms", *total, *self);
                            line += value;
                        }
                    }
                    methods.emplace_back(row.total.value_or(0), line);
                }
                std::sort(methods.begin(), methods.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
                std::map<std::string, size_t> methodCounts;
                for (const auto& method : methods) {
                    const auto timing = method.second.find("  ");
                    const std::string fullName = method.second.substr(0, timing);
                    std::string name = shortFunctionName(fullName);
                    const size_t count = ++methodCounts[name];
                    if (count > 1) name += " #" + std::to_string(count);
                    if (timing != std::string::npos) name += method.second.substr(timing);
                    b.methods.push_back(name);
                    b.methodFullNames.push_back(fullName);
                }
                if (b.methods.empty()) b.methods.push_back(monitor->profileRevision ? "No methods ran" : "Profile to see methods that ran");
                const auto own = ownClassMembers(monitor->classMembers, graph, node.type);
                auto instance = monitor->classMembers.types.find(node.type);
                if (instance != monitor->classMembers.types.end()) b.instance = "#" + std::to_string(instance->second.id);
                for (auto it = own.begin(); it != own.end(); ++it) {
                    std::function<std::string(const nlohmann::json&)> format = [&](const nlohmann::json& value) -> std::string {
                        // Integers stay integers; floats get 2 decimals.
                        if (value.is_number_integer()) return value.dump();
                        if (value.is_number()) { char text[64]; snprintf(text, sizeof(text), "%.2f", value.get<double>()); return text; }
                        if (value.is_array()) {
                            std::string text = "[";
                            for (const auto& item : value) { if (text.size() > 1) text += ", "; text += format(item); }
                            return text + "]";
                        }
                        return value.dump();
                    };
                    b.members.push_back(it.key() + " = " + format(it.value()));
                }
                if (b.members.empty()) b.members.push_back("No reflected members (TC_REFLECT)");
            }
            original.push_back(b);
        }
        if (inheritance) originalEdges = graph.edges;
        conditions.resize(originalEdges.size(), false);
    } else {
        for (size_t index = 0; index < files.boxes.size(); ++index) {
            const auto& node = files.boxes[index];
            Box b;
            b.name = node.name;
            b.full = node.name;
            b.path = node.relPath;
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
            b.badge = fileBoxBadge(node);
            std::set<int> sharedIncludees;
            for (const auto& edge : files.edges) if (edge.from == static_cast<int>(index) && edge.to >= 0 && edge.to < static_cast<int>(crossArea.size()) && !crossArea[edge.to].empty()) sharedIncludees.insert(edge.to);
            if (!sharedIncludees.empty()) {
                char badge[64];
                snprintf(badge, sizeof(badge), text("structure.shared_badge"), static_cast<int>(sharedIncludees.size()));
                b.badge += " · " + std::string(badge);
            }
            if (b.area >= 0 && collapsed[b.area]) b.badge += " · +" + std::to_string(ownership.frames[b.area].members.size() - 1);
            if (b.common) b.badge += " · " + std::to_string(b.includers);
            original.push_back(b);
        }
        for (const auto& e : files.edges) { originalEdges.emplace_back(e.from, e.to); conditions.push_back(e.conditional); }
    }
    // Fold large groups without changing the underlying graph or its selection.
    std::map<int, std::string> folded;
    std::map<std::string, std::vector<int>> groups;
    if (classes) {
        std::vector<std::vector<int>> children(original.size());
        std::vector<int> parents(original.size());
        for (const auto& e : originalEdges) if (e.first >= 0 && e.second >= 0 && e.first < (int)original.size() && e.second < (int)original.size()) { children[e.first].push_back(e.second); ++parents[e.second]; }
        for (int i = 0; i < (int)original.size(); ++i) {
            std::vector<int> leaves;
            for (int child : children[i]) if (children[child].empty() && parents[child] == 1) leaves.push_back(child);
            std::sort(leaves.begin(), leaves.end(), [&](int a, int b) { return original[a].instances != original[b].instances ? original[a].instances > original[b].instances : original[a].full < original[b].full; });
            const std::string key = "class:" + original[i].full;
            if (leaves.size() > 8) for (size_t j = 8; j < leaves.size(); ++j) groups[key].push_back(leaves[j]);
        }
    }
    for (const auto& group : groups) if (!state.expanded.count(group.first)) for (int i : group.second) folded[i] = group.first;
    std::vector<Box> boxes;
    std::vector<int> mapping(original.size(), -1);
    std::map<std::string, int> groupIndex;
    for (int i = 0; i < (int)original.size(); ++i) {
        auto found = folded.find(i);
        if (found == folded.end()) { mapping[i] = (int)boxes.size(); boxes.push_back(original[i]); continue; }
        const auto& key = found->second;
        if (!groupIndex.count(key)) {
            Box b;
            b.folder = true;
            b.group = key;
            b.name = classes ? "+" + std::to_string(groups[key].size()) + text("structure.more") : key.substr(7) + "/";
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
    std::vector<Size> sizes;
    for (const auto& b : boxes) {
        const std::string number = boxBadge(b, classes, profileCurrent);
        float width = ImGui::CalcTextSize(b.name.c_str()).x + ImGui::CalcTextSize(number.c_str()).x + ((classes && !b.folder) || b.area >= 0 ? 42 : 28);
        float height = 28;
        // Size never depends on zoom: a zoom-dependent size feeds back into fit and oscillates.
        if (classes && !b.folder && state.expandedClasses.count(b.full)) {
            const float row = ImGui::GetFontSize() + 4;
            for (const auto& line : b.methods) width = (std::max)(width, ImGui::CalcTextSize(line.c_str()).x + 20);
            for (const auto& line : b.members) width = (std::max)(width, ImGui::CalcTextSize(line.c_str()).x + 20);
            auto count = [&](const auto& lines, const std::string& section) { return state.expandedSections.count(b.full + section) ? lines.size() : (std::min)(size_t(12), lines.size()) + (lines.size() > 12 ? 1 : 0); };
            height += row * (2 + count(b.methods, "methods") + count(b.members, "members")) + 8;
            width = (std::max)(160.0f, (std::min)(300.0f, width));
        } else {
            const float cap = !classes && b.area >= 0 && collapsed[b.area] ? 260.0f : 220.0f;
            width = (std::max)(72.0f, (std::min)(cap, width));
        }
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
    GraphLayout layout;
    FileAreaLayout areas;
    std::vector<bool> visible(boxes.size(), true);
    if (classes) {
        const auto graphLayout = layoutLayered(graphSizes, graphEdges, 44, 12);
        layout.size = graphLayout.size;
        layout.boxes.resize(boxes.size());
        for (size_t i = 0; i < graphBoxes.size(); ++i) layout.boxes[graphBoxes[i]] = graphLayout.boxes[i];
    } else {
        std::vector<std::pair<int, int>> areaEdges;
        for (size_t i = 0; i < edges.size(); ++i) if (!hiddenShortcuts[i]) areaEdges.push_back(edges[i]);
        std::vector<std::pair<int, int>> headerEdges;
        for (const auto& edge : files.edges) if (edge.fromHeader) headerEdges.emplace_back(edge.from, edge.to);
        areas = layoutFileAreas(sizes, areaEdges, ownership, common, collapsed, ImGui::GetFontSize() * theme().shape.captionScale, headerEdges);
        layout = areas.graph;
        if (!areas.cycles.empty()) {
            const std::string cycleCaption = " · " + std::to_string(areas.cycles.size()) + " " + text(areas.cycles.size() == 1 ? "structure.cycle" : "structure.cycles");
            captionDraw->AddText(captionEnd, ImGui::GetColorU32(theme().palette.textDim), cycleCaption.c_str());
        }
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
    const float shelfY = layout.size.h + (graphBoxes.empty() ? 0 : 44);
    float shelfX = ImGui::CalcTextSize(shelfCaption.c_str()).x + 16;
    for (int i = 0; i < static_cast<int>(boxes.size()); ++i) {
        if (!boxes[i].common) continue;
        layout.boxes[i] = {shelfX, shelfY, sizes[i].w, sizes[i].h};
        shelfX += sizes[i].w + 12;
    }
    if (commonCount) {
        layout.size.w = (std::max)(layout.size.w, shelfX - 12);
        layout.size.h = shelfY + 28;
    }
    const int unreachedCount = static_cast<int>(std::count(ownership.unreached.begin(), ownership.unreached.end(), true));
    snprintf(caption, sizeof(caption), text(unreachedCount == 1 ? "structure.unreached_file" : "structure.unreached_files"), unreachedCount);
    const std::string unreachedCaption = caption;
    const float unreachedY = layout.size.h + (layout.size.h > 0 ? 44 : 0);
    float unreachedX = ImGui::CalcTextSize(unreachedCaption.c_str()).x + 16;
    for (int i = 0; i < static_cast<int>(boxes.size()); ++i) {
        if (!boxes[i].unreached) continue;
        layout.boxes[i] = {unreachedX, unreachedY, sizes[i].w, sizes[i].h};
        unreachedX += sizes[i].w + 12;
    }
    if (unreachedCount) {
        layout.size.w = (std::max)(layout.size.w, unreachedX - 12);
        layout.size.h = unreachedY + 28;
    }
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
    ImGui::InvisibleButton("##canvas-input", available, ImGuiButtonFlags_MouseButtonLeft);
    const bool canvasHover = ImGui::IsItemHovered();
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    if (canvasHover && ImGui::GetIO().MouseWheel != 0) {
        const float old = state.zoom;
        state.zoom = (std::max)(kMinZoom, (std::min)(2.0f, old * std::pow(1.1f, ImGui::GetIO().MouseWheel)));
        state.autoFit = false;
        state.x = mouse.x - origin.x - (mouse.x - origin.x - state.x) * state.zoom / old;
        state.y = mouse.y - origin.y - (mouse.y - origin.y - state.y) * state.zoom / old;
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
    if (canvasHover && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && hovered < 0) { state.fit = true; state.fitAll = true; }
    else if (canvasHover && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (hovered < 0) state.selected.clear();
        else if (boxes[hovered].folder) { state.expanded.insert(boxes[hovered].group); state.fit = true; }
        else {
            const auto& rect = layout.boxes[hovered];
            const auto top = position(rect.x, rect.y);
            bool toggledArea = false;
            if (!classes && boxes[hovered].area >= 0 && mouse.x < top.x + 25 * state.zoom) {
                const auto& path = boxes[hovered].path;
                if (!state.collapsedFileAreas.erase(path)) state.collapsedFileAreas.insert(path);
                state.fit = true;
                toggledArea = true;
            }
            if (classes && mouse.x < top.x + 25 * state.zoom && mouse.y < top.y + 28 * state.zoom) {
                const auto& name = boxes[hovered].full;
                if (!state.expandedClasses.erase(name)) state.expandedClasses.insert(name);
            } else if (!toggledArea) state.selected = boxes[hovered].full;
            if (!classes && !toggledArea && !boxes[hovered].framework && !boxes[hovered].path.empty()) openFile(boxes[hovered].path);
        }
    }
    int focus = -1;
    for (int i = 0; i < (int)boxes.size(); ++i) if (visible[i] && boxes[i].full == state.selected) focus = i;
    if (!classes && focus < 0) {
        for (int i = 0; i < static_cast<int>(boxes.size()); ++i) if (boxes[i].full == state.selected) focus = areas.representative[i];
    }
    if (focus < 0) focus = hovered;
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
            const auto a = position(rect.x, rect.y);
            const auto b = position(rect.x + rect.w, rect.y + rect.h);
            const auto& palette = theme().palette;
            const float opacity = focus >= 0 ? .35f : 1.0f;
            draw->AddRectFilled(a, b, ImGui::GetColorU32(palette.card), 8 * state.zoom);
            if (depth == 0) draw->AddRectFilled(a, b, ImGui::GetColorU32(faded(palette.accent, .04f * opacity)), 8 * state.zoom);
            draw->AddRect(a, b, ImGui::GetColorU32(faded(hoveredFrame == i ? palette.accent : palette.divider, opacity)), 8 * state.zoom);
            titleLayers.SetCurrentChannel(draw, 1);
            const auto& owner = boxes[ownership.frames[i].owner];
            const std::string title = owner.name + text("structure.only") + std::to_string(ownership.frames[i].members.size()) + " " + text(ownership.frames[i].members.size() == 1 ? "structure.file" : "structure.files_count");
            const float height = canvasFont(ImGui::GetFontSize() * theme().shape.captionScale * state.zoom);
            const auto titlePos = position(rect.x + 10, rect.y);
            const ImVec2 textPos(titlePos.x, titlePos.y - height * .5f);
            if (height >= kMinTextPx && onCanvas(ImVec2(a.x, textPos.y), ImVec2(b.x, textPos.y + height))) {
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
        if (!conditional[i]) draw->AddBezierCubic(a, ImVec2(a.x, mid), ImVec2(b.x, mid), b, color, 1);
        else {
            ImVec2 last = a;
            for (int j = 1; j <= 24; ++j) {
                const float t = j / 24.0f, u = 1 - t;
                ImVec2 p(u*u*u*a.x + 3*u*u*t*a.x + 3*u*t*t*b.x + t*t*t*b.x, u*u*u*a.y + 3*u*u*t*mid + 3*u*t*t*mid + t*t*t*b.y);
                if (j % 2) draw->AddLine(last, p, color);
                last = p;
            }
        }
    }
    for (int i = 0; i < (int)boxes.size(); ++i) {
        if (!visible[i]) continue;
        const auto& box = boxes[i];
        const auto& rect = layout.boxes[i];
        const auto a = position(rect.x, rect.y);
        const auto b = position(rect.x + rect.w, rect.y + rect.h);
        const float opacity = liveAlpha * (focus >= 0 && !lit.count(i) ? .35f : 1.0f);
        if (!box.framework) draw->AddRectFilled(a, b, ImGui::GetColorU32(faded(theme().palette.card, opacity)), 6 * state.zoom);
        if (box.ms && monitor->averageFps) {
            const double pct = *box.ms * *monitor->averageFps / 10;
            auto color = pct >= 25 ? theme().palette.failure : pct >= 10 ? theme().palette.warning : theme().palette.accent;
            draw->AddRectFilled(a, b, ImGui::GetColorU32(faded(color, opacity * (pct >= 10 ? .35f : .15f))), 6 * state.zoom);
        }
        const ImU32 border = ImGui::GetColorU32(faded(box.framework ? theme().palette.cardBorder : theme().palette.accent, opacity));
        if (box.dashed) {
            dashedLine(draw, a, ImVec2(b.x, a.y), border);
            dashedLine(draw, ImVec2(b.x, a.y), b, border);
            dashedLine(draw, b, ImVec2(a.x, b.y), border);
            dashedLine(draw, ImVec2(a.x, b.y), a, border);
        } else draw->AddRect(a, b, border, 6 * state.zoom);
        const float font = canvasFont(ImGui::GetFontSize() * state.zoom);
        const float y = a.y + (28 * state.zoom - font) * .5f;
        const bool textVisible = font >= kMinTextPx && onCanvas(ImVec2(a.x, y), ImVec2(b.x, y + font));
        bool elided = false;
        if (textVisible) {
            std::string badge = boxBadge(box, classes, profileCurrent);
            float badgeWidth = measure(font, badge.c_str());
            const float availableName = (rect.w - ((classes && !box.folder) || box.area >= 0 ? 34 : 20)) * state.zoom;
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
            elided = name != box.name;
            if (elided) name += "…";
            draw->AddText(ImGui::GetFont(), font, ImVec2(a.x + ((classes && !box.folder) || box.area >= 0 ? 24 : 10) * state.zoom, y), ImGui::GetColorU32(faded(box.framework ? theme().palette.textDim : theme().palette.text, opacity)), name.c_str());
            if (!badge.empty()) draw->AddText(ImGui::GetFont(), font, ImVec2(b.x - badgeWidth - 8 * state.zoom, y), ImGui::GetColorU32(faded(theme().palette.textDim, opacity)), badge.c_str());
        }
        if (classes && hovered == i && (elided || !textVisible) && (!textVisible || mouse.y < a.y + 28 * state.zoom)) {
            tooltipForRect("class:" + box.full, a, !textVisible ? b : ImVec2(b.x, a.y + 28 * state.zoom), box.full);
        }
        if ((classes && !box.folder) || box.area >= 0) {
            // Drawn triangle: the Hub font has no arrow glyphs.
            const ImU32 chevronColor = ImGui::GetColorU32(faded(theme().palette.textDim, opacity));
            const ImVec2 c(a.x + 13 * state.zoom, a.y + 14 * state.zoom);
            const float r = 4 * state.zoom;
            if (r * 2 >= 2 && (classes ? state.expandedClasses.count(box.full) > 0 : !collapsed[box.area])) draw->AddTriangleFilled(ImVec2(c.x - r, c.y - r * .6f), ImVec2(c.x + r, c.y - r * .6f), ImVec2(c.x, c.y + r * .7f), chevronColor);
            else if (r * 2 >= 2) draw->AddTriangleFilled(ImVec2(c.x - r * .6f, c.y - r), ImVec2(c.x - r * .6f, c.y + r), ImVec2(c.x + r * .7f, c.y), chevronColor);
            if (classes && state.expandedClasses.count(box.full) && font >= kMinTextPx) {
                const float row = (ImGui::GetFontSize() + 4) * state.zoom;
                float lineY = a.y + 30 * state.zoom;
                auto section = [&](const char* caption, const std::vector<std::string>& lines) {
                    if (onCanvas(ImVec2(a.x, lineY), ImVec2(b.x, lineY + font))) draw->AddText(ImGui::GetFont(), font, ImVec2(a.x + 10 * state.zoom, lineY), ImGui::GetColorU32(faded(theme().palette.textDim, opacity)), caption);
                    lineY += row;
                    const std::string key = box.full + caption;
                    const size_t count = state.expandedSections.count(key) ? lines.size() : (std::min)(size_t(12), lines.size());
                    for (size_t n = 0; n < count; ++n) {
                        if (!onCanvas(ImVec2(a.x, lineY), ImVec2(b.x, lineY + font))) { lineY += row; continue; }
                        std::string line = lines[n];
                        const auto timing = std::string(caption) == "methods" ? line.find("  ") : std::string::npos;
                        const std::string values = timing == std::string::npos ? "" : line.substr(timing + 2);
                        if (timing != std::string::npos) line.resize(timing);
                        const float room = (rect.w - 20) * state.zoom - (values.empty() ? 0 : measure(font, values.c_str()) + 8 * state.zoom);
                        const std::string originalLine = line;
                        while (!line.empty() && measure(font, line.c_str()) > room && measure(font, (line + "…").c_str()) > room) {
                            size_t end = line.size() - 1;
                            while (end > 0 && (static_cast<unsigned char>(line[end]) & 0xc0) == 0x80) --end;
                            line.resize(end);
                        }
                        if (line != originalLine) line += "…";
                        const bool placeholder = lines[n] == "No methods ran" || lines[n] == "Profile to see methods that ran" || lines[n] == "No reflected members (TC_REFLECT)";
                        draw->AddText(ImGui::GetFont(), font, ImVec2(a.x + 10 * state.zoom, lineY), ImGui::GetColorU32(faded(placeholder ? theme().palette.textDim : theme().palette.text, opacity)), line.c_str());
                        if (!values.empty()) {
                            const auto separator = values.find(" / ");
                            const std::string total = values.substr(0, separator);
                            const std::string self = separator == std::string::npos ? "" : values.substr(separator);
                            const float x = b.x - measure(font, values.c_str()) - 10 * state.zoom;
                            draw->AddText(ImGui::GetFont(), font, ImVec2(x, lineY), ImGui::GetColorU32(faded(theme().palette.text, opacity)), total.c_str());
                            draw->AddText(ImGui::GetFont(), font, ImVec2(x + measure(font, total.c_str()), lineY), ImGui::GetColorU32(faded(theme().palette.textDim, opacity)), self.c_str());
                        }
                        if (canvasHover && line != originalLine && mouse.x >= a.x && mouse.x <= b.x && mouse.y >= lineY && mouse.y < lineY + row) {
                            tooltipForRect(std::string(caption) + ":" + box.full + ":" + std::to_string(n), ImVec2(a.x, lineY), ImVec2(b.x, lineY + row), std::string(caption) == "methods" && n < box.methodFullNames.size() ? box.methodFullNames[n] : lines[n]);
                        }
                        lineY += row;
                    }
                    if (count < lines.size()) {
                        const std::string more = "+" + std::to_string(lines.size() - (std::min)(size_t(12), lines.size())) + text("structure.more");
                        if (onCanvas(ImVec2(a.x, lineY), ImVec2(b.x, lineY + font))) draw->AddText(ImGui::GetFont(), font, ImVec2(a.x + 10 * state.zoom, lineY), ImGui::GetColorU32(faded(theme().palette.textDim, opacity)), more.c_str());
                        if (canvasHover && mouse.x >= a.x && mouse.x <= b.x && mouse.y >= lineY && mouse.y < lineY + row && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) state.expandedSections.insert(key);
                        lineY += row;
                    }
                    lineY += 4 * state.zoom;
                };
                section("methods", box.methods);
                section("members", box.members);
            }
        }
    }
    titleLayers.Merge(draw);
    if (classes && !monitor->classGraphLive) draw->AddText(ImVec2(origin.x + 8, origin.y + 8), ImGui::GetColorU32(theme().palette.textDim), text("structure.last_run"));
    if (!classes && hovered >= 0) {
        const auto& box = boxes[hovered];
        const auto& rect = layout.boxes[hovered];
        std::string tip = box.full;
        if (!box.path.empty()) tip += "\n" + box.path;
        if (box.common) tip += "\n" + box.sharedReason;
        if (box.ms) {
            char timing[48];
            snprintf(timing, sizeof(timing), "\n%.2f ms/frame", *box.ms);
            tip += timing;
        }
        tooltipForRect("file:" + box.full, position(rect.x, rect.y), position(rect.x + rect.w, rect.y + rect.h), tip);
    }
    ImGui::EndChild();
}
}
