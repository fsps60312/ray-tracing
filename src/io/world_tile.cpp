#include "io/world_tile.h"
#include "io/deflate.h"
#include "io/png_loader.h"
#include "io/rtp_loader.h"
#include "scene/bvh.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#ifndef __wasm__
#include <fstream>
#endif
#include <limits>
#include <utility>

namespace rt {
namespace {

constexpr uint32_t kMaxRtwPayloadBytes = 128u * 1024u * 1024u;
constexpr uint32_t kMaxRttPayloadBytes = 32u * 1024u * 1024u;
constexpr uint32_t kMaxRtwTiles = 200000u;
constexpr uint32_t kMaxRttChunks = 16u;

[[nodiscard]] bool finite_f(float v) noexcept {
    return std::isfinite(v);
}

[[nodiscard]] bool read_tris_checked(BinReader& r, uint32_t count, std::vector<GpuTriangle>& out) {
    if (count > 16000000u) return false;
    out.resize(count);
    return count == 0u || r.read_raw(out.data(), static_cast<size_t>(count) * sizeof(GpuTriangle));
}

#ifndef __wasm__
void write_tris_raw(BinWriter& w, const std::vector<GpuTriangle>& tris) {
    if (!tris.empty()) {
        w.write_raw(tris.data(), tris.size() * sizeof(GpuTriangle));
    }
}
#endif

void compute_mesh_aabb(const std::vector<GpuTriangle>& tris, Vec3& out_bmin, Vec3& out_bmax) noexcept {
    if (tris.empty()) {
        out_bmin = {0.0f, 0.0f, 0.0f};
        out_bmax = {0.0f, 0.0f, 0.0f};
        return;
    }
    Vec3 mn{1e30f, 1e30f, 1e30f};
    Vec3 mx{-1e30f, -1e30f, -1e30f};
    for (const auto& t : tris) {
        const Vec3 v0 = t.v0_u0.xyz();
        const Vec3 v1 = v0 + t.e1_v0.xyz();
        const Vec3 v2 = v0 + t.e2_u1.xyz();
        for (const Vec3& p : {v0, v1, v2}) {
            mn.x = std::min(mn.x, p.x); mn.y = std::min(mn.y, p.y); mn.z = std::min(mn.z, p.z);
            mx.x = std::max(mx.x, p.x); mx.y = std::max(mx.y, p.y); mx.z = std::max(mx.z, p.z);
        }
    }
    out_bmin = mn;
    out_bmax = mx;
}

// Emits a watertight tile-local DEM mesh covering [-10, +10) x [-10, +10) with shared border heights
// and macro-aligned UVs compatible with Scene::detail_rings (zero shader changes).
void emit_tile_dem_mesh(std::vector<GpuTriangle>& out,
                        TileCoord tile_coord,
                        const RtgDecoded& rtg,
                        int ground_mat_index,
                        const float macro_bounds[4],
                        int grid_n) {
    if (ground_mat_index < 0 || grid_n < 2) return;
    const float lx0 = -kWorldTileHalfWorld;
    const float lx1 = +kWorldTileHalfWorld;
    const float lz0 = -kWorldTileHalfWorld;
    const float lz1 = +kWorldTileHalfWorld;
    const float gx_off = static_cast<float>(tile_coord.tx) * kWorldTileSizeWorld;
    const float gz_off = static_cast<float>(tile_coord.tz) * kWorldTileSizeWorld;

    const float mx0 = macro_bounds[0];
    const float mx1 = (macro_bounds[1] > macro_bounds[0] + 1e-3f) ? macro_bounds[1] : (mx0 + kWorldTileSizeWorld);
    const float mz0 = macro_bounds[2];
    const float mz1 = (macro_bounds[3] > macro_bounds[2] + 1e-3f) ? macro_bounds[3] : (mz0 + kWorldTileSizeWorld);
    const float inv_mx = 1.0f / (mx1 - mx0);
    const float inv_mz = 1.0f / (mz1 - mz0);

    const size_t stride = static_cast<size_t>(grid_n) + 1u;
    std::vector<Vec3> pts(stride * stride);
    std::vector<Vec2> uvs(stride * stride);
    for (int iz = 0; iz <= grid_n; ++iz) {
        const float fz = static_cast<float>(iz) / static_cast<float>(grid_n);
        const float lz = lz0 + (lz1 - lz0) * fz;
        const float gz = gz_off + lz;
        const float mv = 0.999f - 0.998f * clampf((gz - mz0) * inv_mz, 0.0f, 1.0f);
        for (int ix = 0; ix <= grid_n; ++ix) {
            const float fx = static_cast<float>(ix) / static_cast<float>(grid_n);
            const float lx = lx0 + (lx1 - lx0) * fx;
            const float gx = gx_off + lx;
            const float mu = 0.001f + 0.998f * clampf((gx - mx0) * inv_mx, 0.0f, 1.0f);
            // Sample DEM in tile-local space (or global space if RTG bounds are world-anchored)
            const float sx = (rtg.hdr.x0 >= -kWorldTileHalfWorld - 0.5f && rtg.hdr.x1 <= kWorldTileHalfWorld + 0.5f) ? lx : gx;
            const float sz = (rtg.hdr.z0 >= -kWorldTileHalfWorld - 0.5f && rtg.hdr.z1 <= kWorldTileHalfWorld + 0.5f) ? lz : gz;
            const float hy = sample_rtg_dem_m(rtg, sx, sz) * 0.01f;
            const size_t idx = static_cast<size_t>(iz) * stride + static_cast<size_t>(ix);
            pts[idx] = Vec3{lx, hy, lz};
            uvs[idx] = Vec2{mu, mv};
        }
    }

    auto push_tri = [&](size_t ia, size_t ib, size_t ic) {
        const Vec3& a = pts[ia];
        const Vec3& b = pts[ib];
        const Vec3& c = pts[ic];
        const Vec3 e1 = b - a;
        const Vec3 e2 = c - a;
        Vec3 n = normalize(cross(e1, e2));
        if (length_sq(n) < 1e-6f) n = Vec3{0.0f, 1.0f, 0.0f};
        if (n.y < 0.0f) n = -n;
        const Vec2& ua = uvs[ia];
        const Vec2& ub = uvs[ib];
        const Vec2& uc = uvs[ic];
        out.push_back(GpuTriangle{
            .v0_u0 = Vec4(a, ua.x),
            .e1_v0 = Vec4(e1, ua.y),
            .e2_u1 = Vec4(e2, ub.x),
            .n0_v1 = Vec4(n, ub.y),
            .n1_u2 = Vec4(n, uc.x),
            .n2_v2 = Vec4(n, uc.y),
            .mat_pad = Vec4(static_cast<float>(ground_mat_index), 0.0f, 0.0f, 0.0f),
        });
    };

    out.reserve(out.size() + static_cast<size_t>(grid_n) * static_cast<size_t>(grid_n) * 2u);
    for (int iz = 0; iz < grid_n; ++iz) {
        for (int ix = 0; ix < grid_n; ++ix) {
            const size_t i00 = static_cast<size_t>(iz) * stride + static_cast<size_t>(ix);
            const size_t i10 = i00 + 1u;
            const size_t i01 = i00 + stride;
            const size_t i11 = i01 + 1u;
            push_tri(i00, i01, i11);
            push_tri(i00, i11, i10);
        }
    }
}

} // namespace

std::string world_tile_filename(TileCoord coord) {
    return std::to_string(coord.tx) + "_" + std::to_string(coord.tz) + ".rtt";
}

size_t WorldTileAsset::approx_bytes() const noexcept {
    size_t total = sizeof(WorldTileAsset);
    total += rtg_raw_bytes.size() + rtpl_raw_bytes.size() + roads_json.size();
    if (rtg) {
        total += rtg->dem_dm.size() * sizeof(uint16_t);
        total += rtg->parks.size() * sizeof(RtgPoly);
        total += rtg->rivers.size() * sizeof(RtgRiver);
        total += rtg->roads.size() * sizeof(RtgRoad);
        total += rtg->pts_q.size() * sizeof(uint16_t);
    }
    if (blueprint) {
        total += blueprint->base_triangles.size() * sizeof(GpuTriangle);
        total += blueprint->prop_instances.size() * sizeof(Scene::PendingInstance);
        total += blueprint->buildings.size() * (sizeof(ProcBuildingDesc) + 64u);
        total += blueprint->sweeps.size() * (sizeof(ProcSweepDesc) + 96u);
        total += blueprint->pillars.size() * sizeof(ProcPillarDesc);
        total += blueprint->stations.size() * sizeof(ProcStationDesc);
    }
    total += cached_blas.triangles.size() * sizeof(GpuTriangle);
    total += cached_blas.prebuilt_bvh.size() * sizeof(GpuBvhNode);
    return total;
}

uint32_t WorldTileCache::allocate_slot_locked() noexcept {
    for (uint32_t s = 1u; s <= kMaxActiveTileSlots; ++s) {
        const uint32_t bit = 1u << (s - 1u);
        if ((slot_mask_ & bit) == 0u) {
            slot_mask_ |= bit;
            return s;
        }
    }
    return 0u;
}

void WorldTileCache::release_slot_locked(uint32_t slot) noexcept {
    if (slot >= 1u && slot <= kMaxActiveTileSlots) {
        slot_mask_ &= ~(1u << (slot - 1u));
        slot_valid_[slot] = false;
    }
}

void WorldTileCache::set_max_bytes(size_t max_bytes) {
    cache_.set_max_bytes(max_bytes, [this](const TileCoord&, std::shared_ptr<WorldTileAsset>& asset) {
        if (!asset) return;
#ifndef __wasm__
        std::lock_guard<std::mutex> lk(slot_mtx_);
#endif
        release_slot_locked(asset->slot);
        asset->slot = 0u;
    });
}

void WorldTileCache::clear() {
    cache_.clear([](const TileCoord&, std::shared_ptr<WorldTileAsset>& asset) {
        if (asset) asset->slot = 0u;
    });
#ifndef __wasm__
    std::lock_guard<std::mutex> lk(slot_mtx_);
#endif
    slot_mask_ = 0u;
    slot_valid_.fill(false);
}

bool WorldTileCache::insert(std::shared_ptr<WorldTileAsset> asset) {
    if (!asset) return false;
    const TileCoord coord = asset->coord;
    const size_t sz = asset->approx_bytes();
    if (sz > cache_.max_bytes()) return false;

    auto on_evict = [this](const TileCoord&, std::shared_ptr<WorldTileAsset>& evicted) {
        if (!evicted) return;
#ifndef __wasm__
        std::lock_guard<std::mutex> lk(slot_mtx_);
#endif
        release_slot_locked(evicted->slot);
        evicted->slot = 0u;
    };

    // If replacing an existing tile at `coord`, look up its slot strictly under slot_mtx_
    // (never call cache_.contains() while holding slot_mtx_ to avoid ABBA lock inversion).
    uint32_t slot = 0u;
    {
#ifndef __wasm__
        std::lock_guard<std::mutex> lk(slot_mtx_);
#endif
        for (uint32_t s = 1u; s <= kMaxActiveTileSlots; ++s) {
            if (slot_valid_[s] && slot_to_coord_[s] == coord) {
                slot = s;
                break;
            }
        }
    }

    if (slot == 0u) {
        // Ensure a persistent 1..25 slot is available; if all 25 slots are occupied, evict LRU until one frees.
        while (true) {
            {
#ifndef __wasm__
                std::lock_guard<std::mutex> lk(slot_mtx_);
#endif
                slot = allocate_slot_locked();
            }
            if (slot != 0u) break;
            if (!cache_.evict_lru(on_evict)) break;
        }
    }

    if (slot == 0u) return false;
    asset->slot = slot;
    {
#ifndef __wasm__
        std::lock_guard<std::mutex> lk(slot_mtx_);
#endif
        slot_mask_ |= (1u << (slot - 1u));
        slot_to_coord_[slot] = coord;
        slot_valid_[slot] = true;
    }

    // Re-insert without clearing our freshly allocated slot if replacing same key.
    auto on_evict_other = [this, coord](const TileCoord& k, std::shared_ptr<WorldTileAsset>& evicted) {
        if (!evicted || k == coord) return;
#ifndef __wasm__
        std::lock_guard<std::mutex> lk(slot_mtx_);
#endif
        release_slot_locked(evicted->slot);
        evicted->slot = 0u;
    };
    if (!cache_.insert(coord, std::move(asset), sz, on_evict_other)) {
#ifndef __wasm__
        std::lock_guard<std::mutex> lk(slot_mtx_);
#endif
        release_slot_locked(slot);
        return false;
    }
    return true;
}

std::shared_ptr<WorldTileAsset> WorldTileCache::find(TileCoord coord) {
    std::shared_ptr<WorldTileAsset> out;
    (void)cache_.with_entry_touch(coord, [&](std::shared_ptr<WorldTileAsset>& a) { out = a; });
    return out;
}

std::shared_ptr<WorldTileAsset> WorldTileCache::find_const(TileCoord coord) const {
    std::shared_ptr<WorldTileAsset> out;
    (void)cache_.with_entry_const(coord, [&](const std::shared_ptr<WorldTileAsset>& a) { out = a; });
    return out;
}

std::shared_ptr<WorldTileAsset> WorldTileCache::find_by_slot(uint32_t slot) const {
    if (slot < 1u || slot > kMaxActiveTileSlots) return nullptr;
    TileCoord coord{};
    {
#ifndef __wasm__
        std::lock_guard<std::mutex> lk(slot_mtx_);
#endif
        if (!slot_valid_[slot]) return nullptr;
        coord = slot_to_coord_[slot];
    }
    return find_const(coord);
}

void WorldTileCache::notify_blas_updated(TileCoord coord) {
    auto tile = find(coord);
    if (!tile) return;
    // Re-sync byte footprint with the bounded LRU while preserving persistent slot.
    (void)insert(std::move(tile));
}

void WorldTileCache::gather_rtg_tiles_for_rect(
    TileCoord origin,
    float x0, float z0, float x1, float z1,
    std::vector<RtgTileSlice>& out_slices,
    std::vector<std::shared_ptr<const RtgDecoded>>& out_keep_alive) const {
    out_slices.clear();
    out_keep_alive.clear();
    const int32_t min_dx = static_cast<int32_t>(std::floor((x0 + kWorldTileHalfWorld) / kWorldTileSizeWorld));
    const int32_t max_dx = static_cast<int32_t>(std::floor((x1 + kWorldTileHalfWorld) / kWorldTileSizeWorld));
    const int32_t min_dz = static_cast<int32_t>(std::floor((z0 + kWorldTileHalfWorld) / kWorldTileSizeWorld));
    const int32_t max_dz = static_cast<int32_t>(std::floor((z1 + kWorldTileHalfWorld) / kWorldTileSizeWorld));

    for (int32_t dz = min_dz; dz <= max_dz; ++dz) {
        for (int32_t dx = min_dx; dx <= max_dx; ++dx) {
            const TileCoord tc{origin.tx + dx, origin.tz + dz};
            auto tile = find_const(tc);
            if (!tile || !tile->rtg) continue;
            const Vec3 off = tile_to_origin_offset(tc, origin);
            out_keep_alive.push_back(tile->rtg);
            out_slices.push_back(RtgTileSlice{tile->rtg.get(), off.x, off.z});
        }
    }
}

float WorldTileCache::sample_ground_y(TileCoord origin,
                                      float wx,
                                      float wz,
                                      const RtgDecoded* macro_fallback) const noexcept {
    const WorldPos wp = WorldPos::make_normalized(origin, Vec3{wx, 0.0f, wz});
    if (auto tile = find_const(wp.tile); tile && tile->rtg) {
        const auto& h = tile->rtg->hdr;
        const bool is_local = (h.x0 >= -kWorldTileHalfWorld - 0.5f && h.x1 <= kWorldTileHalfWorld + 0.5f);
        const float sx = is_local ? wp.local.x : (static_cast<float>(wp.tile.tx) * kWorldTileSizeWorld + wp.local.x);
        const float sz = is_local ? wp.local.z : (static_cast<float>(wp.tile.tz) * kWorldTileSizeWorld + wp.local.z);
        return sample_rtg_dem_m(*tile->rtg, sx, sz) * 0.01f;
    }
    if (macro_fallback) {
        const Vec3 g = wp.to_legacy_world();
        return sample_rtg_dem_m(*macro_fallback, g.x, g.z) * 0.01f;
    }
    return 0.0f;
}

bool WorldTileCache::get_tiled_building_obb(TileCoord origin,
                                            uint32_t packed_obj_id,
                                            BuildingObb& out) const noexcept {
    if (!is_tiled_building_obj_id(packed_obj_id)) return false;
    const uint32_t slot = unpack_obj_id_slot(packed_obj_id);
    const uint32_t local_id = unpack_obj_id_local(packed_obj_id);
    auto tile = find_by_slot(slot);
    if (!tile || !tile->blueprint || local_id == 0u || local_id > tile->blueprint->buildings.size()) {
        return false;
    }
    const ProcBuildingDesc& b = tile->blueprint->buildings[local_id - 1u];
    const Vec2& p0 = b.obb_xz[0];
    const Vec2& p1 = b.obb_xz[1];
    const Vec2& p2 = b.obb_xz[2];
    const Vec2& p3 = b.obb_xz[3];
    const Vec3 off = tile_to_origin_offset(tile->coord, origin);
    const float cx = 0.25f * (p0.x + p1.x + p2.x + p3.x) + off.x;
    const float cz = 0.25f * (p0.y + p1.y + p2.y + p3.y) + off.z;
    const float e0x = p1.x - p0.x;
    const float e0z = p1.y - p0.y;
    const float len0 = std::hypot(e0x, e0z);
    const float len1 = std::hypot(p3.x - p0.x, p3.y - p0.y);
    if (len0 < 1e-4f || len1 < 1e-4f) return false;
    out[0] = cx;
    out[1] = cz;
    out[2] = std::max(0.02f, 0.5f * len0);
    out[3] = std::max(0.02f, 0.5f * len1);
    out[4] = e0x / len0;
    out[5] = e0z / len0;
    out[6] = b.y_base;
    out[7] = b.y_top;
    return true;
}

NearestRoadResult WorldTileCache::find_nearest_road(TileCoord origin, float wx, float wz) const {
    const WorldPos wp = WorldPos::make_normalized(origin, Vec3{wx, 0.0f, wz});
    NearestRoadResult best{};
    float best_d = 1e30f;
    for (int32_t dz = -1; dz <= 1; ++dz) {
        for (int32_t dx = -1; dx <= 1; ++dx) {
            const TileCoord tc{wp.tile.tx + dx, wp.tile.tz + dz};
            auto tile = find_const(tc);
            if (!tile || !tile->roads || !tile->roads->loaded()) continue;
            const Vec3 rel = wp.relative_to(tc);
            const NearestRoadResult r = tile->roads->find_nearest(rel.x, rel.z);
            if (r.found && r.primary_dist_m < best_d) {
                best = r;
                best_d = r.primary_dist_m;
            }
        }
    }
    return best;
}

TiledPlaceHit WorldTileCache::pick_place_at(TileCoord origin, float wx, float wz, float max_dist_w) const {
    const WorldPos wp = WorldPos::make_normalized(origin, Vec3{wx, 0.0f, wz});
    for (int32_t dz = -1; dz <= 1; ++dz) {
        for (int32_t dx = -1; dx <= 1; ++dx) {
            const TileCoord tc{wp.tile.tx + dx, wp.tile.tz + dz};
            auto tile = find_const(tc);
            if (!tile || !tile->places || !tile->places->loaded()) continue;
            const Vec3 rel = wp.relative_to(tc);
            const uint32_t pid = tile->places->pick_at_world_xz(rel.x, rel.z, max_dist_w);
            if (pid != UINT32_MAX) {
                return TiledPlaceHit{
                    .tile = tc,
                    .place_id = pid,
                    .addr = std::string(tile->places->addr_of(pid)),
                    .store = std::string(tile->places->store_of(pid)),
                    .ascii = std::string(tile->places->ascii_of(pid)),
                    .found = true,
                };
            }
        }
    }
    return TiledPlaceHit{};
}

std::vector<PlannedTile> plan_active_tile_window(const WorldManifest& manifest,
                                                 TileCoord origin,
                                                 const Vec3& cam_eye_local) {
    std::vector<PlannedTile> out;
    out.reserve(kMaxActiveTileSlots);
    for (int32_t dz = -2; dz <= 2; ++dz) {
        for (int32_t dx = -2; dx <= 2; ++dx) {
            const TileCoord tc{origin.tx + dx, origin.tz + dz};
            if (!manifest.has_tile(tc)) continue;
            const Vec3 center = tile_to_origin_offset(tc, origin);
            const float cx = clampf(cam_eye_local.x, center.x - kWorldTileHalfWorld, center.x + kWorldTileHalfWorld);
            const float cz = clampf(cam_eye_local.z, center.z - kWorldTileHalfWorld, center.z + kWorldTileHalfWorld);
            const float dist_edge = std::hypot(cam_eye_local.x - cx, cam_eye_local.z - cz);
            const int64_t cheb = tc.chebyshev_dist(origin);
            TileBlasLod lod = (cheb <= 1) ? TileBlasLod::Lod1 : TileBlasLod::Lod2;
            out.push_back(PlannedTile{tc, lod, dist_edge});
        }
    }
    std::sort(out.begin(), out.end(), [](const PlannedTile& a, const PlannedTile& b) {
        return a.dist_world < b.dist_world;
    });
    // Promote up to 4 nearest tiles within 500 m (5.0 world units) to Lod0 (Option B budget lock).
    size_t lod0_count = 0u;
    for (auto& pt : out) {
        if (lod0_count < 4u && pt.dist_world <= 5.0f) {
            pt.lod = TileBlasLod::Lod0;
            ++lod0_count;
        }
    }
    return out;
}

void build_tile_blas(WorldTileAsset& tile,
                     TileBlasLod lod,
                     int ground_mat_index,
                     const float macro_bounds[4],
                     int terrain_res_lod0) {
    // Strictly drop old LOD BLAS before building promoted/demoted LOD (Option B 1-BLAS/tile rule).
    tile.cached_blas.triangles.clear();
    tile.cached_blas.prebuilt_bvh.clear();
    tile.cached_blas.triangles.shrink_to_fit();
    tile.cached_blas.prebuilt_bvh.shrink_to_fit();
    tile.cached_lod = TileBlasLod::None;
    if (lod == TileBlasLod::None) return;

    std::vector<GpuTriangle> tris;
    const int bld_lod = (lod == TileBlasLod::Lod0) ? 0 : (lod == TileBlasLod::Lod1 ? 1 : 2);
    const int dem_n = (lod == TileBlasLod::Lod0) ? std::clamp(terrain_res_lod0, 8, 64)
                    : (lod == TileBlasLod::Lod1 ? 12 : 6);

    if (tile.rtg && ground_mat_index >= 0) {
        emit_tile_dem_mesh(tris, tile.coord, *tile.rtg, ground_mat_index, macro_bounds, dem_n);
    }

    if (tile.blueprint) {
        const SceneBlueprint& bp = *tile.blueprint;
        tris.insert(tris.end(), bp.base_triangles.begin(), bp.base_triangles.end());
        for (size_t bi = 0u; bi < bp.buildings.size(); ++bi) {
            const uint32_t packed_oid = (tile.slot >= 1u && tile.slot <= kMaxActiveTileSlots)
                ? pack_tile_obj_id(tile.slot, static_cast<uint32_t>(bi + 1u))
                : static_cast<uint32_t>(bi + 1u);
            generate_proc_building(tris, bp.buildings[bi], bld_lod, packed_oid);
        }
        if (!bp.sweeps.empty()) {
            Scene scratch;
            for (const auto& sw : bp.sweeps) {
                generate_proc_sweep_lod(scratch, sw, bld_lod);
            }
            tris.insert(tris.end(), scratch.triangles.begin(), scratch.triangles.end());
        }
    }

    if (tris.empty()) {
        tile.cached_lod = lod;
        return;
    }

    compute_mesh_aabb(tris, tile.cached_blas.bmin, tile.cached_blas.bmax);
    tile.cached_blas.triangles = std::move(tris);
    build_bvh(tile.cached_blas.triangles, tile.cached_blas.prebuilt_bvh);
    tile.cached_lod = lod;
}

WorldAssembleStats assemble_world_tiles_into_scene(Scene& scene,
                                                   const WorldManifest& manifest,
                                                   WorldTileCache& cache,
                                                   int max_blas_builds_per_call) {
    const auto t0 = std::chrono::steady_clock::now();
    WorldAssembleStats stats{};
    stats.rebased = scene.rebase_floating_origin();

    const Vec3 eye_local = scene.camera.position();
    const auto plan = plan_active_tile_window(manifest, scene.origin_tile, eye_local);

    // Clear staging & rebuild TLAS from cached tile BLASes + shared prop BLASes + macro horizon mesh.
    scene.triangles = manifest.macro_triangles;
    // Shift macro horizon mesh by -origin_tile offset if non-zero so it stays anchored in world space.
    if (!scene.triangles.empty() && (scene.origin_tile.tx != 0 || scene.origin_tile.tz != 0)) {
        const Vec3 shift = tile_to_origin_offset(TileCoord{0, 0}, scene.origin_tile);
        for (auto& tri : scene.triangles) {
            tri.v0_u0.x += shift.x;
            tri.v0_u0.z += shift.z;
        }
    }

    scene.blas_meshes.clear();
    scene.pending_instances.clear();

    // Shared prop BLAS meshes come first (indices 0..N_shared-1) so tile prop_instances index directly into them.
    const int shared_blas_count = static_cast<int>(manifest.shared_blas_meshes.size());
    scene.blas_meshes.reserve(manifest.shared_blas_meshes.size() + plan.size() + 16u);
    for (const auto& bm : manifest.shared_blas_meshes) {
        scene.blas_meshes.push_back(bm);
    }

    ProcBlasCache proc_blas_cache;
    for (const auto& pt : plan) {
        auto tile = cache.find(pt.coord);
        if (!tile) {
            ++stats.missing_tiles;
            continue;
        }
        ++stats.active_tiles;

        if (tile->cached_lod != pt.lod) {
            const bool can_build = (max_blas_builds_per_call <= 0) ||
                                   (static_cast<int>(stats.blas_rebuilt) < max_blas_builds_per_call);
            if (can_build || tile->cached_lod == TileBlasLod::None) {
                build_tile_blas(*tile, pt.lod, manifest.ground_mat_index, manifest.defaults.macro_bounds);
                cache.notify_blas_updated(pt.coord);
                ++stats.blas_rebuilt;
            }
        }

        const Vec3 tile_off = tile_to_origin_offset(pt.coord, scene.origin_tile);
        if (!tile->cached_blas.triangles.empty() && !tile->cached_blas.prebuilt_bvh.empty()) {
            const int blas_idx = static_cast<int>(scene.blas_meshes.size());
            scene.blas_meshes.push_back(tile->cached_blas);
            scene.pending_instances.push_back(Scene::PendingInstance{
                .blas_index = blas_idx,
                .pos = tile_off,
                .scale = 1.0f,
                .rot_y_deg = 0.0f,
                .mat_override = -1,
            });
            stats.total_tris += tile->cached_blas.triangles.size();
        }

        if (tile->blueprint) {
            const int lod_i = (pt.lod == TileBlasLod::Lod0) ? 0 : (pt.lod == TileBlasLod::Lod1 ? 1 : 2);
            for (const auto& pi : tile->blueprint->prop_instances) {
                if (pi.blas_index < 0 || pi.blas_index >= shared_blas_count) continue;
                if (pt.lod == TileBlasLod::Lod2 && pi.scale < 0.8f) continue;
                Scene::PendingInstance shifted = pi;
                shifted.pos += tile_off;
                scene.pending_instances.push_back(shifted);
            }
            for (const auto& pil : tile->blueprint->pillars) {
                ProcPillarDesc shifted = pil;
                shifted.top_pos += tile_off;
                generate_proc_pillar_lod(scene, shifted, proc_blas_cache, lod_i);
            }
            for (const auto& st : tile->blueprint->stations) {
                ProcStationDesc shifted = st;
                shifted.ground_pos += tile_off;
                generate_proc_station_lod(scene, shifted, proc_blas_cache, lod_i);
            }
        }
    }

    stats.tlas_instances = scene.pending_instances.size();
    scene.rebuild_acceleration(true);
    scene.lod_center_xz = {eye_local.x, eye_local.z};
    scene.lod_eye_pos = eye_local;
    scene.dirty = true;

    const auto t1 = std::chrono::steady_clock::now();
    stats.assemble_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return stats;
}

bool update_world_ground_detail(Scene& scene,
                                const WorldManifest& manifest,
                                const WorldTileCache& cache,
                                int max_res) {
    if (manifest.ground_mat_index < 0) return false;
    scene.ground_mat_index = manifest.ground_mat_index;

    const float mx0 = manifest.defaults.macro_bounds[0];
    const float mx1 = (manifest.defaults.macro_bounds[1] > mx0 + 1e-3f) ? manifest.defaults.macro_bounds[1] : (mx0 + kWorldTileSizeWorld);
    const float mz0 = manifest.defaults.macro_bounds[2];
    const float mz1 = (manifest.defaults.macro_bounds[3] > mz0 + 1e-3f) ? manifest.defaults.macro_bounds[3] : (mz0 + kWorldTileSizeWorld);
    const float inv_sx = 1.0f / (mx1 - mx0);
    const float inv_sz = 1.0f / (mz1 - mz0);

    const Vec3 eye = scene.camera.position();
    const Vec3 origin_global = tile_to_origin_offset(scene.origin_tile, TileCoord{0, 0});

    struct RingSpec { float half_win; int fine_res; float move_thresh; };
    static constexpr std::array<RingSpec, Scene::kDetailRingCount> kRings = {{
        {1.5f, 2048, 0.35f}, // T0: 300 m street-level (6.83 px/m fine_street_mode)
        {6.0f, 1536, 1.40f}, // T1: 1.2 km neighborhood (1.28 px/m med_street_mode, full lane parity with T0)
        {22.0f, 1024, 4.50f}, // T2: 4.4 km district (0.23 px/m)
    }};

    bool updated = false;
    std::vector<RtgTileSlice> slices;
    std::vector<std::shared_ptr<const RtgDecoded>> keep_alive;

    // Largest-ring-first priority (T2 -> T1 -> T0).
    for (int r = Scene::kDetailRingCount - 1; r >= 0; --r) {
        const auto& sp = kRings[static_cast<size_t>(r)];
        const auto& ring = scene.detail_rings[static_cast<size_t>(r)];
        const int target_res = std::clamp(std::min(sp.fine_res, max_res), 256, 2048);
        if (scene.detail_mat_index == scene.ground_mat_index &&
            ring.uv_rect.z > 0.0f &&
            ring.res_current >= target_res &&
            std::hypot(eye.x - ring.center_xz.x, eye.z - ring.center_xz.y) < sp.move_thresh) {
            continue;
        }
        const float wx0 = eye.x - sp.half_win;
        const float wx1 = eye.x + sp.half_win;
        const float wz0 = eye.z - sp.half_win;
        const float wz1 = eye.z + sp.half_win;

        cache.gather_rtg_tiles_for_rect(scene.origin_tile, wx0, wz0, wx1, wz1, slices, keep_alive);
        if (slices.empty() && manifest.macro_rtg) {
            const Vec3 m_off = tile_to_origin_offset(TileCoord{0, 0}, scene.origin_tile);
            slices.push_back(RtgTileSlice{manifest.macro_rtg.get(), m_off.x, m_off.z});
        }
        if (slices.empty()) continue;

        auto img = rasterize_rtg_decoded_multi(slices, target_res, wx0, wx1, wz0, wz1);
        if (!img) continue;

        const float gx0 = origin_global.x + wx0;
        const float gz0 = origin_global.z + wz0;
        const float win_span = sp.half_win * 2.0f;
        GroundDetailRequest req{
            .tier = r,
            .resolution = target_res,
            .half_win = sp.half_win,
            .focus_x = eye.x,
            .focus_z = eye.z,
            .uv_rect = Vec4{
                0.001f + 0.998f * ((gx0 - mx0) * inv_sx),
                0.001f + 0.998f * ((gz0 - mz0) * inv_sz),
                0.998f * (win_span * inv_sx),
                0.998f * (win_span * inv_sz),
            },
        };
        scene.apply_ground_detail(req, std::move(*img));
        updated = true;
    }
    return updated;
}

std::optional<WorldManifest> load_rtw_bytes(std::span<const uint8_t> bytes, std::string* out_error) {
    if (bytes.size() < sizeof(RtwHeader)) {
        if (out_error) *out_error = "RTW1 buffer too small for header";
        return std::nullopt;
    }
    BinReader top{bytes, 0u};
    RtwHeader hdr{};
    if (!top.read_pod(hdr) || std::memcmp(hdr.magic, "RTW1", 4) != 0 || hdr.version != kRtwVersion) {
        if (out_error) *out_error = "Invalid RTW1 magic or version";
        return std::nullopt;
    }
    if (!finite_f(hdr.tile_size_world) || hdr.tile_size_world <= 0.0f ||
        hdr.tile_count > kMaxRtwTiles || hdr.payload_raw_size > kMaxRtwPayloadBytes) {
        if (out_error) *out_error = "RTW1 header limits exceeded";
        return std::nullopt;
    }

    WorldManifest out{};
    out.tile_size_world = hdr.tile_size_world;
    out.default_origin = {hdr.default_origin_tx, hdr.default_origin_tz};
    out.ground_mat_index = hdr.ground_mat_index;

    out.tiles.reserve(hdr.tile_count);
    for (uint32_t i = 0u; i < hdr.tile_count; ++i) {
        RtwTileEntry te{};
        if (!top.read_pod(te)) {
            if (out_error) *out_error = "Truncated RTW1 tile index";
            return std::nullopt;
        }
        out.tiles[{te.tx, te.tz}] = te;
    }

    const bool is_comp = (hdr.flags & kRtwFlagCompressed) != 0u;
    if (hdr.atlas_png_size > top.remaining()) {
        if (out_error) *out_error = "Truncated RTW1 atlas";
        return std::nullopt;
    }
    const auto atlas_span = bytes.subspan(top.pos, hdr.atlas_png_size);
    (void)top.skip(hdr.atlas_png_size);
    if (hdr.atlas_png_size > 0u) {
        if (is_comp) {
            auto img = decode_png_rgba(atlas_span);
            if (!img) {
                if (out_error) *out_error = "Failed decoding RTW1 PNG atlas";
                return std::nullopt;
            }
            out.atlas_width = img->width;
            out.atlas_height = img->height;
            out.atlas_rgba = std::move(img->pixels);
        } else {
            if (hdr.atlas_width == 0u || hdr.atlas_height == 0u ||
                hdr.atlas_width > 8192u || hdr.atlas_height > 8192u ||
                static_cast<uint64_t>(hdr.atlas_width) * static_cast<uint64_t>(hdr.atlas_height) * 4ull !=
                    static_cast<uint64_t>(hdr.atlas_png_size)) {
                if (out_error) *out_error = "Invalid uncompressed RTW1 atlas dimensions";
                return std::nullopt;
            }
            out.atlas_width = static_cast<int>(hdr.atlas_width);
            out.atlas_height = static_cast<int>(hdr.atlas_height);
            out.atlas_rgba.assign(atlas_span.begin(), atlas_span.end());
        }
    } else {
        out.atlas_width = 1;
        out.atlas_height = 1;
        out.atlas_rgba = {255u, 255u, 255u, 255u};
    }

    const auto payload_raw_in = bytes.subspan(top.pos);
    std::vector<uint8_t> inflated;
    std::span<const uint8_t> payload_span = payload_raw_in;
    if (is_comp) {
        if (!inflate_zlib(payload_raw_in, inflated, hdr.payload_raw_size) ||
            inflated.size() != hdr.payload_raw_size) {
            if (out_error) *out_error = "RTW1 payload inflate failed";
            return std::nullopt;
        }
        payload_span = inflated;
    } else if (payload_span.size() < hdr.payload_raw_size) {
        if (out_error) *out_error = "Truncated RTW1 uncompressed payload";
        return std::nullopt;
    }

    BinReader r{payload_span, 0u};
    if (!r.read_pod(out.defaults)) {
        if (out_error) *out_error = "Corrupt RTW1 defaults";
        return std::nullopt;
    }
    if (hdr.material_count > 65536u ||
        static_cast<uint64_t>(hdr.material_count) * sizeof(GpuMaterial) > r.remaining()) {
        if (out_error) *out_error = "RTW1 material_count exceeds payload";
        return std::nullopt;
    }
    out.materials.resize(hdr.material_count);
    if (hdr.material_count > 0u &&
        !r.read_raw(out.materials.data(), static_cast<size_t>(hdr.material_count) * sizeof(GpuMaterial))) {
        if (out_error) *out_error = "Corrupt RTW1 materials";
        return std::nullopt;
    }

    // Each BLAS header takes at least 28 B (u32 tc + Vec3 bmin + Vec3 bmax).
    if (hdr.base_blas_count > 65536u ||
        static_cast<uint64_t>(hdr.base_blas_count) * 28ull > r.remaining()) {
        if (out_error) *out_error = "RTW1 base_blas_count exceeds payload";
        return std::nullopt;
    }
    out.shared_blas_meshes.resize(hdr.base_blas_count);
    for (uint32_t i = 0u; i < hdr.base_blas_count; ++i) {
        uint32_t tc = 0u;
        auto& bm = out.shared_blas_meshes[i];
        if (!r.read_pod(tc) || !r.read_pod(bm.bmin) || !r.read_pod(bm.bmax) ||
            !read_tris_checked(r, tc, bm.triangles)) {
            if (out_error) *out_error = "Corrupt RTW1 shared BLAS mesh";
            return std::nullopt;
        }
    }
    Scene::prebuild_blas_bvhs(out.shared_blas_meshes);

    // Optional trailing chunks: "MRTG" (macro RTG1) and "MMSH" (macro horizon/ocean triangles).
    while (r.remaining() >= sizeof(RttChunkHdr)) {
        RttChunkHdr ch{};
        if (!r.read_pod(ch) || ch.byte_size > r.remaining()) {
            if (out_error) *out_error = "Corrupt RTW1 trailing chunk";
            return std::nullopt;
        }
        const auto chunk_span = r.src.subspan(r.pos, ch.byte_size);
        (void)r.skip(ch.byte_size);
        if (std::memcmp(ch.tag, "MRTG", 4) == 0) {
            out.macro_rtg_bytes.assign(chunk_span.begin(), chunk_span.end());
            out.macro_rtg = decode_rtg_bytes(chunk_span, out_error);
            if (!out.macro_rtg) return std::nullopt;
        } else if (std::memcmp(ch.tag, "MMSH", 4) == 0) {
            if ((ch.byte_size % sizeof(GpuTriangle)) != 0u) {
                if (out_error) *out_error = "Misaligned RTW1 MMSH chunk";
                return std::nullopt;
            }
            const size_t n = ch.byte_size / sizeof(GpuTriangle);
            out.macro_triangles.resize(n);
            if (n > 0u) std::memcpy(out.macro_triangles.data(), chunk_span.data(), ch.byte_size);
        }
    }

    return out;
}

std::optional<std::shared_ptr<WorldTileAsset>> load_rtt_bytes(std::span<const uint8_t> bytes,
                                                              std::optional<TileCoord> expected_coord,
                                                              std::string* out_error) {
    if (bytes.size() < sizeof(RttHeader)) {
        if (out_error) *out_error = "RTT1 buffer too small for header";
        return std::nullopt;
    }
    BinReader top{bytes, 0u};
    RttHeader hdr{};
    if (!top.read_pod(hdr) || std::memcmp(hdr.magic, "RTT1", 4) != 0 || hdr.version != kRttVersion) {
        if (out_error) *out_error = "Invalid RTT1 magic or version";
        return std::nullopt;
    }
    if (hdr.chunk_count > kMaxRttChunks || hdr.payload_raw_size > kMaxRttPayloadBytes) {
        if (out_error) *out_error = "RTT1 header limits exceeded";
        return std::nullopt;
    }
    const TileCoord tc{hdr.tx, hdr.tz};
    if (expected_coord.has_value() && *expected_coord != tc) {
        if (out_error) *out_error = "RTT1 TileCoord mismatch";
        return std::nullopt;
    }

    const bool is_comp = (hdr.flags & kRttFlagCompressed) != 0u;
    const auto payload_in = bytes.subspan(top.pos);
    std::vector<uint8_t> inflated;
    std::span<const uint8_t> payload_span = payload_in;
    if (is_comp) {
        if (!inflate_zlib(payload_in, inflated, hdr.payload_raw_size) ||
            inflated.size() != hdr.payload_raw_size) {
            if (out_error) *out_error = "RTT1 inflate failed";
            return std::nullopt;
        }
        payload_span = inflated;
    } else if (payload_span.size() < hdr.payload_raw_size) {
        if (out_error) *out_error = "Truncated RTT1 payload";
        return std::nullopt;
    }

    auto asset = std::make_shared<WorldTileAsset>();
    asset->coord = tc;

    BinReader r{payload_span, 0u};
    for (uint32_t ci = 0u; ci < hdr.chunk_count; ++ci) {
        RttChunkHdr ch{};
        if (!r.read_pod(ch) || ch.byte_size > r.remaining()) {
            if (out_error) *out_error = "Truncated RTT1 chunk";
            return std::nullopt;
        }
        const auto chunk_span = r.src.subspan(r.pos, ch.byte_size);
        (void)r.skip(ch.byte_size);

        if (std::memcmp(ch.tag, "BLUE", 4) == 0) {
            BinReader br{chunk_span, 0u};
            RtpBlueprintCounts counts{};
            if (!br.read_pod(counts)) {
                if (out_error) *out_error = "Corrupt RTT1 BLUE counts";
                return std::nullopt;
            }
            auto bp = std::make_shared<SceneBlueprint>();
            if (!read_rtp_blueprint_body(br, counts, *bp, out_error, true)) {
                return std::nullopt;
            }
            asset->blueprint = std::move(bp);
        } else if (std::memcmp(ch.tag, "RTG1", 4) == 0) {
            asset->rtg_raw_bytes.assign(chunk_span.begin(), chunk_span.end());
            asset->rtg = decode_rtg_bytes(chunk_span, out_error);
            if (!asset->rtg) return std::nullopt;
        } else if (std::memcmp(ch.tag, "RTPL", 4) == 0) {
            asset->rtpl_raw_bytes.assign(chunk_span.begin(), chunk_span.end());
            auto pi = std::make_shared<PlaceIndex>();
            if (!pi->load_from_rtpl(chunk_span)) {
                if (out_error) *out_error = "Corrupt RTT1 RTPL chunk";
                return std::nullopt;
            }
            asset->places = std::move(pi);
        } else if (std::memcmp(ch.tag, "RDNM", 4) == 0) {
            asset->roads_json.assign(reinterpret_cast<const char*>(chunk_span.data()), chunk_span.size());
            auto rl = std::make_shared<RoadLabelIndex>();
            if (!rl->load_from_json(asset->roads_json, true)) {
                if (out_error) *out_error = "Corrupt RTT1 RDNM chunk";
                return std::nullopt;
            }
            asset->roads = std::move(rl);
        }
    }

    return asset;
}

#ifndef __wasm__
namespace {

bool read_file_bytes(const std::filesystem::path& path, std::vector<uint8_t>& out, std::string* out_error) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        if (out_error) *out_error = "Failed to open file: " + path.string();
        return false;
    }
    const std::streamsize sz = in.tellg();
    if (sz <= 0) {
        if (out_error) *out_error = "Empty file: " + path.string();
        return false;
    }
    in.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(sz));
    if (!in.read(reinterpret_cast<char*>(out.data()), sz)) {
        if (out_error) *out_error = "Failed reading file: " + path.string();
        return false;
    }
    return true;
}

} // namespace

