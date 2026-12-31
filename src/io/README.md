# `src/io/`

Zero-dependency loaders for open/portable 3D scene formats (`.png`, `.obj`, `.mtl`, `.scene`).

## Files
- `deflate.h/.cpp` — pure-C++23 RFC 1950/1951 zlib/DEFLATE stream inflater (`inflate_zlib`) with fixed & dynamic Huffman tables and safety bounds.
- `png_loader.h/.cpp` — PNG chunk parser, 5 scanline unfilters, and RGBA8 converter backed by `deflate.h`.
- `obj_loader.h/.cpp` — Wavefront `.obj` + `.mtl` importer (fan-triangulation, negative indices, auto flat normals, `MeshTransform`, `map_Kd` PNG textures).
- `scene_loader.h/.cpp` — `load_scene_from_text()` (in-memory `.scene` manifest parser) and `load_scene_from_file()` (standalone `.obj` or `.scene` files).

## Invariants
- Bounds-check every input byte/index so corrupt files return `std::nullopt` / `false` safely under ASan+UBSan.
- Keep zero external dependencies (no `stb_image`, no `tinyobjloader`).
