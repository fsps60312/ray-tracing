#pragma once

#ifdef __wasm__
#error "src/ui/ui.h is desktop OpenGL UI-only and must not be included in WebAssembly builds."
#endif

#include "gfx/gfx.h"
#include "platform/platform.h"

#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rt {

struct UiRect {
    float x, y, w, h;
};

struct UiCachedGlyph {
    float u0 = 0.0f, v0 = 0.0f, u1 = 0.0f, v1 = 0.0f;
    float w = 0.0f, h = 0.0f;
    float bearing_x = 0.0f, bearing_y = 0.0f;
    float advance = 0.0f;
    bool has_bitmap = false;
};

struct UiGlyphUpload {
    int x = 0, y = 0, w = 0, h = 0;
    std::vector<uint8_t> alpha;
};

// Encapsulated dynamic 1024x1024 R8 glyph shelf cache (ASCII 8x8 at y<64; UTF-8 CJK at y>=80).
// Why: Keeps shelf cursor & pending GPU upload invariants uncorruptible by external callers.
// Depends on: TtfFont::shared_cjk() (src/ui/ttf_font.h), gfx_update_ui_font_region (src/gfx/gfx.h).
// Used by: src/ui/ui.cpp (ui_init, draw_text_utf8, ui_end).
class UiGlyphAtlas {
public:
    UiGlyphAtlas() = default;
    UiGlyphAtlas(const UiGlyphAtlas&) = delete;
    UiGlyphAtlas& operator=(const UiGlyphAtlas&) = delete;

    void reset(GfxContext& gfx);
    [[nodiscard]] const UiCachedGlyph& get_or_cache(uint32_t cp, int px_h);
    void flush_to_gpu(GfxContext& gfx);

private:
    std::unordered_map<uint64_t, UiCachedGlyph> cache_;
    std::vector<UiGlyphUpload> pending_;
    int shelf_x_ = 2;
    int shelf_y_ = 80;
    int shelf_row_h_ = 0;
    bool reset_pending_ = false;
};

struct UiContext {
    UiContext() = default;
    UiContext(const UiContext&) = delete;
    UiContext& operator=(const UiContext&) = delete;

    std::vector<UiVertex> verts;
    std::vector<UiRect> panel_rects;
    UiGlyphAtlas glyph_atlas;

    float mouse_x = 0.0f;
    float mouse_y = 0.0f;
    bool mouse_down = false;
    bool mouse_pressed = false;
    bool mouse_released = false;

    uint32_t hot_id = 0;
    uint32_t active_id = 0;

    float panel_x = 0.0f;
    float panel_y = 0.0f;
    float panel_w = 0.0f;
    float cursor_x = 0.0f;
    float cursor_y = 0.0f;
    float text_scale = 1.5f;
    float pad = 10.0f;
    bool in_panel = false;
    bool prev_wants_mouse = false;
};

void ui_init(UiContext& ui, GfxContext& gfx);
void ui_begin(UiContext& ui, const InputState& input);
void ui_end(UiContext& ui, GfxContext& gfx, int fb_width, int fb_height);
[[nodiscard]] bool ui_wants_mouse(const UiContext& ui) noexcept;

void ui_begin_panel(UiContext& ui, std::string_view title, float x, float y, float w, float h);
void ui_end_panel(UiContext& ui) noexcept;
void ui_spacer(UiContext& ui, float pixels) noexcept;
void ui_label(UiContext& ui, std::string_view text, float r = 0.90f, float g = 0.92f, float b = 0.95f);
[[gnu::format(printf, 2, 3)]] void ui_labelf(UiContext& ui, const char* fmt, ...);
// Typed click result for a two-button row inside a UI panel.
// Why: Eliminates ambiguous bool out-params / positional magic ints for paired navigation controls.
// Depends on: UiContext (src/ui/ui.h).
// Used by: src/main.cpp (Official Angles & Motions page prev/next controls).
struct UiButtonPairResult {
    bool left = false;
    bool right = false;
};

[[nodiscard]] bool ui_button(UiContext& ui, std::string_view label);
[[nodiscard]] UiButtonPairResult ui_button_pair(UiContext& ui, std::string_view left_label, std::string_view right_label);
bool ui_checkbox(UiContext& ui, std::string_view label, bool& value);
bool ui_slider_float(UiContext& ui, std::string_view label, float& value, float min_v, float max_v);
bool ui_slider_int(UiContext& ui, std::string_view label, int& value, int min_v, int max_v);

// Non-interactive HUD drawing primitives (do not block viewport mouse input)
void ui_draw_rect(UiContext& ui, float x, float y, float w, float h,
                  float r, float g, float b, float a);
void ui_draw_tri(UiContext& ui, float x0, float y0, float x1, float y1, float x2, float y2,
                 float r, float g, float b, float a);
void ui_draw_line(UiContext& ui, float x0, float y0, float x1, float y1, float thickness,
                  float r, float g, float b, float a);
void ui_draw_text(UiContext& ui, std::string_view text, float x, float y,
                  float scale, float r, float g, float b, float a = 1.0f);
[[nodiscard]] float ui_measure_text(std::string_view text, float scale);
void ui_draw_badge(UiContext& ui, float cx, float bottom_y, std::string_view text, float scale = 1.25f);
void ui_draw_badge_rotated(UiContext& ui, float cx, float cy, std::string_view text,
                           float angle_rad, float scale = 1.25f, bool highlighted = false);

} // namespace rt
