#pragma once

#include "scene/scene.h"

#include <cstdint>
#ifndef __wasm__
#include <filesystem>
#endif
#include <optional>
#include <span>
#include <string>
#include <type_traits>

namespace rt {

// Compact little-endian binary scene format ("RTB1") storing embedded RGBA8/PNG atlas,
// indexed vertices/triangles in exact SAH BVH leaf order, and prebuilt 8-bin SAH BVH.
struct RtbHeader {
    char magic[4];              // "RTB1"
    uint32_t version;           // 1
    uint32_t flags;             // 0 = raw RGBA8 + raw payload, 1 = PNG atlas + zlib payload
    uint32_t payload_raw_size;  // uncompressed payload byte length
    float cam_target[3];
    float cam_yaw;
    float cam_pitch;
    float cam_distance;
    float cam_fov;
    float sky_intensity;
    float metal_roughness;
    float sun_dir[3];
    float haze_density;
    float sun_direct;
    uint32_t sphere_count;
    uint32_t material_count;
    uint32_t vertex_count;
    uint32_t triangle_count;
    uint32_t bvh_node_count;
    uint32_t atlas_width;
    uint32_t atlas_height;
    uint32_t atlas_png_size;
    uint32_t ground_rtg_size;   // optional embedded RTG1 bytes (rasterized on the fly)
    uint32_t ground_mat_index;  // material index receiving the synthesized ground texture
    uint32_t instance_count;    // RTB v3+: GpuInstance count (TLAS leaves)
    int32_t tlas_root;          // RTB v3+: TLAS root node index in bvh_nodes (-1 if none)
};
static_assert(std::is_trivially_copyable_v<RtbHeader>);
static_assert(sizeof(RtbHeader) == 120, "RtbHeader must be 120 bytes");

struct RtbVertex {
    float px, py, pz;
    float nx, ny, nz;
    float u, v;
};
static_assert(std::is_trivially_copyable_v<RtbVertex>);
static_assert(sizeof(RtbVertex) == 32, "RtbVertex must be 32 bytes");

struct RtbTriIdx {
    uint32_t i0, i1, i2, mat_idx;
};
static_assert(std::is_trivially_copyable_v<RtbTriIdx>);
static_assert(sizeof(RtbTriIdx) == 16, "RtbTriIdx must be 16 bytes");

[[nodiscard]] std::optional<Scene> load_rtb_bytes(std::span<const uint8_t> bytes,
                                                  std::string* out_error = nullptr,
                                                  int ground_res = 2048);

#ifndef __wasm__
[[nodiscard]] std::optional<Scene> load_rtb_file(const std::filesystem::path& path,
                                                 std::string* out_error = nullptr,
                                                 int ground_res = 2048);

[[nodiscard]] bool write_rtb_raw(const std::filesystem::path& path,
                                 const Scene& scene,
                                 std::string* out_error = nullptr);
#endif

} // namespace rt
