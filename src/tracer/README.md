# `src/tracer/`

GPU compute path tracer and matching pure-C++ debug path tracer sharing exact scene memory layout, RNG, and shading math.

## Files
- `tracer.h` — `TracerMode`, `TraceSettings` (incl. `adaptive_sparse`, `target_fps`), `PixelInspectResult`, Pimpl `GpuTracer`, `CpuTracer`, and shared `cpu_trace_sample()`.
- `adaptive_budget.h` — closed-loop EMA frame-rate controller (`AdaptiveRayBudget`, 60 FPS target, 12% headroom, ±7% deadband) scaling randomized ray count per frame.
- `shader_sources.h` — Single Source of Truth for GLSL shaders across `gpu_tracer.cpp`, `gfx_gl.cpp`, `tools/render_egl.cpp`, and WebGL 2 (incl. experimental sparse scatter, atomic resolve, Pull-Push pyramid, and 5×5 Shepard IDW compute shaders).
- `gpu_tracer.cpp` — GLSL 430 compute path tracer built from `shader_sources.h` (progressive accumulation + experimental `render_frame_sparse()` full-FOV randomized scatter & Pull-Push/Shepard interpolation).
- `cpu_tracer.cpp` — pure-C++ matching tracer (zero OpenGL dependencies) with multi-threaded row stepping, `trace_sparse_frame()` (matching Pull-Push + Shepard IDW), and `inspect_pixel()`.

## Invariants
- Keep `cpu_tracer.cpp` and `tracer.h` free of OpenGL/gfx headers so `tests/test_cpu_tracer.cpp` and headless CPU builds link cleanly.
- Guard NaN/Inf and clamp per-sample radiance to `[0, 20]` before accumulation.
- Any shared GLSL change goes in `shader_sources.h` (keeps GLSL 430, GLSL 330, and WebGL 2 ES 300 es automatically in sync); keep `cpu_tracer.cpp` and `web/src/backend_webgpu.js` matching.
