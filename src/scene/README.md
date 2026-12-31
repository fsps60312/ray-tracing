# `src/scene/`

Shared GPU/CPU scene data structures, orbit camera, and preset registry.

## Files
- `scene.h` — `MaterialType` (`enum class : uint32_t`), `alignas(16)` `GpuSphere` (48 B) and `GpuCamera` (64 B), `OrbitCamera`, `Scene`, `ScenePreset`.
- `scene.cpp` — `OrbitCamera` math, `create_default_scene()` (`showcase`), `create_cornell_orbs_scene()` (`cornell_orbs`), and `get_scene_presets()`.

## Invariants
- `GpuSphere` (48 B) and `GpuCamera` (64 B) are locked by `static_assert` (`std::is_trivially_copyable_v`, `std::is_standard_layout_v`, `alignof == 16`) and must match shaders in `src/tracer/`, `tools/render_cli.cpp`, and `web/index.html`.
- Keep large room bounding spheres around `radius = 60..100` (avoid `1000+`) to prevent float32 intersection acne.
- When adding a preset, follow `.agents/skills/add-render-scene/SKILL.md`.
