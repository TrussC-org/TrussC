#pragma once
#include <tc/graphics/tcPath.h>
#include <imgui/imgui.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace gui2 {
// assets/images/logo-title.svg, first path.
constexpr const char* logoPathData = R"SVG(M1017.27,578.54l-391.4-204.21-76.99-42.67c-10.93-6.52-16.6-7.41-20.59-7.41-.03,0-.75-.06-1.96-.06-3.27,0-11.68.46-19.14,4.73L62.18,569.8c-2.33,1.26-7.75,4.6-7.74,8.39,0,8.15,6.02,9.68,18.79,11.05,2.42.26,248.87,26.85,286.99,30.54.23.04,2.39.35,5.77.35,5,0,12.75-.67,21.24-3.83,37.07-13.81,255.16-74.98,264.45-77.58l.31-.09c10.77-3.17,15.12-4.4,15.6-4.5l1.27-.23c1.61-.3,3.28-.61,5.76-.61,3.78,0,8.7.71,15.55,2.26l310.5,52.63,12.73,2.06c3.04.51,5.97-1.32,6.92-4.2.98-2.92-.3-6.08-3.04-7.51ZM910.43,549.55c-1.27,3.83-5.1,6.28-9.24,5.6l-206.06-33.45c-2.87-.47-5.24-2.34-6.36-5.02-1.05-2.51-.76-5.42.74-7.73l39.59-55.21c1.6-1.59,3.67-2.47,5.85-2.47,1.33,0,2.66.33,3.84.94l167.58,87.32c3.65,1.9,5.35,6.11,4.05,10.02ZM711.83,448.95l-38.18,53.46c-1.59,2.03-3.98,3.2-6.54,3.22-2.63,0-5.14-1.27-6.7-3.38l-87.23-118.12-.23-.42c-1.64-2.96-5.48-9.89-1.42-14.31,1.05-1.14,2.25-1.65,3.9-1.65,1.04,0,2.3.2,3.9.61,3.01,1.08,71.33,38.2,128.93,69.66,2.12,1.13,3.66,3.11,4.2,5.46.43,1.85.17,3.81-.62,5.48ZM524.9,357.45c6.1,0,12.72,5.19,18.7,14.7l101.36,137.26c2.21,3.31,2.85,6.29,1.9,8.86-1.32,3.61-5.55,6.39-12.93,8.52-2.25.67-227.71,67.82-231.19,69.02-1.96.67-4.78,1.6-6.5,1.87-.74.12-1.48.19-2.16.19-2.66,0-3.28-1.11-3.49-1.48-1.07-1.9.11-5.68,3.54-11.3l119.02-218.63c3.78-7.45,8.47-9.02,11.74-9.02ZM489.7,363.33c.69,0,.91.36.98.48,1.14,1.86-2.07,8.42-7.08,18.22l-101.02,196.01c-1.81,3.6-4.2,5.5-6.91,5.5-4.09,0-8.45-4.44-10.46-8.57l-45.91-101.4c-1.07-2.43-5.82-14.92,5.42-21.76l161.18-87.24c2.4-1.22,3.23-1.23,3.78-1.23v-1.45s.02,1.45.02,1.45ZM356.16,601.64c-.51.86-1.58,2.01-5,2.01-1.87,0-3.95-.32-5.97-.64-1.17-.18-2.32-.36-3.37-.46l-220.98-28.72c-2.67-.32-6.32-.75-7.7-2.83-.61-.91-.71-2.02-.31-3.4.64-2.22,2.65-3.34,7.17-5.66l163.51-88.79c2.64-1.57,4.89-2.32,6.87-2.32,5.05,0,7.23,5.08,9.35,9.99l.57,1.32,51.25,102.97c4.6,8.37,6.15,13.93,4.61,16.53Z)SVG";

struct LogoGeometry {
    std::vector<std::array<float, 2>> triangles;
    std::vector<std::vector<ImVec2>> rings;
    ImVec2 min{0, 0};
    ImVec2 max{0, 0};
};

