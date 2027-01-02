# Architecture

A minimal, zero-dependency C++23 path tracer engineered around **1:1 GPU/CPU/Web data parity** so shaders, CPU debugging, headless gallery renders, and the browser preview share identical geometry and math.

## Design Philosophy

This repository pairs **recursive modularization (modularization on every level)** with a strict **Single Source of Truth (SSOT)** — from small pure functions and typed descriptors, through cohesive files and decoupled engine subsystems, up to composable zero-dependency CLI tools and data pipelines (`src/wasm/wasm_api.cpp`, `src/scene/preset_scenes.h`, `src/tracer/shader_sources.h`, `tools/goto_view.py`, `web/src/`). Together, they make arbitrary logic reorganization clean and low-risk when unpredictable feature requests arrive, keeping the codebase permanently **manageable, understandable, portable, scalable, flexible, and sustainable**.

## Module Index

| Path | Responsibility |
| :--- | :--- |
| `src/version.h` | Compile-time SemVer 2.0.0 constants synced from `VERSION` via `tools/bump_version.py`. |
| `src/math/math.h`, `color.h` | `constexpr` `Vec2`/`Vec3`/`Vec4`, `std::numbers::pi_v`, `reflect`/`refract`, PCG hash/RNG, ACES Filmic tonemap + sRGB byte conversion. |
| `src/physics/` | Zero-dep double-precision 6-DOF rigid-body & vehicle dynamics SSOT (`RigidBody3D` w/ Euler gyroscopic coupling, `IWorldCollider3D`/`SceneCollider3D`, 4-phase adaptive `Vehicle3D` with Pacejka combined-slip tires, 4-ch ABS, Ackermann steering & 12-probe hull solver, plus procedural sedan `vehicle_mesh` + mini-BVH). |
| `src/io/` | Zero-dep RFC 1950/1951 DEFLATE (`deflate`), `.png` (`png_loader`), `.obj`/`.mtl` (`obj_loader` with `ObjAssetCache` mesh/material/texture/BLAS/path-key deduplication), `.rtg` on-the-fly vector ground synthesizer (`ground_gen`), `.rtb` prebuilt-SAH-BVH binary (`rtb_loader`, v1–v3), and `.scene` parser (`scene_loader` with recursive `include` and `instance`). |
| `src/scene/bvh.h/.cpp` | 8-bin SAH 2-level BVH builder: static BVH (`max_depth 48`) + per-mesh BLAS + `build_tlas_bvh()` (`max_depth 36`, lockstep reorder, leaf `<= 4`, near-child-first `stack[64]` traversal). |
| `assets/` | Curated portable showcase assets (`crystal_shrine.scene`, `taipei_city.scene`, reusable `props/*.obj`, `.obj`/`.mtl`, `.png`). |
| `tools/taipei/` | Modular zero-dep open-data Taipei City pipeline (WGS84↔TWD97, all 12 districts, ear-clipping, DTM/GeoJSON/OSM loaders). |
| `src/scene/preset_scenes.h`, `scene.h/.cpp` | SSOT preset manifests (`showcase`, `cornell_orbs`), `alignas(16)` GPU structs, atlas packer, and scene registry. |
| `src/platform/platform.h` | OS-agnostic window, input (`Key`/`MouseButton`), timer, and RAII `WindowPtr`. |
| `src/platform/platform_win32.cpp` | Win32 + WGL OpenGL 4.3 Core context (no Visual Studio, links `opengl32`/`gdi32`/`user32`). |
| `src/platform/platform_linux.cpp` | X11 + GLX OpenGL 4.3 Core context. |
| `src/gfx/gl_defs.h`, `gl_loader.h` | Shared GL 3.3–4.3 constants, X-macro function lists, shader/texture helpers, and desktop loader (no GLAD/GLEW). |
| `src/gfx/gfx.h`, `gfx_gl.cpp` | Thin GPU interface (`GpuBuffer`, `GpuTexture`, `GpuProgram`, `std::span`), ACES tonemap blit, UI draw. |
| `src/ui/font8x8.h` | Compile-time `constexpr` 128x128 ASCII 8x8 bitmap font atlas. |
| `src/ui/ui.h/.cpp` | Immediate-mode widgets and non-interactive HUD drawing primitives (`ui_draw_rect`/`tri`/`line`/`text`/`badge`/`badge_rotated`) rendered in a single batched draw call. |
| `src/ui/nav_overlay.h/.cpp` | Shared C++23 navigation & road overlay core (compiled into both desktop and `rt_core.wasm` SSOT): TWD97↔WGS84 inverse, heading/pitch, `NavDemGrid`/`NavGroundSampler`, `RoadLabelIndex` v2 JSON parser/spatial hash, 3D-perspective-tilted label projection, near-plane-clipped road highlight projection, plus desktop compass dial & hover highlight. |
| `src/wasm/wasm_api.cpp` | Thin `wasm32-wasi` C-ABI reactor wrapper exposing loaders, adaptive LOD, BVH/TLAS, ground detail clipmap, `CameraScript`, and `rt_nav_*` overlay core to Web with minimal 3-import WASI surface. |
| `src/tracer/tracer.h`, `shader_sources.h` | `GpuTracer` (Pimpl + RAII), `CpuTracer`, shared `cpu_trace_sample()`, and SSOT GLSL shader library. |
| `src/tracer/gpu_tracer.cpp` | GLSL 430 compute path tracer built from `shader_sources.h` (`std430` SSBO + `image2D` accumulation). |
| `src/tracer/cpu_tracer.cpp` | Pure-C++ matching path tracer with `static constexpr` sRGB LUT, pop-time BVH distance culling, deferred hit interpolation, trig-free Marsaglia RNG, unbiased Russian Roulette, `16×16` tiled CLI stepping & `inspect_pixel()`. |
| `tools/render_cli.cpp`, `render_egl.h/.cpp` | Headless CLI + GPU backend (Linux EGL: GL 4.3 Compute → GL 3.3 FBO; Windows `render_cli.exe`: native Win32 WGL GL 4.3 Core Compute with adaptive pass batching & `-g` VTune symbols). |
| `tools/png_util.py`, `ppm_to_png.py` | Zero-dependency stdlib (`zlib`/`struct`) RGB/RGBA PNG encoder/decoder and PPM → PNG converter. |
| `tools/pack_rtb.cpp`, `compress_rtb.py` | Packs any `.scene`/`.obj` into compact `RTB1` v3 binary (PNG atlas w/ albedo + `map_Ke` emissive maps + zlib-compressed indexed verts + static BVH + BLAS/TLAS + `GpuInstance[]`). |
| `tools/build_web.py` | Bundles `web/src/` + zlib-compressed `build/rt_core.wasm` + presets (`preset_scenes.h`) into self-contained `web/index.html` & `web/blogspot-embed.html`. |
| `tools/bump_version.py` | SemVer 2.0.0 bumper & drift checker (`--check`). |
| `tools/check_docs.py` | Verifies every folder has `README.md` (or `SKILL.md`) and `AGENTS.md` stays <= 4 KB. |
| `web/src/` → `web/index.html` | Modular web sources bundled into single-file WebGPU Compute + Wasm SSOT preview (GitHub Pages & Blogspot embed). |

