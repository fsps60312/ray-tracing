# `docs/`

Project architecture documentation, release render gallery, and generated showcase images.

## Contents
- `ARCHITECTURE.md` — module index, render dataflow diagram, `GpuSphere`/`GpuCamera` memory layout, porting notes.
- `MODULE_INDEX.md` — auto-generated catalog of reusable C++23 headers, Wasm C-ABI exports, `web/src/` modules, Python/C++ tools, and assets (`tools/gen_module_index.py`).
- `CONCAVE_BUILDINGS.md` — CSG-free 2.5D LOD0-only concave building architecture (`WallOpening`, `ColonnadeTier`, `AtriumHole`, `ThroughVoid`) & `RTP1` `"CONC"` chunk spec.
- `HERO_BUILDINGS.md` — scalable on-demand hero building streaming architecture (`RTH1` quantized binary format, `RTP1` `"HERO"` trailing chunk, bounded LRU BLAS cache, shared trim-sheets, and `tools/taipei/heroes/` SSOT registry).
- `LARGE_WORLD_ARCHITECTURE.md` — whole-Taiwan / planet-scale floating-origin architecture (`TileCoord` `int32_t` + `WorldPos` local `float32` 55-bit precision, `RTW1`/`RTT1` 2-level tile pyramid, per-tile BLAS + TLAS streaming, multi-tile `RTG1` stitching, and stdlib `.osm.pbf` pipeline).
- `DATA_LICENSES.md` — open-data attributions (ODbL v1.0, OGDL v1.0), Taiwan §58 policy, and prohibited sources.
- `GALLERY.md` — versioned showcase of rendered example scenes with exact settings.
- `QA_OPEN.md` — living backlog of open modeling, urban-data, rendering, and performance questions (`M-xx`, `R-xx`).
- `QA_CLOSED.md` — decision log of resolved modeling, rendering, shader, and WebGPU/Wasm Q&As (`C-01`–`C-20`).
- `TAIPEI_URBAN_RULES.md` — Official Taiwan/Taipei traffic, building, infrastructure, civic lower-bound, and commercial zoning survey & procedural generation spec.
- `TAIPEI_CHAIN_BRANDS.md` — Empirical OSM chained-brand survey (`5,584` deduplicated branches), 12-district distribution, co-location/MRT affinity stats, and zero-trademark 3D storefront/fuel mapping.
- [`../render/current-images/`](../render/current-images/README.md) — active generated PNG renders referenced by `GALLERY.md` and root `README.md`.

## Notes
- Update `GALLERY.md` and regenerate `../render/current-images/` whenever a new visual feature ships (`make render-examples`).
