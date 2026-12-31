# `src/io/`

Zero-dependency loaders for open/portable 3D scene formats (`.png`, `.obj`, `.mtl`, `.scene`).

## Files
- `png_loader.h/.cpp` — pure-C++23 PNG decoder (full RFC 1950/1951 DEFLATE inflate + all 5 scanline filters, 8-bit Gray/RGB/Indexed/GrayAlpha/RGBA → `ImageRgba8`).
- `obj_loader.h/.cpp` — Wavefront `.obj` + `.mtl` importer (fan-triangulation, negative indices, auto flat normals, `MeshTransform`, `map_Kd` PNG textures).
- `scene_loader.h/.cpp` — loads standalone `.obj` (auto-framed camera + default floor/light) or declarative `.scene` manifests.

## Invariants
- Bounds-check every input byte/index so corrupt files return `std::nullopt` / `false` safely under ASan+UBSan.
- Keep zero external dependencies (no `stb_image`, no `tinyobjloader`).
