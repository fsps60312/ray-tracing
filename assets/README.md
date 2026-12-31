# `assets/`

Portable, open-format 3D assets (`.obj`, `.mtl`, `.png`, `.scene`) loaded at runtime by the native app, headless renderer, and unit tests.

## Subdirectories
- [`scenes/`](scenes/README.md) — declarative `.scene` manifests combining meshes, spheres, lights, and cameras.
- [`meshes/`](meshes/README.md) — Wavefront `.obj` geometry + `.mtl` material libraries.
- [`textures/`](textures/README.md) — standard 8-bit RGB PNG textures referenced by `map_Kd`.

## Regenerating
```bash
python3 tools/gen_assets.py
```
