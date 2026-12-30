#pragma once

// =============================================================================
// tcxObjLoader - Load Wavefront OBJ files into Mesh
// Uses tinyobjloader for parsing
// =============================================================================

#include <TrussC.h>
#include <string>
#include <vector>
#include <filesystem>

namespace tcx::obj {

using namespace trussc;  // core types (Mesh, Material, Image, Vec3, ...)
namespace fs = std::filesystem;

// A loaded group/object from OBJ file
struct Group {
    std::string name;
    std::string materialName; // MTL name; empty for faces without a material
    Mesh mesh;
    Material material;   // PBR material (converted from MTL Phong params)
    Image texture;       // Loaded from MTL map_Kd (empty if none)
    bool hasTexture = false;
};

// =============================================================================
// Loader
// =============================================================================
class Loader {
public:
    Loader() = default;

    // -------------------------------------------------------------------------
    // Load
    // -------------------------------------------------------------------------

    // Load OBJ file. Also loads MTL and textures if present.
    // Relative paths resolve via getDataPath(); failures log one Error.
    LoadResult load(const fs::path& path);

    // -------------------------------------------------------------------------
    // Access results
    // -------------------------------------------------------------------------

    // Get all geometry merged into a single mesh; warns each call if materials differ.
    Mesh toMesh() const;
    [[deprecated("Use toMesh. Will be removed in v1.0.0")]]
    Mesh getMesh() const { return toMesh(); }

    // Get groups/objects split by material, in first-use order within each shape
    std::vector<Group>& getGroups() { return groups_; }
    const std::vector<Group>& getGroups() const { return groups_; }

    int getNumGroups() const { return static_cast<int>(groups_.size()); }

    // Clear loaded data
    void clear() { groups_.clear(); }

private:
    std::vector<Group> groups_;

    // Compute area-weighted normals, optionally replacing only marked entries.
    static void computeNormals(Mesh& mesh, const std::vector<bool>& missingNormals = {});
};

}  // namespace tcx::obj





// Compatibility names are removed in v1.0.0.
namespace tcx { using ObjGroup [[deprecated("Use tcx::obj::Group. Will be removed in v1.0.0")]] = tcx::obj::Group; }
namespace tcx { using ObjLoader [[deprecated("Use tcx::obj::Loader. Will be removed in v1.0.0")]] = tcx::obj::Loader; }
namespace trussc { using ObjGroup [[deprecated("Use tcx::obj::Group. Will be removed in v1.0.0")]] = tcx::obj::Group; }
namespace trussc { using ObjLoader [[deprecated("Use tcx::obj::Loader. Will be removed in v1.0.0")]] = tcx::obj::Loader; }

namespace tcx::obj {
using ObjLoader [[deprecated("Use tcx::obj::Loader. Will be removed in v1.0.0")]] = Loader;
}

namespace tcx::obj {
using ObjGroup [[deprecated("Use tcx::obj::Group. Will be removed in v1.0.0")]] = Group;
}
