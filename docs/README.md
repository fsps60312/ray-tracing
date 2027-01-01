# `docs/`

Project architecture documentation, release render gallery, and generated showcase images.

## Contents
- `ARCHITECTURE.md` — module index, render dataflow diagram, `GpuSphere`/`GpuCamera` memory layout, porting notes.
- `DATA_LICENSES.md` — open-data attributions (ODbL v1.0, OGDL v1.0), Taiwan §58 policy, and prohibited sources.
- `GALLERY.md` — versioned showcase of rendered example scenes with exact settings.
- `TAIPEI_URBAN_RULES.md` — Official Taiwan/Taipei traffic, building, infrastructure, civic lower-bound, and commercial zoning survey & procedural generation spec.
- [`renders/`](renders/README.md) — generated PNG renders referenced by `GALLERY.md` and root `README.md`.

## Notes
- Update `GALLERY.md` and regenerate `renders/` whenever a new visual feature ships (`make render-examples`).
