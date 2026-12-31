# `src/scene/`

Shared GPU/CPU scene data structures, orbit camera, and preset registry.

## Files
- `scene.h` — `MaterialType` (`enum class : uint32_t`), `alignas(16)` `GpuSphere` (48 B), `GpuMaterial` (64 B, incl. `emissive_rect` & `params.w = tex_flags` bitmask `1=albedo, 2=emissive`), `GpuTriangle` (112 B), `GpuBvhNode` (32 B), `GpuCamera` (64 B), `OrbitCamera`, `Scene`, `ScenePreset`.
- `preset_scenes.h` — Single Source of Truth `.scene` manifest text for built-in sphere presets (`showcase`, `cornell_orbs`), parsed by C++ via `load_scene_from_text()` and extracted by `tools/build_web.py`.
- `scene.cpp` — `OrbitCamera`, `Scene::finalize()` (shelf-packed `RGBA8` atlas for albedo + `map_Ke` emissive maps + BVH build), and preset registry (`showcase`, `cornell_orbs`, `crystal_shrine`, `taipei_city`).
- `bvh.h` / `bvh.cpp` — 8-bin SAH BVH builder (median fallback, leaf `<= 4`, max depth `48` for fixed shader `stack[64]`).

## Invariants
- `GpuSphere` (48 B) and `GpuCamera` (64 B) are locked by `static_assert` (`std::is_trivially_copyable_v`, `std::is_standard_layout_v`, `alignof == 16`) and must match shaders in `src/tracer/`, `tools/render_cli.cpp`, and `web/index.html`.
- Keep large room bounding spheres around `radius = 60..100` (avoid `1000+`) to prevent float32 intersection acne.
- When adding a preset, follow `.agents/skills/add-render-scene/SKILL.md`.
