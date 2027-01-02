# Concave Building Architecture (`LOD0` CSG-Free 2.5D Primitives)

Design and implementation spec for supporting concave structures, recesses, courtyards, atriums, and ventilation holes on buildings across both native C++23 (GPU/CPU) and WebGPU/Wasm (`src/wasm/wasm_api.cpp`).

## 1. Motivation
Unbroken outer polygon extrusions (`y_base..y_top`) only let props protrude *outward*. Real Taipei buildings rely heavily on carved *inward* volumes:
- **1F arcades (`騎樓`)** with shaded walkable setbacks and perimeter columns,
- **2F open-air colonnades** (e.g., Xinyi District malls connecting directly to pedestrian overpasses),
- **Recessed balconies / loggias** and **underground parking ramp portals**,
- **Open courtyards / light-wells / atriums (`中庭` / `天井`)** common in student dormitories, schools, and hospitals,
- **Horizontal wind-holes / through-passages (`風洞` / `穿堂`)** for ventilation, aesthetics, or OSM `tunnel=building_passage` alleys.

General 3D boolean CSG is brittle, slow in Wasm, and prone to sliver triangles. Instead, every case reduces cleanly to **four exact, CSG-free 2.5D primitives** expanded **only at `LOD0`** (~150 m around camera); `LOD1–3` collapse to solid polygon/OBB extrusions (`0` extra distant triangles).

## 2. Four Core Primitives (`src/io/proc_mesh.{h,cpp}`)

| Primitive | Descriptor | Geometric Operation | Real Taipei Examples |
| :--- | :--- | :--- | :--- |
| **A. `WallOpening`** | `BuildingRecessDesc` (`ParkingPortal`, `SkybridgeDoor`, `PassagePortal`, `BalconyGrid`) | Exact 2D `(u, y)` wall-sheet grid subtraction + inward 5-sided cavity (or sloped ramp for parking; optional open back) | Underground parking exits, recessed balconies, 2F skybridge docking doors |
| **B. `ColonnadeTier`** | `BuildingRecessDesc` (`Arcade1F`, `Colonnade2F`) | Recessed inner wall at `-depth`, covered walkway floor & ceiling soffit, outer perimeter columns every `~5.0 m`, optional `1.15 m` guardrail (`flags & 2`) | 1F `騎樓` arcades, 2F Xinyi mall walkways linking outbound overpasses |
| **C. `AtriumHole`** | `BuildingHoleDesc` | CW inner ring(s) spliced into CCW outer ring via Eberly bridge-cut for roof triangulation + inward-facing courtyard walls + optional floor slab / rim parapet / glass skylight | Student dormitories, university quads, hospitals, courtyard apartments |
| **D. `ThroughVoid`** | `BuildingThroughVoidDesc` | Paired cutouts registered on `edge_a` and `edge_b` + 4-sided open-ended interior tunnel sleeve (+ optional wind-hole guardrails) | Mid-tower ventilation wind-holes, sky-garden gaps, ground `穿堂` breezeways |

### Geometric Algorithms & Safety Guards
- **2D wall-sheet carving (`emit_carved_wall_edge`):** Collects sorted unique `u` fractions and relative heights `y` from all recesses/voids affecting edge `i`, emitting watertight quads only for uncut grid cells with world-locked UVs (zero T-junctions, zero boolean failures).
- **Eberly bridge-cut (`triangulate_ccw_with_holes_xz`):** Sorts valid CW holes by maximum `x` descending, casts a `+X` ray from each hole's rightmost vertex to the nearest mutually visible outer-ring vertex/edge, splices the hole via a zero-width bridge edge, and feeds the resulting simple polygon straight into `triangulate_ccw_xz()`. Any degenerate/self-intersecting/out-of-bounds hole safely falls back to the solid outer polygon.
- **Degenerate-footprint guards:** All indices (`edge_index < n`, `edge_a != edge_b`), UV ranges (`0 <= u0 < u1 <= 1`), vertical spans (`y1 > y0 + 0.005f`), and recess depths (`depth > 0.002f`) are validated and clamped before emitting geometry.
- **Inherited `obj_id`:** Every carved wall, soffit, column, courtyard wall, and tunnel sleeve goes through `stamp_obj_id()` (`GpuTriangle::mat_pad.y`), giving exact parent-building hover highlighting, global illumination, and drivable/walkable `SceneCollider3D` raycasts with zero shader changes.

