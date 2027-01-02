# `src/scene/`

Shared GPU/CPU scene data structures, orbit camera, and preset registry.

## Files
- `scene.h` — `MaterialType` (`enum class : uint32_t`), `alignas(16)` `GpuSphere` (48 B), `GpuMaterial` (64 B, incl. `emissive_rect` & `params.w = tex_flags` bitmask `1=albedo, 2=emissive`), `GpuTriangle` (112 B), `GpuBvhNode` (32 B), `GpuInstance` (32 B: `pos_scale`, `rot_blas`), `GpuCamera` (64 B), `BlasMesh`/`PendingInstance`, `OrbitCamera`, `Scene`, `ScenePreset`.
- `preset_scenes.h` — Single Source of Truth `.scene` manifest text for built-in sphere presets (`showcase`, `cornell_orbs`), parsed by C++ via `load_scene_from_text()` and extracted by `tools/build_web.py`.
- `scene.cpp` — `OrbitCamera`, `Scene::finalize()` (shelf-packed `RGBA8` atlas for albedo + `map_Ke` emissive maps + static BVH + per-mesh local BLAS BVHs + TLAS over `pending_instances`), and preset registry (`showcase`, `cornell_orbs`, `crystal_shrine`, `taipei_city`).
- `bvh.h` / `bvh.cpp` — 8-bin SAH static BVH (`max_depth=48`, 28 B `TriPrim` AABB-center binning, 1-pass 3-axis `SahBin[3][8]` / 4-bin leaves, fused 2-pointer partition, desktop `ScopedPool` parallel top-tree + dynamic work-stealing 256-node atomic slabs + uninitialized gather; Wasm in-place cycle-permute) and `build_tlas_bvh()` (`max_depth=36`, lockstep reorder, leaf `<= 4`) for shader `stack[64]` 2-level TLAS/BLAS traversal.
- `async_updater.h` / `async_updater.cpp` — Persistent race-free 2-thread background updater separating fast ground-detail rasterization (`gd_worker_`) from adaptive blueprint LOD/BVH rebuilds + parallel `tri_geom`/`tri_shade` split (`lod_worker_`) with generation-based invalidation.
- `camera_script.h` / `camera_script.cpp` — Zero-dependency JSON parser and `CameraScript` evaluator supporting both `keyframes` (`look_at`/`orbit`, Catmull-Rom/linear spline, shortest-angle yaw unwrap, hold/cut isolation) and continuous multi-checkpoint `checkpoints` (centripetal Catmull-Rom $\alpha = 0.5$, arc-length + `speed_scale` reparameterization, global cosine-ramped cruise velocity, auto `look_ahead`, optional animated lighting presets & exposure), plus `#ifndef __wasm__` `OfficialCameraView` (`taipei_views.json`) and `OfficialCameraMotion` (`official_motions.json`) catalog loaders.
- `console_cmd.h` / `console_cmd.cpp` — Desktop-only (`#error` on Wasm) live command console executor supporting official `view`/`views`/`motion`/`motions` & bare view-ID jumps, pasted CLI `--cam`/`--sun`/`--sky`/`--sun-direct`/`--haze`/`--exposure`/`--bounces` lines, `tp`, `gps`, lighting/camera tweaks, `drive`, `overlay`, `reset`, and `help`.

## Invariants
- `GpuSphere` (48 B), `GpuMaterial` (64 B), `GpuTriangle` (112 B), `GpuBvhNode` (32 B), `GpuInstance` (32 B), and `GpuCamera` (64 B) are locked by `static_assert` (`std::is_trivially_copyable_v`, `std::is_standard_layout_v`, `alignof == 16`) and must match shaders in `src/tracer/`, `tools/render_egl.cpp`, and `web/src/backend_webgpu.js`.
- Keep large room bounding spheres around `radius = 60..100` (avoid `1000+`) to prevent float32 intersection acne.
- When adding a preset, follow `.agents/skills/add-render-scene/SKILL.md`.
