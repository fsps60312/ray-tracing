# `src/tracer/`

GPU compute path tracer and matching pure-C++ debug path tracer sharing exact scene memory layout, RNG, and shading math.

## Files
- `tracer.h` — desktop-only (`#ifdef __wasm__` `#error`), `TracerMode`, `TraceSettings`, `DenseRenderOptions`, `SparseRenderOptions`, `SparsePresentTarget`, `PixelInspectResult`, `GpuSparseTimings`, Pimpl `GpuTracer`, move-only `CpuTracer`, and shared `cpu_trace_sample()`.
- `adaptive_budget.h` — closed-loop EMA frame-rate controller (`AdaptiveRayBudget`, 60 FPS target, 12% headroom, ±7% deadband) and 2D stratified `8×8` tile-coherent grid helper (`compute_stratified_grid()`).
- `shader_sources.h` — Single Source of Truth for GLSL shaders across `gpu_tracer.cpp`, `gfx_gl.cpp`, `tools/render_egl.cpp`, and WebGL 2 (incl. `sparse_clear`, depth-tested `sparse_reproject`, `sparse_scatter`, coalesced `pull_ssbo`, bilinear `pull`, single-workgroup `pyr_bottom`, `push`, and fused `sparse_present` ACES tonemap).
- `gpu_tracer.cpp` — GLSL 430 compute path tracer built from `shader_sources.h` (progressive accumulation, hot/cold triangle SSBO split, double-buffered scene/detail/sparse buffers, `GL_R32UI` temporal reprojection, and `>= 4×` stationary Pull-Push pyramid bypass).
- `cpu_tracer.cpp` — pure-C++ matching tracer (zero OpenGL dependencies) with multi-threaded row stepping, `trace_sparse_frame()` (matching Pull-Push + Shepard IDW), and `inspect_pixel()`.

## Invariants
- Keep `cpu_tracer.cpp` and `tracer.h` free of OpenGL/gfx headers so `tests/test_cpu_tracer.cpp` and headless CPU builds link cleanly.
- Guard NaN/Inf and clamp per-sample radiance to `[0, 20]` before accumulation.
- Any shared GLSL change goes in `shader_sources.h` (keeps GLSL 430, GLSL 330, and WebGL 2 ES 300 es automatically in sync); keep `cpu_tracer.cpp` and `web/src/backend_webgpu.js` matching.
