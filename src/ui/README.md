# `src/ui/`

DIY immediate-mode UI rendered in a single batched draw call through `gfx_draw_ui()`.

## Files
- `font8x8.h` — `std::array` ASCII 32–126 bitmap glyphs + `constexpr build_font_atlas()` packing a 128×128 alpha atlas with a solid white texel at `(127, 127)` for solid quads (used for pure-ASCII left-panel controls).
- `embedded_cjk_ttf.h` — auto-generated zlib-compressed TrueType subset (`tools/build_cjk_font.py`, ~201 KB zlib, 2,113 codepoints: DejaVu Sans ASCII/punctuation + Droid Sans Fallback Traditional Chinese/CJK/Kana/fullwidth, UPEM=256).
- `ttf_font.h` / `ttf_font.cpp` — zero-dependency C++23 TrueType SFNT parser (`cmap` format 4/12, 16/32-bit `loca`, simple & recursive compound `glyf`), UTF-8 decoder/truncator, and 4×-supersampled scanline anti-aliased rasterizer (never compiled into `rt_core.wasm`).
- `ui.h` / `ui.cpp` — panels, labels (`[[gnu::format(printf, 2, 3)]]`), buttons, checkboxes, float/int sliders, dynamic 1024×1024 R8 glyph shelf cache (ASCII 8×8 padded cells + on-demand TTF CJK glyphs), and non-interactive `ui_draw_rect`/`ui_draw_tri`/`ui_draw_line`/`ui_draw_text`/`ui_measure_text`/`ui_draw_badge`/`ui_draw_badge_rotated` HUD primitives.
- `nav_overlay.h` / `nav_overlay.cpp` — shared C++23 navigation & hover SSOT (compiled into both desktop and `rt_core.wasm`): TWD97/TM2→WGS84 inverse, cardinal heading/pitch, `NavDemGrid`/`NavGroundSampler`, `RoadLabelIndex` (v2 JSON parser, world-space hover highlight query `query_tile_road_highlight`, `pick_road_at_world_xz`, 3D sign road resolver `find_road_for_sign`), `PlaceIndex` (`RTPL` v1 addresses/POIs/landmarks), O(1) `get_blueprint_building_obb()`, `resolve_hover_pick()`, desktop decal & unified cross-platform TTF 3D street-sign updaters, and top-right UTF-8 compass HUD card.

## Dependencies & Callers
- **Depends on:** `src/scene/` (`Scene`, `SceneBlueprint`, `OrbitCamera`), `src/io/deflate.h`, `src/io/ground_gen.h`.
- **Used by:** `src/main.cpp` (desktop UI/overlay/hover), `src/wasm/wasm_api.cpp` (Web SSOT exports), `tests/test_cpu_tracer.cpp`.

## Invariants
- Always store large `constexpr` arrays at namespace scope or `static constexpr` (GCC 11 hangs on 16 KB stack `constexpr` arrays under `-g -fsanitize=address`).
- `embedded_cjk_ttf.h` / `ttf_font.cpp` are guarded out of `WASM_SRCS` so `rt_core.wasm` and `web/index.html` incur 0 B overhead.
- Check `ui_wants_mouse(ui)` before forwarding mouse input to the orbit camera.
- Dead GDI/ASCII sign rasterizers and screen-space label/highlight projectors were pruned once `TtfFont::shared_cjk()`, 3D street signs, and BVH raycasts replaced them.
