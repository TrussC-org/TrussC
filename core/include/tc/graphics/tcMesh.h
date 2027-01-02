#pragma once

// This file is included from TrussC.h
// Note: tcTexture.h and tcImage.h must be included before this file

#include <cstdint>
#include <optional>
#include <vector>
#include "tcPath.h"   // for the out-of-line Path::toFillMesh() definition below

namespace trussc {

// Primitive mode
enum class PrimitiveMode {
    Triangles,
    TriangleStrip,
    TriangleFan,
    Lines,
    LineStrip,
    LineLoop,
    Points
};

namespace internal {

void drawAutomaticShadowMesh(const Mesh& mesh, const Texture* texture = nullptr);

// Direction-equivalent inverse transpose, including mirrors. Keeping the
// cofactor avoids inversion and also supports singular transforms.
inline Mat4 meshNormalMatrix(const Mat4& m) {
    // Divide by the largest entry first so a small uniform scale doesn't
    // shrink the result below the zero check (the direction is unchanged).
    float largest = 0.0f;
    for (int row = 0; row < 3; ++row)
        for (int col = 0; col < 3; ++col)
            largest = std::max(largest, std::abs(m.m[row * 4 + col]));
    const float unit = largest > 0.0f ? 1.0f / largest : 0.0f;
    const Vec3 column0(m.m[0] * unit, m.m[4] * unit, m.m[8] * unit);
    const Vec3 column1(m.m[1] * unit, m.m[5] * unit, m.m[9] * unit);
    const Vec3 column2(m.m[2] * unit, m.m[6] * unit, m.m[10] * unit);
    // A mirror (det < 0) flips the cofactor; negate it so normals keep the
    // inverse-transpose direction and stay outward, like Mesh::scale(-1, 1, 1).
    const float sign = column0.dot(column1.cross(column2)) < 0.0f ? -1.0f : 1.0f;
    const Vec3 cofactor0 = column1.cross(column2) * sign;
    const Vec3 cofactor1 = column2.cross(column0) * sign;
    const Vec3 cofactor2 = column0.cross(column1) * sign;
    return Mat4(
        cofactor0.x, cofactor1.x, cofactor2.x, 0,
        cofactor0.y, cofactor1.y, cofactor2.y, 0,
        cofactor0.z, cofactor1.z, cofactor2.z, 0,
        0, 0, 0, 1);
}

inline Vec3 transformMeshNormal(const Mat4& normalMatrix, const Vec3& normal) {
    const Vec3 transformed = normalMatrix * normal;
    const float length = transformed.length();
    return length > 1e-12f ? transformed / length : normal;
}

inline bool isLineMesh(PrimitiveMode mode) {
    return mode == PrimitiveMode::Lines || mode == PrimitiveMode::LineStrip ||
           mode == PrimitiveMode::LineLoop;
}

// Normalize topology without modifying the mesh's public index data.
inline std::vector<unsigned int> meshListIndices(PrimitiveMode mode, size_t vertexCount,
                                                const std::vector<unsigned int>& indices) {
    const size_t n = indices.empty() ? vertexCount : indices.size();
    auto index = [&](size_t i) { return indices.empty() ? static_cast<unsigned int>(i) : indices[i]; };
    std::vector<unsigned int> result;
    switch (mode) {
        case PrimitiveMode::TriangleStrip:
        case PrimitiveMode::TriangleFan:
            if (n < 3) return result;
            result.reserve((n - 2) * 3);
            for (size_t i = 0; i + 2 < n; ++i) {
                if (mode == PrimitiveMode::TriangleFan) {
                    result.insert(result.end(), {index(0), index(i + 1), index(i + 2)});
                } else if (i % 2) {
                    result.insert(result.end(), {index(i + 1), index(i), index(i + 2)});
                } else {
                    result.insert(result.end(), {index(i), index(i + 1), index(i + 2)});
                }
            }
            break;
        case PrimitiveMode::LineStrip:
        case PrimitiveMode::LineLoop:
            if (n < 2) return result;
            result.reserve((n - 1 + (mode == PrimitiveMode::LineLoop)) * 2);
            for (size_t i = 0; i + 1 < n; ++i) {
                result.insert(result.end(), {index(i), index(i + 1)});
            }
            if (mode == PrimitiveMode::LineLoop) {
                result.insert(result.end(), {index(n - 1), index(0)});
            }
            break;
        default:
            result.reserve(n);
            for (size_t i = 0; i < n; ++i) result.push_back(index(i));
            break;
    }
    return result;
}

} // namespace internal

// Mesh - Class with vertices, colors, and indices
class Mesh {
public:
    Mesh() : mode_(PrimitiveMode::Triangles) {}

    ~Mesh() {
        releaseGpuBuffers();
    }

    // Copy does not transfer GPU buffers; the copy starts out dirty and will
    // re-upload on next GpuPbr draw. This matches VBO ownership semantics.
    Mesh(const Mesh& other)
        : mode_(other.mode_),
          vertices_(other.vertices_),
          normals_(other.normals_),
          colors_(other.colors_),
          indices_(other.indices_),
          texCoords_(other.texCoords_),
          tangents_(other.tangents_) {}

    Mesh& operator=(const Mesh& other) {
        if (this == &other) return *this;
        releaseGpuBuffers();
        mode_ = other.mode_;
        vertices_ = other.vertices_;
        normals_ = other.normals_;
        colors_ = other.colors_;
        indices_ = other.indices_;
        texCoords_ = other.texCoords_;
        tangents_ = other.tangents_;
        markChanged();
        return *this;
    }

    Mesh(Mesh&& other) noexcept
        : mode_(other.mode_),
          vertices_(std::move(other.vertices_)),
          normals_(std::move(other.normals_)),
          colors_(std::move(other.colors_)),
          indices_(std::move(other.indices_)),
          texCoords_(std::move(other.texCoords_)),
          tangents_(std::move(other.tangents_)),
          vbuf_(other.vbuf_),
          ibuf_(other.ibuf_),
          gpuVertexCount_(other.gpuVertexCount_),
          gpuIndexCount_(other.gpuIndexCount_),
          dataRevision_(other.dataRevision_),
          gpuRevision_(other.gpuRevision_),
          pbuf_(other.pbuf_),
          gpuPointCount_(other.gpuPointCount_),
          pointGpuRevision_(other.pointGpuRevision_) {
        other.vbuf_ = {};
        other.ibuf_ = {};
        other.gpuVertexCount_ = 0;
        other.gpuIndexCount_ = 0;
        other.pbuf_ = {};
        other.gpuPointCount_ = 0;
        other.markChanged();
    }

