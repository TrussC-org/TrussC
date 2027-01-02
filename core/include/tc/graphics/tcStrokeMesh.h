#pragma once

// This file is included from TrussC.h

#include <vector>
#include <cmath>
#include <algorithm>

namespace trussc {

// =============================================================================
// StrokeMesh - Class to generate triangle mesh with width from Polyline
// =============================================================================

class StrokeMesh {
public:
    // Processing / NanoVG-like style definitions
    enum CapType {
        CAP_BUTT,   // Butt (standard: cut flat)
        CAP_ROUND,  // Round (semicircle)
        CAP_SQUARE  // Square (extend by width)
    };

    enum JoinType {
        JOIN_MITER, // Miter (pointed sharp corners)
        JOIN_ROUND, // Round (rounded corners)
        JOIN_BEVEL  // Bevel (flat cut corners)
    };

    // =========================================================================
    // Constructor
    // =========================================================================

    StrokeMesh() {
        strokeWidth_ = 2.0f;
        strokeColor_ = Color(1.0f, 1.0f, 1.0f, 1.0f);
        startCapType_ = endCapType_ = CAP_BUTT;
        joinType_ = JOIN_MITER;
        miterLimit_ = 10.0f;
        bClosed_ = false;
        bDirty_ = true;

        polylines_.push_back(Path());
    }

    StrokeMesh(const Path& polyline) : StrokeMesh() {
        setShape(polyline);
    }

    // =========================================================================
    // Settings
    // =========================================================================

    StrokeMesh& setWidth(float width) {
        strokeWidth_ = width;
        bDirty_ = true;
        return *this;
    }

    StrokeMesh& setColor(const Color& color) {
        strokeColor_ = color;
        bDirty_ = true;
        return *this;
    }

    StrokeMesh& setCapType(CapType type) {
        startCapType_ = endCapType_ = type;
        bDirty_ = true;
        return *this;
    }

    StrokeMesh& setJoinType(JoinType type) {
        joinType_ = type;
        joins_.clear();
        bDirty_ = true;
        return *this;
    }

    StrokeMesh& setCapType(StrokeCap type) {
        switch (type) {
            case StrokeCap::Round: return setCapType(CAP_ROUND);
            case StrokeCap::Square: return setCapType(CAP_SQUARE);
            default: return setCapType(CAP_BUTT);
        }
    }

    StrokeMesh& setJoinType(StrokeJoin type) {
        switch (type) {
            case StrokeJoin::Round: return setJoinType(JOIN_ROUND);
            case StrokeJoin::Bevel: return setJoinType(JOIN_BEVEL);
            default: return setJoinType(JOIN_MITER);
        }
    }

    // How much sharpness to allow with Miter Join
    StrokeMesh& setMiterLimit(float limit) {
        miterLimit_ = limit;
        bDirty_ = true;
        return *this;
    }

    // =========================================================================
    // Input
    // =========================================================================

    StrokeMesh& addVertex(float x, float y, float z = 0) {
        return addVertex(Vec3{x, y, z});
    }

    StrokeMesh& addVertex(const Vec3& p) {
        if (polylines_.empty()) {
            polylines_.push_back(Path());
        }
        polylines_[0].addVertex(p);
        bDirty_ = true;
        return *this;
    }

    StrokeMesh& addVertex(const Vec2& p) {
        return addVertex(Vec3{p.x, p.y, 0});
    }

    // Add vertex and width together (for variable width strokes)
    StrokeMesh& addVertexWithWidth(float x, float y, float width) {
        return addVertexWithWidth(Vec3{x, y, 0}, width);
    }

    StrokeMesh& addVertexWithWidth(const Vec3& p, float width) {
        if (polylines_.empty()) {
            polylines_.push_back(Path());
        }
        polylines_[0].addVertex(p);
        widths_.push_back(width);
        bDirty_ = true;
        return *this;
    }

    // Set width array directly
    StrokeMesh& setWidths(const std::vector<float>& w) {
        widths_ = w;
        bDirty_ = true;
        return *this;
    }

    // Set and overwrite existing shape
    StrokeMesh& setShape(const Path& polyline) {
        polylines_.clear();
        polylines_.push_back(polyline);
        widths_.clear();
        colors_.clear();
        joins_.clear();
        bClosed_ = polyline.isClosed();
        bDirty_ = true;
        return *this;
    }

