#pragma once

#ifdef __wasm__
#error "src/io/obj_loader.h is desktop filesystem-only and must not be included in WebAssembly builds."
#endif

#include "math/math.h"
#include "scene/scene.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace rt {

struct MeshTransform {
    Vec3 translate{0.0f, 0.0f, 0.0f};
    Vec3 rotate_deg{0.0f, 0.0f, 0.0f}; // Euler XYZ in degrees
    Vec3 scale{1.0f, 1.0f, 1.0f};
};

// Optional material override when loading an OBJ without custom MTL properties.
struct MaterialOverride {
    std::optional<MaterialType> type;
    std::optional<Vec3> albedo;
    std::optional<float> roughness;
    std::optional<float> ior;
    std::optional<float> emission;
};

struct ParsedObjData;

// Shared cache across multiple append_obj_to_scene() calls so reused props,
// materials, and PNG/RTG textures are parsed and uploaded once per scene.
struct ObjAssetCache {
    ObjAssetCache() = default;
    ObjAssetCache(const ObjAssetCache&) = delete;
    ObjAssetCache& operator=(const ObjAssetCache&) = delete;
    ObjAssetCache(ObjAssetCache&&) noexcept = default;
    ObjAssetCache& operator=(ObjAssetCache&&) noexcept = default;

    std::unordered_map<std::string, int> tex_cache;
    std::unordered_map<std::string, int> mat_cache;
    std::unordered_map<std::string, int> named_materials;
    std::unordered_map<std::string, std::shared_ptr<ParsedObjData>> obj_cache;
    std::unordered_map<std::string, int> blas_cache;
    std::unordered_map<std::string, std::string> path_key_cache;
};

// Parses a Wavefront .mtl file and registers all materials into `scene` (deduplicated via `asset_cache`).
[[nodiscard]] bool load_mtl_into_scene(Scene& scene,
                                       const std::filesystem::path& mtl_path,
                                       ObjAssetCache& asset_cache,
                                       std::string* out_error = nullptr);

// Pre-parses unique .obj files concurrently across CPU threads into asset_cache->obj_cache.
void preload_objs_parallel(const std::vector<std::filesystem::path>& obj_paths,
                           ObjAssetCache& asset_cache);

// Loads a Wavefront .obj (plus any referenced .mtl and map_Kd .png textures) into `scene`.
// Pass `asset_cache` across multiple calls to parse each OBJ/MTL/PNG once and deduplicate materials.
[[nodiscard]] bool append_obj_to_scene(Scene& scene,
                                       const std::filesystem::path& obj_path,
                                       const MeshTransform& xform = {},
                                       const MaterialOverride& mat_override = {},
                                       std::string* out_error = nullptr,
                                       ObjAssetCache* asset_cache = nullptr);

// Stages an OBJ as a shared local-space BLAS + PendingInstance (uniform scale + Y rotation).
// Falls back cleanly to append_obj_to_scene() for non-uniform scale or X/Z rotation.
[[nodiscard]] bool append_obj_instance_to_scene(Scene& scene,
                                                const std::filesystem::path& obj_path,
                                                const MeshTransform& xform = {},
                                                const MaterialOverride& mat_override = {},
                                                std::string* out_error = nullptr,
                                                ObjAssetCache* asset_cache = nullptr);

// Backward-compatible overload accepting a texture-only cache map.
[[nodiscard]] bool append_obj_to_scene(Scene& scene,
                                       const std::filesystem::path& obj_path,
                                       const MeshTransform& xform,
                                       const MaterialOverride& mat_override,
                                       std::string* out_error,
                                       std::unordered_map<std::string, int>* shared_tex_cache);

} // namespace rt