    Mesh& operator=(Mesh&& other) noexcept {
        if (this == &other) return *this;
        releaseGpuBuffers();
        mode_ = other.mode_;
        vertices_ = std::move(other.vertices_);
        normals_ = std::move(other.normals_);
        colors_ = std::move(other.colors_);
        indices_ = std::move(other.indices_);
        texCoords_ = std::move(other.texCoords_);
        tangents_ = std::move(other.tangents_);
        vbuf_ = other.vbuf_;
        ibuf_ = other.ibuf_;
        gpuVertexCount_ = other.gpuVertexCount_;
        gpuIndexCount_ = other.gpuIndexCount_;
        // Assignment changes this mesh even when both objects have the same
        // revision. Preserve the transferred buffers' clean/stale state.
        const bool gpuClean = other.gpuRevision_ == other.dataRevision_;
        const bool pointsClean = other.pointGpuRevision_ == other.dataRevision_;
        markChanged();
        gpuRevision_ = gpuClean ? dataRevision_ : dataRevision_ - 1;
        pbuf_ = other.pbuf_;
        gpuPointCount_ = other.gpuPointCount_;
        pointGpuRevision_ = pointsClean ? dataRevision_ : dataRevision_ - 1;
        other.vbuf_ = {};
        other.ibuf_ = {};
        other.gpuVertexCount_ = 0;
        other.gpuIndexCount_ = 0;
        other.pbuf_ = {};
        other.gpuPointCount_ = 0;
        other.markChanged();
        return *this;
    }

    // Mode settings
    Mesh& setMode(PrimitiveMode mode) {
        mode_ = mode;
        markChanged();
        return *this;
    }

    PrimitiveMode getMode() const {
        return mode_;
    }

    // ---------------------------------------------------------------------------
    // Vertices
    // ---------------------------------------------------------------------------
    Mesh& addVertex(float x, float y, float z = 0.0f) {
        vertices_.push_back(Vec3{x, y, z});
        markChanged();
        return *this;
    }

    Mesh& addVertex(const Vec2& v) {
        vertices_.push_back(Vec3{v.x, v.y, 0.0f});
        markChanged();
        return *this;
    }

    Mesh& addVertex(const Vec3& v) {
        vertices_.push_back(v);
        markChanged();
        return *this;
    }

    Mesh& addVertices(const std::vector<Vec3>& verts) {
        for (const auto& v : verts) {
            vertices_.push_back(v);
        }
        markChanged();
        return *this;
    }

    // Non-const access marks the mesh changed (writes through the reference
    // are uploaded on the next GPU draw). To only read, use a const Mesh&
    // (or std::as_const(mesh).getVertices()).
    std::vector<Vec3>& getVertices() { markChanged(); return vertices_; }
    const std::vector<Vec3>& getVertices() const { return vertices_; }
    int getNumVertices() const { return static_cast<int>(vertices_.size()); }

    // ---------------------------------------------------------------------------
    // Colors (vertex colors)
    // ---------------------------------------------------------------------------
    Mesh& addColor(const Color& c) {
        colors_.push_back(c);
        markChanged();
        return *this;
    }

    Mesh& addColor(float r, float g, float b, float a = 1.0f) {
        colors_.push_back(Color{r, g, b, a});
        markChanged();
        return *this;
    }

    Mesh& addColors(const std::vector<Color>& cols) {
        for (const auto& c : cols) {
            colors_.push_back(c);
        }
        markChanged();
        return *this;
    }

    // Non-const access marks the mesh changed (writes through the reference
    // are uploaded on the next GPU draw). To only read, use a const Mesh&
    // (or std::as_const(mesh).getColors()).
    std::vector<Color>& getColors() { markChanged(); return colors_; }
    const std::vector<Color>& getColors() const { return colors_; }
    int getNumColors() const { return static_cast<int>(colors_.size()); }
    bool hasColors() const { return !colors_.empty(); }

    // ---------------------------------------------------------------------------
    // Indices
    // ---------------------------------------------------------------------------
    Mesh& addIndex(unsigned int index) {
        indices_.push_back(index);
        markChanged();
        return *this;
    }

    Mesh& addIndices(const std::vector<unsigned int>& inds) {
        for (auto i : inds) {
            indices_.push_back(i);
        }
        markChanged();
        return *this;
    }

    // Add triangle (3 indices)
    Mesh& addTriangle(unsigned int i0, unsigned int i1, unsigned int i2) {
        indices_.push_back(i0);
        indices_.push_back(i1);
        indices_.push_back(i2);
        markChanged();
        return *this;
    }

    // Non-const access marks the mesh changed (writes through the reference
    // are uploaded on the next GPU draw). To only read, use a const Mesh&
    // (or std::as_const(mesh).getIndices()).
    std::vector<unsigned int>& getIndices() { markChanged(); return indices_; }
    const std::vector<unsigned int>& getIndices() const { return indices_; }
    int getNumIndices() const { return static_cast<int>(indices_.size()); }
    bool hasIndices() const { return !indices_.empty(); }

    // ---------------------------------------------------------------------------
    // Normals (for lighting)
    // ---------------------------------------------------------------------------
    Mesh& addNormal(float nx, float ny, float nz) {
        normals_.push_back(Vec3{nx, ny, nz});
        markChanged();
        return *this;
    }

    Mesh& addNormal(const Vec3& n) {
        normals_.push_back(n);
        markChanged();
        return *this;
    }

    Mesh& addNormals(const std::vector<Vec3>& norms) {
        for (const auto& n : norms) {
            normals_.push_back(n);
        }
        markChanged();
        return *this;
    }

    Mesh& setNormal(size_t index, const Vec3& n) {
        if (index < normals_.size()) {
            normals_[index] = n;
        }
        markChanged();
        return *this;
    }

    Vec3 getNormal(size_t index) const {
        if (index < normals_.size()) {
            return normals_[index];
        }
        return Vec3{0, 0, 1};  // Default: Z direction
    }

    // Non-const access marks the mesh changed (writes through the reference
    // are uploaded on the next GPU draw). To only read, use a const Mesh&
    // (or std::as_const(mesh).getNormals()).
    std::vector<Vec3>& getNormals() { markChanged(); return normals_; }
    const std::vector<Vec3>& getNormals() const { return normals_; }
    int getNumNormals() const { return static_cast<int>(normals_.size()); }
    bool hasNormals() const { return !normals_.empty(); }

    // ---------------------------------------------------------------------------
    // Texture coordinates
    // ---------------------------------------------------------------------------
    Mesh& addTexCoord(float u, float v) {
        texCoords_.push_back(Vec2{u, v});
        markChanged();
        return *this;
    }

    Mesh& addTexCoord(const Vec2& t) {
        texCoords_.push_back(t);
        markChanged();
        return *this;
    }

    // Non-const access marks the mesh changed (writes through the reference
    // are uploaded on the next GPU draw). To only read, use a const Mesh&
    // (or std::as_const(mesh).getTexCoords()).
    std::vector<Vec2>& getTexCoords() { markChanged(); return texCoords_; }
    const std::vector<Vec2>& getTexCoords() const { return texCoords_; }
    int getNumTexCoords() const { return static_cast<int>(texCoords_.size()); }
    bool hasTexCoords() const { return !texCoords_.empty(); }
    bool hasValidTexCoords() const {
        return hasTexCoords() && texCoords_.size() >= vertices_.size();
    }

