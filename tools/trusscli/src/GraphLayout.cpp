#include "GraphLayout.h"
#include "IncludeGraph.h"
#include <map>
#include <set>
#include <algorithm>
#include <functional>
#include <queue>
#include <limits>
#include <cmath>

namespace projectOps {
ContainmentRoute routeContainment(const GraphRect& from, const GraphRect& to, int port, int ports) {
    const bool upward = to.y <= from.y;
    const float ay = from.y + from.h;
    const float controlY = upward ? std::min(ay, to.y) - 22 : (ay + to.y) * .5f;
    return {from.x + from.w * .5f, ay,
        to.x + to.w * (port + 1.0f) / (ports + 1.0f), to.y, controlY, upward ? ay + 22 : controlY};
}
// Route on an orthogonal visibility grid. Every segment is checked against every
// box, including intermediate rows. Callers cache paths with the layout.
ContainmentPath routeContainmentPath(const std::vector<GraphRect>& boxes, int from, int to, int port, int ports) {
    const auto route = routeContainment(boxes[from], boxes[to], port, ports);
    const std::pair<float, float> start{route.ax, route.ay + 10}, end{route.bx, route.by};
    const float approach = route.by - 24;
    std::vector<float> xs{start.first, end.first}, ys{start.second, approach};
    for (const auto& box : boxes) {
        xs.push_back(box.x - 10); xs.push_back(box.x + box.w + 10);
        ys.push_back(box.y - 10); ys.push_back(box.y + box.h + 10);
    }
    auto unique = [](auto& values) { std::sort(values.begin(), values.end()); values.erase(std::unique(values.begin(), values.end()), values.end()); };
    unique(xs); unique(ys);
    const int width = static_cast<int>(xs.size()), height = static_cast<int>(ys.size());
    auto index = [&](float x, float y) { return static_cast<int>(std::lower_bound(ys.begin(), ys.end(), y) - ys.begin()) * width + static_cast<int>(std::lower_bound(xs.begin(), xs.end(), x) - xs.begin()); };
    auto clear = [&](float ax, float ay, float bx, float by, int endpoint = -1) {
        for (size_t i = 0; i < boxes.size(); ++i) {
            if (static_cast<int>(i) == endpoint) continue;
            const auto& rect = boxes[i];
            const GraphRect box{rect.x - 6, rect.y - 6, rect.w + 12, rect.h + 12};
            if (ax == bx && ax > box.x && ax < box.x + box.w && std::max(ay, by) > box.y && std::min(ay, by) < box.y + box.h) return false;
            if (ay == by && ay > box.y && ay < box.y + box.h && std::max(ax, bx) > box.x && std::min(ax, bx) < box.x + box.w) return false;
        }
        return true;
    };
    const int first = index(start.first, start.second), last = index(end.first, approach);
    std::vector<float> distances(width * height, std::numeric_limits<float>::infinity());
    std::vector<int> previous(width * height, -1);
    using Step = std::pair<float, int>;
    std::priority_queue<Step, std::vector<Step>, std::greater<Step>> pending;
    distances[first] = 0; pending.emplace(0, first);
    while (!pending.empty()) {
        const auto [distance, current] = pending.top(); pending.pop();
        if (distance != distances[current]) continue;
        if (current == last) break;
        const int x = current % width, y = current / width;
        for (const auto& [dx, dy] : {std::pair{-1, 0}, {1, 0}, {0, -1}, {0, 1}}) {
            const int nx = x + dx, ny = y + dy;
            if (nx < 0 || nx >= width || ny < 0 || ny >= height || !clear(xs[x], ys[y], xs[nx], ys[ny])) continue;
            const int next = ny * width + nx;
            const float cost = distance + std::abs(xs[x] - xs[nx]) + std::abs(ys[y] - ys[ny]) + 1;
            if (cost < distances[next]) { distances[next] = cost; previous[next] = current; pending.emplace(cost, next); }
        }
    }
    if (!std::isfinite(distances[last]) || !clear(end.first, approach, end.first, end.second, to) || !clear(route.ax, route.ay, start.first, start.second, from)) return {};
    ContainmentPath reversed;
    for (int current = last; current != -1; current = previous[current]) reversed.emplace_back(xs[current % width], ys[current / width]);
    std::reverse(reversed.begin(), reversed.end());
    reversed.insert(reversed.begin(), {route.ax, route.ay});
    reversed.push_back(end);
    return reversed;
}
void layoutFileShelf(GraphLayout& layout, const std::vector<Size>& sizes,
    const std::vector<int>& nodes, float captionWidth, float y, float width) {
    if (nodes.empty()) return;
    const float startX = captionWidth + 16;
    const float limit = std::max(600.0f, width);
    float x = startX;
    float rowHeight = 0;
    for (int node : nodes) {
        const auto& size = sizes[node];
        if (x > startX && x + size.w > limit) {
            x = startX;
            y += rowHeight + 12;
            rowHeight = 0;
        }
        layout.boxes[node] = {x, y, size.w, size.h};
        layout.size.w = std::max(layout.size.w, x + size.w);
        rowHeight = std::max(rowHeight, size.h);
        x += size.w + 12;
    }
    layout.size.h = y + rowHeight;
}
GraphLayout layoutLayered(const std::vector<Size>& sizes,
    const std::vector<std::pair<int, int>>& edges, float layerGap, float siblingGap, bool wrapLeaves) {
    GraphLayout result;
    const int count = int(sizes.size());
    result.boxes.resize(count);
    if (!count) return result;
    layerGap = std::max(0.0f, layerGap);
    siblingGap = std::max(0.0f, siblingGap);
    std::vector<std::vector<std::pair<int, int>>> original(count);
    for (int i = 0; i < int(edges.size()); ++i) {
        const auto [a, b] = edges[i];
        if (a >= 0 && b >= 0 && a < count && b < count) original[a].emplace_back(b, i);
    }
    std::vector<int> color(count), reverse(edges.size());
    std::function<void(int)> visit = [&](int node) {
        color[node] = 1;
        for (const auto& [child, index] : original[node]) {
            if (color[child] == 1) {
                reverse[index] = 1;
                result.reversed.push_back(index);
            } else if (!color[child]) visit(child);
        }
        color[node] = 2;
    };
    for (int i = 0; i < count; ++i) if (!color[i]) visit(i);
    std::sort(result.reversed.begin(), result.reversed.end());
    std::vector<std::vector<int>> parents(count), children(count);
    std::vector<int> degrees(count), layers(count);
    for (int i = 0; i < int(edges.size()); ++i) {
        auto [a, b] = edges[i];
        if (a < 0 || b < 0 || a >= count || b >= count || a == b) continue;
        if (reverse[i]) std::swap(a, b);
        children[a].push_back(b);
        parents[b].push_back(a);
        ++degrees[b];
    }
    std::vector<int> queue;
    for (int i = 0; i < count; ++i) if (!degrees[i]) queue.push_back(i);
    for (size_t i = 0; i < queue.size(); ++i) {
        const int node = queue[i];
        for (int child : children[node]) {
            layers[child] = std::max(layers[child], layers[node] + 1);
            if (!--degrees[child]) queue.push_back(child);
        }
    }
    std::vector<std::vector<int>> rows(*std::max_element(layers.begin(), layers.end()) + 1);
    for (int i = 0; i < count; ++i) rows[layers[i]].push_back(i);
    auto nameLess = [&](int a, int b) {
        if (sizes[a].key != sizes[b].key) return sizes[a].key < sizes[b].key;
        return a < b;
    };
    std::vector<double> positions(count);
    auto positionsFromRows = [&] {
        for (const auto& row : rows) for (size_t i = 0; i < row.size(); ++i) positions[row[i]] = double(i);
    };
    for (auto& row : rows) std::sort(row.begin(), row.end(), nameLess);
    positionsFromRows();
    auto reorder = [&](std::vector<int>& row, const std::vector<std::vector<int>>& neighbors) {
        std::vector<double> bary(count);
        for (int node : row) {
            bary[node] = positions[node];
            if (!neighbors[node].empty()) {
                double sum = 0;
                for (int adjacent : neighbors[node]) sum += positions[adjacent];
                bary[node] = sum / neighbors[node].size();
            }
        }
        std::sort(row.begin(), row.end(), [&](int a, int b) {
            if (bary[a] != bary[b]) return bary[a] < bary[b];
            return nameLess(a, b);
        });
        positionsFromRows();
    };
    for (int sweep = 0; sweep < 3; ++sweep) {
        for (size_t i = 1; i < rows.size(); ++i) reorder(rows[i], parents);
        for (int i = int(rows.size()) - 2; i >= 0; --i) reorder(rows[i], children);
    }
    // End on a top-down pass so each row follows its parents. An upward pass last
    // lets a lone child row drag a box away from its siblings' parent.
    for (size_t i = 1; i < rows.size(); ++i) reorder(rows[i], parents);
    if (wrapLeaves) {
        auto rowWidth = [&](const std::vector<int>& row) {
            float width = 0;
            for (int node : row) width += std::max(0.0f, sizes[node].w) + siblingGap;
            return row.empty() ? 0.0f : width - siblingGap;
        };
        std::vector<std::vector<int>> wrapped;
        for (size_t i = 0; i < rows.size(); ++i) {
            float otherWidth = 0;
            for (size_t j = 0; j < rows.size(); ++j) if (i != j) otherWidth = std::max(otherWidth, rowWidth(rows[j]));
            const float limit = std::max(600.0f, 1.6f * otherWidth);
            if (rowWidth(rows[i]) <= limit) {
                wrapped.push_back(rows[i]);
                continue;
            }
            std::vector<int> row, leaves;
            for (int node : rows[i]) {
                if (original[node].empty()) leaves.push_back(node);
                else row.push_back(node);
            }
            float width = rowWidth(row);
            for (int node : leaves) {
                const float next = std::max(0.0f, sizes[node].w) + (row.empty() ? 0 : siblingGap);
                if (!row.empty() && width + next > limit) {
                    wrapped.push_back(row);
                    row.clear();
                    width = 0;
                }
                width += std::max(0.0f, sizes[node].w) + (row.empty() ? 0 : siblingGap);
                row.push_back(node);
            }
            if (!row.empty()) wrapped.push_back(row);
        }
        rows = std::move(wrapped);
    }
    float y = 0;
    float minimumX = 0;
    for (const auto& row : rows) {
        // Isotonic regression gives the closest parent-centered positions subject
        // to the ordering and spacing constraints, including wide sibling groups.
        struct Block {
            size_t begin, end;
            double sum;
            int count;
        };
        std::vector<Block> blocks;
        std::vector<float> offsets;
        float offset = 0;
        float height = 0;
        for (size_t i = 0; i < row.size(); ++i) {
            const int node = row[i];
            const float w = std::max(0.0f, sizes[node].w);
            const float h = std::max(0.0f, sizes[node].h);
            double desired = offset;
            if (!parents[node].empty()) {
                double sum = 0;
                for (int parent : parents[node]) sum += result.boxes[parent].x + result.boxes[parent].w / 2;
                desired = sum / parents[node].size() - w / 2;
            }
            offsets.push_back(offset);
            blocks.push_back({i, i + 1, desired - offset, 1});
            while (blocks.size() > 1) {
                auto& last = blocks.back();
                auto& previous = blocks[blocks.size() - 2];
                if (previous.sum / previous.count <= last.sum / last.count) break;
                previous.end = last.end;
                previous.sum += last.sum;
                previous.count += last.count;
                blocks.pop_back();
            }
            result.boxes[node] = {0, y, w, h};
            offset += w + siblingGap;
            height = std::max(height, h);
        }
        for (const auto& block : blocks) {
            for (size_t i = block.begin; i < block.end; ++i) {
                auto& box = result.boxes[row[i]];
                box.x = float(block.sum / block.count) + offsets[i];
                // Avoid a rounding error shrinking the requested gap.
                if (i) {
                    const auto& previous = result.boxes[row[i - 1]];
                    box.x = std::max(box.x, previous.x + previous.w + siblingGap);
                }
                minimumX = std::min(minimumX, box.x);
                result.size.w = std::max(result.size.w, box.x + box.w);
            }
        }
        y += height + layerGap;
    }
    for (auto& box : result.boxes) box.x -= minimumX;
    result.size.w -= minimumX;
    result.size.h = y - layerGap;
    return result;
}
FileAreaLayout layoutFileAreas(const std::vector<Size>& sizes,
    const std::vector<std::pair<int, int>>& edges, const FileOwnership& ownership,
    const std::vector<bool>& common, const std::vector<bool>& collapsed, float captionHeight,
    const std::vector<std::pair<int, int>>& headerEdges) {
    FileAreaLayout result;
    const int count = static_cast<int>(sizes.size());
    const int frameCount = static_cast<int>(ownership.frames.size());
    result.graph.boxes.resize(count);
    result.frames.resize(frameCount);
    result.frameVisible.assign(frameCount, false);
    result.representative.resize(count);
    auto isCollapsed = [&](int frame) {
        return frame < static_cast<int>(collapsed.size()) && collapsed[frame];
    };
    auto isCommon = [&](int node) {
        return (node < static_cast<int>(common.size()) && common[node]) ||
            (node < static_cast<int>(ownership.unreached.size()) && ownership.unreached[node]);
    };
    for (int node = 0; node < count; ++node) {
        result.representative[node] = node;
        for (int frame = ownership.frame[node]; frame >= 0; frame = ownership.frames[frame].parent) {
            if (isCollapsed(frame)) result.representative[node] = ownership.frames[frame].owner;
        }
    }
    // Membership uses file reachability, so dominated descendants do not join a cycle.
    std::vector<std::vector<int>> children(count);
    for (const auto& [a, b] : edges) {
        if (a >= 0 && b >= 0 && a < count && b < count && !isCommon(a) && !isCommon(b)) children[a].push_back(b);
    }
    std::vector<std::vector<bool>> reachable(count, std::vector<bool>(count, false));
    for (int start = 0; start < count; ++start) {
        std::vector<int> pending{start};
        reachable[start][start] = true;
        while (!pending.empty()) {
            const int node = pending.back();
            pending.pop_back();
            for (int child : children[node]) if (!reachable[start][child]) {
                reachable[start][child] = true;
                pending.push_back(child);
            }
        }
    }
    struct Unit {
        int box = -1;
        int frame = -1;
    };
    std::function<Size(int)> arrange = [&](int scope) {
        std::vector<Unit> units;
        std::vector<Size> unitSizes;
        std::vector<int> unitForBox(count, -1);
        std::map<int, int> frameUnits;
        std::vector<int> nodeOrder;
        if (scope >= 0) nodeOrder.push_back(ownership.frames[scope].owner);
        for (int node = 0; node < count; ++node) {
            if (scope < 0 || node != ownership.frames[scope].owner) nodeOrder.push_back(node);
        }
        for (int node : nodeOrder) {
            if (isCommon(node) || result.representative[node] != node) continue;
            int frame = ownership.frame[node];
            if (frame >= 0 && isCollapsed(frame)) frame = ownership.frames[frame].parent;
            int child = -1;
            while (frame >= 0 && frame != scope) {
                child = frame;
                frame = ownership.frames[frame].parent;
            }
            if (frame != scope) continue;
            if (child < 0) {
                unitForBox[node] = static_cast<int>(units.size());
                units.push_back({node, -1});
                unitSizes.push_back(sizes[node]);
            } else {
                if (!frameUnits.count(child)) {
                    frameUnits[child] = static_cast<int>(units.size());
                    units.push_back({-1, child});
                    auto size = arrange(child);
                    size.key = sizes[ownership.frames[child].owner].key;
                    unitSizes.push_back(size);
                }
                unitForBox[node] = frameUnits.at(child);
            }
        }
        std::set<std::pair<int, int>> uniqueEdges;
        for (const auto& [from, to] : edges) {
            if (from < 0 || to < 0 || from >= count || to >= count) continue;
            const int a = unitForBox[result.representative[from]];
            const int b = unitForBox[result.representative[to]];
            if (a >= 0 && b >= 0 && a != b) uniqueEdges.emplace(a, b);
        }
        const std::vector<std::pair<int, int>> unitEdges(uniqueEdges.begin(), uniqueEdges.end());
        // Condense cycles in this container before layering its units.
        const int unitCount = static_cast<int>(units.size());
        std::vector<std::vector<int>> children(unitCount), components;
        for (const auto& [a, b] : unitEdges) children[a].push_back(b);
        std::vector<int> index(unitCount, -1), low(unitCount), component(unitCount, -1), stack;
        std::vector<bool> active(unitCount, false);
        int nextIndex = 0;
        std::function<void(int)> visit = [&](int node) {
            index[node] = nextIndex;
            low[node] = nextIndex;
            ++nextIndex;
            stack.push_back(node);
            active[node] = true;
            for (int child : children[node]) {
                if (index[child] < 0) {
                    visit(child);
                    low[node] = std::min(low[node], low[child]);
                } else if (active[child]) low[node] = std::min(low[node], index[child]);
            }
            if (low[node] != index[node]) return;
            components.emplace_back();
            while (!stack.empty()) {
                const int member = stack.back();
                stack.pop_back();
                active[member] = false;
                component[member] = static_cast<int>(components.size()) - 1;
                components.back().push_back(member);
                if (member == node) break;
            }
        };
        for (int node = 0; node < unitCount; ++node) {
            if (index[node] < 0) visit(node);
        }
        std::vector<std::vector<int>> cycleMembersForUnit(unitCount), cycleFiles(components.size());
        for (size_t group = 0; group < components.size(); ++group) {
            if (components[group].size() < 2) continue;
            int seed = -1;
            for (const auto& [a, b] : edges) {
                if (a < 0 || b < 0 || a >= count || b >= count) continue;
                const int x = unitForBox[a], y = unitForBox[b];
                if (x >= 0 && y >= 0 && x != y && component[x] == static_cast<int>(group) &&
                    component[y] == static_cast<int>(group) && reachable[b][a]) { seed = a; break; }
            }
            if (seed < 0) continue;
            for (int member = 0; member < count; ++member) {
                if (reachable[seed][member] && reachable[member][seed]) cycleFiles[group].push_back(member);
                const int unit = unitForBox[member];
                if (unit >= 0 && component[unit] == static_cast<int>(group) && reachable[seed][member] && reachable[member][seed]) cycleMembersForUnit[unit].push_back(member);
            }
            for (int unit : components[group]) {
                if (units[unit].frame < 0) continue;
                float width = 0;
                for (int member : cycleMembersForUnit[unit]) width += sizes[member].w + 12;
                unitSizes[unit].w = std::max(unitSizes[unit].w, width - 12);
            }
        }
        std::vector<Size> groupSizes;
        std::vector<GraphRect> localRects(unitCount);
        for (auto& members : components) {
            std::sort(members.begin(), members.end(), [&](int a, int b) {
                if (unitSizes[a].key != unitSizes[b].key) return unitSizes[a].key < unitSizes[b].key;
                return a < b;
            });
            if (members.size() == 1) {
                const int node = members.front();
                groupSizes.push_back(unitSizes[node]);
                localRects[node] = {0, 0, unitSizes[node].w, unitSizes[node].h};
                continue;
            }
            float x = 8;
            float height = 0;
            for (int node : members) {
                localRects[node] = {x, 24, unitSizes[node].w, unitSizes[node].h};
                x += unitSizes[node].w + 12;
                height = std::max(height, unitSizes[node].h + (units[node].frame >= 0 ? 44 : 0));
            }
            groupSizes.push_back({x - 12 + 8, height + 32, unitSizes[members.front()].key});
        }
        std::set<std::pair<int, int>> groupEdges;
        for (const auto& [a, b] : unitEdges) {
            if (component[a] != component[b]) groupEdges.emplace(component[a], component[b]);
        }
        const auto layout = layoutLayered(groupSizes, {groupEdges.begin(), groupEdges.end()}, 44, 12, false); // No width wrapping: rows mean include depth only.
        const float padding = scope < 0 ? 0 : 10;
        for (size_t i = 0; i < units.size(); ++i) {
            auto rect = localRects[i];
            rect.x += layout.boxes[component[i]].x;
            rect.y += layout.boxes[component[i]].y;
            rect.x += padding;
            rect.y += padding + (scope < 0 ? 0 : captionHeight);
            if (units[i].box >= 0) result.graph.boxes[units[i].box] = rect;
            else {
                const int child = units[i].frame;
                const bool inCycle = components[component[i]].size() > 1;
                // Keep the owner in the cycle strip and hang its area below it.
                if (inCycle) rect.y += 44;
                for (int node : ownership.frames[child].members) {
                    result.graph.boxes[node].x += rect.x;
                    result.graph.boxes[node].y += rect.y;
                }
                for (auto& cycle : result.cycles) {
                    int ancestor = cycle.scope;
                    while (ancestor >= 0 && ancestor != child) ancestor = ownership.frames[ancestor].parent;
                    if (ancestor != child) continue;
                    cycle.rect.x += rect.x;
                    cycle.rect.y += rect.y;
                    for (auto& unit : cycle.units) {
                        unit.rect.x += rect.x;
                        unit.rect.y += rect.y;
                    }
                }
                for (int nested = 0; nested < frameCount; ++nested) {
                    int ancestor = nested;
                    while (ancestor >= 0 && ancestor != child) ancestor = ownership.frames[ancestor].parent;
                    if (ancestor != child || !result.frameVisible[nested]) continue;
                    result.frames[nested].x += rect.x;
                    result.frames[nested].y += rect.y;
                }
                if (inCycle) {
                    float width = -12;
                    for (int member : cycleMembersForUnit[i]) width += sizes[member].w + 12;
                    float x = rect.x + (rect.w - width) * .5f;
                    for (int member : cycleMembersForUnit[i]) {
                        result.graph.boxes[member] = {x, rect.y - 44, sizes[member].w, sizes[member].h};
                        x += sizes[member].w + 12;
                    }
                }
            }
        }
        for (size_t group = 0; group < components.size(); ++group) {
            if (components[group].size() < 2) continue;
            FileCycle cycle;
            cycle.scope = scope;
            cycle.rect = layout.boxes[group];
            cycle.rect.x += padding;
            cycle.rect.y += padding + (scope < 0 ? 0 : captionHeight);
            float bottom = cycle.rect.y + 24;
            std::vector<int> cycleMembers;
            for (int node : components[group]) {
                for (int member : cycleMembersForUnit[node]) {
                    FileCycleUnit unit;
                    unit.rect = result.graph.boxes[member];
                    unit.members.push_back(member);
                    bottom = std::max(bottom, unit.rect.y + unit.rect.h);
                    cycleMembers.push_back(member);
                    cycle.units.push_back(std::move(unit));
                }
            }
            if (cycle.units.size() < 2) continue;
            cycle.rect.h = bottom + 8 - cycle.rect.y;
            cycle.headerCycle = true;
            for (int start : cycleFiles[group]) {
                std::set<int> seen{start};
                std::vector<int> pending{start};
                while (!pending.empty()) {
                    const int node = pending.back();
                    pending.pop_back();
                    for (const auto& [a, b] : headerEdges) {
                        if (a == node && std::find(cycleFiles[group].begin(), cycleFiles[group].end(), b) != cycleFiles[group].end() && seen.insert(b).second) pending.push_back(b);
                    }
                }
                if (seen.size() != cycleFiles[group].size()) { cycle.headerCycle = false; break; }
            }
            // A containing SCC replaces any partial group found inside a child area.
            result.cycles.erase(std::remove_if(result.cycles.begin(), result.cycles.end(), [&](const FileCycle& inner) {
                for (const auto& unit : inner.units) for (int member : unit.members) {
                    if (std::find(cycleMembers.begin(), cycleMembers.end(), member) != cycleMembers.end()) return true;
                }
                return false;
            }), result.cycles.end());
            result.cycles.push_back(std::move(cycle));
        }
        Size size = {layout.size.w + padding * 2, layout.size.h + padding * 2 + (scope < 0 ? 0 : captionHeight), ""};
        if (scope >= 0) {
            result.frames[scope] = {0, 0, size.w, size.h};
            result.frameVisible[scope] = true;
        }
        return size;
    };
    result.graph.size = arrange(-1);
    return result;
}

FileEdgeRoute routeFileEdge(const FileAreaLayout& layout, int from, int to) {
    const auto& sourceBox = layout.graph.boxes[from];
    const auto& targetBox = layout.graph.boxes[to];
    FileEdgeRoute route{sourceBox.x + sourceBox.w * .5f, sourceBox.y + sourceBox.h,
        targetBox.x + targetBox.w * .5f, targetBox.y, 0};
    route.midY = (route.ay + route.by) * .5f;
    for (const auto& cycle : layout.cycles) {
        const FileCycleUnit* source = nullptr;
        const FileCycleUnit* target = nullptr;
        for (const auto& unit : cycle.units) {
            if (std::find(unit.members.begin(), unit.members.end(), from) != unit.members.end()) source = &unit;
            if (std::find(unit.members.begin(), unit.members.end(), to) != unit.members.end()) target = &unit;
        }
        if (!source || !target || source == target) continue;
        const bool top = source->rect.x < target->rect.x;
        route.ay = sourceBox.y + (top ? 0 : sourceBox.h);
        route.by = targetBox.y + (top ? 0 : targetBox.h);
        route.midY = top ? cycle.rect.y + 18 : cycle.rect.y + cycle.rect.h - 2;
        break;
    }
    return route;
}

}
