#pragma once

#include "math/math.h"
#include "scene/scene.h"

#include <cstddef>
#include <cstdint>
#ifndef __wasm__
#include <filesystem>
#include <mutex>
#endif
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rt {

// Base obj_id offset stamped into GpuTriangle::mat_pad.y for hero building BLAS triangles.
// Why: Keeps hero IDs strictly disjoint from OSM building IDs (1..~200k) and well under the
//      exact float32 integer limit (2^24 = 16,777,216) with 0 B GPU struct overhead.
// Depends on: Scene::raycast_primary (src/scene/scene.cpp), get_blueprint_building_obb (src/ui/nav_overlay.cpp).
// Used by: src/io/hero_loader.cpp, src/io/proc_mesh.cpp, src/ui/nav_overlay.cpp, tests/test_cpu_tracer.cpp.
inline constexpr uint32_t kHeroObjIdBase = 1000000u;
inline constexpr uint32_t kMaxHeroId = 65535u;
static_assert(kHeroObjIdBase + kMaxHeroId < (1u << 24), "Hero obj_id must stay exact in float32");

// Compact on-demand hero model binary header ("RTH1" v1).
// Why: Quantized indexed vertices + optional prebuilt local BLAS BVH cut per-hero transfer ~15-25x
//      vs ASCII OBJ and eliminate runtime build_bvh() latency when streaming heroes on demand.
// Depends on: inflate_zlib (src/io/deflate.h), build_bvh (src/scene/bvh.h).
// Used by: src/io/hero_loader.cpp, tools/taipei/heroes/pack_rth.py, tests/test_cpu_tracer.cpp.
struct RthHeader {
    char magic[4];            // "RTH1"
    uint32_t version;         // 1
    uint32_t flags;           // bit0 = zlib-compressed payload, bit1 = u32 triangle indices
    uint32_t hero_id;         // matches HeroBuildingDesc::hero_id
    uint32_t lod_count;       // 1 (LOD0 only) or 2 (LOD0 + LOD1)
    float bmin[3];            // local-space quantization bounds min
    float bmax[3];            // local-space quantization bounds max
    uint32_t payload_raw_size;
};
static_assert(sizeof(RthHeader) == 48, "RthHeader wire size must remain 48 bytes");
static_assert(std::is_trivially_copyable_v<RthHeader>);

// Quantized 16-byte vertex record inside RTH1 payloads.
struct RthVertex {
    uint16_t px, py, pz, pad0; // quantized over [bmin, bmax] + reserved u16
    int8_t nx, ny, nz, pad1;   // signed unit normal * 127
    int16_t u, v;              // fixed-point UV * 512 (range [-64, +64])
};
static_assert(sizeof(RthVertex) == 16, "RthVertex wire size must remain 16 bytes");
static_assert(std::is_trivially_copyable_v<RthVertex>);

struct RthTri16 {
    uint16_t i0, i1, i2;
    int16_t mat_idx;
};
static_assert(sizeof(RthTri16) == 8, "RthTri16 wire size must remain 8 bytes");
static_assert(std::is_trivially_copyable_v<RthTri16>);

struct RthTri32 {
    uint32_t i0, i1, i2;
    int32_t mat_idx;
};
static_assert(sizeof(RthTri32) == 16, "RthTri32 wire size must remain 16 bytes");
static_assert(std::is_trivially_copyable_v<RthTri32>);

struct RthLodHdr {
    uint32_t vert_count;
    uint32_t tri_count;
    uint32_t bvh_count;
    uint32_t reserved;
};
static_assert(sizeof(RthLodHdr) == 16, "RthLodHdr wire size must remain 16 bytes");
static_assert(std::is_trivially_copyable_v<RthLodHdr>);

// Strict slug validator preventing path traversal or malformed hero asset paths.
[[nodiscard]] bool is_valid_hero_slug(std::string_view slug) noexcept;

struct HeroMeshLod {
    std::vector<GpuTriangle> triangles;
    std::vector<GpuBvhNode> bvh_nodes;
    Vec3 bmin{};
    Vec3 bmax{};
};

struct HeroAsset {
    HeroAsset() = default;
    HeroAsset(const HeroAsset&) = delete;
    HeroAsset& operator=(const HeroAsset&) = delete;
    HeroAsset(HeroAsset&&) noexcept = default;
    HeroAsset& operator=(HeroAsset&&) noexcept = default;

    uint32_t hero_id = 0u;
    std::vector<HeroMeshLod> lods; // lods[0] = LOD0 (finest), optional lods[1] = LOD1 (mid)
    Vec3 bmin{};
    Vec3 bmax{};

    [[nodiscard]] size_t approx_bytes() const noexcept;
};

// Bounded thread-safe LRU cache of streamed HeroAsset BLAS meshes.
// Why: Caps Wasm (<=16 MB) and Desktop (<=48 MB) RAM regardless of total city hero count (500+).
// Depends on: HeroAsset (src/io/hero_loader.h).
// Used by: Scene (src/scene/scene.h), proc_mesh.cpp, async_updater.cpp, wasm_api.cpp, main.cpp.
class HeroStreamCache {
public:
#ifdef __wasm__
    static constexpr size_t kDefaultMaxBytes = 16u * 1024u * 1024u;
#else
    static constexpr size_t kDefaultMaxBytes = 48u * 1024u * 1024u;
#endif

    explicit HeroStreamCache(size_t max_bytes = kDefaultMaxBytes) noexcept : max_bytes_(max_bytes) {}
    HeroStreamCache(const HeroStreamCache&) = delete;
    HeroStreamCache& operator=(const HeroStreamCache&) = delete;

    void set_max_bytes(size_t max_bytes);
    [[nodiscard]] size_t max_bytes() const noexcept;
    [[nodiscard]] size_t used_bytes() const noexcept;
    [[nodiscard]] size_t count() const noexcept;

    void clear();
    [[nodiscard]] bool contains(uint32_t hero_id) const;
    void insert(uint32_t hero_id, HeroAsset&& asset);

    // Copies the selected LOD's triangles & prebuilt BVH into `out_mesh` if resident (thread-safe snapshot).
    [[nodiscard]] bool copy_lod_blas(uint32_t hero_id,
                                     float dist_world,
                                     float lod0_dist,
                                     float lod1_dist,
                                     Scene::BlasMesh& out_mesh);

private:
    struct Entry {
        HeroAsset asset;
        size_t bytes = 0u;
        uint64_t last_tick = 0u;
    };

    void evict_to_budget_locked(size_t incoming_bytes);

#ifndef __wasm__
    mutable std::mutex mtx_;
#endif
    size_t max_bytes_ = kDefaultMaxBytes;
    size_t used_bytes_ = 0u;
    uint64_t tick_ = 0u;
    std::unordered_map<uint32_t, Entry> entries_;
};

[[nodiscard]] std::optional<HeroAsset> load_rth_bytes(std::span<const uint8_t> bytes,
                                                      uint32_t expected_hero_id = 0u,
                                                      uint32_t stamp_obj_id = 0u,
                                                      std::string* out_error = nullptr);

#ifndef __wasm__
[[nodiscard]] std::optional<HeroAsset> load_rth_file(const std::filesystem::path& path,
                                                     uint32_t expected_hero_id = 0u,
                                                     uint32_t stamp_obj_id = 0u,
                                                     std::string* out_error = nullptr);
[[nodiscard]] bool write_rth_raw(const std::filesystem::path& path,
                                 const HeroAsset& asset,
                                 std::string* out_error = nullptr);
#endif

} // namespace rt