    // ---------------------------------------------------------------------------
    // Tangents (for normal mapping)
    // ---------------------------------------------------------------------------
    // Vec4: xyz = tangent direction along texture U axis,
    //       w   = bitangent sign (+1 or -1) for handedness.
    // Bitangent is reconstructed in the shader: B = cross(N, T.xyz) * T.w
    Mesh& addTangent(float tx, float ty, float tz, float tw = 1.0f) {
        tangents_.push_back(Vec4{tx, ty, tz, tw});
        markChanged();
        return *this;
    }

    Mesh& addTangent(const Vec4& t) {
        tangents_.push_back(t);
        markChanged();
        return *this;
    }

    Mesh& addTangent(const Vec3& t, float w = 1.0f) {
        tangents_.push_back(Vec4{t.x, t.y, t.z, w});
        markChanged();
        return *this;
    }

    // Non-const access marks the mesh changed (writes through the reference
    // are uploaded on the next GPU draw). To only read, use a const Mesh&
    // (or std::as_const(mesh).getTangents()).
    std::vector<Vec4>& getTangents() { markChanged(); return tangents_; }
    const std::vector<Vec4>& getTangents() const { return tangents_; }
    int getNumTangents() const { return static_cast<int>(tangents_.size()); }
    bool hasTangents() const { return !tangents_.empty(); }

    // ---------------------------------------------------------------------------
    // Clear
    // ---------------------------------------------------------------------------
    Mesh& clear() {
        vertices_.clear();
        normals_.clear();
        colors_.clear();
        indices_.clear();
        texCoords_.clear();
        tangents_.clear();
        markChanged();
        return *this;
    }

    Mesh& clearVertices() { vertices_.clear(); markChanged(); return *this; }
    Mesh& clearNormals() { normals_.clear(); markChanged(); return *this; }
    Mesh& clearColors() { colors_.clear(); markChanged(); return *this; }
    Mesh& clearIndices() { indices_.clear(); markChanged(); return *this; }
    Mesh& clearTexCoords() { texCoords_.clear(); markChanged(); return *this; }
    Mesh& clearTangents() { tangents_.clear(); markChanged(); return *this; }

    // ---------------------------------------------------------------------------
    // Transform
    // ---------------------------------------------------------------------------

    /// Translate all vertices
    Mesh& translate(float x, float y, float z) {
        for (auto& v : vertices_) {
            v.x += x;
            v.y += y;
            v.z += z;
        }
        markChanged();
        return *this;
    }

    Mesh& translate(const Vec3& offset) {
        translate(offset.x, offset.y, offset.z);
        return *this;
    }

    /// Rotate around X axis (radians)
    Mesh& rotateX(float radians) {
        float c = std::cos(radians);
        float s = std::sin(radians);
        for (auto& v : vertices_) {
            float y = v.y * c - v.z * s;
            float z = v.y * s + v.z * c;
            v.y = y;
            v.z = z;
        }
        for (auto& n : normals_) {
            float y = n.y * c - n.z * s;
            float z = n.y * s + n.z * c;
            n.y = y;
            n.z = z;
        }
        markChanged();
        return *this;
    }

    /// Rotate around Y axis (radians)
    Mesh& rotateY(float radians) {
        float c = std::cos(radians);
        float s = std::sin(radians);
        for (auto& v : vertices_) {
            float x = v.x * c + v.z * s;
            float z = -v.x * s + v.z * c;
            v.x = x;
            v.z = z;
        }
        for (auto& n : normals_) {
            float x = n.x * c + n.z * s;
            float z = -n.x * s + n.z * c;
            n.x = x;
            n.z = z;
        }
        markChanged();
        return *this;
    }

    /// Rotate around Z axis (radians)
    Mesh& rotateZ(float radians) {
        float c = std::cos(radians);
        float s = std::sin(radians);
        for (auto& v : vertices_) {
            float x = v.x * c - v.y * s;
            float y = v.x * s + v.y * c;
            v.x = x;
            v.y = y;
        }
        for (auto& n : normals_) {
            float x = n.x * c - n.y * s;
            float y = n.x * s + n.y * c;
            n.x = x;
            n.y = y;
        }
        markChanged();
        return *this;
    }

    /// Scale all vertices
    Mesh& scale(float x, float y, float z) {
        for (auto& v : vertices_) {
            v.x *= x;
            v.y *= y;
            v.z *= z;
        }
        // Normals need to be renormalized if non-uniform scale
        if (x != y || y != z) {
            for (auto& n : normals_) {
                n.x /= x;
                n.y /= y;
                n.z /= z;
                float len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
                if (len > 0.0001f) {
                    n.x /= len;
                    n.y /= len;
                    n.z /= len;
                }
            }
        }
        markChanged();
        return *this;
    }

    Mesh& scale(float s) {
        scale(s, s, s);
        return *this;
    }

    Mesh& scale(const Vec3& s) {
        scale(s.x, s.y, s.z);
        return *this;
    }

    /// Apply transformation matrix to all vertices and normals
    Mesh& transform(const Mat4& m) {
        for (auto& v : vertices_) {
            v = m * v;
        }
        const Mat4 normalMatrix = internal::meshNormalMatrix(m);
        for (auto& n : normals_) n = internal::transformMeshNormal(normalMatrix, n);
        markChanged();
        return *this;
    }

    // ---------------------------------------------------------------------------
    // Append
    // ---------------------------------------------------------------------------

    /// Append another mesh to this mesh
    Mesh& append(const Mesh& other) {
        if (other.vertices_.empty()) {
            markChanged();
            return *this;
        }

        unsigned int baseIndex = static_cast<unsigned int>(vertices_.size());

        // Append vertices
        for (const auto& v : other.vertices_) {
            vertices_.push_back(v);
        }

        // Append normals
        for (const auto& n : other.normals_) {
            normals_.push_back(n);
        }

        // Keep incoming colors aligned with their vertices across uncolored gaps.
        // Trailing missing colors are resolved as white at upload/draw time.
        if (!other.colors_.empty() && colors_.size() < baseIndex) {
            colors_.resize(baseIndex, Color(1, 1, 1, 1));
        }
        for (const auto& c : other.colors_) {
            colors_.push_back(c);
        }

        // Append texcoords
        for (const auto& t : other.texCoords_) {
            texCoords_.push_back(t);
        }

        // Append tangents
        for (const auto& t : other.tangents_) {
            tangents_.push_back(t);
        }

        // Append indices with offset
        for (auto idx : other.indices_) {
            indices_.push_back(idx + baseIndex);
        }
        markChanged();
        return *this;
    }

    /// Returns true if every non-empty per-vertex array (normals, colors,
    /// texcoords, tangents) has the vertex count and every index is in range.
    /// Empty arrays mean "not used" and are valid.
    /// When false, drawing uses available values and fills missing attributes
    /// with defaults: normals (0,0,1), colors white, texcoords (0,0), tangents zero.
    /// Drawing warns about missing values and out-of-range indices.
    /// Compare getNumVertices() with getNumNormals(), getNumColors(),
    /// getNumTexCoords(), and getTangents().size() to find count mismatches.
    /// Read the draw warning to find out-of-range indices.
    /// With no normals at all, a Material mesh is valid but drawn unlit with
    /// a warning. Add normals with addNormal() / addNormals() for lighting.
    /// Validation is O(index count) after edits, O(1) while unchanged.
    /// Later edits through retained mutable references need markGpuDirty().
    bool isValid() const {
        if (validationRevision_ != dataRevision_) {
            const size_t count = vertices_.size();
            invalidAttributes_ = 0;
            const size_t sizes[] = {normals_.size(), colors_.size(),
                                    texCoords_.size(), tangents_.size()};
            for (size_t i = 0; i < 4; ++i) {
                if (sizes[i] != 0 && sizes[i] != count) invalidAttributes_ |= 1u << i;
            }
            invalidIndices_ = false;
            for (auto index : indices_) {
                if (index >= count) { invalidIndices_ = true; break; }
            }
            validationRevision_ = dataRevision_;
        }
        return invalidAttributes_ == 0 && !invalidIndices_;
    }

