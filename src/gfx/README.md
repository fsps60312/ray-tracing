# `src/gfx/`

Thin, zero-dependency OpenGL 4.3 backend structured so future backends (e.g., `gfx_webgpu.cpp`) can implement the same interface.

## Files
- `gl_defs.h` — `#ifndef`-guarded GL 3.3–4.3 constants (incl. `GL_R32UI`, `GL_RED_INTEGER`, `GL_TIME_ELAPSED`), portable typedefs, X-macro function lists (`RT_GL_SHADER_FUNCS`, `RT_GL_COMMON_FUNCS`, `RT_GL_COMPUTE_FUNCS`, `RT_GL_FBO_FUNCS`, `RT_GL_UI_FUNCS`, `RT_GL_TIMER_FUNCS`), and `rt::gl_util` shader compile/link/`RGBA8` texture helpers shared with `tools/render_egl.cpp`.
- `gl_loader.h` — desktop X-macro OpenGL 4.3 loader composing `gl_defs.h` lists (no GLAD/GLEW/glext).
- `gfx.h` — desktop-only (`#ifdef __wasm__` `#error`), RAII `GfxPtr`, move-only `GpuHandle` wrappers (`GpuBuffer`, `GpuTexture`, `GpuProgram`), typed dispatch/blit descriptors (`GfxSceneBindings`, `ComputeDispatchDesc`, `SparseScatterDesc`, `SparseReprojectDesc`, `SparseBlitDesc`), and `std::span` backend API.
- `gfx_gl.cpp` — OpenGL 4.3 implementation reusing `rt::gl_util`, shared `bind_scene_and_camera_uniforms()`, and `src/tracer/shader_sources.h` (SSBOs, `RGBA32F`/`RGBA16F`/`R32UI` textures, 3-slot non-blocking `GL_TIME_ELAPSED` query ring, compute dispatches, fused fullscreen `sparse_present` + ACES filmic blit, batched UI draw).

## Invariants
- Always check `wglGetProcAddress` sentinel values (`0, 1, 2, 3, ~0`) via `std::bit_cast<uintptr_t>` and fall back to `GetProcAddress("opengl32.dll")`.
- Bind a VAO (even empty) before `glDrawArrays` in Core Profile; issue `glMemoryBarrier` after `glDispatchCompute`.
- Pass explicit string lengths (`std::string_view`) to `glShaderSource`.
