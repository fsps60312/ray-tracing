#pragma once

#ifdef __wasm__
#error "src/gfx/gl_loader.h is desktop OpenGL-only and must not be included in WebAssembly builds."
#endif

#include "gfx/gl_defs.h"

#ifndef _WIN32
#include <GL/glx.h>
#endif

// All OpenGL 4.3 functions required by gfx_gl.cpp
#define RT_GL_FUNCTIONS(X) \
    RT_GL_COMMON_FUNCS(X) \
    RT_GL_COMPUTE_FUNCS(X) \
    RT_GL_UI_FUNCS(X) \
    RT_GL_TIMER_FUNCS(X)

namespace rt_gl {

#define RT_GL_DECLARE_PFN(ret, name, args) \
    typedef ret (APIENTRY *PFN_##name) args; \
    extern PFN_##name name;

RT_GL_FUNCTIONS(RT_GL_DECLARE_PFN)
#undef RT_GL_DECLARE_PFN

[[nodiscard]] bool load_functions() noexcept;

} // namespace rt_gl