## Render Dataflow

```mermaid
flowchart LR
    Scene["ScenePreset (src/scene/scene.cpp)"] --> SSBO["std430 SSBO / WGSL Storage (GpuSphere 48B)"]
    Scene --> CPU["cpu_trace_sample() (src/tracer/cpu_tracer.cpp)"]
    SSBO --> GPU["GLSL 430 Compute / WebGPU Compute"]
    GPU --> Accum["RGBA32F Accumulation"]
    CPU --> Accum
    CPU --> Inspect["Shift+LMB Pixel Inspector"]
    CPU --> CLI["tools/render_cli.cpp -> ppm_to_png.py -> render/current-images/*.png"]
    Accum --> Blit["ACES Filmic + Gamma 1/2.2 Blit"]
    UI["DIY UI (src/ui/ui.cpp)"] --> Blit
```

## Shared GPU/CPU/Web Memory Layout

All structs are verified with `static_assert` for `std::is_trivially_copyable_v`, `std::is_standard_layout_v`, `alignof == 16`, and exact byte size:

| Struct | Size | Fields (`vec4` each) |
| :--- | :--- | :--- |
| `GpuSphere` | 48 B | `center_radius` (`xyz`, `r`), `albedo_type` (`rgb`, `MaterialType`), `params` (`roughness`, `ior`, `emission`, `0`) |
| `GpuMaterial` | 64 B | `albedo_type` (`rgb`, `MaterialType`), `params` (`roughness`, `ior`, `emission`, `tex_flags`: `1=albedo, 2=emissive`), `tex_rect` (`u0`, `v0`, `uw`, `vh`), `emissive_rect` (`u0`, `v0`, `uw`, `vh` for `map_Ke`) |
| `GpuTriangle` | 112 B | `v0_u0`, `e1_v0`, `e2_u1`, `n0_v1`, `n1_u2`, `n2_v2`, `mat_pad` (`mat_idx`) |
| `GpuBvhNode` | 32 B | `bmin_left` (`min`, `left_or_offset`), `bmax_count` (`max`, `count; 0=internal`) |
| `GpuInstance` | 32 B | `pos_scale` (`xyz` world pos, `w` uniform scale), `rot_blas` (`cos(yaw)`, `sin(yaw)`, `blas_root`, `mat_override` or `-1`) |
| `GpuCamera` | 64 B | `origin_fov` (`xyz`, `fov_deg`), `forward_aspect` (`xyz`, `w/h`), `right_pad` (`xyz`, `0`), `up_pad` (`xyz`, `0`) |

`MaterialType`: `0 = Diffuse`, `1 = Metal`, `2 = Emissive`, `3 = Dielectric`, `4 = Coat` (Schlick Fresnel clearcoat over diffuse/textured albedo; standard `.mtl` `illum 2` with `max(Ks) > 0.5 && Pm < 0.5`). Scene-level lighting uses `vec4 u_sun_dir_haze` (`xyz` = sun direction, `w` = exponential distance haze density) and `float u_sun_direct` (opt-in 1-shadow-ray NEE direct sunlight; `0.0` preserves bit-exact parity).

## Wasm SSOT Maintainability Principle

When C++ desktop and Web share non-trivial logic — binary/JSON loaders, geometry & LOD generation, BVH/TLAS building, coordinate/projection math, `CameraScript` evaluation, or navigation/road spatial indexing — implement it **once** in C++23 (guarding native-only `<fstream>`/`<thread>`/UI code with `#ifndef __wasm__` so WASI imports stay minimal) and expose a thin C ABI in `src/wasm/wasm_api.cpp`. Keep `web/src/` focused on WebGPU rendering, DOM events, and Canvas2D/SVG presentation so parity bugs and duplicated maintenance cost stay at zero.

## Porting Notes

* **Android:** Add `src/platform/platform_android.cpp` (NDK `android_native_app_glue` + EGL) and compile compute shader with `#version 310 es`.
* **Web (Native C++ / Emscripten):** Add `src/platform/platform_web.cpp` and `src/gfx/gfx_webgpu.cpp` implementing `src/gfx/gfx.h`. (The current `web/index.html` already runs the same `GpuSphere` layout natively via WGSL WebGPU compute + Zig-compiled `wasm32-wasi` C++23 SSOT core with zero Emscripten toolchain required.)
