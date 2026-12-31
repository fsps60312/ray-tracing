# `src/ui/`

DIY immediate-mode UI rendered in a single batched draw call through `gfx_draw_ui()`.

## Files
- `font8x8.h` — `std::array` ASCII 32–126 bitmap glyphs + `constexpr build_font_atlas()` packing a 128×128 alpha atlas with a solid white texel at `(127, 127)` for solid quads.
- `ui.h` / `ui.cpp` — panels, labels (`[[gnu::format(printf, 2, 3)]]`), buttons, checkboxes, and float/int sliders using `std::string_view` and non-null references.

## Invariants
- Always store `build_font_atlas()` in a `static constexpr` variable (GCC 11 hangs on 16 KB stack `constexpr` arrays under `-g -fsanitize=address`).
- Check `ui_wants_mouse(ui)` before forwarding mouse input to the orbit camera.
