# Large-World Tiled Streaming Architecture (`TileCoord` + `WorldPos`, `RTW1` + `RTT1`)

Zero-dependency architecture for scaling from **Taipei City** (`18 × 18 km`, `272 km²`) to **all of Taiwan** (`394 × 144 km`, `36,197 km²`, `3,952 m` relief, ~`3.5M–4.5M` buildings) and beyond while keeping **active RAM, transfer, BVH rebuild time, and `float32` precision `O(1)`** across Desktop, WebGPU, and WebAssembly.

---

## 1. Bottlenecks of a Single-Blueprint City (`RTP1`) at Island Scale

| Subsystem | Taipei (`18 × 18 km`) | Whole Taiwan (`394 × 144 km`) | Failure Mode |
| :--- | :--- | :--- | :--- |
| **Blueprint (`RTP1`)** | `125k` bld, `230k` props, `16 MB`, Wasm `759 MB` | ~`4M` bld, `5M+` props, `~400 MB`, `~10 GB` RAM | OOMs Wasm (`800 MB` cap) and consumer RAM; `O(N_total)` LOD scan |
| **Global `float32` Coords** | `±9 km` → `< 1 mm` ULP | Kenting `z ≈ 3700` (`370 km`) → **`2.44 cm` ULP** | Shadow acne, z-fighting, `15 cm` curbs & `2 cm` wall insets quantize |
| **`RTG1` `uint16` & DEM** | `0.27 m` road quant, `70 m` DEM | `6.1 m` road quant, `1.56 km` DEM | Adjacent road lanes collapse; gorges & valleys vanish |
| **Monolithic `build_bvh()`** | `225 ms` Desktop / `~1.1 s` Wasm | Seconds–minutes per move | Single flat BVH rebuild does not scale past ~2M tris |
| **Places / Labels / Git** | `1.9 MB` + `1.7 MB` in repo | `~35 MB` + `~400 MB` tiles | Monolithic downloads & cannot commit hundreds of MB into git |

---

## 2. Pillar 1 — Integer-Tile + Local-`float32` Coordinates (`src/math/world_pos.h`)

Instead of global `double` coordinates (unsupported in WGSL/WebGPU, 2× register pressure in Wasm, and still requiring floating-origin subtraction before GPU upload), every global position is represented as an **integer tile index paired with a tile-local `float32` offset**:

```cpp
struct TileCoord {
    int32_t tx = 0; // 2 km TWD97/TM2 (EPSG:3826) grid index along +X (East)
    int32_t tz = 0; // 2 km TWD97/TM2 (EPSG:3826) grid index along +Z (South)
};

struct WorldPos {
    TileCoord tile{};
    Vec3 local{};   // local.x, local.z normalized to [-10.0, +10.0) world units (1 u = 100 m)
};
```

