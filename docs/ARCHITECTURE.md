# Architecture

A minimal, zero-dependency C++23 path tracer engineered around **1:1 GPU/CPU/Web data parity** so shaders, CPU debugging, headless gallery renders, and the browser preview share identical geometry and math.

## Module Index

| Path | Responsibility |
| :--- | :--- |
| `src/version.h` | Compile-time SemVer 2.0.0 constants synced from `VERSION` via `tools/bump_version.py`. |
| `src/math/math.h` | `constexpr` `Vec2`/`Vec3`/`Vec4`, `std::numbers::pi_v`, `reflect`/`refract`, PCG hash/RNG. |
| `src/scene/scene.h/.cpp` | `alignas(16)` `GpuSphere` (48 B), `GpuCamera` (64 B), `OrbitCamera`, and `ScenePreset` registry. |
| `src/platform/platform.h` | OS-agnostic window, input (`Key`/`MouseButton`), timer, and RAII `WindowPtr`. |
| `src/platform/platform_win32.cpp` | Win32 + WGL OpenGL 4.3 Core context (no Visual Studio, links `opengl32`/`gdi32`/`user32`). |
| `src/platform/platform_linux.cpp` | X11 + GLX OpenGL 4.3 Core context. |
| `src/gfx/gl_loader.h` | Minimal OpenGL 4.3 function loader (no GLAD/GLEW). |
| `src/gfx/gfx.h/.cpp` (`gfx_gl.cpp`) | Thin GPU interface (`GpuBuffer`, `GpuTexture`, `GpuProgram`, `std::span`), ACES tonemap blit, UI draw. |
| `src/ui/font8x8.h` | Compile-time `constexpr` 128x128 ASCII 8x8 bitmap font atlas. |
| `src/ui/ui.h/.cpp` | Immediate-mode widgets rendered in a single batched draw call. |
| `src/tracer/tracer.h` | `GpuTracer` (Pimpl + RAII), `CpuTracer`, shared `cpu_trace_sample()`. |
| `src/tracer/gpu_tracer.cpp` | GLSL 430 compute shader path tracer (`std430` SSBO + `image2D` accumulation). |
| `src/tracer/cpu_tracer.cpp` | Pure-C++ matching path tracer with progressive row stepping & `inspect_pixel()`. |
| `tools/render_cli.cpp` | Headless renderer with auto GPU acceleration (EGL GL 4.3 Compute → GL 3.3+ Fragment FBO → CPU fallback; `--backend auto\|gpu\|cpu`). |
| `tools/ppm_to_png.py` | Zero-dependency stdlib (`zlib`/`struct`) PPM → PNG converter. |
| `tools/build_web.py` | Extracts & validates `web/blogspot-embed.html` from `web/index.html`. |
| `tools/bump_version.py` | SemVer 2.0.0 bumper & drift checker (`--check`). |
| `tools/check_docs.py` | Verifies every folder has `README.md` (or `SKILL.md`) and `AGENTS.md` stays <= 4 KB. |
| `web/index.html` | Single-file WebGPU compute + WebGL 2 fallback interactive preview (GitHub Pages). |

## Render Dataflow

```mermaid
flowchart LR
    Scene["ScenePreset (src/scene/scene.cpp)"] --> SSBO["std430 SSBO / WGSL Storage (GpuSphere 48B)"]
    Scene --> CPU["cpu_trace_sample() (src/tracer/cpu_tracer.cpp)"]
    SSBO --> GPU["GLSL 430 Compute / WebGPU Compute"]
    GPU --> Accum["RGBA32F Accumulation"]
    CPU --> Accum
    CPU --> Inspect["Shift+LMB Pixel Inspector"]
    CPU --> CLI["tools/render_cli.cpp -> ppm_to_png.py -> docs/renders/*.png"]
    Accum --> Blit["ACES Filmic + Gamma 1/2.2 Blit"]
    UI["DIY UI (src/ui/ui.cpp)"] --> Blit
```

## Shared GPU/CPU/Web Memory Layout

All structs are verified with `static_assert` for `std::is_trivially_copyable_v`, `std::is_standard_layout_v`, `alignof == 16`, and exact byte size:

| Struct | Size | Fields (`vec4` each) |
| :--- | :--- | :--- |
| `GpuSphere` | 48 B | `center_radius` (`xyz`, `r`), `albedo_type` (`rgb`, `MaterialType`), `params` (`roughness`, `ior`, `emission`, `0`) |
| `GpuCamera` | 64 B | `origin_fov` (`xyz`, `fov_deg`), `forward_aspect` (`xyz`, `w/h`), `right_pad` (`xyz`, `0`), `up_pad` (`xyz`, `0`) |

`MaterialType`: `0 = Diffuse`, `1 = Metal`, `2 = Emissive`, `3 = Dielectric`.

## Porting Notes

* **Android:** Add `src/platform/platform_android.cpp` (NDK `android_native_app_glue` + EGL) and compile compute shader with `#version 310 es`.
* **Web (Native C++ / Emscripten):** Add `src/platform/platform_web.cpp` and `src/gfx/gfx_webgpu.cpp` implementing `src/gfx/gfx.h`. (The current `web/index.html` already runs the same `GpuSphere` layout natively via WGSL compute + WebGL 2 fallback with zero Emscripten toolchain required.)