    // ---------------------------------------------------------------------------
    // Drawing
    // ---------------------------------------------------------------------------
    void draw() const {
        if (internal::isAutomaticShadowReplay()) {
            internal::drawAutomaticShadowMesh(*this);
            return;
        }
        validateForDraw();
        if (vertices_.empty()) return;
        warnIfMissingMaterialNormals();

        // GPU point path: a Points-mode mesh lives in a GPU buffer and is drawn
        // GPU-resident (see tcMeshPointPipeline.h) — Square/Round as billboarded
        // splats, Pixel as a true 1px point primitive.
        if (mode_ == PrimitiveMode::Points) {
            drawGpuPoints();
            return;
        }

        // GPU PBR path: requires normals and a Material.
        // Evaluated per-pixel on the GPU via the meshPbr shader.
        if (hasNormals() &&
            internal::currentWindowContext().currentMaterial) {
            drawGpuPbr();
            return;
        }

        // Normal drawing (no material set or no normals)
        drawNoLighting();
    }

    // Draw with texture
    void draw(const Texture& texture) const {
        if (internal::isAutomaticShadowReplay()) {
            internal::drawAutomaticShadowMesh(*this, &texture);
            return;
        }
        validateForDraw();
        if (vertices_.empty()) return;
        warnIfMissingMaterialNormals();
        if (mode_ == PrimitiveMode::Points) {
            drawNoLightingWithTexture(texture);
            return;
        }
        if (hasNormals() &&
            internal::currentWindowContext().currentMaterial) {
            drawGpuPbrWithBaseColorTexture(&texture);
            return;
        }
        drawNoLightingWithTexture(texture);
    }

    // Draw with image (convenience method)
    void draw(const Image& image) const {
        draw(image.getTexture());
    }

    // Normal drawing without lighting
    void drawNoLighting() const {
        if (internal::isAutomaticShadowReplay()) {
            internal::drawAutomaticShadowMesh(*this);
            return;
        }
        validateForDraw();
        if (vertices_.empty()) return;

        if (internal::isShaderActive()) {
            size_t count = hasIndices() ? indices_.size() : vertices_.size();
            size_t expansion = 1;
            if (mode_ == PrimitiveMode::TriangleFan) {
                count = hasIndices() && indices_.size() >= 3 ? indices_.size() : vertices_.size();
                count = count >= 3 ? count - 2 : 0;
                expansion = 3;
            } else if (mode_ == PrimitiveMode::LineLoop) {
                // Include the closing vertex without overflowing the input count.
                if (count == (std::numeric_limits<size_t>::max)()) return;
                ++count;
            }
            if (!internal::shaderWriter.prepare(count, expansion)) return;
        }

        const bool valid = isValid();
        // A mesh without texture coordinates writes (0,0) once after begin; otherwise write them per vertex.
        const bool useTexCoords = hasTexCoords();
        bool useColors = hasColors();
        bool useIndices = hasIndices();
        Color defColor = getColor();
        auto& writer = internal::getActiveWriter();

        // Convert PrimitiveMode to PrimitiveType and begin
        PrimitiveType primType;
        switch (mode_) {
            case PrimitiveMode::Triangles:
                primType = PrimitiveType::Triangles;
                break;
            case PrimitiveMode::TriangleStrip:
                primType = PrimitiveType::TriangleStrip;
                break;
            case PrimitiveMode::TriangleFan:
                // No direct support, expand to triangles
                drawTriangleFan(useColors, useIndices, valid, useTexCoords);
                return;
            case PrimitiveMode::Lines:
                primType = PrimitiveType::Lines;
                break;
            case PrimitiveMode::LineStrip:
                primType = PrimitiveType::LineStrip;
                break;
            case PrimitiveMode::LineLoop:
                // No direct support, use line_strip + close
                drawLineLoop(useColors, useIndices, valid, useTexCoords);
                return;
            case PrimitiveMode::Points:
                primType = PrimitiveType::Points;
                break;
        }

        writer.begin(primType);
        if (!useTexCoords) writer.texCoord(0, 0);

        // Add vertices
        if (useIndices) {
            for (auto idx : indices_) {
                if (idx < vertices_.size()) {
                    if (useColors) {
                        const Color color = valid ? colors_[idx] : drawVertexColor(idx);
                        writer.color(color.r, color.g, color.b, color.a);
                    } else {
                        writer.color(defColor.r, defColor.g, defColor.b, defColor.a);
                    }
                    if (useTexCoords) writeTexCoord(writer, idx, valid);
                    writer.vertex(vertices_[idx].x, vertices_[idx].y, vertices_[idx].z);
                }
            }
        } else {
            for (size_t i = 0; i < vertices_.size(); i++) {
                if (useColors) {
                    const Color color = valid ? colors_[i] : drawVertexColor(i);
                    writer.color(color.r, color.g, color.b, color.a);
                } else {
                    writer.color(defColor.r, defColor.g, defColor.b, defColor.a);
                }
                if (useTexCoords) writeTexCoord(writer, i, valid);
                writer.vertex(vertices_[i].x, vertices_[i].y, vertices_[i].z);
            }
        }

        writer.end();
    }

    // Draw with lighting (CPU-side lighting calculation)
    void drawWithLighting() const {
        if (internal::isAutomaticShadowReplay()) {
            internal::drawAutomaticShadowMesh(*this);
            return;
        }
        drawWithLightingTexture(nullptr);
    }

private:
    // Match Texture::draw for every sgl mesh topology, including early-return
    // fan/loop helpers and the CPU lighting fallback. Explicit blend modes
    // retain their existing source/color interpretation.
    struct ScopedTextureDraw {
        const Texture& texture;
        bool premultiplied;
        explicit ScopedTextureDraw(const Texture& source)
            : texture(source), premultiplied(source.isPremultipliedAlpha() &&
                internal::currentTarget().currentBlendMode == BlendMode::Alpha) {
            if (premultiplied) internal::loadTemporaryPipeline(internal::activePremult());
            texture.bind();
        }
        ~ScopedTextureDraw() {
            texture.unbind();
            if (premultiplied) internal::restoreCurrentPipeline();
        }
        Color color(Color value) const { return textureColor(value, premultiplied); }
    };
    static Color textureColor(Color value, bool premultiplied) {
        if (premultiplied) {
            value.r *= value.a; value.g *= value.a; value.b *= value.a;
        }
        return value;
    }