inline tc::Path parseLogoPath(const char* input) {
    tc::Path path;
    ImVec2 p(0, 0), start(0, 0), cubic(0, 0), quadratic(0, 0);
    char command = 0;
    char previous = 0;
    auto number = [&]() {
        while (std::isspace(static_cast<unsigned char>(*input)) || *input == ',') ++input;
        char* end = nullptr;
        float value = std::strtof(input, &end);
        if (end == input) return 0.0f;
        input = end;
        return value;
    };
    while (true) {
        while (std::isspace(static_cast<unsigned char>(*input)) || *input == ',') ++input;
        if (!*input) break;
        if (std::isalpha(static_cast<unsigned char>(*input))) command = *input++;
        else if (!command) break;
        const bool relative = std::islower(static_cast<unsigned char>(command));
        const char op = static_cast<char>(std::toupper(static_cast<unsigned char>(command)));
        if (op == 'Z') {
            path.close();
            p = start;
            previous = op;
            command = 0;
            continue;
        }
        auto point = [&]() {
            float x = number();
            float y = number();
            return ImVec2(x + (relative ? p.x : 0), y + (relative ? p.y : 0));
        };
        if (op == 'M' || op == 'L') {
            ImVec2 end = point();
            if (op == 'M') {
                path.moveTo(end.x, end.y);
                start = end;
                command = relative ? 'l' : 'L';
            } else path.lineTo(end.x, end.y);
            p = end;
        } else if (op == 'H' || op == 'V') {
            float value = number();
            if (op == 'H') p.x = value + (relative ? p.x : 0);
            else p.y = value + (relative ? p.y : 0);
            path.lineTo(p.x, p.y);
        } else if (op == 'C' || op == 'S' || op == 'Q' || op == 'T') {
            ImVec2 c1, c2, end;
            if (op == 'C') {
                c1 = point();
                c2 = point();
                end = point();
            } else if (op == 'S') {
                c1 = (previous == 'C' || previous == 'S') ? ImVec2(2*p.x-cubic.x, 2*p.y-cubic.y) : p;
                c2 = point();
                end = point();
            } else {
                ImVec2 q = op == 'Q' ? point() :
                    ((previous == 'Q' || previous == 'T') ? ImVec2(2*p.x-quadratic.x, 2*p.y-quadratic.y) : p);
                end = point();
                c1 = ImVec2(p.x + (q.x-p.x)*2/3, p.y + (q.y-p.y)*2/3);
                c2 = ImVec2(end.x + (q.x-end.x)*2/3, end.y + (q.y-end.y)*2/3);
                quadratic = q;
            }
            // Fixed samples avoid dependence on the global, scale-aware curve style.
            path.bezierTo(c1.x, c1.y, c2.x, c2.y, end.x, end.y, 64);
            cubic = c2;
            p = end;
        } else break;
        previous = op;
    }
    return path;
}

inline const LogoGeometry& logoGeometry() {
    static const LogoGeometry geometry = [] {
        LogoGeometry out;
        const auto path = parseLogoPath(logoPathData);
        out.triangles = path.buildFillTriangles();
        const auto& vertices = path.getVertices();
        for (size_t i = 0; i < path.getNumSubpaths(); ++i) {
            auto range = path.getSubpathRange(i);
            std::vector<ImVec2> ring;
            for (size_t j = range.first; j < range.second; ++j) {
                ImVec2 p(vertices[j].x, vertices[j].y);
                if (ring.empty() || p.x != ring.back().x || p.y != ring.back().y) ring.push_back(p);
            }
            if (ring.size() > 1 && ring.front().x == ring.back().x && ring.front().y == ring.back().y) ring.pop_back();
            out.rings.push_back(std::move(ring));
        }
        if (!out.triangles.empty()) {
            out.min = out.max = ImVec2(out.triangles[0][0], out.triangles[0][1]);
            for (const auto& p : out.triangles) {
                out.min.x = (std::min)(out.min.x, p[0]);
                out.min.y = (std::min)(out.min.y, p[1]);
                out.max.x = (std::max)(out.max.x, p[0]);
                out.max.y = (std::max)(out.max.y, p[1]);
            }
        }
        return out;
    }();
    return geometry;
}

