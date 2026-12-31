# Workspace Guide (`ray-tracing`)

Zero-dependency **C++23** GPU/CPU path tracer (OpenGL 4.3 compute + pure-C++ debug tracer + DIY immediate-mode UI + WebGPU/WebGL 2 preview).

## Key Paths
- `VERSION` / `src/version.h` / `CHANGELOG.md` — SemVer 2.0.0 single source of truth (`tools/bump_version.py`).
- `src/math/math.h` — `constexpr` vectors, `reflect`/`refract`, PCG RNG.
- `src/scene/scene.h/.cpp` — `GpuSphere` (48 B), `GpuCamera` (64 B), `ScenePreset` registry.
- `src/platform/` — Win32+WGL and Linux X11+GLX backends (`WindowPtr`).
- `src/gfx/` — OpenGL 4.3 loader + RAII `GpuBuffer`/`GpuTexture`/`GpuProgram` (`std::span`).
- `src/ui/` — `constexpr` 8x8 bitmap atlas + single-batch immediate-mode UI.
- `src/tracer/` — `GpuTracer` (Pimpl, GLSL 430 compute) + `CpuTracer` + `cpu_trace_sample()`.
- `tools/` — `render_cli.cpp` (auto EGL GPU→CPU), `ppm_to_png.py`, `build_web.py`, `bump_version.py`.
- `web/` — `index.html` (GitHub Pages) and generated `blogspot-embed.html` (scoped `.rt-app` CSS).
- `docs/` — `ARCHITECTURE.md`, `GALLERY.md`, `renders/*.png`.

## One-Line Verification
```bash
make check   # version sync + test + test-san + linux + win + web
```

## Environment & Compiler Constraints (WSL2)
- **GCC 11.4.0 (`g++`):** supports `-std=c++23` with `<span>`, `<numbers>`, `<bit>`, `<concepts>`, `<optional>`, `<array>`, `std::to_underlying`. Do **not** use `<expected>`, `<format>`, or `<print>`.
- **Large `constexpr` arrays:** mark `static constexpr` (stack `constexpr` 16 KB arrays hang GCC 11 DWARF+ASan).
- **Zig Clang 22 (`make win`):** lives at `/tmp/zig/zig` (ephemeral across WSL restarts; never extract onto `/mnt/c` 9p — it stalls). Use `ZIG_GLOBAL_CACHE_DIR=/tmp/zig-cache ZIG_LOCAL_CACHE_DIR=/tmp/zig-local-cache`.
- **Sandbox:** `.git/` writes and SSH/network commands require elevated execution outside the sandbox.

## Invariants
- **No external dependencies** in C++, Python tools (stdlib only), or `web/` (no CDN).
- **1:1 struct layout:** `GpuSphere` (48 B, `alignas(16)`) and `GpuCamera` (64 B, `alignas(16)`) must match across `src/scene/scene.h`, `src/tracer/gpu_tracer.cpp`, `src/tracer/cpu_tracer.cpp`, and `web/index.html`.
- **Y-axis parity:** GL/CPU origin is bottom-left (`py=0` bottom). `tools/render_cli.cpp` flips rows top-down for PPM; WebGPU flips `uv.y = 1.0 - ...`.
- **Blogspot safety:** Keep all CSS inside `<!-- RT_EMBED_START -->`..`<!-- RT_EMBED_END -->` scoped under `.rt-app`.
- **New features:** Add a showcase scene + PNG render (`make render-examples`), update `docs/GALLERY.md`, `CHANGELOG.md`, and run `make check`.

## Project Skills (load on demand)
- `build-and-verify` — full check, Windows PE/ELF checks, recovering `/tmp/zig`.
- `add-render-scene` — adding a preset to C++ & Web, rendering & inspecting PNG, updating gallery.
- `release-version` — SemVer 2.0.0 bump, changelog, gallery, verification, and git tagging.