std::optional<WorldManifest> load_rtw_file(const std::filesystem::path& path, std::string* out_error) {
    std::vector<uint8_t> buf;
    if (!read_file_bytes(path, buf, out_error)) return std::nullopt;
    auto m = load_rtw_bytes(buf, out_error);
    if (m) {
        m->tile_dir = path.parent_path() / "tiles";
    }
    return m;
}

std::optional<std::shared_ptr<WorldTileAsset>> load_rtt_file(const std::filesystem::path& path,
                                                             std::optional<TileCoord> expected_coord,
                                                             std::string* out_error) {
    std::vector<uint8_t> buf;
    if (!read_file_bytes(path, buf, out_error)) return std::nullopt;
    return load_rtt_bytes(buf, expected_coord, out_error);
}

bool write_rtw_raw(const std::filesystem::path& path,
                   const WorldManifest& manifest,
                   std::string* out_error) {
    BinWriter pw;
    pw.write_pod(manifest.defaults);
    for (const auto& m : manifest.materials) pw.write_pod(m);
    for (const auto& bm : manifest.shared_blas_meshes) {
        const uint32_t tc = static_cast<uint32_t>(bm.triangles.size());
        pw.write_pod(tc);
        pw.write_pod(bm.bmin);
        pw.write_pod(bm.bmax);
        write_tris_raw(pw, bm.triangles);
    }
    if (!manifest.macro_rtg_bytes.empty()) {
        const RttChunkHdr ch{{'M', 'R', 'T', 'G'}, static_cast<uint32_t>(manifest.macro_rtg_bytes.size()), 0u};
        pw.write_pod(ch);
        pw.write_raw(manifest.macro_rtg_bytes.data(), manifest.macro_rtg_bytes.size());
    }
    if (!manifest.macro_triangles.empty()) {
        const uint32_t bsz = static_cast<uint32_t>(manifest.macro_triangles.size() * sizeof(GpuTriangle));
        const RttChunkHdr ch{{'M', 'M', 'S', 'H'}, bsz, 0u};
        pw.write_pod(ch);
        write_tris_raw(pw, manifest.macro_triangles);
    }

    RtwHeader hdr{};
    std::memcpy(hdr.magic, "RTW1", 4);
    hdr.version = kRtwVersion;
    hdr.flags = 0u;
    hdr.tile_size_world = manifest.tile_size_world;
    hdr.tile_count = static_cast<uint32_t>(manifest.tiles.size());
    hdr.material_count = static_cast<uint32_t>(manifest.materials.size());
    hdr.base_blas_count = static_cast<uint32_t>(manifest.shared_blas_meshes.size());
    hdr.atlas_width = static_cast<uint32_t>(manifest.atlas_width);
    hdr.atlas_height = static_cast<uint32_t>(manifest.atlas_height);
    hdr.atlas_png_size = static_cast<uint32_t>(manifest.atlas_rgba.size());
    hdr.payload_raw_size = static_cast<uint32_t>(pw.data.size());
    hdr.ground_mat_index = manifest.ground_mat_index;
    hdr.default_origin_tx = manifest.default_origin.tx;
    hdr.default_origin_tz = manifest.default_origin.tz;

    std::ofstream out(path, std::ios::binary);
    if (!out) {
        if (out_error) *out_error = "Failed to open RTW1 for writing: " + path.string();
        return false;
    }
    out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    // Deterministic tile ordering by (tz, tx)
    std::vector<RtwTileEntry> sorted_tiles;
    sorted_tiles.reserve(manifest.tiles.size());
    for (const auto& kv : manifest.tiles) sorted_tiles.push_back(kv.second);
    std::sort(sorted_tiles.begin(), sorted_tiles.end(), [](const RtwTileEntry& a, const RtwTileEntry& b) {
        return (a.tz != b.tz) ? (a.tz < b.tz) : (a.tx < b.tx);
    });
    for (const auto& te : sorted_tiles) {
        out.write(reinterpret_cast<const char*>(&te), sizeof(te));
    }
    if (!manifest.atlas_rgba.empty()) {
        out.write(reinterpret_cast<const char*>(manifest.atlas_rgba.data()),
                  static_cast<std::streamsize>(manifest.atlas_rgba.size()));
    }
    if (!pw.data.empty()) {
        out.write(reinterpret_cast<const char*>(pw.data.data()),
                  static_cast<std::streamsize>(pw.data.size()));
    }
    return static_cast<bool>(out);
}

