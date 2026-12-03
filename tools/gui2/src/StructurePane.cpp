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

namespace gui2 {
namespace {
struct Box {
    std::string name, full, path, badge, group;
    bool framework = false, dashed = false, folder = false;
    int instances = -1;
    std::optional<double> ms;
};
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
    // Right-aligned outlined pill, sized like the profiler's Reset.
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * .9f);
    const float fitWidth = ImGui::CalcTextSize(text("structure.fit")).x + ImGui::GetStyle().FramePadding.x * 2 + 2;
    ImGui::PopFont();
    ImGui::SameLine((std::max)(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - fitWidth));
    if (button("structure.fit")) { state.fit = true; state.fitAll = true; }
    const bool classes = state.view == 0;
    const bool inheritance = monitor && monitor->classGraph.inheritanceAvailable;
    ImGui::TextDisabled("%s", text(classes ? (monitor && !inheritance && monitor->classGraphRevision ? "structure.inheritance" : "structure.class_caption") : "structure.file_caption"));
    if (!classes && files.possiblyStale) {
        ImGui::SameLine(0, 0);
        ImGui::TextColored(theme().palette.warningText, "%s", text("structure.stale"));
    }
    if (!classes && files.unresolvedIncludes > 0) {
        ImGui::SameLine(0, 0);
        ImGui::TextDisabled(text("structure.unresolved"), files.unresolvedIncludes);
    }
    if (classes && !state.selected.empty() && monitor) {
        std::string chain = state.selected;
        auto current = std::find_if(monitor->classGraph.nodes.begin(), monitor->classGraph.nodes.end(), [&](const ClassNode& n) { return n.type == state.selected; });
        std::set<int> visited;
        if (current != monitor->classGraph.nodes.end()) {
            int index = static_cast<int>(current - monitor->classGraph.nodes.begin());
            chain = current->displayName;
            while (visited.insert(index).second) {
                auto edge = std::find_if(monitor->classGraph.edges.begin(), monitor->classGraph.edges.end(), [&](const auto& e) { return e.second == index && !visited.count(e.first); });
                if (edge == monitor->classGraph.edges.end()) break;
                index = edge->first;
                chain += " → " + monitor->classGraph.nodes[index].displayName;
            }
        }
        ImGui::TextUnformatted(chain.c_str());
        ImGui::SameLine();
        if (button("structure.show_profiler")) showProfiler(state.selected);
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
    std::vector<Box> original;
    std::vector<std::pair<int, int>> originalEdges;
    std::vector<bool> conditions;
    if (classes) {
        for (const auto& node : monitor->classGraph.nodes) {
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
            original.push_back(b);
        }
        if (inheritance) originalEdges = monitor->classGraph.edges;
        conditions.resize(originalEdges.size(), false);
    } else {
        for (const auto& node : files.boxes) {
            Box b;
            b.name = node.name;
            b.full = node.name;
            b.path = node.relPath;
            b.framework = node.framework;
            b.badge = node.hasHeader ? (node.hasSource ? "h|cpp" : "h") : (node.hasSource ? "cpp" : "");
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
            if (leaves.size() > 8 && !state.expanded.count(key)) for (size_t j = 8; j < leaves.size(); ++j) groups[key].push_back(leaves[j]);
        }
    } else if (original.size() > 40) {
        for (int i = 0; i < (int)original.size(); ++i) {
            const auto path = std::filesystem::path(original[i].path);
            auto it = path.begin();
            if (it == path.end() || *it != "src") continue;
            ++it;
            if (it == path.end()) continue;
            const std::string folder = it->string();
            ++it;
            if (it == path.end() || original[i].name == "tcApp" || original[i].name == "main") continue;
            const std::string key = "folder:" + folder;
            if (!state.expanded.count(key)) groups[key].push_back(i);
        }
    }
    for (const auto& group : groups) for (int i : group.second) folded[i] = group.first;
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
            b.name = classes ? "+" + std::to_string(groups[key].size()) + " more" : key.substr(7) + "/";
            b.full = b.name;
            groupIndex[key] = (int)boxes.size();
            boxes.push_back(b);
        }
        mapping[i] = groupIndex[key];
    }
    std::map<std::pair<int, int>, bool> merged;
    for (size_t i = 0; i < originalEdges.size(); ++i) {
        const auto e = originalEdges[i];
        if (e.first < 0 || e.second < 0 || e.first >= (int)mapping.size() || e.second >= (int)mapping.size()) continue;
        const auto key = std::make_pair(mapping[e.first], mapping[e.second]);
        if (key.first == key.second) continue;
        auto inserted = merged.emplace(key, conditions[i]);
        if (!inserted.second) inserted.first->second = inserted.first->second && conditions[i];
    }
    std::vector<std::pair<int, int>> edges;
    std::vector<bool> conditional;
    for (const auto& e : merged) { edges.push_back(e.first); conditional.push_back(e.second); }
    std::vector<Size> sizes;
    for (const auto& b : boxes) {
        char number[48] = {};
        if (b.ms) snprintf(number, sizeof(number), "%.2f ms", *b.ms);
        else if (classes && b.instances >= 0 && !(b.framework && b.instances == 0)) snprintf(number, sizeof(number), "×%d", b.instances);
        else if (!classes) snprintf(number, sizeof(number), "%s", b.badge.c_str());
        const float width = ImGui::CalcTextSize(b.name.c_str()).x + ImGui::CalcTextSize(number).x + 28;
        sizes.push_back({(std::max)(72.0f, (std::min)(220.0f, width)), 28, b.name});
    }
    const auto layout = layoutLayered(sizes, edges, 44, 12);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 available = ImGui::GetContentRegionAvail();
    if (std::abs(available.x - state.canvasWidth) > 1) {
        if (state.canvasWidth > 0) state.fit = true;
        state.canvasWidth = available.x;
    }
    if (state.fit && layout.size.w > 0) {
        const float widthZoom = (available.x - 24) / layout.size.w;
        const float heightZoom = layout.size.h > 0 ? (available.y - 24) / layout.size.h : 1.0f;
        state.zoom = (std::min)(1.0f, (std::max)(0.4f, state.fitAll ? (std::min)(widthZoom, heightZoom) : widthZoom));
        state.x = (std::max)(12.0f, (available.x - layout.size.w * state.zoom) * .5f);
        state.y = 12;
        state.fit = false;
        state.fitAll = false;
    }
    ImGui::InvisibleButton("##canvas-input", available, ImGuiButtonFlags_MouseButtonLeft);
    const bool canvasHover = ImGui::IsItemHovered();
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    if (canvasHover && ImGui::GetIO().MouseWheel != 0) {
        const float old = state.zoom;
        state.zoom = (std::max)(0.4f, (std::min)(2.0f, old * std::pow(1.1f, ImGui::GetIO().MouseWheel)));
        state.x = mouse.x - origin.x - (mouse.x - origin.x - state.x) * state.zoom / old;
        state.y = mouse.y - origin.y - (mouse.y - origin.y - state.y) * state.zoom / old;
    }
    int hovered = -1;
    auto position = [&](float x, float y) { return ImVec2(origin.x + state.x + x * state.zoom, origin.y + state.y + y * state.zoom); };
    for (int i = 0; i < (int)boxes.size(); ++i) {
        const auto& r = layout.boxes[i];
        const auto a = position(r.x, r.y);
        const auto b = position(r.x + r.w, r.y + r.h);
        if (canvasHover && mouse.x >= a.x && mouse.x <= b.x && mouse.y >= a.y && mouse.y <= b.y) hovered = i;
    }
    if (canvasHover && hovered < 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) { state.x += ImGui::GetIO().MouseDelta.x; state.y += ImGui::GetIO().MouseDelta.y; }
    if (canvasHover && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && hovered < 0) { state.fit = true; state.fitAll = true; }
    else if (canvasHover && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (hovered < 0) state.selected.clear();
        else if (boxes[hovered].folder) { state.expanded.insert(boxes[hovered].group); state.fit = true; }
        else {
            state.selected = boxes[hovered].full;
            if (!classes && !boxes[hovered].framework && !boxes[hovered].path.empty()) openFile(boxes[hovered].path);
        }
    }
    int focus = -1;
    for (int i = 0; i < (int)boxes.size(); ++i) if (boxes[i].full == state.selected) focus = i;
    if (focus < 0) focus = hovered;
    std::set<int> lit;
    if (focus >= 0) {
        lit.insert(focus);
        for (int direction = 0; direction < 2; ++direction) {
            std::vector<int> pending{focus};
            std::set<int> seen{focus};
            while (!pending.empty()) {
                int node = pending.back();
                pending.pop_back();
                for (const auto& e : edges) {
                    int next = direction == 0 && e.first == node ? e.second : direction == 1 && e.second == node ? e.first : -1;
                    if (next >= 0 && seen.insert(next).second) { lit.insert(next); pending.push_back(next); }
                }
            }
        }
    }
    auto* draw = ImGui::GetWindowDrawList();
    const float liveAlpha = classes && !monitor->classGraphLive ? .5f : 1.0f;
    for (size_t i = 0; i < edges.size(); ++i) {
        const auto& from = layout.boxes[edges[i].first];
        const auto& to = layout.boxes[edges[i].second];
        const auto a = position(from.x + from.w * .5f, from.y + from.h);
        const auto b = position(to.x + to.w * .5f, to.y);
        const float alpha = liveAlpha * (focus >= 0 && (!lit.count(edges[i].first) || !lit.count(edges[i].second)) ? .35f : 1.0f);
        const ImU32 color = ImGui::GetColorU32(faded(theme().palette.cardBorder, alpha));
        const float mid = (a.y + b.y) * .5f;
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
        std::string badge;
        if (state.zoom >= .6f) {
            char buffer[48] = {};
            if (box.ms) snprintf(buffer, sizeof(buffer), "%.2f ms", *box.ms);
            else if (classes && box.instances >= 0 && !(box.framework && box.instances == 0)) snprintf(buffer, sizeof(buffer), "×%d", box.instances);
            else if (!classes) snprintf(buffer, sizeof(buffer), "%s", box.badge.c_str());
            badge = buffer;
        }
        std::string name = box.name;
        const float badgeWidth = ImGui::CalcTextSize(badge.c_str()).x;
        // Elide only when the full name doesn't fit.
        const float nameRoom = rect.w - 20 - badgeWidth;
        const bool fits = ImGui::CalcTextSize(name.c_str()).x <= nameRoom;
        while (!fits && !name.empty() && ImGui::CalcTextSize((name + "…").c_str()).x > nameRoom) {
            size_t end = name.size() - 1;
            while (end > 0 && (static_cast<unsigned char>(name[end]) & 0xc0) == 0x80) --end;
            name.resize(end);
        }
        if (name != box.name) name += "…";
        const float font = ImGui::GetFontSize() * state.zoom;
        const float y = a.y + (28 * state.zoom - font) * .5f;
        draw->AddText(ImGui::GetFont(), font, ImVec2(a.x + 10 * state.zoom, y), ImGui::GetColorU32(faded(box.framework ? theme().palette.textDim : theme().palette.text, opacity)), name.c_str());
        if (!badge.empty()) draw->AddText(ImGui::GetFont(), font, ImVec2(b.x - (badgeWidth + 8) * state.zoom, y), ImGui::GetColorU32(faded(theme().palette.textDim, opacity)), badge.c_str());
    }
    if (classes && !monitor->classGraphLive) draw->AddText(ImVec2(origin.x + 8, origin.y + 8), ImGui::GetColorU32(theme().palette.textDim), text("structure.last_run"));
    if (hovered >= 0) {
        const auto& box = boxes[hovered];
        ImGui::BeginTooltip();
        ImGui::TextUnformatted(box.full.c_str());
        if (classes && box.instances >= 0) ImGui::Text("×%d", box.instances);
        if (!classes && !box.path.empty()) ImGui::TextUnformatted(box.path.c_str());
        if (box.ms) ImGui::Text("%.2f ms/frame", *box.ms);
        ImGui::EndTooltip();
    }
    ImGui::EndChild();
}
}
