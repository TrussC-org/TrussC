#pragma once

// This file is included from TrussC.h
// To access variables in internal namespace

#include <vector>
#include "../utils/tcAnnotations.h"

namespace trussc {

// Internal state for shape/stroke drawing
namespace internal {

    // Stroke vertex: capture the current style together with its position.
    struct StrokeVertex {
        Vec3 pos;
        Color color;
        float width;
        StrokeCap cap;
        StrokeJoin join;
    };

    // Lines (independent line segments) vertices + colors
    struct LinesVertex {
        Vec3 pos;
        Color color;
    };

    // The begin/end{Shape,Lines,Stroke} accumulators (shapeVertices/shapeStarted,
    // linesVertices/linesStarted, strokeVertices/strokeStarted)
    // are now PER-WINDOW: they live in WindowContext (tc/app/tcWindowContext.h)
    // and are reached through currentWindowContext(). Moved out of process
    // globals so a shape left open at end-of-tick can't bleed into the next
    // window. StrokeVertex / LinesVertex above stay defined here (WindowContext
    // holds their vectors by forward declaration).
}

// ===========================================================================
// Shape drawing (polygons)
// ===========================================================================

// Begin shape drawing
inline void beginShape() {
    auto& wctx = internal::currentWindowContext();
    wctx.shapeVertices.clear();
    wctx.shapeStarted = true;
    wctx.strokeStarted = false;
    wctx.linesStarted = false;
}

// End shape drawing
// close: if true, connects start and end points
inline void endShape(bool close = false) {
    auto& wctx = internal::currentWindowContext();
    if (!wctx.shapeStarted || wctx.shapeVertices.empty()) {
        wctx.shapeStarted = false;
        return;
    }

    auto& verts = wctx.shapeVertices;
    size_t n = verts.size();
    auto& ctx = ::trussc::internal::getDefaultContext();
    Color col = ctx.getColor();
    auto& writer = internal::getActiveWriter();

    // Fill mode: triangle fan (only renders convex shapes correctly)
    if (ctx.isFillEnabled() && n >= 3) {
        writer.begin(PrimitiveType::Triangles);
        writer.color(col.r, col.g, col.b, col.a);
        // Triangle fan: vertex 0 as center
        for (size_t i = 1; i < n - 1; i++) {
            writer.vertex(verts[0].x, verts[0].y, verts[0].z);
            writer.vertex(verts[i].x, verts[i].y, verts[i].z);
            writer.vertex(verts[i+1].x, verts[i+1].y, verts[i+1].z);
        }
        writer.end();
    }

    // Stroke mode: line strip
    if (ctx.isStrokeEnabled() && n >= 2) {
        writer.begin(PrimitiveType::LineStrip);
        writer.color(col.r, col.g, col.b, col.a);
        for (size_t i = 0; i < n; i++) {
            writer.vertex(verts[i].x, verts[i].y, verts[i].z);
        }
        if (close && n > 2) {
            writer.vertex(verts[0].x, verts[0].y, verts[0].z);
        }
        writer.end();
    }

    wctx.shapeVertices.clear();
    wctx.shapeStarted = false;
}

class ShapeScope;
TC_LUA_SKIP [[nodiscard]] inline ShapeScope scopedShape(bool close = false);

class [[nodiscard]] TC_LUA_SKIP ShapeScope {
public:
    ~ShapeScope() { if (!internal::frameworkShutdown()) endShape(close_); }
    ShapeScope(const ShapeScope&) = delete;
    ShapeScope& operator=(const ShapeScope&) = delete;
    ShapeScope(ShapeScope&&) = delete;
    ShapeScope& operator=(ShapeScope&&) = delete;

private:
    explicit ShapeScope(bool close) : close_(close) { beginShape(); }
    friend ShapeScope scopedShape(bool close);
    bool close_;
};

TC_LUA_SKIP [[nodiscard]] inline ShapeScope scopedShape(bool close) { return ShapeScope(close); }

// ===========================================================================
// Lines drawing (independent line segments, pairs of vertices)
// ===========================================================================

// Begin batch line drawing
inline void beginLines() {
    auto& wctx = internal::currentWindowContext();
    wctx.linesVertices.clear();
    wctx.linesStarted = true;
    wctx.shapeStarted = false;
    wctx.strokeStarted = false;
}

// End batch line drawing — draws all accumulated vertex pairs as independent lines
inline void endLines() {
    auto& wctx = internal::currentWindowContext();
    if (!wctx.linesStarted || wctx.linesVertices.size() < 2) {
        wctx.linesStarted = false;
        return;
    }

    auto& verts = wctx.linesVertices;
    size_t n = verts.size();
    auto& writer = internal::getActiveWriter();

    writer.begin(PrimitiveType::Lines);
    for (size_t i = 0; i + 1 < n; i += 2) {
        writer.color(verts[i].color.r, verts[i].color.g, verts[i].color.b, verts[i].color.a);
        writer.vertex(verts[i].pos.x, verts[i].pos.y, verts[i].pos.z);
        writer.color(verts[i+1].color.r, verts[i+1].color.g, verts[i+1].color.b, verts[i+1].color.a);
        writer.vertex(verts[i+1].pos.x, verts[i+1].pos.y, verts[i+1].pos.z);
    }
    writer.end();

    wctx.linesVertices.clear();
    wctx.linesStarted = false;
}

// ===========================================================================
// Stroke drawing (lines with width/cap/join)
// ===========================================================================

// Begin stroke drawing
inline void beginStroke() {
    auto& wctx = internal::currentWindowContext();
    wctx.strokeVertices.clear();
    wctx.strokeStarted = true;
    wctx.shapeStarted = false;
    wctx.linesStarted = false;
}

// End stroke drawing - renders using StrokeMesh
// close: if true, connects end to start
inline void endStroke(bool close = false);  // Forward declaration (implemented after StrokeMesh)

// ===========================================================================
// Vertex functions (shared between shape and stroke)
// ===========================================================================

// Add vertex (3D)
inline void vertex(float x, float y, float z) {
    auto& wctx = internal::currentWindowContext();
    if (wctx.linesStarted) {
        auto& ctx = ::trussc::internal::getDefaultContext();
        wctx.linesVertices.push_back({Vec3{x, y, z}, ctx.getColor()});
    } else if (wctx.shapeStarted) {
        wctx.shapeVertices.push_back(Vec3{x, y, z});
    } else if (wctx.strokeStarted) {
        auto& ctx = ::trussc::internal::getDefaultContext();
        wctx.strokeVertices.push_back({
            Vec3{x, y, z},
            ctx.getColor(),
            ctx.getStrokeWeight(),
            ctx.getStrokeCap(),
            ctx.getStrokeJoin()
        });
    }
}

// Add vertex (2D)
inline void vertex(float x, float y) {
    vertex(x, y, 0.0f);
}

// Add vertex (Vec2)
inline void vertex(const Vec2& v) {
    vertex(v.x, v.y);
}

// Add vertex (Vec3)
inline void vertex(const Vec3& v) {
    vertex(v.x, v.y, v.z);
}

// ===========================================================================
// Curve appenders (shape buffer)
//
// Push a curved sequence of vertices into the active beginShape() /
// beginStroke() / beginLines() buffer using the current CurveStyle. All
// `append*` functions are pure conveniences — calling vertex() in a loop
// gives the same result.
// ===========================================================================

// Append an arc spanning [angleBegin, angleEnd] radians around `(cx, cy)`.
// Includes BOTH endpoints. If the previous shape vertex coincides with the
// arc start, the duplicate is benign (degenerate triangle in the fan).
inline void appendArc(float cx, float cy, float radius,
                      float angleBegin, float angleEnd) {
    if (radius <= 0.0f) return;
    float span = angleEnd - angleBegin;
    if (span == 0.0f) return;
    auto& ctx = ::trussc::internal::getDefaultContext();
    int segs = ctx.decideArcSegments(radius, std::abs(span));
    if (segs < 2) segs = 2;
    for (int i = 0; i <= segs; i++) {
        float a = angleBegin + span * ((float)i / (float)segs);
        vertex(cx + std::cos(a) * radius, cy + std::sin(a) * radius);
    }
}

inline void appendArc(const Vec2& center, float radius,
                      float angleBegin, float angleEnd) {
    appendArc(center.x, center.y, radius, angleBegin, angleEnd);
}

// Append the full closed outline of a superellipse (Lamé curve) inscribed in
// the rect (x, y, w, h) — same bounding-box convention as drawSuperellipse.
// Emits the start point twice (loop closure); the duplicate is benign.
// Note: endShape() fills with a first-vertex fan, which is only correct for
// convex outlines — fine for n >= 1; for concave n < 1 shapes use
// drawSuperellipse (center fan) or fill via Path.
inline void appendSuperellipse(float x, float y, float w, float h,
                               float n = 5.0f) {
    if (n <= 0.0f) return;
    if (w < 0) { x += w; w = -w; }
    if (h < 0) { y += h; h = -h; }
    float rx = w * 0.5f, ry = h * 0.5f;
    float cx = x + rx, cy = y + ry;
    auto& ctx = ::trussc::internal::getDefaultContext();
    int segs = ctx.decideArcSegments(std::max(rx, ry), TAU);
    if (segs < 8) segs = 8;
    float expo = 2.0f / n;
    for (int i = 0; i <= segs; i++) {
        float a = TAU * ((float)i / (float)segs);
        float c = std::cos(a), s = std::sin(a);
        vertex(cx + std::copysign(std::pow(std::abs(c), expo), c) * rx,
               cy + std::copysign(std::pow(std::abs(s), expo), s) * ry);
    }
}

inline void appendSuperellipse(const Vec2& pos, const Vec2& size,
                               float n = 5.0f) {
    appendSuperellipse(pos.x, pos.y, size.x, size.y, n);
}

// Helper — tessellate one Catmull-Rom segment (with p0/p3 as tangent
// influences, p1->p2 as the visible piece) into the active vertex buffer.
namespace internal {
struct CurveAppendCheckpoint {
    WindowContext& window = currentWindowContext();
    size_t size = window.linesStarted ? window.linesVertices.size() :
                  window.shapeStarted ? window.shapeVertices.size() : window.strokeVertices.size();
    void restore() const {
        if (window.linesStarted) window.linesVertices.resize(size);
        else if (window.shapeStarted) window.shapeVertices.resize(size);
        // Resizing also rolls back the colors, widths, caps and joins.
        else if (window.strokeStarted) window.strokeVertices.resize(size);
    }
};
inline void appendCatmullRomSegment_(const Vec3& p0, const Vec3& p1,
                                     const Vec3& p2, const Vec3& p3) {
    const auto& ctx = ::trussc::internal::getDefaultContext();
    Vec3 b1{p1.x + (p2.x - p0.x) / 6.0f,
            p1.y + (p2.y - p0.y) / 6.0f,
            p1.z + (p2.z - p0.z) / 6.0f};
    Vec3 b2{p2.x - (p3.x - p1.x) / 6.0f,
            p2.y - (p3.y - p1.y) / 6.0f,
            p2.z - (p3.z - p1.z) / 6.0f};
    if (ctx.getCurveMode() == CurveStyle::Mode::Tolerance) {
        std::vector<Vec3> tmp;
        tessellateCubicBezier(p1, b1, b2, p2,
                              ctx.getCurveTolerance() / ctx.getScale(),
                              tmp);
        for (auto& q : tmp) vertex(q.x, q.y, q.z);
    } else {
        int n = std::max(2, ctx.getCurveResolution());
        for (int j = 0; j <= n; j++) {
            float t = (float)j / n;
            float u = 1 - t;
            float c0 = u*u*u, c1 = 3*u*u*t, c2 = 3*u*t*t, c3 = t*t*t;
            vertex(c0*p1.x + c1*b1.x + c2*b2.x + c3*p2.x,
                   c0*p1.y + c1*b1.y + c2*b2.y + c3*p2.y,
                   c0*p1.z + c1*b1.z + c2*b2.z + c3*p2.z);
        }
    }
}
} // namespace internal

// Append a chained Catmull-Rom curve through `points`. Emits (N-3)
// segments; needs N >= 4. Tangent points (first and last) are NOT
// pushed as vertices — only the visible interior is appended.
inline void appendCurve(const std::vector<Vec3>& points) {
    if (points.size() < 4) return;
    const internal::CurveAppendCheckpoint checkpoint;
    try {
        for (size_t i = 0; i + 3 < points.size(); i++) {
            internal::appendCatmullRomSegment_(points[i], points[i+1],
                                               points[i+2], points[i+3]);
        }
    } catch (const std::bad_alloc&) {
        checkpoint.restore();
        internal::reportImportError("Shape", "could not allocate curve vertices");
    }
}

// Closed loop variant — wraparound tangents, all N points are passed
// through.
inline void appendCurve(const std::vector<Vec3>& points, bool closed) {
    if (!closed) { appendCurve(points); return; }
    const size_t n = points.size();
    if (n < 3) return;
    const internal::CurveAppendCheckpoint checkpoint;
    try {
        for (size_t i = 0; i < n; i++) {
            internal::appendCatmullRomSegment_(points[i == 0 ? n - 1 : i - 1],
                                               points[i],
                                               points[i == n - 1 ? 0 : i + 1],
                                               points[i >= n - 2 ? i - (n - 2) : i + 2]);
        }
    } catch (const std::bad_alloc&) {
        checkpoint.restore();
        internal::reportImportError("Shape", "could not allocate curve vertices");
    }
}

} // namespace trussc