    // Whether to make closed shape
    StrokeMesh& setClosed(bool closed) {
        bClosed_ = closed;
        bDirty_ = true;
        return *this;
    }

    // Clear
    StrokeMesh& clear() {
        polylines_.clear();
        polylines_.push_back(Path());
        widths_.clear();
        colors_.clear();
        joins_.clear();
        mesh_.clear();
        bDirty_ = true;
        return *this;
    }

    // =========================================================================
    // Update and Draw (Core)
    // =========================================================================

    void update() {
        if (!bDirty_) return;

        mesh_.clear();
        mesh_.setMode(PrimitiveMode::Triangles);

        // Prepare width per vertex (fill with default if not specified)
        std::vector<float> vertWidths;
        int totalVerts = 0;
        for (auto& pl : polylines_) {
            totalVerts += pl.size();
        }

        if (widths_.empty()) {
            vertWidths.resize(totalVerts, strokeWidth_);
        } else if ((int)widths_.size() < totalVerts) {
            vertWidths = widths_;
            vertWidths.resize(totalVerts, strokeWidth_);
        } else {
            vertWidths = widths_;
        }

        int widthOffset = 0;
        for (auto& pl : polylines_) {
            if (pl.size() < 2) continue;

            if (bClosed_ && !pl.isClosed()) {
                pl.setClosed(true);
            }

            std::vector<float> plWidths(vertWidths.begin() + widthOffset,
                                        vertWidths.begin() + widthOffset + pl.size());
            appendStrokeToMesh(pl, mesh_, plWidths, widthOffset);
            widthOffset += pl.size();
        }

        bDirty_ = false;
    }

    void draw() {
        if (internal::isAutomaticShadowReplay()) return;
        mesh_.draw();
    }

    // =========================================================================
    // Accessors
    // =========================================================================

    Mesh& getMesh() {
        return mesh_;
    }

    std::vector<Path>& getPolylines() {
        return polylines_;
    }

private:
    // endStroke supplies the style captured by vertex(); direct input stays uniform.
    friend void endStroke(bool close);

    std::vector<Path> polylines_;
    std::vector<float> widths_;
    std::vector<Color> colors_;
    std::vector<JoinType> joins_;
    Mesh mesh_;

    float strokeWidth_;
    Color strokeColor_;
    CapType startCapType_, endCapType_;
    JoinType joinType_;
    float miterLimit_;
    bool bClosed_;
    bool bDirty_;

    // Calculate normal vector
    Vec3 getNormal(const Vec3& p1, const Vec3& p2) {
        Vec3 dir = p2 - p1;
        float len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
        if (len > 0) {
            dir.x /= len;
            dir.y /= len;
            dir.z /= len;
        }
        return Vec3{-dir.y, dir.x, 0.0f};
    }

    // Normalize vector
    Vec3 normalize(const Vec3& v) {
        float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
        if (len > 0) {
            return Vec3{v.x / len, v.y / len, v.z / len};
        }
        return v;
    }

    // Dot product
    float dot(const Vec3& a, const Vec3& b) {
        return a.x * b.x + a.y * b.y + a.z * b.z;
    }

    // Add triangle
    void addTriangle(Mesh& mesh, const Vec3& a, const Vec3& b, const Vec3& c, const Color& color) {
        addTriangle(mesh, a, b, c, color, color, color);
    }

    void addTriangle(Mesh& mesh, const Vec3& a, const Vec3& b, const Vec3& c,
                     const Color& colorA, const Color& colorB, const Color& colorC) {
        mesh.addVertex(a);
        mesh.addColor(colorA);
        mesh.addVertex(b);
        mesh.addColor(colorB);
        mesh.addVertex(c);
        mesh.addColor(colorC);
    }