    // CPU fallback keeps the per-draw texture and material/vertex RGBA.
    void drawWithLightingTexture(const Texture* texture) const {
        validateForDraw();
        if (mode_ == PrimitiveMode::Points) {
            drawNoLighting();
            return;
        }

        // Get current transformation matrix
        Mat4 modelMatrix = ::trussc::internal::getDefaultContext().getMatrix();
        const Mat4 normalMatrix = internal::meshNormalMatrix(modelMatrix);

        const Material& baseMaterial = *internal::currentWindowContext().currentMaterial;
        Material mat = baseMaterial;
        const Color& base = baseMaterial.getBaseColor();

        std::optional<ScopedTextureDraw> textureDraw;
        if (texture) textureDraw.emplace(*texture);
        if (internal::isLineMesh(mode_)) sgl_begin_lines();
        else sgl_begin_triangles();

        auto processVertex = [&](size_t idx) {
            const Vec3& localPos = vertices_[idx];
            const Vec3 localNormal = vertexNormal(idx);

            // Transform to world coordinates
            Vec3 worldPos = modelMatrix * localPos;

            const Vec3 worldNormal = internal::transformMeshNormal(normalMatrix, localNormal);

            // Match GPU PBR: multiply RGBA, treating missing colors as white.
            const Color color = materialVertexColor(idx);
            mat.setBaseColor(Color(base.r * color.r, base.g * color.g,
                                   base.b * color.b, base.a * color.a));
            Color litColor = calculateLighting(worldPos, worldNormal, mat);
            if (textureDraw) litColor = textureDraw->color(litColor);

            if (texture) {
                const Vec2 uv = vertexTexCoord(idx);
                sgl_t2f(uv.x, uv.y);
            }
            sgl_c4f(litColor.r, litColor.g, litColor.b, litColor.a);
            sgl_v3f(localPos.x, localPos.y, localPos.z);
        };

        const auto list = internal::meshListIndices(mode_, vertices_.size(), indices_);
        // Skip invalid primitives as a whole, retaining the topology of valid ones.
        const size_t stride = internal::isLineMesh(mode_) ? 2 : 3;
        for (size_t i = 0; i + stride <= list.size(); i += stride) {
            bool valid = true;
            for (size_t j = 0; j < stride; ++j) {
                if (list[i + j] >= vertices_.size()) valid = false;
            }
            if (valid) {
                for (size_t j = 0; j < stride; ++j) processVertex(list[i + j]);
            }
        }

        sgl_end();
    }

public:
    // Draw with texture (no lighting)
    void drawNoLightingWithTexture(const Texture& texture) const {
        if (internal::isAutomaticShadowReplay()) {
            internal::drawAutomaticShadowMesh(*this, &texture);
            return;
        }
        validateForDraw();
        if (vertices_.empty()) return;
        if (internal::isShaderActive() &&
            (mode_ == PrimitiveMode::Triangles || mode_ == PrimitiveMode::TriangleStrip ||
             mode_ == PrimitiveMode::TriangleFan)) {
            // Shader::setTexture selects custom shader bindings for triangles.
            // Other topologies retain their existing textured sgl path.
            drawNoLighting();
            return;
        }

        bool useColors = hasColors();
        bool useIndices = hasIndices();
        Color defColor = getColor();

        // Enable texture
        const ScopedTextureDraw textureDraw(texture);

        // Start sokol_gl draw mode
        switch (mode_) {
            case PrimitiveMode::Triangles:
                sgl_begin_triangles();
                break;
            case PrimitiveMode::TriangleStrip:
                sgl_begin_triangle_strip();
                break;
            case PrimitiveMode::TriangleFan:
                // sokol_gl doesn't have triangle_fan, use triangles instead
                drawTriangleFanWithTexture(useColors, useIndices, defColor, textureDraw.premultiplied);
                return;
            case PrimitiveMode::Lines:
                sgl_begin_lines();
                break;
            case PrimitiveMode::LineStrip:
                sgl_begin_line_strip();
                break;
            case PrimitiveMode::LineLoop:
                // sokol_gl doesn't have line_loop, use line_strip + close
                drawLineLoopWithTexture(useColors, useIndices, defColor, textureDraw.premultiplied);
                return;
            case PrimitiveMode::Points:
                sgl_begin_points();
                break;
        }

        // Add vertices with texture coordinates (using combined API)
        if (useIndices) {
            for (auto idx : indices_) {
                if (idx < vertices_.size()) {
                    const Color col = textureDraw.color(useColors ? drawVertexColor(idx) : defColor);
                    const Vec2& tex = vertexTexCoord(idx);
                    
                    // Use combined API: position + texture + color in one call
                    sgl_v3f_t2f_c4f(vertices_[idx].x, vertices_[idx].y, vertices_[idx].z,
                                    tex.x, tex.y,
                                    col.r, col.g, col.b, col.a);
                }
            }
        } else {
            for (size_t i = 0; i < vertices_.size(); i++) {
                const Color col = textureDraw.color(useColors ? drawVertexColor(i) : defColor);
                const Vec2& tex = vertexTexCoord(i);
                
                // Use combined API: position + texture + color in one call
                sgl_v3f_t2f_c4f(vertices_[i].x, vertices_[i].y, vertices_[i].z,
                                tex.x, tex.y,
                                col.r, col.g, col.b, col.a);
            }
        }

        sgl_end();
    }

    // Wireframe drawing (draw triangle edges as lines)
    void drawWireframe() const {
        if (internal::isAutomaticShadowReplay()) return;
        validateForDraw();
        if (vertices_.empty()) return;

        // If current mode is not triangle-based, use normal draw
        if (mode_ != PrimitiveMode::Triangles &&
            mode_ != PrimitiveMode::TriangleStrip &&
            mode_ != PrimitiveMode::TriangleFan) {
            draw();
            return;
        }

        const auto list = internal::meshListIndices(mode_, vertices_.size(), indices_);
        sgl_begin_lines();
        auto emit = [&](unsigned int index) {
            const Color color = drawVertexColor(index);
            const Vec3& vertex = vertices_[index];
            sgl_c4f(color.r, color.g, color.b, color.a);
            sgl_v3f(vertex.x, vertex.y, vertex.z);
        };
        for (size_t i = 0; i + 2 < list.size(); i += 3) {
            const unsigned int i0 = list[i];
            const unsigned int i1 = list[i + 1];
            const unsigned int i2 = list[i + 2];
            if (i0 >= vertices_.size() || i1 >= vertices_.size() || i2 >= vertices_.size()) continue;
            emit(i0); emit(i1);
            emit(i1); emit(i2);
            emit(i2); emit(i0);
        }

        sgl_end();
    }

private:
    void writeTexCoord(internal::VertexWriter& writer, size_t index, bool valid) const {
        const Vec2 uv = valid ? texCoords_[index] : vertexTexCoord(index);
        writer.texCoord(uv.x, uv.y);
    }

    // Per-draw override; never changes the active Material.
    void drawGpuPbrWithBaseColorTexture(const Texture* texture) const;

