#pragma once

#include "io/png_loader.h"

#include <array>
#include <cstdint>
#ifndef __wasm__
#include <filesystem>
#endif
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

namespace rt {

// Compact little-endian vector ground format ("RTG1") storing decimeter DEM,
// OSM park polygons, river park corridors, and detailed OSM roads (with widths,
// bridges, oneways, medians) for on-the-fly rasterization at any resolution.
struct RtgHeader {
    char magic[4];              // "RTG1"
    uint32_t version;           // 1
    uint32_t flags;             // bit 0 = RFC 1950 zlib payload
    uint32_t payload_raw_size;  // uncompressed payload bytes
    float x0, x1, z0, z1;       // world XZ bounds
    uint32_t dem_nx, dem_nz;    // e.g. 256, 256
    uint32_t park_count;
    uint32_t river_count;
    uint32_t road_count;
    uint32_t total_points;
    uint32_t reserved[2];
};
static_assert(std::is_trivially_copyable_v<RtgHeader>);
static_assert(sizeof(RtgHeader) == 64, "RtgHeader must be 64 bytes");

struct RtgPoly {
    uint32_t pt_offset;
    uint32_t pt_count;
};
static_assert(sizeof(RtgPoly) == 8);

struct RtgRiver {
    uint32_t pt_offset;
    uint32_t pt_count;
    float half_width;
};
static_assert(sizeof(RtgRiver) == 12);

struct RtgRoad {
    uint32_t pt_offset;
    uint16_t pt_count;
    uint8_t hw_class; // 0=living/alley, 1=res, 2=tertiary, 3=secondary, 4=primary, 5=trunk, 6=motorway, 7=runway
    uint8_t flags;    // bit0=bridge, bit1=oneway, bit2=has_median
    float width_m;
};
static_assert(sizeof(RtgRoad) == 12);

struct RtgDecoded {
    RtgHeader hdr{};
    std::vector<uint16_t> dem_dm;
    std::vector<RtgPoly> parks;
    std::vector<RtgRiver> rivers;
    std::vector<RtgRoad> roads;
    std::vector<uint16_t> pts_q;
};

// LOD-invariant single-source-of-truth road lane layout shared by all ground detail rings
// (Global, T2, T1, T0) and intersection approach markings in src/io/ground_gen.cpp.
// Why: Guarantees identical lane count and lateral divider positions across every ground LOD.
// Depends on: RtgRoad (src/io/ground_gen.h).
// Used by: src/io/ground_gen.cpp, tests/test_cpu_tracer.cpp.
enum class RoadCenterKind : uint8_t {
    None = 0,
    DashedYellow = 1,
    DoubleYellow = 2,
    GreenMedian = 3,
};

struct RoadLaneLayout {
    RoadCenterKind center_kind = RoadCenterKind::None;
    int total_lanes = 1;
    int lanes_per_dir = 1;
    int dash_count = 0;
    std::array<float, 6> dash_offsets_m{};
    float center_half_w_m = 0.0f;
    float lane_width_m = 3.5f;
};

[[nodiscard]] RoadLaneLayout compute_road_lane_layout(uint8_t hw_class,
                                                      float width_m,
                                                      float half_w_m,
                                                      uint8_t flags) noexcept;

[[nodiscard]] std::shared_ptr<const RtgDecoded> decode_rtg_bytes(std::span<const uint8_t> bytes,
                                                                 std::string* out_error = nullptr);

// Positioned RTG1 tile slice for seamless multi-tile ground clipmap rasterization & DEM sampling.
// Why: Eliminates cross-tile crosswalk clipping, lane discontinuities, and DEM border seams by
//      feeding 1..4 overlapping 2 km RTG1 tiles into one unified rasterization pass (never alpha-stitching).
// Depends on: RtgDecoded (src/io/ground_gen.h).
// Used by: rasterize_rtg_decoded_multi() (src/io/ground_gen.cpp), WorldTileCache (src/io/world_tile.{h,cpp}),
//          NavGroundSampler (src/ui/nav_overlay.{h,cpp}), tests/test_cpu_tracer.cpp.
struct RtgTileSlice {
    const RtgDecoded* rtg = nullptr;
    float offset_x = 0.0f; // world X offset relative to Scene::origin_tile
    float offset_z = 0.0f; // world Z offset relative to Scene::origin_tile
};

[[nodiscard]] float sample_rtg_dem_m(const RtgDecoded& rtg, float local_x, float local_z) noexcept;
[[nodiscard]] float sample_rtg_tiles_dem_m(std::span<const RtgTileSlice> tiles, float wx, float wz) noexcept;

[[nodiscard]] std::optional<ImageRgba8> rasterize_rtg_decoded_multi(std::span<const RtgTileSlice> tiles,
                                                                    int resolution,
                                                                    float sub_x0,
                                                                    float sub_x1,
                                                                    float sub_z0,
                                                                    float sub_z1,
                                                                    std::string* out_error = nullptr,
                                                                    unsigned int max_threads = 0u);

[[nodiscard]] std::optional<ImageRgba8> rasterize_rtg_decoded(const RtgDecoded& decoded,
                                                              int resolution,
                                                              float sub_x0,
                                                              float sub_x1,
                                                              float sub_z0,
                                                              float sub_z1,
                                                              std::string* out_error = nullptr,
                                                              unsigned int max_threads = 0u);

[[nodiscard]] std::optional<ImageRgba8> rasterize_rtg_region(std::span<const uint8_t> bytes,
                                                             int resolution,
                                                             float sub_x0,
                                                             float sub_x1,
                                                             float sub_z0,
                                                             float sub_z1,
                                                             std::string* out_error = nullptr);

[[nodiscard]] std::optional<ImageRgba8> rasterize_rtg_bytes(std::span<const uint8_t> bytes,
                                                            int resolution,
                                                            std::string* out_error = nullptr);

#ifndef __wasm__
[[nodiscard]] std::optional<ImageRgba8> rasterize_rtg_file(const std::filesystem::path& path,
                                                           int resolution,
                                                           std::string* out_error = nullptr);
#endif

} // namespace rt