    // Main stroke generation logic
    void appendStrokeToMesh(const Path& pl, Mesh& targetMesh, const std::vector<float>& vertWidths, size_t vertexOffset) {
        const auto& srcVerts = pl.getVertices();
        if (srcVerts.size() < 2) return;

        // Filter out points that are too close together (prevents jagged strokes)
        // Minimum distance is proportional to stroke width to avoid self-intersection
        std::vector<Vec3> verts;
        std::vector<float> filteredWidths;
        std::vector<Color> filteredColors;
        std::vector<JoinType> filteredJoins;
        verts.reserve(srcVerts.size());
        filteredWidths.reserve(vertWidths.size());
        filteredColors.reserve(srcVerts.size());
        filteredJoins.reserve(srcVerts.size());

        for (size_t i = 0; i < srcVerts.size(); i++) {
            float w = (i < vertWidths.size()) ? vertWidths[i] : strokeWidth_;
            const Color color = i + vertexOffset < colors_.size() ? colors_[i + vertexOffset] : strokeColor_;
            const JoinType join = i + vertexOffset < joins_.size() ? joins_[i + vertexOffset] : joinType_;
            if (verts.empty()) {
                verts.push_back(srcVerts[i]);
                filteredWidths.push_back(w);
                filteredColors.push_back(color);
                filteredJoins.push_back(join);
            } else {
                // Skip only if exactly same position (distance ~= 0)
                Vec3 diff = srcVerts[i] - verts.back();
                float distSq = diff.x * diff.x + diff.y * diff.y + diff.z * diff.z;
                if (distSq > 0.0001f) {  // epsilon for floating point comparison
                    verts.push_back(srcVerts[i]);
                    filteredWidths.push_back(w);
                    filteredColors.push_back(color);
                    filteredJoins.push_back(join);
                }
            }
        }

        int numVerts = (int)verts.size();
        if (numVerts < 2) return;

        // Use filtered widths
        auto getHalfWidth = [&](int idx) -> float {
            if (idx < 0) idx += numVerts;
            idx = idx % numVerts;
            if (idx < (int)filteredWidths.size()) return filteredWidths[idx] * 0.5f;
            return strokeWidth_ * 0.5f;
        };

        bool isClosed = pl.isClosed();
        int numSegments = isClosed ? numVerts : numVerts - 1;

        auto miterPoints = [&](int i, Vec3& leftPt, Vec3& rightPt) {
            Vec3 curr = verts[i];

            float hw = getHalfWidth(i);

            int prevIdx = (i == 0) ? (isClosed ? numVerts - 1 : 0) : i - 1;
            int nextIdx = (i == numVerts - 1) ? (isClosed ? 0 : numVerts - 1) : i + 1;

            Vec3 prev = verts[prevIdx];
            Vec3 next = verts[nextIdx];

            if (!isClosed && i == 0) {
                Vec3 normal = getNormal(curr, next);
                leftPt = Vec3{curr.x + normal.x * hw, curr.y + normal.y * hw, curr.z};
                rightPt = Vec3{curr.x - normal.x * hw, curr.y - normal.y * hw, curr.z};
            }
            else if (!isClosed && i == numVerts - 1) {
                Vec3 normal = getNormal(prev, curr);
                leftPt = Vec3{curr.x + normal.x * hw, curr.y + normal.y * hw, curr.z};
                rightPt = Vec3{curr.x - normal.x * hw, curr.y - normal.y * hw, curr.z};
            }
            else {
                Vec3 n1 = getNormal(prev, curr);
                Vec3 n2 = getNormal(curr, next);
                Vec3 avgNormal = normalize(Vec3{n1.x + n2.x, n1.y + n2.y, n1.z + n2.z});

                float dotVal = dot(n1, avgNormal);
                if (dotVal < 0.001f) dotVal = 0.001f;
                float miterLength = 1.0f / dotVal;

                if (miterLength <= miterLimit_) {
                    // Both sides extend to the miter point — this preserves the
                    // perpendicular stroke width across the join. Using avgNormal
                    // on the inside (shorter) would pinch the stroke thinner near
                    // the joint. Inner vertex may overshoot the spine on sharp
                    // angles (self-intersecting geometry), but the rasterized area
                    // is still correct; miterLimit_ guards against extreme cases.
                    Vec3 miterNormal = Vec3{avgNormal.x * miterLength, avgNormal.y * miterLength, avgNormal.z * miterLength};
                    leftPt = Vec3{curr.x + miterNormal.x * hw, curr.y + miterNormal.y * hw, curr.z};
                    rightPt = Vec3{curr.x - miterNormal.x * hw, curr.y - miterNormal.y * hw, curr.z};
                } else {
                    leftPt = Vec3{curr.x + avgNormal.x * hw, curr.y + avgNormal.y * hw, curr.z};
                    rightPt = Vec3{curr.x - avgNormal.x * hw, curr.y - avgNormal.y * hw, curr.z};
                }
            }
        };

        // Draw each segment independently
        for (int seg = 0; seg < numSegments; seg++) {
            int i0 = seg;
            int i1 = (seg + 1) % numVerts;

            Vec3 p0 = verts[i0];
            Vec3 p1 = verts[i1];
            Vec3 n = getNormal(p0, p1);

            float hw0 = getHalfWidth(i0);
            float hw1 = getHalfWidth(i1);

            Vec3 left0 = Vec3{p0.x + n.x * hw0, p0.y + n.y * hw0, p0.z};
            Vec3 right0 = Vec3{p0.x - n.x * hw0, p0.y - n.y * hw0, p0.z};
            Vec3 left1 = Vec3{p1.x + n.x * hw1, p1.y + n.y * hw1, p1.z};
            Vec3 right1 = Vec3{p1.x - n.x * hw1, p1.y - n.y * hw1, p1.z};

            // Miter corners share a cross-section between adjacent segments.
            // Round/bevel corners keep their original segment ends and fill below.
            if (filteredJoins[i0] == JOIN_MITER) miterPoints(i0, left0, right0);
            if (filteredJoins[i1] == JOIN_MITER) miterPoints(i1, left1, right1);

            addTriangle(targetMesh, left0, right0, left1, filteredColors[i0], filteredColors[i0], filteredColors[i1]);
            addTriangle(targetMesh, right0, right1, left1, filteredColors[i0], filteredColors[i1], filteredColors[i1]);
        }

        // Corner processing
        for (int i = 0; i < numVerts; i++) {
            bool isEndpoint = !isClosed && (i == 0 || i == numVerts - 1);
            if (isEndpoint || filteredJoins[i] == JOIN_MITER) continue;
            const JoinType join = filteredJoins[i];

            int currSeg = i;
            if (!isClosed && currSeg >= numSegments) continue;

            Vec3 prev = verts[(i - 1 + numVerts) % numVerts];
            Vec3 curr = verts[i];
            Vec3 next = verts[(i + 1) % numVerts];

            Vec3 n1 = getNormal(prev, curr);
            Vec3 n2 = getNormal(curr, next);

            float hw = getHalfWidth(i);

            Vec3 d1 = normalize(Vec3{curr.x - prev.x, curr.y - prev.y, curr.z - prev.z});
            Vec3 d2 = normalize(Vec3{next.x - curr.x, next.y - curr.y, next.z - curr.z});
            float cross = d1.x * d2.y - d1.y * d2.x;
            float dotDir = d1.x * d2.x + d1.y * d2.y;

            // Near 180-degree turn: need to fill both sides
            bool is180Turn = (dotDir < -0.5f && std::abs(cross) < 0.5f);

            bool turnsLeft = cross < 0;

            // For 180-degree turn, we need to fill both sides
            if (is180Turn) {
                Vec3 leftP1 = Vec3{curr.x + n1.x * hw, curr.y + n1.y * hw, curr.z};
                Vec3 leftP2 = Vec3{curr.x + n2.x * hw, curr.y + n2.y * hw, curr.z};
                Vec3 rightP1 = Vec3{curr.x - n1.x * hw, curr.y - n1.y * hw, curr.z};
                Vec3 rightP2 = Vec3{curr.x - n2.x * hw, curr.y - n2.y * hw, curr.z};

                if (join == JOIN_ROUND) {
                    // Draw semicircles on both sides
                    float angleL1 = std::atan2(n1.y, n1.x);
                    float angleL2 = std::atan2(n2.y, n2.x);
                    float deltaL = angleL2 - angleL1;
                    while (deltaL > HALF_TAU) deltaL -= TAU;
                    while (deltaL < -HALF_TAU) deltaL += TAU;

                    int segments = std::max(8, (int)(hw * 2));
                    for (int j = 0; j < segments; j++) {
                        float t1 = (float)j / segments;
                        float t2 = (float)(j + 1) / segments;
                        float a1 = angleL1 + deltaL * t1;
                        float a2 = angleL1 + deltaL * t2;
                        Vec3 pt1 = Vec3{curr.x + std::cos(a1) * hw, curr.y + std::sin(a1) * hw, curr.z};
                        Vec3 pt2 = Vec3{curr.x + std::cos(a2) * hw, curr.y + std::sin(a2) * hw, curr.z};
                        addTriangle(targetMesh, curr, pt1, pt2, filteredColors[i]);
                    }

                    float angleR1 = angleL1 + HALF_TAU;
                    float angleR2 = angleL2 + HALF_TAU;
                    float deltaR = angleR2 - angleR1;
                    while (deltaR > HALF_TAU) deltaR -= TAU;
                    while (deltaR < -HALF_TAU) deltaR += TAU;

                    for (int j = 0; j < segments; j++) {
                        float t1 = (float)j / segments;
                        float t2 = (float)(j + 1) / segments;
                        float a1 = angleR1 + deltaR * t1;
                        float a2 = angleR1 + deltaR * t2;
                        Vec3 pt1 = Vec3{curr.x + std::cos(a1) * hw, curr.y + std::sin(a1) * hw, curr.z};
                        Vec3 pt2 = Vec3{curr.x + std::cos(a2) * hw, curr.y + std::sin(a2) * hw, curr.z};
                        addTriangle(targetMesh, curr, pt1, pt2, filteredColors[i]);
                    }
                } else {
                    // BEVEL or MITER: just fill with triangles on both sides
                    addTriangle(targetMesh, curr, leftP1, leftP2, filteredColors[i]);
                    addTriangle(targetMesh, curr, rightP1, rightP2, filteredColors[i]);
                }
                continue;
            }

            Vec3 innerP1, innerP2;
            if (turnsLeft) {
                innerP1 = Vec3{curr.x - n1.x * hw, curr.y - n1.y * hw, curr.z};
                innerP2 = Vec3{curr.x - n2.x * hw, curr.y - n2.y * hw, curr.z};
            } else {
                innerP1 = Vec3{curr.x + n1.x * hw, curr.y + n1.y * hw, curr.z};
                innerP2 = Vec3{curr.x + n2.x * hw, curr.y + n2.y * hw, curr.z};
            }
            addTriangle(targetMesh, curr, innerP1, innerP2, filteredColors[i]);

            Vec3 outerP1 = turnsLeft ? Vec3{curr.x + n1.x * hw, curr.y + n1.y * hw, curr.z}
                                     : Vec3{curr.x - n1.x * hw, curr.y - n1.y * hw, curr.z};
            Vec3 outerP2 = turnsLeft ? Vec3{curr.x + n2.x * hw, curr.y + n2.y * hw, curr.z}
                                     : Vec3{curr.x - n2.x * hw, curr.y - n2.y * hw, curr.z};

            if (join == JOIN_BEVEL) {
                addTriangle(targetMesh, curr, outerP1, outerP2, filteredColors[i]);
            }
            else if (join == JOIN_ROUND) {
                int segments = std::max(8, (int)(hw * 2));

                Vec3 dir1 = normalize(Vec3{outerP1.x - curr.x, outerP1.y - curr.y, 0});
                Vec3 dir2 = normalize(Vec3{outerP2.x - curr.x, outerP2.y - curr.y, 0});
                float angle1 = std::atan2(dir1.y, dir1.x);
                float angle2 = std::atan2(dir2.y, dir2.x);

                float deltaAngle = angle2 - angle1;
                while (deltaAngle > HALF_TAU) deltaAngle -= TAU;
                while (deltaAngle < -HALF_TAU) deltaAngle += TAU;

                for (int j = 0; j < segments; j++) {
                    float t1 = (float)j / segments;
                    float t2 = (float)(j + 1) / segments;
                    float a1 = angle1 + deltaAngle * t1;
                    float a2 = angle1 + deltaAngle * t2;

                    Vec3 pt1 = Vec3{curr.x + std::cos(a1) * hw, curr.y + std::sin(a1) * hw, curr.z};
                    Vec3 pt2 = Vec3{curr.x + std::cos(a2) * hw, curr.y + std::sin(a2) * hw, curr.z};

                    addTriangle(targetMesh, curr, pt1, pt2, filteredColors[i]);
                }
            }
        }

        // Cap processing (ends of open lines)
        if (!isClosed) {
            float startHW = getHalfWidth(0);
            Vec3 startDir = normalize(Vec3{verts[1].x - verts[0].x, verts[1].y - verts[0].y, verts[1].z - verts[0].z});
            Vec3 startNormal = getNormal(verts[0], verts[1]);

            if (startCapType_ == CAP_SQUARE) {
                Vec3 left = Vec3{verts[0].x + startNormal.x * startHW, verts[0].y + startNormal.y * startHW, verts[0].z};
                Vec3 right = Vec3{verts[0].x - startNormal.x * startHW, verts[0].y - startNormal.y * startHW, verts[0].z};
                Vec3 extLeft = Vec3{left.x - startDir.x * startHW, left.y - startDir.y * startHW, left.z};
                Vec3 extRight = Vec3{right.x - startDir.x * startHW, right.y - startDir.y * startHW, right.z};
                addTriangle(targetMesh, left, extLeft, extRight, filteredColors.front());
                addTriangle(targetMesh, left, extRight, right, filteredColors.front());
            }
            else if (startCapType_ == CAP_ROUND) {
                int segments = std::max(8, (int)(startHW * 4));
                for (int j = 0; j < segments; j++) {
                    float a1 = HALF_TAU * (float)j / segments;
                    float a2 = HALF_TAU * (float)(j + 1) / segments;

                    Vec3 pt1 = Vec3{
                        verts[0].x - startNormal.x * std::cos(a1) * startHW - startDir.x * std::sin(a1) * startHW,
                        verts[0].y - startNormal.y * std::cos(a1) * startHW - startDir.y * std::sin(a1) * startHW,
                        verts[0].z
                    };
                    Vec3 pt2 = Vec3{
                        verts[0].x - startNormal.x * std::cos(a2) * startHW - startDir.x * std::sin(a2) * startHW,
                        verts[0].y - startNormal.y * std::cos(a2) * startHW - startDir.y * std::sin(a2) * startHW,
                        verts[0].z
                    };

                    addTriangle(targetMesh, verts[0], pt1, pt2, filteredColors.front());
                }
            }

            // End point
            int last = numVerts - 1;
            float endHW = getHalfWidth(last);
            Vec3 endDir = normalize(Vec3{verts[last].x - verts[last - 1].x, verts[last].y - verts[last - 1].y, verts[last].z - verts[last - 1].z});
            Vec3 endNormal = getNormal(verts[last - 1], verts[last]);

            if (endCapType_ == CAP_SQUARE) {
                Vec3 left = Vec3{verts[last].x + endNormal.x * endHW, verts[last].y + endNormal.y * endHW, verts[last].z};
                Vec3 right = Vec3{verts[last].x - endNormal.x * endHW, verts[last].y - endNormal.y * endHW, verts[last].z};
                Vec3 extLeft = Vec3{left.x + endDir.x * endHW, left.y + endDir.y * endHW, left.z};
                Vec3 extRight = Vec3{right.x + endDir.x * endHW, right.y + endDir.y * endHW, right.z};
                addTriangle(targetMesh, left, right, extRight, filteredColors.back());
                addTriangle(targetMesh, left, extRight, extLeft, filteredColors.back());
            }
            else if (endCapType_ == CAP_ROUND) {
                int segments = std::max(8, (int)(endHW * 4));
                for (int j = 0; j < segments; j++) {
                    float a1 = HALF_TAU * (float)j / segments;
                    float a2 = HALF_TAU * (float)(j + 1) / segments;

                    Vec3 pt1 = Vec3{
                        verts[last].x + endNormal.x * std::cos(a1) * endHW + endDir.x * std::sin(a1) * endHW,
                        verts[last].y + endNormal.y * std::cos(a1) * endHW + endDir.y * std::sin(a1) * endHW,
                        verts[last].z
                    };
                    Vec3 pt2 = Vec3{
                        verts[last].x + endNormal.x * std::cos(a2) * endHW + endDir.x * std::sin(a2) * endHW,
                        verts[last].y + endNormal.y * std::cos(a2) * endHW + endDir.y * std::sin(a2) * endHW,
                        verts[last].z
                    };

                    addTriangle(targetMesh, verts[last], pt1, pt2, filteredColors.back());
                }
            }
        }
    }
};

// ===========================================================================
// endStroke() implementation (uses StrokeMesh)
// ===========================================================================
inline void endStroke(bool close) {
    auto& wctx = internal::currentWindowContext();
    if (!wctx.strokeStarted || wctx.strokeVertices.empty()) {
        wctx.strokeStarted = false;
        return;
    }

    auto& verts = wctx.strokeVertices;
    if (verts.size() < 2) {
        wctx.strokeVertices.clear();
        wctx.strokeStarted = false;
        return;
    }

    // When closing, drop a trailing duplicate of the first vertex so that
    // the natural idiom
    //     for (int i = 0; i <= N; i++) vertex(cos(TAU*i/N), sin(TAU*i/N));
    //     endStroke(true);
    // doesn't produce a degenerate zero-length segment between the last and
    // first vertex (which used to cause a NaN normal at the closing join
    // and render as a spike/notch). Tolerance is tied to the stroke width
    // so sub-pixel duplicates count regardless of coordinate scale.
    if (close && verts.size() >= 3) {
        const auto& a = verts.front().pos;
        const auto& b = verts.back().pos;
        const float dx = a.x - b.x;
        const float dy = a.y - b.y;
        const float w  = verts.back().width;
        const float tol = std::max(1e-4f, w * 0.01f);
        if (dx * dx + dy * dy < tol * tol) {
            verts.pop_back();
        }
    }

    // Convert StrokeCap to StrokeMesh::CapType
    auto toMeshCap = [](StrokeCap cap) -> StrokeMesh::CapType {
        switch (cap) {
            case StrokeCap::Round:  return StrokeMesh::CAP_ROUND;
            case StrokeCap::Square: return StrokeMesh::CAP_SQUARE;
            default:                return StrokeMesh::CAP_BUTT;
        }
    };

    // Convert StrokeJoin to StrokeMesh::JoinType
    auto toMeshJoin = [](StrokeJoin join) -> StrokeMesh::JoinType {
        switch (join) {
            case StrokeJoin::Round: return StrokeMesh::JOIN_ROUND;
            case StrokeJoin::Bevel: return StrokeMesh::JOIN_BEVEL;
            default:                return StrokeMesh::JOIN_MITER;
        }
    };

    // Build StrokeMesh from stroke vertices
    StrokeMesh stroke;
    stroke.startCapType_ = toMeshCap(verts.front().cap);
    stroke.endCapType_ = toMeshCap(verts.back().cap);

    // Keep each captured style paired with its source position.
    stroke.colors_.reserve(verts.size());
    stroke.joins_.reserve(verts.size());
    for (auto& v : verts) {
        stroke.addVertexWithWidth(v.pos, v.width);
        stroke.colors_.push_back(v.color);
        stroke.joins_.push_back(toMeshJoin(v.join));
    }

    if (close) {
        stroke.setClosed(true);
    }

    stroke.update();
    stroke.draw();

    wctx.strokeVertices.clear();
    wctx.strokeStarted = false;
}

class StrokeScope;
TC_LUA_SKIP [[nodiscard]] inline StrokeScope scopedStroke(bool close = false);

class [[nodiscard]] TC_LUA_SKIP StrokeScope {
public:
    ~StrokeScope() { if (!internal::frameworkShutdown()) endStroke(close_); }
    StrokeScope(const StrokeScope&) = delete;
    StrokeScope& operator=(const StrokeScope&) = delete;
    StrokeScope(StrokeScope&&) = delete;
    StrokeScope& operator=(StrokeScope&&) = delete;

private:
    explicit StrokeScope(bool close) : close_(close) { beginStroke(); }
    friend StrokeScope scopedStroke(bool close);
    bool close_;
};

TC_LUA_SKIP [[nodiscard]] inline StrokeScope scopedStroke(bool close) { return StrokeScope(close); }

// ===========================================================================
// drawStroke() - Draw a single line segment with stroke style
// ===========================================================================
inline void drawStroke(float x1, float y1, float x2, float y2) {
    beginStroke();
    vertex(x1, y1);
    vertex(x2, y2);
    endStroke();
}

inline void drawStroke(const Vec2& p1, const Vec2& p2) {
    drawStroke(p1.x, p1.y, p2.x, p2.y);
}

} // namespace trussc