### Precision & Architectural Guarantees
- **55 bits of uniform precision:** `int32_t` (`32` bits) + `float32` mantissa (`23` bits) = **55 effective bits** (exceeding IEEE-754 `double`'s 53-bit mantissa) with **zero precision degradation with distance**.
- **`< 0.1 mm` precision everywhere:** Inside `local ∈ [-10, +10)` world units (`±1 km`), `float32` ULP is `2^-20` world units = **`0.095 mm`** across `±4.29 trillion km` (`int32_t` tile span).
- **Exact integer floating-origin rebasing:** Converting any `WorldPos` into GPU camera-relative `float32` relative to `Scene::origin_tile` is an **exact integer subtraction** `(tile.tx - origin.tx) * 20.0f + local.x`. Inside the active `5×5` tile window (`|Δt| ≤ 2`), GPU coordinates stay within `[-50, +50]` (`< 0.4 mm` ULP) with **0 changes to GPU structs or shaders**.
- **Native `i32` + `f32` everywhere:** Identical representation across C++, Wasm32-WASI, GLSL, and WGSL.
- **Strong-type compile guard:** `WorldPos` forbids implicit conversions to/from raw `Vec3`, preventing accidental mixing of global, tile-local, and camera-relative coordinates.
- **100% Taipei backward compatibility:** Existing Taipei City scenes use `origin_tile = {0, 0}` (`Taipei Main Station`, TWD97 central meridian `121°E` covers all of Taiwan with `< 0.01%` distortion).

---

## 3. Pillar 2 — Two-Level Tile Pyramid (`RTW1` Manifest + `RTT1` Tiles)

Generalizes the on-demand LRU streaming design of [`docs/HERO_BUILDINGS.md`](HERO_BUILDINGS.md) from individual hero buildings to spatial world tiles:

1. **Always-Resident Island Macro Layer (`~6–10 MB` total for all of Taiwan):**
   - Island-wide `100 m` DEM terrain mesh + ocean plane (Pacific Ocean / Taiwan Strait) + coastline mask.
   - `16 km × 16 km` **Macro Super-Tiles** (~`180` land tiles): low-poly mountain & skyline massing (keeping `3,952 m` Yushan and Snow Mountain visible from `100+ km`), coarse expressway/river/forest `RTG1`, and resident LOD2 hero proxies (`<= 150` tris).
2. **Streamed `2 km × 2 km` Detail Tiles (`tiles/2km/{tx}_{tz}.rtt`, `~150–400 KB` compressed each):**
   - Bounded LRU **`WorldTileCache`** (`5×5 = 25` active tiles = `~10–15 MB` RAM regardless of total map size).
   - Each tile stores tile-local mini-`RTP1` geometry (buildings, sweeps, piers, props, cutouts), tile-local `2 km` `RTG1` (**`2000 m / 65535 = 3.05 cm` road precision**, `128×128` = `15 m` DEM), and tile-local `RTPL` doorplates + road labels.

---

## 4. Pillar 3 — Per-Tile Cached BLAS + Instant TLAS Refit

- Instead of rebuilding one monolithic static BVH (`225 ms` Desktop / `1.1 s` Wasm) on every camera move:
  - Each streamed `2 km` tile builds (or loads prebuilt) its own **tile BLAS** (`15k–60k` tris) **once** on tile load (LOD0 BLAS for inner `3×3` tiles; LOD2 OBB BLAS for outer `5×5` ring).
  - Moving across Taiwan only inserts/evicts `1–5` border tiles and rebuilds a tiny **TLAS over `~25` tile BLASes + active prop/hero instances** (**`< 2–5 ms`** per move, **0 new WebGPU storage buffers (`8/8`)**).
- **Multi-million-building `obj_id` encoding (`src/scene/obj_id.h`):** Pack `(tile_slot_5bit << 18) | local_bld_id_18bit` (`262,143` buildings/tile, `slots 1..25` for active `5×5` tiles, `slot 30` for heroes `kHeroObjIdBase = 7,864,320`, all strictly `< 2^23` so `uint(mat_p.y + 0.5)` is 100% exact in C++/GLSL/WGSL without IEEE-754 odd-integer rounding).

---

## 5. Pillar 4 — Multi-Tile Ground Clipmap & Zero-Dep `.osm.pbf` Pipeline

- **Tiled Ground Clipmap (`T0..T3` + Island Macro):** `T0 (150 m)` and `T1 (600 m)` stitch the `1–4` overlapping `2 km` `RTG1` tiles (`3 cm` road precision); `T2 (2.2 km)` and `T3 (16 km)` rasterize from `16 km` macro `RTG1` super-tiles, preserving SSOT `compute_road_lane_layout()` and largest-ring-first priority (`T3 → T2 → T1 → T0`).
- **Zero-Dep Island Compiler (`tools/taiwan/`):** Replace per-district Overpass API scraping with a ~150-line stdlib-only Python **OSM `.pbf` protobuf + zlib reader** streaming Geofabrik `taiwan-latest.osm.pbf` (`~200 MB`, ODbL v1.0) directly into `2 km` tile buckets in `O(tile)` RAM, paired with MOI 20m DTM / Terrarium DEM tiles and static HTTP/CDN tile hosting (`tileBaseUrl` in `RTW1`, keeping git lean).

---

## 6. Phased Implementation Plan

1. **Phase 1 (Shipped in `v0.50.0`):** `TileCoord` + `WorldPos` strong types (`src/math/world_pos.h`), `Scene::origin_tile` & `Scene::rebase_floating_origin()` (`src/scene/scene.{h,cpp}`), exact integer-tile `world_pos_to_wgs84()` (`src/ui/nav_overlay.{h,cpp}`), and extreme-distance precision & rebasing unit tests (`#34 world_pos_floating_origin`).
2. **Phase 2 (Shipped in `v0.50.0`):** `RTW1` manifest + `RTT1` `2 km` binary tile format (`src/io/world_tile.{h,cpp}`), SSOT `BinReader`/`BinWriter` (`src/io/bin_io.h`), `BoundedLruCache` (`src/io/lru_cache.h`), `obj_id.h` 23-bit non-overlapping packing, graded `5×5` active window + per-tile cached BLAS + 0-rebuild intra-tile TLAS refit (`#35 world_tile_streaming_and_tlas`), and pure-TLAS empty-root sentinel across CPU/GLSL/WGSL.
3. **Phase 3 (Shipped in `v0.50.0`):** Unified multi-tile `RTG1` stitching (`rasterize_rtg_decoded_multi` in `src/io/ground_gen.{h,cpp}` sharing `pre_juncs` / `strip_owner` / `compute_road_lane_layout()`), `NavGroundSampler::rtg_tiles`, `WorldTileCache` cross-tile DEM/road/place/OBB queries, `.rtw` scene loading in `scene_loader.cpp` & `render_cli`, and pixel-level seam verification (`#36 multitile_rtg_stitching_and_hud`).
4. **Phase 4 (Shipped in `v0.51.0`):** Zero-dependency stdlib Python `.osm.pbf` reader/writer + TWD97 tile projector + wire-checked `RTW1`/`RTT1` packer + streaming `2 km` tile compiler (`tools/world/`) with automated 4-tile seam programmatic (`make test-world`) & headless `render_cli` visual verification (ready to compile Greater Taipei → Whole Taiwan whenever a `.osm.pbf` extract is supplied).