    // Draw Triangle Fan as triangles
    void drawTriangleFan(bool useColors, bool useIndices, bool valid, bool useTexCoords) const {
        if (vertices_.size() < 3) return;

        Color defColor = getColor();
        auto& writer = internal::getActiveWriter();
        writer.begin(PrimitiveType::Triangles);
        if (!useTexCoords) writer.texCoord(0, 0);

        if (useIndices && indices_.size() >= 3) {
            // Using indices
            for (size_t i = 1; i < indices_.size() - 1; i++) {
                unsigned int i0 = indices_[0];
                unsigned int i1 = indices_[i];
                unsigned int i2 = indices_[i + 1];

                for (auto idx : {i0, i1, i2}) {
                    if (idx < vertices_.size()) {
                        if (useColors) {
                            const Color color = valid ? colors_[idx] : drawVertexColor(idx);
                            writer.color(color.r, color.g, color.b, color.a);
                        } else {
                            writer.color(defColor.r, defColor.g, defColor.b, defColor.a);
                        }
                        if (useTexCoords) writeTexCoord(writer, idx, valid);
                        writer.vertex(vertices_[idx].x, vertices_[idx].y, vertices_[idx].z);
                    }
                }
            }
        } else {
            // Vertices only
            for (size_t i = 1; i < vertices_.size() - 1; i++) {
                for (size_t j : {(size_t)0, i, i + 1}) {
                    if (useColors) {
                        const Color color = valid ? colors_[j] : drawVertexColor(j);
                        writer.color(color.r, color.g, color.b, color.a);
                    } else {
                        writer.color(defColor.r, defColor.g, defColor.b, defColor.a);
                    }
                    if (useTexCoords) writeTexCoord(writer, j, valid);
                    writer.vertex(vertices_[j].x, vertices_[j].y, vertices_[j].z);
                }
            }
        }

        writer.end();
    }

    // Draw Line Loop as line_strip (close at end)
    void drawLineLoop(bool useColors, bool useIndices, bool valid, bool useTexCoords) const {
        if (vertices_.size() < 2) return;

        Color defColor = getColor();
        auto& writer = internal::getActiveWriter();
        writer.begin(PrimitiveType::LineStrip);
        if (!useTexCoords) writer.texCoord(0, 0);

        if (useIndices && !indices_.empty()) {
            for (auto idx : indices_) {
                if (idx < vertices_.size()) {
                    if (useColors) {
                        const Color color = valid ? colors_[idx] : drawVertexColor(idx);
                        writer.color(color.r, color.g, color.b, color.a);
                    } else {
                        writer.color(defColor.r, defColor.g, defColor.b, defColor.a);
                    }
                    if (useTexCoords) writeTexCoord(writer, idx, valid);
                    writer.vertex(vertices_[idx].x, vertices_[idx].y, vertices_[idx].z);
                }
            }
            // Close
            if (!indices_.empty() && indices_[0] < vertices_.size()) {
                auto idx = indices_[0];
                if (useColors) {
                    const Color color = valid ? colors_[idx] : drawVertexColor(idx);
                    writer.color(color.r, color.g, color.b, color.a);
                } else {
                    writer.color(defColor.r, defColor.g, defColor.b, defColor.a);
                }
                if (useTexCoords) writeTexCoord(writer, idx, valid);
                writer.vertex(vertices_[idx].x, vertices_[idx].y, vertices_[idx].z);
            }
        } else {
            for (size_t i = 0; i < vertices_.size(); i++) {
                if (useColors) {
                    const Color color = valid ? colors_[i] : drawVertexColor(i);
                    writer.color(color.r, color.g, color.b, color.a);
                } else {
                    writer.color(defColor.r, defColor.g, defColor.b, defColor.a);
                }
                if (useTexCoords) writeTexCoord(writer, i, valid);
                writer.vertex(vertices_[i].x, vertices_[i].y, vertices_[i].z);
            }
            // Close
            if (useColors) {
                const Color color = valid ? colors_[0] : drawVertexColor(0);
                writer.color(color.r, color.g, color.b, color.a);
            } else {
                writer.color(defColor.r, defColor.g, defColor.b, defColor.a);
            }
            if (useTexCoords) writeTexCoord(writer, 0, valid);
            writer.vertex(vertices_[0].x, vertices_[0].y, vertices_[0].z);
        }

        writer.end();
    }

    // Draw Triangle Fan with texture
    void drawTriangleFanWithTexture(bool useColors, bool useIndices,
                                    const Color& defColor, bool premultiplied) const {
        if (vertices_.size() < 3) return;

        sgl_begin_triangles();

        if (useIndices && indices_.size() >= 3) {
            // Using indices
            for (size_t i = 1; i < indices_.size() - 1; i++) {
                unsigned int i0 = indices_[0];
                unsigned int i1 = indices_[i];
                unsigned int i2 = indices_[i + 1];

                for (auto idx : {i0, i1, i2}) {
                    if (idx < vertices_.size()) {
                        const Color col = textureColor(useColors ? drawVertexColor(idx) : defColor, premultiplied);
                        const Vec2& tex = vertexTexCoord(idx);
                        
                        sgl_v3f_t2f_c4f(vertices_[idx].x, vertices_[idx].y, vertices_[idx].z,
                                        tex.x, tex.y,
                                        col.r, col.g, col.b, col.a);
                    }
                }
            }
        } else {
            // Vertices only
            for (size_t i = 1; i < vertices_.size() - 1; i++) {
                for (size_t j : {(size_t)0, i, i + 1}) {
                    const Color col = textureColor(useColors ? drawVertexColor(j) : defColor, premultiplied);
                    const Vec2& tex = vertexTexCoord(j);
                    
                    sgl_v3f_t2f_c4f(vertices_[j].x, vertices_[j].y, vertices_[j].z,
                                    tex.x, tex.y,
                                    col.r, col.g, col.b, col.a);
                }
            }
        }

        sgl_end();
    }