bool write_rtt_raw(const std::filesystem::path& path,
                   const WorldTileAsset& tile,
                   std::string* out_error) {
    BinWriter pw;
    uint32_t chunk_count = 0u;
    uint32_t bld_c = 0u, swp_c = 0u, pil_c = 0u, sta_c = 0u, prp_c = 0u;

    if (tile.blueprint) {
        const SceneBlueprint& bp = *tile.blueprint;
        bld_c = static_cast<uint32_t>(bp.buildings.size());
        swp_c = static_cast<uint32_t>(bp.sweeps.size());
        pil_c = static_cast<uint32_t>(bp.pillars.size());
        sta_c = static_cast<uint32_t>(bp.stations.size());
        prp_c = static_cast<uint32_t>(bp.prop_instances.size());

        BinWriter bw;
        const RtpBlueprintCounts counts{
            .base_tri_count = static_cast<uint32_t>(bp.base_triangles.size()),
            .base_blas_count = static_cast<uint32_t>(bp.base_blas_meshes.size()),
            .prop_inst_count = prp_c,
            .building_count = bld_c,
            .sweep_count = swp_c,
            .pillar_count = pil_c,
            .station_count = sta_c,
        };
        bw.write_pod(counts);
        write_rtp_blueprint_body(bw, bp);
        const RttChunkHdr ch{{'B', 'L', 'U', 'E'}, static_cast<uint32_t>(bw.data.size()), 0u};
        pw.write_pod(ch);
        pw.write_raw(bw.data.data(), bw.data.size());
        ++chunk_count;
    }

    if (!tile.rtg_raw_bytes.empty()) {
        const RttChunkHdr ch{{'R', 'T', 'G', '1'}, static_cast<uint32_t>(tile.rtg_raw_bytes.size()), 0u};
        pw.write_pod(ch);
        pw.write_raw(tile.rtg_raw_bytes.data(), tile.rtg_raw_bytes.size());
        ++chunk_count;
    }
    if (!tile.rtpl_raw_bytes.empty()) {
        const RttChunkHdr ch{{'R', 'T', 'P', 'L'}, static_cast<uint32_t>(tile.rtpl_raw_bytes.size()), 0u};
        pw.write_pod(ch);
        pw.write_raw(tile.rtpl_raw_bytes.data(), tile.rtpl_raw_bytes.size());
        ++chunk_count;
    }
    if (!tile.roads_json.empty()) {
        const RttChunkHdr ch{{'R', 'D', 'N', 'M'}, static_cast<uint32_t>(tile.roads_json.size()), 0u};
        pw.write_pod(ch);
        pw.write_raw(tile.roads_json.data(), tile.roads_json.size());
        ++chunk_count;
    }

    RttHeader hdr{};
    std::memcpy(hdr.magic, "RTT1", 4);
    hdr.version = kRttVersion;
    hdr.flags = 0u;
    hdr.tx = tile.coord.tx;
    hdr.tz = tile.coord.tz;
    hdr.chunk_count = chunk_count;
    hdr.payload_raw_size = static_cast<uint32_t>(pw.data.size());
    hdr.bld_count = bld_c;
    hdr.sweep_count = swp_c;
    hdr.pillar_count = pil_c;
    hdr.station_count = sta_c;
    hdr.prop_inst_count = prp_c;

    std::ofstream out(path, std::ios::binary);
    if (!out) {
        if (out_error) *out_error = "Failed to open RTT1 for writing: " + path.string();
        return false;
    }
    out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    if (!pw.data.empty()) {
        out.write(reinterpret_cast<const char*>(pw.data.data()),
                  static_cast<std::streamsize>(pw.data.size()));
    }
    return static_cast<bool>(out);
}

