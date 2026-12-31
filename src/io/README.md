# `src/io/`

Zero-dependency loaders for open/portable 3D scene formats (`.png`, `.obj`, `.mtl`, `.scene`).

## Files
- `deflate.h/.cpp` — pure-C++23 RFC 1950/1951 zlib/DEFLATE stream inflater (`inflate_zlib`) with fixed & dynamic Huffman tables and safety bounds.
- `png_loader.h/.cpp` — PNG chunk parser, 5 scanline unfilters, and RGBA8 converter backed by `deflate.h`.
- `obj_loader.h/.cpp` — Wavefront `.obj` + `.mtl` importer (fan-triangulation, negative indices, auto flat normals, `MeshTransform`, `ObjAssetCache` mesh/material/texture deduplication, `load_mtl_into_scene`, `map_Kd`/`map_Ke` PNG textures).
- `proc_mesh.h/.cpp` — on-the-fly 3D procedural generator for variable-length/width/height swept elevated structures (`box_deck`, `u_guideway`, `skybridge`, `wall`) and quantized BLAS-instanced support piers (`hammerhead`, `portal`, `column`).
- `rtb_loader.h/.cpp` — compact `RTB1` binary scene reader/writer (embedded PNG atlas, optional `RTG1` vector ground, zlib payload via `deflate.h`, indexed vertices, prebuilt 8-bin SAH BVH; skips `finalize()`).
- `ground_gen.h/.cpp` — on-the-fly `RTG1` vector ground synthesizer (multi-threaded DEM + canopy hillshade, parks, AA SDF roads, curbs, medians, dashed lane markings) at any `[256, 4096]` resolution.
- `scene_loader.h/.cpp` — `load_scene_from_text()` (in-memory `.scene` manifest parser with recursive `include` + shared `ObjAssetCache`) and `load_scene_from_file()` (standalone `.obj`, `.scene`, or `.rtb` files).

## Invariants
- Bounds-check every input byte/index so corrupt files return `std::nullopt` / `false` safely under ASan+UBSan.
- Keep zero external dependencies (no `stb_image`, no `tinyobjloader`).