    // Draw Line Loop with texture
    void drawLineLoopWithTexture(bool useColors, bool useIndices,
                                  const Color& defColor, bool premultiplied) const {
        if (vertices_.size() < 2) return;

        sgl_begin_line_strip();

        if (useIndices && !indices_.empty()) {
            for (auto idx : indices_) {
                if (idx < vertices_.size()) {
                    const Color col = textureColor(useColors ? drawVertexColor(idx) : defColor, premultiplied);
                    const Vec2& tex = vertexTexCoord(idx);
                    
                    sgl_v3f_t2f_c4f(vertices_[idx].x, vertices_[idx].y, vertices_[idx].z,
                                    tex.x, tex.y,
                                    col.r, col.g, col.b, col.a);
                }
            }
            // Close
            if (!indices_.empty() && indices_[0] < vertices_.size()) {
                auto idx = indices_[0];
                if (useColors) {
                    const Color color = textureColor(drawVertexColor(idx), premultiplied);
                    sgl_c4f(color.r, color.g, color.b, color.a);
                } else {
                    const Color color = textureColor(defColor, premultiplied);
                    sgl_c4f(color.r, color.g, color.b, color.a);
                }
                
                const Vec2 uv = vertexTexCoord(idx);
                sgl_t2f(uv.x, uv.y);
                
                sgl_v3f(vertices_[idx].x, vertices_[idx].y, vertices_[idx].z);
            }
        } else {
            for (size_t i = 0; i < vertices_.size(); i++) {
                const Color col = textureColor(useColors ? drawVertexColor(i) : defColor, premultiplied);
                const Vec2& tex = vertexTexCoord(i);
                
                sgl_v3f_t2f_c4f(vertices_[i].x, vertices_[i].y, vertices_[i].z,
                                tex.x, tex.y,
                                col.r, col.g, col.b, col.a);
            }
            // Close
            const Color col0 = textureColor(useColors ? drawVertexColor(0) : defColor, premultiplied);
            const Vec2& tex0 = vertexTexCoord(0);
            
            sgl_v3f_t2f_c4f(vertices_[0].x, vertices_[0].y, vertices_[0].z,
                            tex0.x, tex0.y,
                            col0.r, col0.g, col0.b, col0.a);
        }

        sgl_end();
    }

public:
    // ---------------------------------------------------------------------------
    // GPU buffer management (for LightingMode::GpuPbr path)
    // ---------------------------------------------------------------------------
    //
    // Mesh owns optional sg_buffer handles which are created lazily on the
    // first GpuPbr draw and kept alive until the Mesh is destroyed.
    //
    // Every mutator (clear*/add*/set*/translate/rotate*/scale/transform/
    // append/setMode) and every non-const getter bumps a data revision. The
    // revision is recorded at upload time (separately for the PBR buffers and
    // the Points buffer); a draw re-uploads when the recorded revision differs
    // from the current one. markGpuDirty() is not needed after normal edits.
    // If a mutable reference is kept across draws, call markGpuDirty() after
    // later writes through it: only fetching the reference bumps the revision.

    // Force a re-upload on the next GpuPbr / GpuPoints draw.
    void markGpuDirty() const { markChanged(); }

    // Current data revision. Changes whenever the mesh data is changed (see
    // above). Compare with != only; the value itself has no meaning.
    uint64_t getDataRevision() const { return dataRevision_; }

    // Upload interleaved (pos, normal, uv, tangent, color) data to a sg_buffer. Lazy; no-op if
    // already clean and sizes match. Called automatically from drawGpuPbr().
    void uploadToGpu() const {
        validateForDraw();
        if (vbuf_.id != 0 && gpuRevision_ == dataRevision_) return;
        if (vertices_.empty()) return;

        // isValid() cached this bound check; preserve CPU fallback semantics.
        if (invalidIndices_) {
            static OnceGate invalidIndexWarned{60.0};
            if (invalidIndexWarned.isFirstTime()) {
                const auto badIndex = std::find_if(indices_.begin(), indices_.end(),
                    [&](unsigned int index) { return index >= vertices_.size(); });
                // The cached check can be stale after unmarked edits; don't dereference end().
                logWarning("Mesh") << "Index out of range: "
                    << (badIndex != indices_.end() ? std::to_string(*badIndex) : std::string("?"))
                    << " (" << vertices_.size() << " vertices). Drawing with CPU lighting: "
                    << "Material textures, normal map, IBL, shadows, projector/IES and the spot cone "
                    << "are not applied. Each primitive referencing an out-of-range vertex is skipped entirely. "
                    << "Fix the indices to get the GPU path back.";
            }
            releaseGpuBuffers();
            return;
        }
        const auto list = internal::meshListIndices(mode_, vertices_.size(), indices_);
        if (list.empty()) {
            releaseGpuBuffers();
            return;
        }

        // Pack interleaved: pos(3) + normal(3) + uv(2) + tangent(4) + color(4) = 64 bytes
        struct PbrVertex {
            float x, y, z;
            float nx, ny, nz;
            float u, v;
            float tx, ty, tz, tw;
            float r, g, b, a;
        };
        std::vector<PbrVertex> packed;
        packed.resize(vertices_.size());
        for (size_t i = 0; i < vertices_.size(); ++i) {
            PbrVertex& pv = packed[i];
            pv.x = vertices_[i].x;
            pv.y = vertices_[i].y;
            pv.z = vertices_[i].z;
            const Color color = materialVertexColor(i);
            pv.r = color.r; pv.g = color.g; pv.b = color.b; pv.a = color.a;
            const Vec3 normal = vertexNormal(i);
            pv.nx = normal.x; pv.ny = normal.y; pv.nz = normal.z;
            const Vec2 uv = vertexTexCoord(i);
            pv.u = uv.x; pv.v = uv.y;
            const Vec4 tangent = vertexAttribute(tangents_, i, Vec4(0, 0, 0, 0));
            pv.tx = tangent.x; pv.ty = tangent.y; pv.tz = tangent.z; pv.tw = tangent.w;
        }

        releaseGpuBuffers();

        sg_buffer_desc vbd = {};
        vbd.data.ptr = packed.data();
        vbd.data.size = packed.size() * sizeof(PbrVertex);
        vbd.label = "tc_mesh_pbr_vbuf";
        vbuf_ = sg_make_buffer(&vbd);
        gpuVertexCount_ = static_cast<int>(vertices_.size());

        sg_buffer_desc ibd = {};
        ibd.usage.index_buffer = true;
        ibd.data.ptr = list.data();
        ibd.data.size = list.size() * sizeof(unsigned int);
        ibd.label = "tc_mesh_pbr_ibuf";
        ibuf_ = sg_make_buffer(&ibd);
        gpuIndexCount_ = static_cast<int>(list.size());

        gpuRevision_ = dataRevision_;
    }

    // Draw via the GPU PBR pipeline. Defined in tcMeshPbrPipeline.h which is
    // included after this file by TrussC.h.
    void drawGpuPbr() const;

    // Draw via the GPU point-splat pipeline. Defined in tcMeshPointPipeline.h
    // (included after this file). Used for PrimitiveMode::Points with a non-Pixel
    // PointStyle.
    void drawGpuPoints() const;

    // Upload per-point instance data (pos3 + color4 = 28 bytes) to pbuf_. Lazy;
    // no-op when clean and the point count is unchanged. Uncolored points get
    // white so the shader's tint (the current draw color) shows through. Called
    // from drawGpuPoints().
    void uploadPointsToGpu() const {
        validateForDraw();
        if (pbuf_.id != 0 && pointGpuRevision_ == dataRevision_) return;
        if (vertices_.empty()) return;

        const int n = static_cast<int>(vertices_.size());

        pointPacked_.resize(static_cast<size_t>(n) * 7);
        for (int i = 0; i < n; ++i) {
            float* o = &pointPacked_[static_cast<size_t>(i) * 7];
            o[0] = vertices_[i].x; o[1] = vertices_[i].y; o[2] = vertices_[i].z;
            const Color color = materialVertexColor(static_cast<size_t>(i));
            o[3] = color.r; o[4] = color.g; o[5] = color.b; o[6] = color.a;
        }

        if (pbuf_.id != 0) { internal::deferGpuDestroy(pbuf_); pbuf_ = {}; }
        sg_buffer_desc pbd = {};
        pbd.data.ptr  = pointPacked_.data();
        pbd.data.size = pointPacked_.size() * sizeof(float);
        pbd.label = "tc_mesh_point_vbuf";
        pbuf_ = sg_make_buffer(&pbd);
        gpuPointCount_ = n;
        pointGpuRevision_ = dataRevision_;
    }