size_t stream_world_tiles_from_disk(const WorldManifest& manifest,
                                    WorldTileCache& cache,
                                    const std::vector<PlannedTile>& plan,
                                    std::string* out_error) {
    size_t loaded = 0u;
    for (const auto& pt : plan) {
        if (cache.contains(pt.coord)) continue;
        const auto tile_path = manifest.tile_dir / world_tile_filename(pt.coord);
        auto asset = load_rtt_file(tile_path, pt.coord, out_error);
        if (!asset) continue;
        if (cache.insert(std::move(*asset))) {
            ++loaded;
        }
    }
    return loaded;
}

std::optional<Scene> load_world_scene_from_rtw_file(const std::filesystem::path& rtw_path,
                                                    std::string* out_error,
                                                    int detail_res) {
    auto man_opt = load_rtw_file(rtw_path, out_error);
    if (!man_opt) return std::nullopt;
    auto manifest = std::make_shared<WorldManifest>(std::move(*man_opt));
    auto cache = std::make_shared<WorldTileCache>();

    Scene scene{};
    scene.origin_tile = manifest->default_origin;
    scene.camera.target = {manifest->defaults.cam_target[0], manifest->defaults.cam_target[1], manifest->defaults.cam_target[2]};
    scene.camera.yaw = manifest->defaults.cam_yaw;
    scene.camera.pitch = manifest->defaults.cam_pitch;
    scene.camera.distance = manifest->defaults.cam_distance;
    scene.camera.fov_deg = manifest->defaults.cam_fov;
    scene.sky_intensity = manifest->defaults.sky_intensity;
    scene.metal_roughness = manifest->defaults.metal_roughness;
    scene.sun_dir = {manifest->defaults.sun_dir[0], manifest->defaults.sun_dir[1], manifest->defaults.sun_dir[2]};
    scene.haze_density = manifest->defaults.haze_density;
    scene.sun_direct = manifest->defaults.sun_direct;
    scene.materials = manifest->materials;
    scene.atlas_width = manifest->atlas_width;
    scene.atlas_height = manifest->atlas_height;
    scene.atlas_rgba = manifest->atlas_rgba;
    scene.atlas_dirty = true;
    scene.ground_mat_index = manifest->ground_mat_index;
    scene.world_manifest = manifest;
    scene.world_tiles = cache;

    // Re-rasterize macro RTG1 into the ground material atlas slot if present
    if (!manifest->macro_rtg_bytes.empty() && scene.ground_mat_index >= 0 &&
        static_cast<size_t>(scene.ground_mat_index) < scene.materials.size()) {
        const auto& gm = scene.materials[static_cast<size_t>(scene.ground_mat_index)];
        if ((static_cast<int>(gm.params.w + 0.5f) & 1) != 0) {
            const int x0 = static_cast<int>(std::lround(gm.tex_rect.x * static_cast<float>(scene.atlas_width) - 0.5f));
            const int y0 = static_cast<int>(std::lround(gm.tex_rect.y * static_cast<float>(scene.atlas_height) - 0.5f));
            const int tw = static_cast<int>(std::lround(gm.tex_rect.z * static_cast<float>(scene.atlas_width))) + 1;
            const int th = static_cast<int>(std::lround(gm.tex_rect.w * static_cast<float>(scene.atlas_height))) + 1;
            const int want = std::clamp(std::max(tw, th), 256, 4096);
            if (x0 >= 0 && y0 >= 0 && tw == th && x0 + tw <= scene.atlas_width && y0 + th <= scene.atlas_height) {
                if (auto gimg = rasterize_rtg_bytes(manifest->macro_rtg_bytes, want)) {
                    for (int y = 0; y < gimg->height; ++y) {
                        const size_t srow = static_cast<size_t>(y) * static_cast<size_t>(gimg->width) * 4u;
                        const size_t drow = (static_cast<size_t>(y0 + y) * static_cast<size_t>(scene.atlas_width) +
                                             static_cast<size_t>(x0)) * 4u;
                        std::copy_n(gimg->pixels.data() + srow, static_cast<size_t>(gimg->width) * 4u,
                                    scene.atlas_rgba.data() + drow);
                    }
                }
            }
        }
    }

    const auto plan = plan_active_tile_window(*manifest, scene.origin_tile, scene.camera.position());
    (void)stream_world_tiles_from_disk(*manifest, *cache, plan, out_error);
    (void)assemble_world_tiles_into_scene(scene, *manifest, *cache);
    if (detail_res > 0) {
        (void)update_world_ground_detail(scene, *manifest, *cache, detail_res);
    }
    return scene;
}
#endif

} // namespace rt
