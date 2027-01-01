# `src/wasm/`

Thin C-ABI reactor wrapper exposing the C++23 scene, binary loader (`RTB1` / `RTP1` / `RTG1`), adaptive multi-LOD, SAH BVH/TLAS, 3-ring ground detail clipmap, hot/cold `GpuTriGeom`/`GpuTriShade` split, `CameraScript` JSON engine, and navigation/road-overlay core (`rt_nav_*`) to `wasm32-wasi` WebAssembly.

- `wasm_api.cpp` — Exported `rt_*` and `rt_nav_*` functions backed by handle pools and zero-copy linear-memory buffer pointers.
- Built via `make wasm` (Zig Clang 22 `wasm32-wasi` with `-O3 -msimd128 -mbulk-memory -mnontrapping-fptoint -msign-ext -flto -mexec-model=reactor`) into `build/rt_core.wasm`, then zlib-compressed and inlined by `tools/build_web.py`.
