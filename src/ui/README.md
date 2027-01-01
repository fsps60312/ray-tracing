# `src/ui/`

DIY immediate-mode UI rendered in a single batched draw call through `gfx_draw_ui()`.

## Files
- `font8x8.h` — `std::array` ASCII 32–126 bitmap glyphs + `constexpr build_font_atlas()` packing a 128×128 alpha atlas with a solid white texel at `(127, 127)` for solid quads.
- `ui.h` / `ui.cpp` — panels, labels (`[[gnu::format(printf, 2, 3)]]`), buttons, checkboxes, float/int sliders, and non-interactive `ui_draw_rect`/`ui_draw_tri`/`ui_draw_line`/`ui_draw_text`/`ui_draw_badge`/`ui_draw_badge_rotated` HUD primitives.
- `nav_overlay.h` / `nav_overlay.cpp` — shared C++23 navigation core (compiled into both desktop and `rt_core.wasm` SSOT): exact TWD97/TM2→WGS84 GPS inverse, cardinal heading/pitch, `NavDemGrid`/`NavGroundSampler`, `RoadLabelIndex` v2 JSON parser & spatial hash (per-anchor unit tangents + RDP centerlines, ASCII-only desktop mode or full UTF-8 Web mode, 19-road offline fallback), 3D-perspective-tilted label projection, near-plane-clipped road highlight projection, plus the desktop top-right vector compass dial HUD card and hover-to-highlight road badges.

## Invariants
- Always store `build_font_atlas()` in a `static constexpr` variable (GCC 11 hangs on 16 KB stack `constexpr` arrays under `-g -fsanitize=address`).
- Check `ui_wants_mouse(ui)` before forwarding mouse input to the orbit camera.