## 3. Data Model & Wire Format

### C++ Descriptors (`src/io/proc_mesh.h`)
- `BuildingHoleDesc`: `poly_xz` (CW world XZ), `y_floor_rel`, `flags` (`bit0 = skylight`, `bit1 = rim_parapet`), `wall_mat`, `floor_mat`.
- `RecessKind` (`uint8_t`, `static_assert`-locked): `Arcade1F=0`, `Colonnade2F=1`, `BalconyGrid=2`, `ParkingPortal=3`, `SkybridgeDoor=4`, `PassagePortal=5`.
- `BuildingRecessDesc`: `edge_index`, `kind`, `flags` (`bit0 = open_back`, `bit1 = guardrail`), `u0_frac`, `u1_frac`, `y0_rel`, `y1_rel`, `depth`, `interior_mat`, `soffit_mat`.
- `BuildingThroughVoidDesc`: `edge_a`, `edge_b`, `flags` (`bit0 = guardrail`), `u0_a`, `u1_a`, `u0_b`, `u1_b`, `y0_rel`, `y1_rel`, `interior_mat`.

### `.scene` Manifest Syntax (`src/io/scene_loader.cpp`)
Optional repeatable tokens on `building` lines:
```text
hole x0,z0;x1,z1;... [hole_y0 F] [hole_skylight] [hole_parapet]
recess <arcade1f|colonnade2f|balcony|parking|skybridge|passage> <edge> <u0> <u1> <y0> <y1> <depth> [flags]
void <edge_a> <u0a> <u1a> <edge_b> <u0b> <u1b> <y0> <y1> [flags]
```

### Backward-Compatible `RTP1` Trailing `"CONC"` Chunk (`src/io/rtp_loader.cpp`)
`RtpHeader` remains strictly **144 bytes** and unchanged for older files. When any building has non-empty `holes`, `recesses`, or `through_voids`, `write_rtp_raw()` appends a tagged trailing block:
- Header (`16 B`): `tag[4] = "CONC"`, `hole_count`, `recess_count`, `void_count`.
- Records (`static_assert`-verified PODs): `DiskHoleHdr` (+ `Vec2[]`), `DiskRecess`, `DiskThroughVoid`, each carrying `uint32_t building_index`.
Older `RTP1` files without `"CONC"` load seamlessly with zero extra memory.

## 4. Concave-Aware Prop Attachment Model
When city placement hooks consume concave recesses (Phases 2–4), each recessed edge exposes three explicit attachment planes:
1. **Inner wall (`offset = -depth`):** storefront glazing, doors, interior signage, ATMs.
2. **Outer column/beam line (`offset = 0`):** hanging arcade fascias, vertical blades, green doorplates.
3. **Covered floor (`offset ∈ [-depth, 0]`):** parked scooters, potted plants, directory boards tucked beneath the soffit.
4. **Skybridge dock anchor:** `elevated_structures.py` snaps outbound pedestrian overpasses flush to `Colonnade2F` guardrail gaps or `SkybridgeDoor` portals.

