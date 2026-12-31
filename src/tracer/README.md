# `src/tracer/`

GPU compute path tracer and matching pure-C++ debug path tracer sharing exact scene memory layout, RNG, and shading math.

## Files
- `tracer.h` — `TracerMode`, `TraceSettings`, `PixelInspectResult`, Pimpl `GpuTracer`, `CpuTracer`, and shared `cpu_trace_sample()`.
- `gpu_tracer.cpp` — GLSL 430 compute shader path tracer (`std430` SSBO + `RGBA32F` `image2D` progressive accumulation).
- `cpu_tracer.cpp` — pure-C++ matching tracer (zero OpenGL dependencies) with progressive row stepping and `inspect_pixel()` (`std::optional`).

## Invariants
- Keep `cpu_tracer.cpp` and `tracer.h` free of OpenGL/gfx headers so `tests/test_cpu_tracer.cpp` and headless CPU builds link cleanly.
- Guard NaN/Inf and clamp per-sample radiance to `[0, 20]` before accumulation.
- Any material, camera, or RNG math change must stay synchronized across `gpu_tracer.cpp`, `cpu_tracer.cpp`, `tools/render_cli.cpp`, and `web/index.html`.
