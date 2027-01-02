# Hero Buildings On-Demand Streaming Architecture (`RTH1` + `RTP1` `"HERO"`)

Scalable, zero-dependency architecture for supporting **200–500+ detailed hero buildings** (2M–8M+ unique LOD0 triangles across Taipei City) under strict Desktop, WebGPU, and WebAssembly memory/latency budgets.

---

## 1. Why Monolithic `landmarks.obj` Does Not Scale
Previously, all hero landmarks were baked into one world-space `landmarks.obj` → `SceneBlueprint::base_triangles` (112 B/tri unindexed, always resident, never LOD-culled, rebuilt into the static BVH on every move):
- At `41 MB` Wasm headroom (`759 MB → 800 MB` cap), `base_triangles` OOMs Wasm at ~365k hero tris (**~30–40 heroes**) and locks ~40% of the Web `1.05M` `tri_budget` permanently.
- Baking unique per-hero textures overflows the single `4096×4096` RGBA8 atlas (`4096×2567` current) after ~12–20 landmarks.
- Hand-coded `LANDMARK_EXCLUSIONS` (`tools/taipei/landmarks.py`) and `HERO_LANDMARKS` (`tools/taipei/addresses.py`) duplicated coordinates and O(N) exclusion loops.

---

## 2. Core Design: Per-Hero On-Demand `.rth` Streaming + Resident LOD2 Proxies

### 2.1 Zero-Bloat `RTP1` Trailing `"HERO"` Chunk
- `RtpHeader` stays **144 bytes** (backward-compatible trailing chunk alongside `"CONC"` and `"TCUT"`).
- Each hero building stores:
  - A permanently resident **LOD2 skyline proxy** (`<= 150` tris, prebuilt local BLAS in `bp.base_blas_meshes`) so distant skylines never show holes and Blogspot offline `embed` mode degrades gracefully with zero HTTP requests.
  - A compact `DiskHeroEntry` (`hero_id`, safe `[a-z0-9_-]{1,48}` `slug`, world `pos`, `rot_y_deg`, `scale`, `obb_xz[4]`, `y_base`, `y_top`, `lod2_blas_index`, `lod0_dist`, `lod1_dist`).

### 2.2 Compact `RTH1` On-Demand Model Format (`assets/taipei/heroes/<slug>.rth`)
Authors and Python builders still output standard local-space `.obj` meshes referencing shared city materials (`taipei_city.mtl`). `tools/taipei/heroes/pack_rth.py` packs each hero into a self-contained binary:
- **`RthHeader` (48 B):** `magic="RTH1"`, `version=1`, `flags` (`bit0=zlib`, `bit1=u32_indices`), `hero_id`, `lod_count` (1–2), `bmin[3]`, `bmax[3]`, `payload_raw_size`.
- **Per-LOD section:** `vert_count`, `tri_count`, `bvh_count`:
  - `RthVertex` (`16 B`): `uint16_t px, py, pz` quantized over `[bmin, bmax]`, `int8_t nx, ny, nz, pad`, `int16_t u, v` (fixed-point `1/512`).
  - `RthTri16` (`8 B`: `uint16_t i0, i1, i2`, `int16_t mat_idx`) or `RthTri32` (`16 B`).
  - Optional prebuilt local `GpuBvhNode` array (`bvh_count × 32 B`, or built once via `build_bvh()` if `bvh_count == 0`).
- Typical size: **~7–15 B/tri compressed** (`~80–150 KB` for a 15k-tri hero vs ~3 MB ASCII `.obj`).
- Single C++23 SSOT loader (`src/io/hero_loader.{h,cpp}`) compiled into **both Desktop and `rt_core.wasm`** (`#ifndef __wasm__` guards file I/O).

### 2.3 Bounded LRU BLAS Cache & TLAS Hot-Swap
- `HeroStreamCache` holds decoded `HeroAsset` entries with an explicit byte cap (**`<= 16 MB` Web / `<= 48 MB` Desktop**), evicting the least-recently-used hero(es) before exceeding budget.
- Heroes are instantiated via `GpuInstance` (32 B) in the TLAS using their prebuilt local BLAS BVH (**0 static `build_bvh()` cost** and **0 new WebGPU storage buffers**, staying at `8/8`).
- Hover picking parity (0 B GPU struct growth): hero BLAS triangles stamp `mat_pad.y = float(kHeroObjIdBase + hero_id)` (`kHeroObjIdBase = 1000000u`, disjoint from OSM building IDs and `< 2^24` float32 exact integer limit). `Scene::raycast_primary()` preserves `obj_id` on `best_is_inst` hits whenever `mat_p.y > 0.5f`.

