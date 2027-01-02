# `src/ui/`

DIY immediate-mode UI rendered in a single batched draw call through `gfx_draw_ui()`.

## Files
- `font8x8.h` — `std::array` ASCII 32–126 bitmap glyphs + `constexpr build_font_atlas()` packing a 128×128 alpha atlas with a solid white texel at `(127, 127)` for solid quads.
- `ui.h` / `ui.cpp` — panels, labels (`[[gnu::format(printf, 2, 3)]]`), buttons, checkboxes, float/int sliders, and non-interactive `ui_draw_rect`/`ui_draw_tri`/`ui_draw_line`/`ui_draw_text`/`ui_draw_badge`/`ui_draw_badge_rotated` HUD primitives.
- `nav_overlay.h` / `nav_overlay.cpp` — shared C++23 navigation & hover SSOT (compiled into both desktop and `rt_core.wasm`): TWD97/TM2→WGS84 inverse, cardinal heading/pitch, `NavDemGrid`/`NavGroundSampler`, `RoadLabelIndex` (v2 JSON parser, world-space hover highlight query `query_tile_road_highlight`, `pick_road_at_world_xz`, 3D sign road resolver `find_road_for_sign`), `PlaceIndex` (`RTPL` v1 addresses/POIs/landmarks), O(1) `get_blueprint_building_obb()`, `resolve_hover_pick()`, desktop decal & 3D street-sign updaters, and top-right compass HUD card.

## Dependencies & Callers
- **Depends on:** `src/scene/` (`Scene`, `SceneBlueprint`, `OrbitCamera`), `src/io/deflate.h`, `src/io/ground_gen.h`.
- **Used by:** `src/main.cpp` (desktop UI/overlay/hover), `src/wasm/wasm_api.cpp` (Web SSOT exports), `tests/test_cpu_tracer.cpp`.

## Invariants
- Always store `build_font_atlas()` in a `static constexpr` variable (GCC 11 hangs on 16 KB stack `constexpr` arrays under `-g -fsanitize=address`).
- Check `ui_wants_mouse(ui)` before forwarding mouse input to the orbit camera.
- Dead screen-space label/highlight projectors and `pick_road_at_screen_pos()` were pruned once 3D street signs and BVH raycasts replaced them.
