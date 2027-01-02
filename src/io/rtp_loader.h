#pragma once

#include "io/bin_io.h"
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

// Compact little-endian binary parametric blueprint format ("RTP1") storing embedded
// texture atlas (raw RGBA8 or PNG), optional RTG1 vector ground, base static hero meshes,
// reusable prop BLAS meshes, and procedural descriptors (terrain_dem, buildings, sweeps,
// pillars, stations, prop instances) for on-the-fly camera-adaptive multi-LOD generation.
struct RtpHeader {
    char magic[4];              // "RTP1"
    uint32_t version;           // 1
    uint32_t flags;             // bit 0 = PNG atlas + zlib payload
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
    uint32_t base_tri_count;
    uint32_t base_blas_count;
    uint32_t prop_inst_count;
    uint32_t building_count;
    uint32_t sweep_count;
    uint32_t pillar_count;
    uint32_t station_count;
    uint32_t atlas_width;
    uint32_t atlas_height;
    uint32_t atlas_png_size;
    uint32_t ground_rtg_size;
    uint32_t ground_mat_index;
    uint32_t terrain_enabled;
    uint32_t terrain_nx;
    uint32_t terrain_nz;
    int32_t terrain_mat;
};
static_assert(std::is_trivially_copyable_v<RtpHeader>);
static_assert(sizeof(RtpHeader) == 144, "RtpHeader must be 144 bytes");

// Shared POD counts header for serializing/deserializing a SceneBlueprint body
// across both monolithic RTP1 and 2 km RTT1 world-tile "BLUE" chunks (SSOT).
struct RtpBlueprintCounts {
    uint32_t base_tri_count = 0u;
    uint32_t base_blas_count = 0u;
    uint32_t prop_inst_count = 0u;
    uint32_t building_count = 0u;
    uint32_t sweep_count = 0u;
    uint32_t pillar_count = 0u;
    uint32_t station_count = 0u;
    uint32_t reserved = 0u;
};
static_assert(std::is_trivially_copyable_v<RtpBlueprintCounts>);
static_assert(sizeof(RtpBlueprintCounts) == 32, "RtpBlueprintCounts wire size must remain 32 bytes");

[[nodiscard]] bool read_rtp_blueprint_body(BinReader& r,
                                           const RtpBlueprintCounts& counts,
                                           SceneBlueprint& bp,
                                           std::string* out_error = nullptr,
                                           bool allow_external_blas_idx = false);

#ifndef __wasm__
void write_rtp_blueprint_body(BinWriter& pw, const SceneBlueprint& bp);
#endif

[[nodiscard]] std::optional<Scene> load_rtp_bytes(std::span<const uint8_t> bytes,
                                                  std::string* out_error = nullptr,
                                                  int ground_res = 2048,
                                                  int tri_budget = 1850000,
                                                  bool build_initial_lod = true);

#ifndef __wasm__
[[nodiscard]] std::optional<Scene> load_rtp_file(const std::filesystem::path& path,
                                                 std::string* out_error = nullptr,
                                                 int ground_res = 2048,
                                                 int tri_budget = 1850000,
                                                 bool build_initial_lod = true);

[[nodiscard]] bool write_rtp_raw(const std::filesystem::path& path,
                                 const Scene& scene,
                                 std::string* out_error = nullptr);
#endif

} // namespace rt
