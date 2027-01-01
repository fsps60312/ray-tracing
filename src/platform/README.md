# `src/platform/`

Tiny OS abstraction for creating an OpenGL 4.3 Core window, polling keyboard/mouse/resize events, swapping buffers, VSync, and monotonic timing.

## Files
- `log.h` — Header-only zero-dependency file + stderr logger (`log_init`, `log_info`/`warn`/`error`, `log_fmt`, `log_recent_errors`, fallback to temp dir when cwd is read-only).
- `platform.h` — `enum class Key` (WASD/QE, Arrows, `+`/`-`, `N`, `M`, `R`, `Space`, `Shift`, `Escape`), `enum class MouseButton`, `InputState` (`std::array` + `scroll_x`/`scroll_y`), and RAII `WindowPtr` (out-of-line deleter).
- `platform_win32.cpp` — Win32 + WGL backend (dummy-context extension load, `WM_MOUSEHWHEEL` horizontal touchpad scroll, manual WGL ARB constants, no Visual Studio).
- `platform_linux.cpp` — X11 + GLX backend (buttons 6/7 horizontal scroll, `RT_PFNGLX*` typedefs avoid colliding with Mesa `<GL/glxext.h>`).

## Invariants
- Ignore `0x0` minimized resize events before recreating GPU textures.
- Convert `std::string_view` to `std::string` at C-API boundaries (Win32/X11 require null termination).
- Cast `WM_MOUSEMOVE` coordinates via `(int)(short)` to preserve negative coordinates when dragging outside the window.
