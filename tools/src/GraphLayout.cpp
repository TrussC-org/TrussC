#include "GraphLayout.h"
#include <algorithm>
#include <functional>

namespace projectOps {
GraphLayout layoutLayered(const std::vector<Size>& sizes,
    const std::vector<std::pair<int, int>>& edges, float layerGap, float siblingGap) {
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
}
