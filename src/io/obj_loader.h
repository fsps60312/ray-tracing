#pragma once

#include "math/math.h"
#include "scene/scene.h"

#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>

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

// Loads a Wavefront .obj (plus any referenced .mtl and map_Kd .png textures) into `scene`.
// Pass `shared_tex_cache` across multiple calls to deduplicate shared PNG textures in the atlas.
// Returns true if at least one triangle was appended.
[[nodiscard]] bool append_obj_to_scene(Scene& scene,
                                       const std::filesystem::path& obj_path,
                                       const MeshTransform& xform = {},
                                       const MaterialOverride& mat_override = {},
                                       std::string* out_error = nullptr,
                                       std::unordered_map<std::string, int>* shared_tex_cache = nullptr);

} // namespace rt