    // Accessors used by PbrPipeline
    sg_buffer getGpuVertexBuffer() const { return vbuf_; }
    // Uploaded list indices: TriangleStrip/Fan expand to triangle lists and
    // LineStrip/Loop expand to line lists. Without source indices, use 0..N-1
    // (N = vertex count), including for Points. Custom pipelines must draw
    // triangle modes as triangle lists and line modes as line lists.
    sg_buffer getGpuIndexBuffer() const { return ibuf_; }
    int getGpuVertexCount() const { return gpuVertexCount_; }
    // Number of uploaded list indices (see getGpuIndexBuffer), including the
    // generated indices for meshes without source indices.
    int getGpuIndexCount() const { return gpuIndexCount_; }

    // Accessors used by PointPipeline
    sg_buffer getGpuPointBuffer() const { return pbuf_; }
    int getGpuPointCount() const { return gpuPointCount_; }

private:
    // Automatic Material lighting requires at least one supplied normal.
    void warnIfMissingMaterialNormals() const {
        if (!hasNormals() && internal::currentWindowContext().currentMaterial) {
            static OnceGate missingNormalsWarned{60.0};
            if (missingNormalsWarned.isFirstTime()) {
                logWarning("Mesh") << "Material needs normals to be lit; drawing unlit. "
                    << "Add normals with addNormal() / addNormals().";
            }
        }
    }

    // Validation and rendering share the count/bounds decision.
    void validateForDraw() const {
        if (isValid()) return;
        static OnceGate normalsWarned{60.0};
        static OnceGate colorsWarned{60.0};
        static OnceGate texcoordsWarned{60.0};
        static OnceGate tangentsWarned{60.0};
        OnceGate* gates[] = {&normalsWarned, &colorsWarned, &texcoordsWarned, &tangentsWarned};
        const size_t sizes[] = {normals_.size(), colors_.size(),
                                texCoords_.size(), tangents_.size()};
        const char* names[] = {"normals", "colors", "texcoords", "tangents"};
        const char* defaults[] = {"(0, 0, 1)", "white (1, 1, 1, 1)",
                                  "(0, 0)", "(0, 0, 0, 0)"};
        for (size_t i = 0; i < 4; ++i) {
            if ((invalidAttributes_ & (1u << i)) && sizes[i] < vertices_.size() &&
                gates[i]->isFirstTime()) {
                logWarning("Mesh") << sizes[i] << " " << names[i] << " for "
                    << vertices_.size() << " vertices; the missing ones are " << defaults[i];
            }
        }
    }

    // Internal draw indices are already in vertex range. The common validation
    // chooses the complete-array fast path; invalid arrays use their valid
    // prefix and the same per-attribute default on every renderer.
    template<typename T>
    T vertexAttribute(const std::vector<T>& values, size_t index, const T& fallback) const {
        if (!values.empty() && (isValid() || index < values.size())) return values[index];
        return fallback;
    }

    Vec3 vertexNormal(size_t index) const {
        return vertexAttribute(normals_, index, Vec3(0, 0, 1));
    }

    Color drawVertexColor(size_t index) const {
        return colors_.empty() ? getColor() : materialVertexColor(index);
    }

    Vec2 vertexTexCoord(size_t index) const {
        return vertexAttribute(texCoords_, index, Vec2(0, 0));
    }

    Color materialVertexColor(size_t index) const {
        return vertexAttribute(colors_, index, Color(1, 1, 1, 1));
    }

    // Bump the data revision. Unsigned wrap-around is well defined, and the
    // upload check only uses ==, so a wrap cannot cause a missed upload unless
    // exactly 2^64 changes happen between two uploads.
    void markChanged() const { ++dataRevision_; validationRevision_ = dataRevision_ - 1; }

    void releaseGpuBuffers() const {
        // Deferred destroy: a deferred draw command recorded this frame may
        // still hold these handles (see internal::deferGpuDestroy in tcGpuDestroyQueue.h).
        if (vbuf_.id != 0) {
            internal::deferGpuDestroy(vbuf_);
            vbuf_ = {};
        }
        if (ibuf_.id != 0) {
            internal::deferGpuDestroy(ibuf_);
            ibuf_ = {};
        }
        if (pbuf_.id != 0) {
            internal::deferGpuDestroy(pbuf_);
            pbuf_ = {};
        }
        gpuVertexCount_ = 0;
        gpuIndexCount_ = 0;
        gpuPointCount_ = 0;
    }

    PrimitiveMode mode_;
    std::vector<Vec3> vertices_;
    std::vector<Vec3> normals_;
    std::vector<Color> colors_;
    std::vector<unsigned int> indices_;
    std::vector<Vec2> texCoords_;
    std::vector<Vec4> tangents_;

    // GPU buffers for LightingMode::GpuPbr. mutable so that draw() (const) can
    // lazily upload.
    mutable sg_buffer vbuf_{};
    mutable sg_buffer ibuf_{};
    mutable int gpuVertexCount_{0};
    mutable int gpuIndexCount_{0};

    // Data revision (bumped by markChanged()) and the revision each GPU buffer
    // was uploaded from. A buffer is re-uploaded when its id is 0 or its
    // recorded revision differs from dataRevision_.
    mutable uint64_t dataRevision_{1};
    mutable uint64_t gpuRevision_{0};
    mutable uint64_t validationRevision_{0};
    mutable unsigned int invalidAttributes_{0};
    mutable bool invalidIndices_{false};

    // GPU instance buffer for the point-splat path (PrimitiveMode::Points).
    // Packs pos(3) + color(4) per point; independent of the PBR buffers above.
    mutable sg_buffer pbuf_{};
    mutable int gpuPointCount_{0};
    mutable uint64_t pointGpuRevision_{0};
    mutable std::vector<float> pointPacked_;   // reused scratch for the upload
};

// Out-of-line: needs the complete Mesh type. Builds a flat (z=0) filled mesh from
// the path contours using the same tessellation as Path::drawFill() (non-zero
// winding, holes, self-intersection splitting). Normals face +Z and UVs are zero,
// so it drops straight into the unlit or PBR-lit mesh draw paths.
inline Mesh Path::toFillMesh() const {
    Mesh mesh;
    mesh.setMode(PrimitiveMode::Triangles);
    const std::vector<std::array<float, 2>> tris = buildFillTriangles();
    unsigned int base = 0;
    for (size_t i = 0; i + 2 < tris.size(); i += 3) {
        for (int k = 0; k < 3; ++k) {
            mesh.addVertex(tris[i + k][0], tris[i + k][1], 0.0f);
            mesh.addNormal(0.0f, 0.0f, 1.0f);
            mesh.addTexCoord(0.0f, 0.0f);
        }
        mesh.addTriangle(base, base + 1, base + 2);
        base += 3;
    }
    return mesh;
}

} // namespace trussc
