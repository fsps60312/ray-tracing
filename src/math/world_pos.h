#pragma once

#include "math/math.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace rt {

// Large-world floating-origin coordinate system: (int32_t tx, int32_t tz) + local float32 offset.
// Why: Pairs 32-bit integer tile indices with 23-bit float32 local mantissa for 55 bits of uniform
//      precision (< 0.1 mm inside every 2 km tile across +-4.29 trillion km) with zero double
//      arithmetic on Wasm/GPU and exact integer subtraction when rebasing to Scene::origin_tile.
//      Distinct strong types prevent accidentally mixing global WorldPos with GPU-relative Vec3.
// Depends on: Vec3 (src/math/math.h).
// Used by: Scene / OrbitCamera (src/scene/scene.{h,cpp}), world_pos_to_wgs84 (src/ui/nav_overlay.{h,cpp}),
//          tests/test_cpu_tracer.cpp.

inline constexpr float kWorldTileSizeWorld = 20.0f;  // 20.0 world units = 2,000 m per tile (1 u = 100 m)
inline constexpr float kWorldTileHalfWorld = 10.0f;  // normalized local.x/z in [-10.0, +10.0)
inline constexpr float kWorldTileSizeMeters = 2000.0f;

struct TileCoord {
    int32_t tx = 0; // +X East tile index
    int32_t tz = 0; // +Z South tile index

    [[nodiscard]] constexpr bool operator==(const TileCoord&) const noexcept = default;

    [[nodiscard]] constexpr TileCoord operator+(const TileCoord& o) const noexcept {
        return {tx + o.tx, tz + o.tz};
    }
    [[nodiscard]] constexpr TileCoord operator-(const TileCoord& o) const noexcept {
        return {tx - o.tx, tz - o.tz};
    }

    [[nodiscard]] constexpr int64_t chebyshev_dist(const TileCoord& o) const noexcept {
        const int64_t dx = static_cast<int64_t>(tx) - static_cast<int64_t>(o.tx);
        const int64_t dz = static_cast<int64_t>(tz) - static_cast<int64_t>(o.tz);
        const int64_t adx = dx < 0 ? -dx : dx;
        const int64_t adz = dz < 0 ? -dz : dz;
        return adx > adz ? adx : adz;
    }
};

struct TileCoordHash {
    [[nodiscard]] size_t operator()(const TileCoord& c) const noexcept {
        const uint64_t k = (static_cast<uint64_t>(static_cast<uint32_t>(c.tx)) << 32u) |
                           static_cast<uint64_t>(static_cast<uint32_t>(c.tz));
        uint64_t h = k * 0x9E3779B97F4A7C15ull;
        h ^= (h >> 30u);
        h *= 0xBF58476D1CE4E5B9ull;
        h ^= (h >> 27u);
        return static_cast<size_t>(h);
    }
};

// Strongly-typed global world position (no implicit conversions to/from raw Vec3).
struct WorldPos {
    TileCoord tile{};
    Vec3 local{}; // local.x, local.z kept inside [-kWorldTileHalfWorld, +kWorldTileHalfWorld)

    constexpr WorldPos() noexcept = default;
    explicit constexpr WorldPos(TileCoord t, Vec3 loc) noexcept : tile(t), local(loc) {}

    // Carries any local.x / local.z overflow into integer tile indices so local stays in [-10, +10).
    void normalize() noexcept {
        if (std::isfinite(local.x)) {
            const float fx = std::floor((local.x + kWorldTileHalfWorld) / kWorldTileSizeWorld);
            if (fx != 0.0f) {
                const int64_t dx = static_cast<int64_t>(fx);
                tile.tx = static_cast<int32_t>(static_cast<int64_t>(tile.tx) + dx);
                local.x -= static_cast<float>(dx) * kWorldTileSizeWorld;
            }
        }
        if (std::isfinite(local.z)) {
            const float fz = std::floor((local.z + kWorldTileHalfWorld) / kWorldTileSizeWorld);
            if (fz != 0.0f) {
                const int64_t dz = static_cast<int64_t>(fz);
                tile.tz = static_cast<int32_t>(static_cast<int64_t>(tile.tz) + dz);
                local.z -= static_cast<float>(dz) * kWorldTileSizeWorld;
            }
        }
    }

    [[nodiscard]] static WorldPos make_normalized(TileCoord t, Vec3 loc) noexcept {
        WorldPos wp(t, loc);
        wp.normalize();
        return wp;
    }

    // Bridge from legacy origin-{0,0} world Vec3 (e.g. Taipei City coordinates).
    [[nodiscard]] static WorldPos from_legacy_world(const Vec3& legacy_world) noexcept {
        return make_normalized(TileCoord{0, 0}, legacy_world);
    }

    // Adds a world-unit displacement and re-normalizes cleanly across tile boundaries.
    [[nodiscard]] WorldPos shifted(const Vec3& delta_world) const noexcept {
        return make_normalized(tile, local + delta_world);
    }

    // Converts into GPU-ready float32 coordinates relative to `origin` using exact integer tile subtraction.
    [[nodiscard]] Vec3 relative_to(TileCoord origin) const noexcept {
        const float dx_tile = static_cast<float>(static_cast<int64_t>(tile.tx) - static_cast<int64_t>(origin.tx));
        const float dz_tile = static_cast<float>(static_cast<int64_t>(tile.tz) - static_cast<int64_t>(origin.tz));
        return {
            dx_tile * kWorldTileSizeWorld + local.x,
            local.y,
            dz_tile * kWorldTileSizeWorld + local.z,
        };
    }

    // Exact displacement vector (`other - *this`) computed via integer tile subtraction first.
    [[nodiscard]] Vec3 delta_to(const WorldPos& other) const noexcept {
        const float dx_tile = static_cast<float>(static_cast<int64_t>(other.tile.tx) - static_cast<int64_t>(tile.tx));
        const float dz_tile = static_cast<float>(static_cast<int64_t>(other.tile.tz) - static_cast<int64_t>(tile.tz));
        return {
            dx_tile * kWorldTileSizeWorld + (other.local.x - local.x),
            other.local.y - local.y,
            dz_tile * kWorldTileSizeWorld + (other.local.z - local.z),
        };
    }

    [[nodiscard]] Vec3 to_legacy_world() const noexcept {
        return relative_to(TileCoord{0, 0});
    }
};

// Exact integer-tile offset of `tile`'s local origin relative to `origin` in GPU world units.
// Why: Forces floating-origin integer subtraction before placing any streamed tile BLAS into TLAS.
[[nodiscard]] constexpr Vec3 tile_to_origin_offset(TileCoord tile, TileCoord origin) noexcept {
    const float dx_tile = static_cast<float>(static_cast<int64_t>(tile.tx) - static_cast<int64_t>(origin.tx));
    const float dz_tile = static_cast<float>(static_cast<int64_t>(tile.tz) - static_cast<int64_t>(origin.tz));
    return {dx_tile * kWorldTileSizeWorld, 0.0f, dz_tile * kWorldTileSizeWorld};
}

static_assert(std::is_trivially_copyable_v<TileCoord>);
static_assert(std::is_trivially_copyable_v<WorldPos>);
static_assert(!std::is_convertible_v<Vec3, WorldPos>, "WorldPos must not implicitly convert from raw Vec3");
static_assert(!std::is_convertible_v<WorldPos, Vec3>, "WorldPos must not implicitly convert to raw Vec3");

} // namespace rt
