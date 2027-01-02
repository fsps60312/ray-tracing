# `src/platform/`

Tiny OS abstraction for creating an OpenGL 4.3 Core window, polling keyboard/mouse/resize events, swapping buffers, VSync, and monotonic timing.

## Files
- `log.h` — Header-only zero-dependency file + stderr logger (`log_init`, `log_info`/`warn`/`error`, `log_fmt`, `log_recent_errors`, fallback to temp dir when cwd is read-only).
- `platform.h` — `enum class Key` (WASD/QE, Arrows, `+`/`-`, `N`, `M`, `R`, `Space`, `Shift`, `Escape`), `enum class MouseButton`, `InputState` (`std::array` + `scroll_x`/`scroll_y` + `pointer_is_touch`/`touch_active`/`touch_suppress_single`/`touch_entered_multi` + 2-finger `touch_pan`/`touch_pinch_px`/`touch_rotate_rad`), and RAII `WindowPtr` (out-of-line deleter).
- `touch_gesture.h` — SSOT pure-C++23 `TwoFingerTracker` recognizing 2-finger pan, lossless pixel-delta pinch, dead-zone-filtered twist rotation (`kTwoFingerTwistDeadzoneRad = 0.22`) for movement & official-motion speed dials, and the 1F→2F pre-rotation reset + suppress-single-until-all-up latch across Win32 and Linux.
- `platform_win32.cpp` — Win32 + WGL backend (dummy-context extension load, `WM_MOUSEHWHEEL`, dynamic `GetPointerType` `WM_POINTER*` multi-touch feeding `TwoFingerTracker`, manual WGL ARB constants, no Visual Studio).
- `platform_linux.cpp` — X11 + GLX backend (buttons 6/7 horizontal scroll, optional `dlopen("libXi.so.6")` XInput2 multi-touch feeding `TwoFingerTracker`, `RT_PFNGLX*` typedefs avoid colliding with Mesa `<GL/glxext.h>`).

## Invariants
- Ignore `0x0` minimized resize events before recreating GPU textures.
- Convert `std::string_view` to `std::string` at C-API boundaries (Win32/X11 require null termination).
- Cast `WM_MOUSEMOVE` coordinates via `(int)(short)` to preserve negative coordinates when dragging outside the window.
- On Win32, handle **all** `PT_TOUCH` `WM_POINTERDOWN`/`UPDATE`/`UP`/`LEAVE`/`CAPTURECHANGED` messages directly (`return 0`); never mix `DefWindowProcA` legacy mouse/gesture promotion with `return 0`, or Windows can drop `WM_POINTERUP` and leave fingers stuck in `TwoFingerTracker`.