## 5. Phased Rollout
1. **Phase 1 (Complete):** Core 4-primitive LOD0 engine in `src/io/proc_mesh.{h,cpp}` (now split into `src/io/proc_building_concave.{h,cpp}`), `.scene` parser, backward-compatible `RTP1` `"CONC"` chunk, real Taipei OSM `role="inner"` courtyard rings (`tools/taipei/loaders.py` + `build_city.py`), and CPU raycast + RTP round-trip unit tests.
   - **Concave LOD0 distance tiers:** Solid `LOD0` reaches `4.5–5.5 * q` (`450–550 m`), so concave modifiers are gated separately in `rebuild_scene_from_blueprint()` via `ConcaveLodMask` — `d <= 1.6 * q` for courtyards/colonnades/portals/voids and `d <= 1.2 * q` for `BalconyGrid` — with reusable per-worker `ConcaveScratch` buffers and exact carved-grid/guardrail triangle estimation.
   - **Coordinate invariants:** `BuildingRecessDesc::y0_rel` is relative to `y_base` (`ground_y - 0.16` for standard Taipei buildings), so above-ground heights always add `ground_rel = ground_y - y_base`. Python runs `canonicalize_building_poly_xz()` (`.3f` rounding, `min_edge = 0.0045 > C++ 0.004f`, CCW winding) before serializing `pts` and computing `edge_index`.
2. **Phase 1.5 (Complete):** Exempt buildings carrying real OSM `role="inner"` `holes_xz` (or recesses) from `use_obb` fallback in `tools/taipei/build_city.py` so `< 26 m` dorms, schools, and hospitals bake their courtyards directly into `taipei_city.rtp`.
3. **Phase 2 (Complete):** Shared `tools/taipei/concave_planes.py` (`ConcaveAttachmentPlane` SSOT), Xinyi / major-mall `Colonnade2F` setbacks (with guardrail gaps), and flush `SkybridgeDoor` overpass docking in `tools/taipei/elevated_structures.py` (skipping embedded end pillars and freestanding stair towers on docked ends).
4. **Phase 3 (Complete):** Added `load_osm_building_passages()` in `tools/taipei/loaders.py` (non-rail `tunnel=building_passage`, `layer >= 0`) and unified `compute_city_concave_map()` in `tools/taipei/concave_planes.py` under locked Balanced budgets (`CONC <= 1,000 KB` raw):
   - **3a (`ThroughVoid` building passages):** real OSM `tunnel=building_passage` ways intersected against footprints with midpoint-inside guard (`2` full-city carved corridors).
   - **3b (`BalconyGrid` residential loggias):** carved multi-floor residential balconies with slab seals & outer balustrades (`6,039` buildings, `11,925` emitted edges, `<= 6` bays/bldg).
   - **3c (`ThroughVoid` dorm wind-holes):** mid-tower open ventilation voids with guardrails (`flags=1`) on student dormitories / university buildings (`110` emitted voids, opposite-wall inward-projection & lateral alignment guarded).
5. **Phase 4 (Complete):** Carved arterial 1F `Arcade1F` (`騎樓`, `2,654` buildings, `2,982` emitted edges) with solid concrete spandrel UVs on columns/soffits (`src/io/proc_building_concave.cpp`) and unified 3-plane prop mounting (`_mount_arcade_bay()` across Sections 1, 2d, and 2e in `tools/taipei/street_detail.py`):
   - **Plane 1 (`-depth` inner wall):** flush recessed `shop_awning_unit.obj` (`1,548` bays, `4 cm` clearance).
   - **Plane 2 (`0` outer column/beam line):** hanging brand/commercial fascias (`1,548`), vertical blades, and column-snapped green doorplates (`nearest_column_t()`).
   - **Plane 3 (`[-depth, 0]` covered floor):** parked scooters & potted plants seated directly on `pl.y0_world` (`1,321` under-soffit props), replacing protruding `shopfront_arcade_unit.obj` (`596`) and skipping duplicate `balcony_bay_unit.obj` on carved `BalconyGrid` buildings (`693`).
   - **Verified City Budgets (`assets/taipei/taipei_city.rtp`, `15.27 MiB`):** `CONC` chunk = **`558.1 KB` raw / `71.0 KB` zlib** (`296` holes, `15,055` recesses, `112` voids — 44% under budget); Wasm `test_wasm.mjs` peak memory **`727.1 MB`** (`dMem=0.4 MB`). Official visual verification renders are cataloged in [`docs/GALLERY.md`](GALLERY.md).
