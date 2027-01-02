# `src/io/`

Zero-dependency loaders for open/portable 3D scene formats (`.png`, `.obj`, `.mtl`, `.scene`).

## Files
- `deflate.h/.cpp` — pure-C++23 RFC 1950/1951 zlib/DEFLATE stream inflater (`inflate_zlib`) with fixed & dynamic Huffman tables and safety bounds.
- `png_loader.h/.cpp` — PNG chunk parser, 5 scanline unfilters, and RGBA8 converter backed by `deflate.h`.
- `obj_parse.h/.cpp` — pure, zero-filesystem C++23 Wavefront `.obj` text parser (`parse_obj_text`, negative indices, polygon fan triangulation, `mtllib`/`usemtl` slots, tight AABB) compiled into both Desktop and `rt_core.wasm` as the single source of truth for C++ and JavaScript `.obj` loading.
- `obj_loader.h/.cpp` — Desktop Wavefront `.obj` + `.mtl` importer built on `obj_parse.h` (auto flat normals, `MeshTransform`, `ObjAssetCache` mesh/material/texture deduplication, `load_mtl_into_scene`, `preload_objs_parallel`, `map_Kd`/`map_Ke` PNG textures).
- `hero_loader.h/.cpp` — compact quantized indexed `RTH1` v1 on-demand hero building loader/writer + thread-safe bounded LRU `HeroStreamCache` (`16 MB` Wasm / `48 MB` Desktop) + `kHeroObjIdBase` hover-picking offset (`1000000u`).
- `proc_mesh.h/.cpp` — generic C++23 `SceneBlueprint` & on-the-fly multi-LOD procedural generators: minimum-area OBB buildings (`building`), adaptive centripetal Catmull-Rom-smoothed swept structures (`box_deck`, `u_guideway`, `skybridge`, `wall`, `sidewalk`, LOD 0 & 1 curve preservation, sharp corner isolation), quantized BLAS piers (`hammerhead`, `portal`, `column`) & transit halls (`station`), monotonic camera-adaptive warped `terrain_dem`, z-fight 3D-vs-texture cutoff, angular-size prop culling, and binary-search `tri_budget` solver (delegates concave building primitives & triangulation to `proc_building_concave.h/.cpp`).
- `proc_building_concave.h/.cpp` — dedicated LOD0-only concave building module (`AtriumHole` Eberly bridge-cut, `ColonnadeTier`, `WallOpening`, `ThroughVoid`, `ConcaveLodMask` `1.6*q` / `1.2*q` tiers, per-worker `ConcaveScratch` buffer reuse, exact `estimate_concave_building_tris`, and shared `emit_tri_geom` / `emit_quad_geom` / ear-clip helpers).
- `rtb_loader.h/.cpp` — compact `RTB1` binary scene reader/writer (embedded PNG atlas, optional `RTG1` vector ground, zlib payload via `deflate.h`, indexed vertices, prebuilt 8-bin SAH BVH; skips `finalize()`).
- `rtp_loader.h/.cpp` — compact `RTP1` v1 parametric blueprint binary reader/writer (144 B header, PNG atlas, optional `RTG1` vector ground, chunked zlib payload storing `terrain_dem`, `buildings`, `sweeps`, `pillars`, `stations`, hero meshes & prop instances for adaptive runtime LOD, prebuilding immutable `base_blas_meshes` BVHs once on load, plus optional backward-compatible trailing `"CONC"` concave-building, `"TCUT"` tunnel-cutout, and `"HERO"` streamable-hero chunks).
- `ground_gen.h/.cpp` — on-the-fly `RTG1` vector ground synthesizer (multi-threaded DEM + canopy hillshade, parks, adaptive Catmull-Rom-smoothed AA SDF roads & bikeways, curbs, medians, SSOT `compute_road_lane_layout()` LOD-invariant lane counts & markings across T0/T1/T2/Global rings) at any `[256, 4096]` resolution.
- `scene_loader.h/.cpp` — `load_scene_from_text()` (in-memory `.scene` manifest parser with recursive `include` + `terrain_dem` + `building` [incl. `hole`, `hole_y0`, `hole_skylight`, `hole_parapet`, `recess`, `void`] + `sweep` + `pillar` + `station` + shared `ObjAssetCache`) and `load_scene_from_file()` (standalone `.obj`, `.scene`, `.rtb`, or `.rtp` files).

## Invariants
- Bounds-check every input byte/index (and reject unknown `RecessKind >= RecessKind::Count` values in trailing `RTP1` `"CONC"` chunks) so corrupt files return `std::nullopt` / `false` safely under ASan+UBSan.
- Keep zero external dependencies (no `stb_image`, no `tinyobjloader`).
