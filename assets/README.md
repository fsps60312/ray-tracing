# `assets/`

Portable, open-format 3D assets (`.obj`, `.mtl`, `.png`, `.scene`) loaded at runtime by the native app, headless renderer, and unit tests.

## Subdirectories
- [`scenes/`](scenes/README.md) — declarative `.scene` manifests combining meshes, spheres, lights, and cameras.
- [`meshes/`](meshes/README.md) — Wavefront `.obj` geometry + `.mtl` material libraries.
- [`props/`](props/README.md) — 19 reusable 1 cm-precision modular street-prop & sub-unit `.obj` files (`props.mtl`), instanced across scenes via `include` + `ObjAssetCache`.
- [`textures/`](textures/README.md) — standard 8-bit RGB PNG textures referenced by `map_Kd`.
- [`taipei/`](taipei/README.md) — modular 12-district open-data **Taipei City** showcase (© OpenStreetMap contributors, **ODbL v1.0**; see [`docs/DATA_LICENSES.md`](../docs/DATA_LICENSES.md)).

## Regenerating
```bash
python3 tools/gen_assets.py
make taipei-fetch && make taipei-showcase
```
