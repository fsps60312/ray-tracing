#pragma once

#include <cstdint>

namespace rt {

// Single-source-of-truth 23-bit obj_id bit-packing stored in GpuTriangle::mat_pad.y.
// Why: Packs monolithic RTP1 buildings (slot 0, up to 262,143), up to 25 active 5x5 world-tile BLASes
//      (slots 1..25), and up to 65,535 on-demand hero buildings (slot 30) strictly below 2^23 (8,388,608)
//      so `uint(mat_p.y + 0.5)` is 100% exact (ULP <= 0.5, never rounds odd IDs up) across C++/GLSL/WGSL!
// Depends on: Nothing (pure constexpr arithmetic).
// Used by: src/io/hero_loader.h, src/io/world_tile.{h,cpp}, src/scene/scene.cpp,
//          src/tracer/shader_sources.h, src/ui/nav_overlay.cpp, tests/test_cpu_tracer.cpp.
inline constexpr uint32_t kObjIdLocalBits = 18u;
inline constexpr uint32_t kObjIdLocalMask = (1u << kObjIdLocalBits) - 1u; // 262,143 per slot
inline constexpr uint32_t kMaxActiveTileSlots = 25u;                       // 5x5 active tile window (slots 1..25)
inline constexpr uint32_t kTileObjIdBase = 1u << kObjIdLocalBits;          // 262,144
inline constexpr uint32_t kHeroObjIdSlot = 30u;
inline constexpr uint32_t kHeroObjIdBase = kHeroObjIdSlot << kObjIdLocalBits; // 7,864,320
inline constexpr uint32_t kMaxHeroId = 65535u;

static_assert(kObjIdLocalMask == 262143u, "18-bit local building ID mask");
static_assert(((kMaxActiveTileSlots + 1u) << kObjIdLocalBits) <= kHeroObjIdBase,
              "Active world-tile slots 1..25 must stay strictly disjoint from kHeroObjIdBase");
static_assert(kHeroObjIdBase + kMaxHeroId < (1u << 23),
              "All packed obj_ids must stay < 2^23 so (float(id) + 0.5f) round-trips exactly in GLSL/WGSL/C++");

[[nodiscard]] constexpr uint32_t pack_tile_obj_id(uint32_t tile_slot, uint32_t local_bld_id) noexcept {
    if (tile_slot == 0u || tile_slot > kMaxActiveTileSlots || local_bld_id == 0u || local_bld_id > kObjIdLocalMask) {
        return 0u;
    }
    return (tile_slot << kObjIdLocalBits) | local_bld_id;
}

[[nodiscard]] constexpr uint32_t unpack_obj_id_slot(uint32_t obj_id) noexcept {
    return obj_id >> kObjIdLocalBits;
}

[[nodiscard]] constexpr uint32_t unpack_obj_id_local(uint32_t obj_id) noexcept {
    return obj_id & kObjIdLocalMask;
}

[[nodiscard]] constexpr bool is_hero_obj_id(uint32_t obj_id) noexcept {
    return obj_id >= kHeroObjIdBase && obj_id <= (kHeroObjIdBase + kMaxHeroId);
}

[[nodiscard]] constexpr bool is_tiled_building_obj_id(uint32_t obj_id) noexcept {
    const uint32_t slot = unpack_obj_id_slot(obj_id);
    return slot >= 1u && slot <= kMaxActiveTileSlots && unpack_obj_id_local(obj_id) > 0u;
}

// Generic instanced props carry obj_id == 0 (or legacy low test IDs < kTileObjIdBase);
// instanced tile BLAS buildings (slots 1..25) and heroes (slot 30) all have obj_id >= kTileObjIdBase.
[[nodiscard]] constexpr bool is_instanced_building_or_hero_obj_id(uint32_t obj_id) noexcept {
    return is_tiled_building_obj_id(obj_id) || is_hero_obj_id(obj_id);
}

} // namespace rt
