# `tests/`

Standalone unit and compile-time verification tests (zero OpenGL/X11/Win32 dependencies).

## Files
- `test_cpu_tracer.cpp` — compile-time `static_assert` checks (`GpuSphere`/`GpuCamera` layout, `constexpr` math, `static constexpr` font atlas) plus runtime finiteness, luminance variance, and `inspect_pixel()` tests.

## Running
```bash
make test       # optimized C++23 build + run
make test-san   # ASan + UBSan build + run
```
