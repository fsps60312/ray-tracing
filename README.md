# Zero-Dependency DIY C++23 Ray Tracer

A minimal, zero-external-dependency C++23 starter for **GPU path tracing** (OpenGL 4.3 compute shaders + `std430` SSBOs), a matching **CPU debug path tracer** with click-to-inspect pixel debugging, and a **DIY immediate-mode OpenGL UI** with an embedded 8x8 bitmap font.

## Architecture

```text
src/
├── math/math.h               # Vec2/Vec3/Vec4 + deterministic PCG RNG
├── scene/
│   ├── scene.h               # alignas(16) GpuSphere & GpuCamera shared by GPU & CPU
│   └── scene.cpp             # Default Cornell-style showcase scene + OrbitCamera
├── platform/
│   ├── platform.h            # Tiny window/input/clock interface
│   ├── platform_win32.cpp    # DIY Win32 + WGL OpenGL 4.3 Core (no Visual Studio)
│   └── platform_linux.cpp    # DIY X11 + GLX OpenGL 4.3 Core
├── gfx/
│   ├── gl_loader.h           # Minimal OpenGL 4.3 loader (no GLAD/GLEW)
│   ├── gfx.h                 # Thin GPU backend interface (ready for future gfx_webgpu.cpp)
│   └── gfx_gl.cpp            # OpenGL 4.3 implementation (SSBOs, compute, tonemap, UI)
├── ui/
│   ├── font8x8.h             # Embedded 8x8 ASCII bitmap font atlas generator
│   ├── ui.h / ui.cpp         # DIY immediate-mode UI widgets (single batched draw call)
├── tracer/
│   ├── tracer.h              # GpuTracer & CpuTracer interfaces + TraceSettings
│   ├── gpu_tracer.cpp        # GLSL 430 compute shader path tracer
│   └── cpu_tracer.cpp        # Matching CPU debug tracer + inspect_pixel()
└── main.cpp                  # Main loop, camera controls, UI panel
tests/
└── test_cpu_tracer.cpp       # Layout, finiteness, variance, and pixel-inspect checks
```

## Building on Windows (No Visual Studio)

### Option 1: From WSL2 / Linux (using local portable Zig)
```bash
make win
```
Produces a standalone `build/raytracer.exe` linking only `opengl32`, `gdi32`, and `user32`.
If `zig` is placed at `.tools/zig/zig` (or in `PATH`), `make win` detects it automatically. It also falls back to `x86_64-w64-mingw32-g++` or `g++.exe`.

### Option 2: Natively on Windows (w64devkit, MSYS2, or Zig)
```cmd
build_win.bat
```

## Building on Linux & Running Tests

```bash
make test     # Compile and run CPU tracer verification tests (-std=c++23 + strict warnings)
make test-san # Run CPU tracer tests with ASan + UBSan
make linux    # Compile build/raytracer (requires X11 & OpenGL headers/libs)
make clean    # Remove build/
```

## Controls

- **Left-Drag / Right-Drag**: Orbit camera
- **Middle-Drag / Shift+Right-Drag**: Pan camera
- **Mouse Wheel**: Zoom in/out
- **WASD / QE**: Move camera target
- **R**: Reset camera
- **Shift + Left-Click**: Inspect pixel using the CPU debug path tracer (prints ray/hit info to HUD and `stderr`)

## Extending to Android & WebGPU Later

- **Android**: Add `src/platform/platform_android.cpp` (NDK `android_native_app_glue` + EGL) and target OpenGL ES 3.1 compute shaders (`#version 310 es`).
- **Web (WebGPU)**: Add `src/platform/platform_web.cpp` (`<emscripten/html5.h>`) and `src/gfx/gfx_webgpu.cpp` implementing `src/gfx/gfx.h`. The `alignas(16)` `GpuSphere` and `GpuCamera` structs map 1:1 to WGSL `storage` and `uniform` buffers. If WebGPU is unavailable in a browser, you can fall back to `CpuTracer` blitted to a 2D canvas.