### 2.4 Texture & Material Scaling
- **Shared PBR trim-sheets (default):** Heroes reference shared architectural materials in the city atlas (`0` per-hero atlas pixels).
- **Dynamic CJK plaques & banners:** Reuse runtime TTF sign/decal slots instead of baking static per-hero textures.
- **Future optional LRU Hero Tile Pool:** One `2048×2048` 4×4 slot texture (`16 × 512px` slots, `GpuMaterial::params.w` bit 2, `0` SSBOs) if unique painted murals are ever required.

### 2.5 Pluggable SSOT Authoring Registry, Provenance Catalog & Live 3D Viewer
- `tools/taipei/heroes/{spec,registry,provenance,pack_rth,export_heroes,validate}.py`:
  - `HERO_REGISTRY` is the SSOT for hero IDs, slugs, WGS84 coordinates, exclusion radii, LOD radii, and Chinese/English addresses (imported by both `tools/taipei/landmarks.py` and `tools/taipei/addresses.py`).
  - `HERO_PROVENANCE` documents *when* each hero was implemented/updated (`implemented_date`, `last_updated_date`, git commits, versions), *how* it was created (`source.kind`: `ai_procedural` / `internet_download` / `hybrid`, `method`, ordered `steps`), `quality_tier`, and actionable `upgrade_notes` for prioritizing incremental upgrades of legacy silhouettes.
  - `export_heroes.py` exports standalone local-origin `.obj` models (`assets/taipei/heroes/models/<slug>.obj`), quantized zlib-compressed `.rth` binaries (`assets/taipei/heroes/<slug>.rth`), and `assets/taipei/heroes/catalog.json`.
  - `validate.py` is enforced automatically by `tools/check_docs.py` (`make check` / `make check-fast`).
- **C++23 OBJ Parser SSOT (`src/io/obj_parse.{h,cpp}`):** Shared between Desktop `src/io/obj_loader.cpp` and `rt_core.wasm` (`rt_obj_parse`), eliminating duplicate JS OBJ parsers across both `web/index.html` and `web/heroes.html`.
- **Hero Catalog Frontend (`web/heroes.html`, generated from `web/src/heroes.html`):** Zero-CDN interactive catalog + live WebGL2 3D `.obj` viewer (powered by C++23 Wasm `rt_obj_parse`) with search/filter/sort by upgrade priority, provenance steps, local `.obj` drag-and-drop preview, and deep links into `web/index.html#cam=...`.

---

## 3. Resource Budgets (500 Heroes = 2M–8M Unique LOD0 Tris)

| Resource | Hard Cap | Current (`v0.48.2`) | Target w/ 500 Heroes |
| --- | ---: | ---: | ---: |
| `taipei_city.rtp` (initial download) | ≤ 20.0 MB | 16.19 MB | ~17.2 MB (`+1.0 MB` LOD2 + `"HERO"`) |
| On-demand `.rth` library (disk) | ≤ 30 MB | 48.6 KB (21 heroes) | 10–25 MB (0 initial download) |
| Wasm `peakMem` (LRU-bounded) | ≤ 800 MB | 759 MB | ≤ 785 MB (`<= 16 MB` LRU cache) |
| Active hero tris (Web / Desktop) | ≤ 160k / 280k | 53.6k static | ≤ 160k Web / ≤ 280k Desktop |
| Base atlas (`4096×4096` max) | 16.78M px | 10.51M px | ≤ 12.1M px (0 per-hero baked tiles) |
| WebGPU storage buffers / shader | ≤ 8 | 8 | **8** (0 new SSBOs) |

---

## 4. Phased Implementation Plan
1. **Phase 1 (Shipped in `v0.49.0`):** `RTH1` loader/writer + `HeroStreamCache` (`src/io/hero_loader.{h,cpp}`), `RTP1` `"HERO"` trailing chunk, `Scene::raycast_primary()` hero `obj_id` picking, `src/io/obj_parse.{h,cpp}` C++23 OBJ parser SSOT (Desktop + Wasm), `tools/taipei/heroes/` registry + provenance + `catalog.json` + `.obj`/`.rth` exporter/validator, Desktop `AsyncSceneUpdater` & Web Wasm `fetch()` streaming, `web/heroes.html` live 3D catalog frontend, and unit/Wasm tests.
2. **Phase 2 (Zero-Hitch Tail-Slice GPU Swap & Hero Trim-Sheets):** Dedicated GPU BLAS tail arena (`glBufferSubData` / `queue.writeBuffer` sub-upload like `Vehicle3D`) so streaming a hero swaps BLAS pointers in `< 0.5 ms` without touching static city buffers, plus up to 6 shared `512²` architectural PBR trim-sheets.
3. **Phase 3 (Expanded Taipei Hero Catalog):** Migrate & upgrade existing 21 landmarks to high-detail LOD0/LOD1 `.rth` models and scale out district-by-district (`tools/taipei/heroes/districts/`) using incremental per-hero `.rth` rebuilds.
