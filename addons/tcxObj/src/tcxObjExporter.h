#pragma once

// =============================================================================
// tcxObjExporter - Export Mesh data to Wavefront OBJ format
// =============================================================================

#include <TrussC.h>
#include <ostream>
#include <string>
#include <vector>
#include <filesystem>

namespace tcx::obj {

using namespace trussc;  // core types (Mesh, Image, Pixels, Color, ...)
namespace fs = std::filesystem;

// How to export vertex colors
enum class VertexColorMode {
    VertexRGB,    // Write as v x y z r g b (default, simple but non-standard)
    BakeTexture   // Bake vertex colors into a texture using UVs
};

// A mesh entry to be exported (mesh + optional name + optional texture)
struct ExportEntry {
    const Mesh* mesh = nullptr;
    std::string name;
    const Image* texture = nullptr;
};

// =============================================================================
// Exporter
// =============================================================================
class Exporter {
public:
    Exporter() = default;

    // -------------------------------------------------------------------------
    // Add meshes
    // -------------------------------------------------------------------------

    // Add mesh without texture
    Exporter& addMesh(const Mesh& mesh, const std::string& name = "") {
        entries_.push_back({&mesh, name.empty() ? defaultName() : name, nullptr});
        return *this;
    }

    // Add mesh with texture
    Exporter& addMesh(const Mesh& mesh, const std::string& name, const Image& texture) {
        entries_.push_back({&mesh, name.empty() ? defaultName() : name, &texture});
        return *this;
    }

    // -------------------------------------------------------------------------
    // Settings
    // -------------------------------------------------------------------------

    // Max texture dimension (width and height clamped independently)
    Exporter& setMaxTextureSize(int size) {
        maxTextureSize_ = size;
        return *this;
    }

    // Swap Y and Z axes (TrussC Y-up -> common 3D tools Z-up)
    Exporter& setFlipYZ(bool flip) {
        flipYZ_ = flip;
        return *this;
    }

    // Uniform scale applied to all vertices
    Exporter& setScale(float scale) {
        scale_ = scale;
        return *this;
    }

    // How to handle vertex colors (default: VertexRGB)
    Exporter& setVertexColorMode(VertexColorMode mode) {
        vertexColorMode_ = mode;
        return *this;
    }

    // Texture size for baking vertex colors (default: 1024)
    Exporter& setBakeTextureSize(int size) {
        bakeTextureSize_ = size;
        return *this;
    }

    // -------------------------------------------------------------------------
    // Export
    // -------------------------------------------------------------------------

    // Save to OBJ file. Generates .obj, .mtl, and texture files.
    // Returns the first failure and logs one Error. Text files are replaced atomically.
    // path: e.g. "output/model.obj"
    SaveResult save(const fs::path& path) const;

    // Clear all entries
    void clear() { entries_.clear(); }

private:
    std::vector<ExportEntry> entries_;
    int maxTextureSize_ = 0;  // 0 = no limit
    bool flipYZ_ = false;
    float scale_ = 1.0f;
    VertexColorMode vertexColorMode_ = VertexColorMode::VertexRGB;
    int bakeTextureSize_ = 1024;

    std::string defaultName() const {
        return "object" + std::to_string(entries_.size());
    }

    // Check if entry needs a material (has texture or baked vertex colors)
    bool needsMaterial(const ExportEntry& entry) const;

    // Write geometry for one mesh entry
    void writeMeshGeometry(std::ostream& file, const ExportEntry& entry,
                           int& vertexOffset, int& normalOffset, int& texCoordOffset) const;

    // Save texture (with optional resize)
    SaveResult saveTexture(const Image& image, const fs::path& path) const;
    SaveResult savePixels(const Pixels& pixels, const fs::path& path) const;

    // Bake vertex colors into a texture using UVs
    Pixels bakeVertexColors(const Mesh& mesh, int texSize) const;

    // Resize pixels to fit maxTextureSize
    static Pixels resizePixels(const Pixels& src, int maxSize);
};

}  // namespace tcx::obj





// Compatibility names are removed in v1.0.0.
namespace tcx { using VertexColorMode [[deprecated("Use tcx::obj::VertexColorMode. Will be removed in v1.0.0")]] = tcx::obj::VertexColorMode; }
namespace tcx { using ObjExportEntry [[deprecated("Use tcx::obj::ExportEntry. Will be removed in v1.0.0")]] = tcx::obj::ExportEntry; }
namespace tcx { using ObjExporter [[deprecated("Use tcx::obj::Exporter. Will be removed in v1.0.0")]] = tcx::obj::Exporter; }
namespace trussc { using VertexColorMode [[deprecated("Use tcx::obj::VertexColorMode. Will be removed in v1.0.0")]] = tcx::obj::VertexColorMode; }
namespace trussc { using ObjExportEntry [[deprecated("Use tcx::obj::ExportEntry. Will be removed in v1.0.0")]] = tcx::obj::ExportEntry; }
namespace trussc { using ObjExporter [[deprecated("Use tcx::obj::Exporter. Will be removed in v1.0.0")]] = tcx::obj::Exporter; }

namespace tcx::obj {
using ObjExporter [[deprecated("Use tcx::obj::Exporter. Will be removed in v1.0.0")]] = Exporter;
}

namespace tcx::obj {
using ObjExportEntry [[deprecated("Use tcx::obj::ExportEntry. Will be removed in v1.0.0")]] = ExportEntry;
}
