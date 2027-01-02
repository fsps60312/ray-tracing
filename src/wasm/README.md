# `src/wasm/`

Thin C-ABI reactor wrapper exposing the C++23 scene, binary loader (`RTB1` / `RTP1` / `RTG1`), adaptive multi-LOD, SAH BVH/TLAS, 3-ring ground detail clipmap, hot/cold `GpuTriGeom`/`GpuTriShade` split, `CameraScript` JSON engine, vehicle physics (`rt_drive_*`), and live navigation/hover SSOT (`rt_nav_*`, `rt_scene_pick_ray`, `rt_scene_building_obb_by_id`, `rt_nav_resolve_hover_pick`) to `wasm32-wasi` WebAssembly.

## Dependencies & Callers
- **Depends on:** `src/io/`, `src/physics/`, `src/scene/`, `src/ui/nav_overlay.{h,cpp}`.
- **Used by:** `web/src/*.js` (enforced by `tools/check_docs.py`: every `RT_EXPORT(...)` must have a live caller in `web/src/*.js`).

## Files & Build
- `wasm_api.cpp` — Exported `rt_*` functions backed by handle pools and zero-copy linear-memory buffer pointers.
- Built via `make wasm` (Zig Clang 22 `wasm32-wasi` with `-O3 -msimd128 -mbulk-memory -mnontrapping-fptoint -msign-ext -flto -mexec-model=reactor`) into `build/rt_core.wasm`, then zlib-compressed and inlined by `tools/build_web.py`.
