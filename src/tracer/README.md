# `src/tracer/`

GPU compute path tracer and matching pure-C++ debug path tracer sharing exact scene memory layout, RNG, and shading math.

## Files
- `tracer.h` — `TracerMode`, `TraceSettings`, `PixelInspectResult`, Pimpl `GpuTracer`, `CpuTracer`, and shared `cpu_trace_sample()`.
- `shader_sources.h` — Single Source of Truth for GLSL shaders across `gpu_tracer.cpp`, `gfx_gl.cpp`, `tools/render_egl.cpp`, and WebGL 2 (`tools/build_web.py` extracts `RT_GLSL_BEGIN`/`END` blocks).
- `gpu_tracer.cpp` — GLSL 430 compute path tracer built from `shader_sources.h` (`std430` SSBO + `RGBA32F` `image2D` progressive accumulation).
- `cpu_tracer.cpp` — pure-C++ matching tracer (zero OpenGL dependencies) with multi-threaded row stepping (`std::thread` + `std::atomic<int>`) and `inspect_pixel()` (`std::optional`).

## Invariants
- Keep `cpu_tracer.cpp` and `tracer.h` free of OpenGL/gfx headers so `tests/test_cpu_tracer.cpp` and headless CPU builds link cleanly.
- Guard NaN/Inf and clamp per-sample radiance to `[0, 20]` before accumulation.
- Any shared GLSL change goes in `shader_sources.h` (keeps GLSL 430, GLSL 330, and WebGL 2 ES 300 es automatically in sync); keep `cpu_tracer.cpp` and `web/src/backend_webgpu.js` matching.
