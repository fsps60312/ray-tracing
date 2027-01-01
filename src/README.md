# `src/`

Zero-dependency C++23 source tree for the native desktop path tracer (Windows Win32+WGL and Linux X11+GLX).

## Subdirectories
- [`math/`](math/README.md) — `constexpr` vectors, reflection/refraction, PCG RNG.
- [`physics/`](physics/README.md) — zero-dep double-precision 6-DOF `RigidBody3D`, 4-phase adaptive `Vehicle3D` physics (BMW 330i xDrive / Genesis G70 class), `SceneCollider3D`, and articulated sedan mesh/mini-BVH generator.
- [`io/`](io/README.md) — zero-dep `.png`, `.obj`/`.mtl`, and `.scene` loaders.
- [`scene/`](scene/README.md) — 16-byte aligned GPU/CPU structs, BVH builder, texture atlas, `OrbitCamera`, `ScenePreset` registry.
- [`platform/`](platform/README.md) — OS windowing, input, timing, RAII `WindowPtr`.
- [`gfx/`](gfx/README.md) — minimal OpenGL 4.3 loader + RAII GPU resource wrappers.
- [`ui/`](ui/README.md) — `constexpr` 8x8 bitmap font + single-batch immediate-mode UI.
- [`tracer/`](tracer/README.md) — GLSL 430 compute tracer (`GpuTracer`) + pure-C++ debug tracer (`CpuTracer`).
- [`wasm/`](wasm/README.md) — thin C-ABI reactor wrapper compiling the C++23 core to `wasm32-wasi` WebAssembly (`build/rt_core.wasm`).

## Root Files
- `version.h` — compile-time SemVer 2.0.0 constants synced from `VERSION`.
- `main.cpp` — main loop, camera/UI wiring, live scene/GPU/CPU switching, `Shift+LMB` pixel inspection.