inline float logoHeight(float width) {
    const auto& g = logoGeometry();
    return width * (g.max.y-g.min.y) / (g.max.x-g.min.x);
}

inline bool logoContains(const LogoGeometry& g, ImVec2 p) {
    bool inside = false;
    for (const auto& ring : g.rings) {
        for (size_t i = 0, j = ring.size()-1; i < ring.size(); j = i++) {
            const auto a = ring[i];
            const auto b = ring[j];
            if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x-a.x)*(p.y-a.y)/(b.y-a.y)+a.x) inside = !inside;
        }
    }
    return inside;
}

inline void drawLogo(ImDrawList* draw, ImVec2 topLeft, float width, ImU32 color) {
    const auto& g = logoGeometry();
    if (g.triangles.empty() || width <= 0) return;
    const float scale = width / (g.max.x-g.min.x);
    const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    auto screen = [&](ImVec2 p) { return ImVec2(topLeft.x+(p.x-g.min.x)*scale, topLeft.y+(p.y-g.min.y)*scale); };
    draw->PrimReserve(static_cast<int>(g.triangles.size()), static_cast<int>(g.triangles.size()));
    for (const auto& p : g.triangles) draw->PrimVtx(screen(ImVec2(p[0], p[1])), uv, color);
    const ImU32 clear = color & ~IM_COL32_A_MASK;
    static const auto ringNormals = [&] {
        std::vector<std::vector<ImVec2>> result;
        for (const auto& ring : g.rings) {
            const size_t count = ring.size();
            std::vector<ImVec2> normals(count);
            for (size_t i = 0; i < count; ++i) {
                const auto a = ring[i];
                const auto b = ring[(i+1)%count];
                float dx = b.x-a.x;
                float dy = b.y-a.y;
                float length = std::hypot(dx, dy);
                if (length == 0) continue;
                ImVec2 n(dy/length, -dx/length);
                ImVec2 probe((a.x+b.x)*.5f+n.x*.01f, (a.y+b.y)*.5f+n.y*.01f);
                if (logoContains(g, probe)) n = ImVec2(-n.x, -n.y);
                normals[i] = n;
            }
            result.push_back(std::move(normals));
        }
        return result;
    }();
    for (size_t r = 0; r < g.rings.size(); ++r) {
        const auto& ring = g.rings[r];
        const auto& normals = ringNormals[r];
        const size_t count = ring.size();
        if (count < 3) continue;
        std::vector<ImVec2> inner(count), outer(count);
        for (size_t i = 0; i < count; ++i) {
            ImVec2 n((normals[(i+count-1)%count].x+normals[i].x)*.5f, (normals[(i+count-1)%count].y+normals[i].y)*.5f);
            float d = n.x*n.x+n.y*n.y;
            if (d > 0.000001f) {
                float miter = (std::min)(1.0f/d, 100.0f);
                n.x *= miter;
                n.y *= miter;
            }
            const auto p = screen(ring[i]);
            const float half = draw->_FringeScale * .5f;
            inner[i] = ImVec2(p.x-n.x*half, p.y-n.y*half);
            outer[i] = ImVec2(p.x+n.x*half, p.y+n.y*half);
        }
        draw->PrimReserve(static_cast<int>(count*6), static_cast<int>(count*6));
        for (size_t i = 0; i < count; ++i) {
            size_t j = (i+1)%count;
            draw->PrimVtx(inner[i], uv, color);
            draw->PrimVtx(inner[j], uv, color);
            draw->PrimVtx(outer[j], uv, clear);
            draw->PrimVtx(inner[i], uv, color);
            draw->PrimVtx(outer[j], uv, clear);
            draw->PrimVtx(outer[i], uv, clear);
        }
    }
}
}
