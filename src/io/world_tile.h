#pragma once

#include "io/bin_io.h"
#include "io/ground_gen.h"
#include "io/lru_cache.h"
#include "io/proc_mesh.h"
#include "math/world_pos.h"
#include "scene/obj_id.h"
#include "scene/scene.h"
#include "ui/nav_overlay.h"

#include <array>
#include <cstddef>
#include <cstdint>
#ifndef __wasm__
#include <filesystem>
#include <mutex>
#endif
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace rt {

// Large-world tiled streaming formats ("RTW1" manifest + "RTT1" 2 km tiles) and bounded LRU
// WorldTileCache with per-tile cached BLAS + instant TLAS assembly.
// Why: Scales from Taipei (18x18 km) to whole-Taiwan (394x144 km) with O(1) active RAM,
//      < 0.1 mm float32 precision via floating-origin integer tiles, 0 new GPU buffers (8/8),
//      and < 5 ms TLAS-only movement rebuilds (see docs/LARGE_WORLD_ARCHITECTURE.md).
// Depends on: TileCoord/WorldPos (src/math/world_pos.h), obj_id.h, bin_io.h, lru_cache.h,
//             rtp_loader.h (SSOT blueprint serializer), ground_gen.h (multi-tile RTG1).
// Used by: Scene (src/scene/scene.h), nav_overlay.cpp, tools/render_cli.cpp, tests/test_cpu_tracer.cpp.

inline constexpr uint32_t kRtwVersion = 1u;
inline constexpr uint32_t kRtwFlagCompressed = 1u;
inline constexpr uint32_t kRttVersion = 1u;
inline constexpr uint32_t kRttFlagCompressed = 1u;

inline constexpr uint32_t kRtwTileFlagBlue = 1u << 0u;
inline constexpr uint32_t kRtwTileFlagRtg  = 1u << 1u;
inline constexpr uint32_t kRtwTileFlagRtpl = 1u << 2u;
inline constexpr uint32_t kRtwTileFlagRdnm = 1u << 3u;

struct RtwHeader {
    char magic[4];              // "RTW1"
    uint32_t version;           // 1
    uint32_t flags;             // bit0 = PNG atlas + zlib shared payload
    float tile_size_world;      // 20.0f (2,000 m)
    uint32_t tile_count;
    uint32_t material_count;
    uint32_t base_blas_count;   // shared prop BLAS meshes referenced by tiles
    uint32_t atlas_width;
    uint32_t atlas_height;
    uint32_t atlas_png_size;
    uint32_t payload_raw_size;
    int32_t ground_mat_index;   // -1 => none
    int32_t default_origin_tx;
    int32_t default_origin_tz;
    uint32_t reserved[2];
};
static_assert(std::is_trivially_copyable_v<RtwHeader>);
static_assert(sizeof(RtwHeader) == 64, "RtwHeader wire size must remain 64 bytes");

struct RtwDefaults {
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
    float macro_bounds[4];      // global x0, x1, z0, z1 for UV mapping
};
static_assert(std::is_trivially_copyable_v<RtwDefaults>);
static_assert(sizeof(RtwDefaults) == 72, "RtwDefaults wire size must remain 72 bytes");

struct RtwTileEntry {
    int32_t tx;
    int32_t tz;
    uint32_t flags;             // kRtwTileFlag*
    uint32_t file_size;
    uint32_t building_count;
    uint32_t reserved;
};
static_assert(std::is_trivially_copyable_v<RtwTileEntry>);
static_assert(sizeof(RtwTileEntry) == 24, "RtwTileEntry wire size must remain 24 bytes");

struct RttHeader {
    char magic[4];              // "RTT1"
    uint32_t version;           // 1
    uint32_t flags;             // bit0 = zlib-compressed chunk stream
    int32_t tx;
    int32_t tz;
    uint32_t chunk_count;
    uint32_t payload_raw_size;
    uint32_t bld_count;
    uint32_t sweep_count;
    uint32_t pillar_count;
    uint32_t station_count;
    uint32_t prop_inst_count;
};
static_assert(std::is_trivially_copyable_v<RttHeader>);
static_assert(sizeof(RttHeader) == 48, "RttHeader wire size must remain 48 bytes");

struct RttChunkHdr {
    char tag[4];                // "BLUE" | "RTG1" | "RTPL" | "RDNM"
    uint32_t byte_size;
    uint32_t reserved;
};
static_assert(std::is_trivially_copyable_v<RttChunkHdr>);
static_assert(sizeof(RttChunkHdr) == 12, "RttChunkHdr wire size must remain 12 bytes");

// Strict integer-only tile filename ("{tx}_{tz}.rtt") preventing path traversal.
[[nodiscard]] std::string world_tile_filename(TileCoord coord);

enum class TileBlasLod : uint8_t {
    None = 0,
    Lod2 = 1, // outer 5x5 ring (coarse OBB prisms, ~22k tris/tile)
    Lod1 = 2, // mid 3x3 ring (medium footprints, ~45k tris/tile)
    Lod0 = 3, // <= 4 nearest tiles within 500 m (full detail + concave, ~120k tris/tile)
};

struct PlannedTile {
    TileCoord coord{};
    TileBlasLod lod = TileBlasLod::Lod2;
    float dist_world = 0.0f;
};

struct WorldTileAsset {
    WorldTileAsset() = default;
    WorldTileAsset(const WorldTileAsset&) = delete;
    WorldTileAsset& operator=(const WorldTileAsset&) = delete;
    WorldTileAsset(WorldTileAsset&&) noexcept = default;
    WorldTileAsset& operator=(WorldTileAsset&&) noexcept = default;

    TileCoord coord{};
    uint32_t slot = 0u; // Persistent 1..25 slot assigned by WorldTileCache for 23-bit obj_id packing
    std::shared_ptr<SceneBlueprint> blueprint;
    std::shared_ptr<const RtgDecoded> rtg;
    std::vector<uint8_t> rtg_raw_bytes; // optional raw RTG1 bytes for serialization
    std::shared_ptr<PlaceIndex> places;
    std::vector<uint8_t> rtpl_raw_bytes;
    std::shared_ptr<RoadLabelIndex> roads;
    std::string roads_json;

    // Strictly 1 cached BLAS per tile (old LOD dropped before building promoted LOD).
    TileBlasLod cached_lod = TileBlasLod::None;
    Scene::BlasMesh cached_blas;

    [[nodiscard]] size_t approx_bytes() const noexcept;
};

struct WorldManifest {
    WorldManifest() = default;
    WorldManifest(const WorldManifest&) = delete;
    WorldManifest& operator=(const WorldManifest&) = delete;
    WorldManifest(WorldManifest&&) noexcept = default;
    WorldManifest& operator=(WorldManifest&&) noexcept = default;

    float tile_size_world = kWorldTileSizeWorld;
    TileCoord default_origin{};
    RtwDefaults defaults{};
    int ground_mat_index = -1;
    int atlas_width = 1;
    int atlas_height = 1;
    std::vector<uint8_t> atlas_rgba;
    std::vector<GpuMaterial> materials;
    std::vector<Scene::BlasMesh> shared_blas_meshes;
    std::shared_ptr<const RtgDecoded> macro_rtg;
    std::vector<uint8_t> macro_rtg_bytes;
    std::vector<GpuTriangle> macro_triangles; // always-resident macro DEM/ocean horizon mesh
    std::unordered_map<TileCoord, RtwTileEntry, TileCoordHash> tiles;
#ifndef __wasm__
    std::filesystem::path tile_dir;
#endif

    [[nodiscard]] bool has_tile(TileCoord c) const noexcept {
        return tiles.find(c) != tiles.end();
    }
};

struct WorldAssembleStats {
    size_t active_tiles = 0u;
    size_t missing_tiles = 0u;
    size_t blas_rebuilt = 0u;
    size_t tlas_instances = 0u;
    size_t total_tris = 0u;
    bool rebased = false;
    double assemble_ms = 0.0;
};

struct TiledPlaceHit {
    TileCoord tile{};
    uint32_t place_id = UINT32_MAX;
    std::string addr;
    std::string store;
    std::string ascii;
    bool found = false;
};

// Bounded thread-safe LRU cache for streamed 2 km WorldTileAssets with persistent 1..25 slot allocation.
// Why: Caps Wasm (<=160 MB) and Desktop (<=512 MB) tile RAM while guaranteeing O(1) tiled obj_id
//      resolution and zero BLAS rebuilds during floating-origin rebasing.
class WorldTileCache {
public:
#ifdef __wasm__
    static constexpr size_t kDefaultMaxBytes = 160u * 1024u * 1024u;
#else
    static constexpr size_t kDefaultMaxBytes = 512u * 1024u * 1024u;
#endif

    explicit WorldTileCache(size_t max_bytes = kDefaultMaxBytes) noexcept : cache_(max_bytes) {}
    WorldTileCache(const WorldTileCache&) = delete;
    WorldTileCache& operator=(const WorldTileCache&) = delete;

    void set_max_bytes(size_t max_bytes);
    [[nodiscard]] size_t max_bytes() const noexcept { return cache_.max_bytes(); }
    [[nodiscard]] size_t used_bytes() const noexcept { return cache_.used_bytes(); }
    [[nodiscard]] size_t count() const noexcept { return cache_.count(); }

    void clear();
    [[nodiscard]] bool contains(TileCoord coord) const { return cache_.contains(coord); }

    // Inserts tile, allocating a persistent 1..25 slot (evicting LRU tile if needed).
    // Returns false if tile exceeds max_bytes_.
    bool insert(std::shared_ptr<WorldTileAsset> asset);

    [[nodiscard]] std::shared_ptr<WorldTileAsset> find(TileCoord coord);
    [[nodiscard]] std::shared_ptr<WorldTileAsset> find_const(TileCoord coord) const;
    [[nodiscard]] std::shared_ptr<WorldTileAsset> find_by_slot(uint32_t slot) const;

    // Refreshes cached byte accounting after a tile's BLAS is built/promoted.
    void notify_blas_updated(TileCoord coord);

    // Phase 3 multi-tile queries (origin-relative coordinates):
    void gather_rtg_tiles_for_rect(TileCoord origin,
                                   float x0, float z0, float x1, float z1,
                                   std::vector<RtgTileSlice>& out_slices,
                                   std::vector<std::shared_ptr<const RtgDecoded>>& out_keep_alive) const;

    [[nodiscard]] float sample_ground_y(TileCoord origin,
                                        float wx,
                                        float wz,
                                        const RtgDecoded* macro_fallback = nullptr) const noexcept;

    [[nodiscard]] bool get_tiled_building_obb(TileCoord origin,
                                              uint32_t packed_obj_id,
                                              BuildingObb& out) const noexcept;

    [[nodiscard]] NearestRoadResult find_nearest_road(TileCoord origin, float wx, float wz) const;
    [[nodiscard]] TiledPlaceHit pick_place_at(TileCoord origin, float wx, float wz, float max_dist_w = 0.14f) const;

private:
    uint32_t allocate_slot_locked() noexcept;
    void release_slot_locked(uint32_t slot) noexcept;

#ifndef __wasm__
    mutable std::mutex slot_mtx_;
#endif
    uint32_t slot_mask_ = 0u; // bit (s-1) set => slot s in [1..kMaxActiveTileSlots] occupied
    std::array<TileCoord, kMaxActiveTileSlots + 1u> slot_to_coord_{};
    std::array<bool, kMaxActiveTileSlots + 1u> slot_valid_{};
    BoundedLruCache<TileCoord, std::shared_ptr<WorldTileAsset>, TileCoordHash> cache_;
};

// Graded 5x5 active tile window planner (Option B: <=4 Lod0 within 500 m, rest 3x3 Lod1, outer 5x5 Lod2).
[[nodiscard]] std::vector<PlannedTile> plan_active_tile_window(const WorldManifest& manifest,
                                                               TileCoord origin,
                                                               const Vec3& cam_eye_local);

// Builds (or replaces) the tile's single cached local-space BLAS at `lod` with packed obj_ids.
void build_tile_blas(WorldTileAsset& tile,
                     TileBlasLod lod,
                     int ground_mat_index,
                     const float macro_bounds[4],
                     int terrain_res_lod0 = 24);

// Assembles the graded 5x5 active tile window into `scene` using cached tile BLASes + instant TLAS refit.
WorldAssembleStats assemble_world_tiles_into_scene(Scene& scene,
                                                   const WorldManifest& manifest,
                                                   WorldTileCache& cache,
                                                   int max_blas_builds_per_call = 0);

// Updates Scene::detail_rings (largest-ring-first T2 -> T1 -> T0) via unified multi-tile RTG1 stitching.
bool update_world_ground_detail(Scene& scene,
                                const WorldManifest& manifest,
                                const WorldTileCache& cache,
                                int max_res = 2048);

// Memory parsers (shared across Desktop & Wasm).
[[nodiscard]] std::optional<WorldManifest> load_rtw_bytes(std::span<const uint8_t> bytes,
                                                          std::string* out_error = nullptr);

[[nodiscard]] std::optional<std::shared_ptr<WorldTileAsset>> load_rtt_bytes(std::span<const uint8_t> bytes,
                                                                            std::optional<TileCoord> expected_coord = std::nullopt,
                                                                            std::string* out_error = nullptr);

#ifndef __wasm__
[[nodiscard]] std::optional<WorldManifest> load_rtw_file(const std::filesystem::path& path,
                                                         std::string* out_error = nullptr);

[[nodiscard]] std::optional<std::shared_ptr<WorldTileAsset>> load_rtt_file(const std::filesystem::path& path,
                                                                           std::optional<TileCoord> expected_coord = std::nullopt,
                                                                           std::string* out_error = nullptr);

[[nodiscard]] bool write_rtw_raw(const std::filesystem::path& path,
                                 const WorldManifest& manifest,
                                 std::string* out_error = nullptr);

[[nodiscard]] bool write_rtt_raw(const std::filesystem::path& path,
                                 const WorldTileAsset& tile,
                                 std::string* out_error = nullptr);

// Synchronously loads any missing active 5x5 tiles from `manifest.tile_dir` into `cache`.
size_t stream_world_tiles_from_disk(const WorldManifest& manifest,
                                    WorldTileCache& cache,
                                    const std::vector<PlannedTile>& plan,
                                    std::string* out_error = nullptr);

// Loads a complete tiled world Scene from a `world.rtw` manifest on disk and assembles its initial 5x5 window.
[[nodiscard]] std::optional<Scene> load_world_scene_from_rtw_file(const std::filesystem::path& rtw_path,
                                                                  std::string* out_error = nullptr,
                                                                  int detail_res = 2048);
#endif

} // namespace rt
