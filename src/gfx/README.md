# `src/gfx/`

Thin, zero-dependency OpenGL 4.3 backend structured so future backends (e.g., `gfx_webgpu.cpp`) can implement the same interface.

## Files
- `gl_loader.h` — minimal X-macro OpenGL 4.3 loader with `#ifndef`-guarded constants (no GLAD/GLEW/glext).
- `gfx.h` — RAII `GfxPtr`, move-only `GpuHandle` wrappers (`GpuBuffer`, `GpuTexture`, `GpuProgram`), and `std::span` backend API.
- `gfx_gl.cpp` — OpenGL 4.3 implementation (SSBOs, `RGBA32F` textures, compute dispatch, ACES filmic + gamma `1/2.2` blit, batched UI draw).

## Invariants
- Always check `wglGetProcAddress` sentinel values (`0, 1, 2, 3, ~0`) via `std::bit_cast<uintptr_t>` and fall back to `GetProcAddress("opengl32.dll")`.
- Bind a VAO (even empty) before `glDrawArrays` in Core Profile; issue `glMemoryBarrier` after `glDispatchCompute`.
- Pass explicit string lengths (`std::string_view`) to `glShaderSource`.
