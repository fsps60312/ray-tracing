#include "ui/ui.h"
#include "ui/font8x8.h"
#include "math/math.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace rt {

static uint32_t fnv1a_hash(const char* str) {
    uint32_t h = 2166136261u;
    while (*str) {
        h ^= static_cast<uint8_t>(*str++);
        h *= 16777619u;
    }
    return h;
}

static bool point_in_rect(float px, float py, float x, float y, float w, float h) {
    return px >= x && px <= x + w && py >= y && py <= y + h;
}

static void push_quad(UiContext* ui, float x, float y, float w, float h,
                      float u0, float v0, float u1, float v1,
                      float r, float g, float b, float a) {
    UiVertex v[6] = {
        {x,     y,     u0, v0, r, g, b, a},
        {x + w, y,     u1, v0, r, g, b, a},
        {x + w, y + h, u1, v1, r, g, b, a},
        {x,     y,     u0, v0, r, g, b, a},
        {x + w, y + h, u1, v1, r, g, b, a},
        {x,     y + h, u0, v1, r, g, b, a},
    };
    ui->verts.insert(ui->verts.end(), v, v + 6);
}

static void draw_rect(UiContext* ui, float x, float y, float w, float h,
                      float r, float g, float b, float a) {
    constexpr float kSolidUV = 127.5f / static_cast<float>(kFontAtlasSize);
    push_quad(ui, x, y, w, h, kSolidUV, kSolidUV, kSolidUV, kSolidUV, r, g, b, a);
}

static void draw_text(UiContext* ui, const char* text, float x, float y,
                      float scale, float r, float g, float b, float a = 1.0f) {
    float cx = x;
    float cy = y;
    float glyph_size = 8.0f * scale;
    float inv_atlas = 1.0f / static_cast<float>(kFontAtlasSize);

    for (const char* p = text; *p; ++p) {
        char ch = *p;
        if (ch == '\n') {
            cx = x;
            cy += glyph_size + 4.0f;
            continue;
        }
        int idx = static_cast<int>(ch) - 32;
        if (idx < 0 || idx >= 95) idx = 0;
        if (idx > 0) {
            float gx = static_cast<float>((idx % 16) * 8);
            float gy = static_cast<float>((idx / 16) * 8);
            float u0 = gx * inv_atlas;
            float v0 = gy * inv_atlas;
            float u1 = (gx + 8.0f) * inv_atlas;
            float v1 = (gy + 8.0f) * inv_atlas;
            push_quad(ui, cx, cy, glyph_size, glyph_size, u0, v0, u1, v1, r, g, b, a);
        }
        cx += glyph_size;
    }
}

void ui_init(UiContext* ui, GfxContext* gfx) {
    uint8_t atlas[kFontAtlasSize * kFontAtlasSize];
    build_font_atlas(atlas);
    gfx_init_ui_font(gfx, atlas, kFontAtlasSize, kFontAtlasSize);
    ui->verts.reserve(8192);
    ui->text_scale = 1.5f;
}

void ui_begin(UiContext* ui, const InputState& input) {
    ui->verts.clear();
    ui->panel_rects.clear();
    ui->mouse_x = input.mouse_x;
    ui->mouse_y = input.mouse_y;
    ui->mouse_down = input.mouse_down[0];
    ui->mouse_pressed = input.mouse_pressed[0];
    ui->mouse_released = input.mouse_released[0];
    ui->hot_id = 0;
    ui->in_panel = false;
}

void ui_end(UiContext* ui, GfxContext* gfx, int fb_width, int fb_height) {
    if (ui->mouse_released) {
        ui->active_id = 0;
    }
    bool over_panel = false;
    for (const auto& r : ui->panel_rects) {
        if (point_in_rect(ui->mouse_x, ui->mouse_y, r.x, r.y, r.w, r.h)) {
            over_panel = true;
            break;
        }
    }
    ui->prev_wants_mouse = over_panel || (ui->active_id != 0);
    gfx_draw_ui(gfx, ui->verts.data(), static_cast<int>(ui->verts.size()), fb_width, fb_height);
}

bool ui_wants_mouse(const UiContext* ui) {
    return ui->prev_wants_mouse || ui->active_id != 0;
}

void ui_begin_panel(UiContext* ui, const char* title, float x, float y, float w, float h) {
    ui->panel_x = x;
    ui->panel_y = y;
    ui->panel_w = w;
    ui->cursor_x = x + ui->pad;
    ui->cursor_y = y + ui->pad;
    ui->in_panel = true;
    ui->panel_rects.push_back({x, y, w, h});

    // Panel body
    draw_rect(ui, x, y, w, h, 0.08f, 0.09f, 0.12f, 0.86f);
    // Title bar
    float title_h = 28.0f;
    draw_rect(ui, x, y, w, title_h, 0.16f, 0.21f, 0.30f, 0.96f);
    // Thin border
    draw_rect(ui, x, y, w, 1.0f, 0.35f, 0.45f, 0.62f, 0.8f);
    draw_rect(ui, x, y + h - 1.0f, w, 1.0f, 0.35f, 0.45f, 0.62f, 0.8f);
    draw_rect(ui, x, y, 1.0f, h, 0.35f, 0.45f, 0.62f, 0.8f);
    draw_rect(ui, x + w - 1.0f, y, 1.0f, h, 0.35f, 0.45f, 0.62f, 0.8f);

    draw_text(ui, title, x + ui->pad, y + 8.0f, ui->text_scale, 0.95f, 0.97f, 1.0f);
    ui->cursor_y = y + title_h + ui->pad;
}

void ui_end_panel(UiContext* ui) {
    ui->in_panel = false;
}

void ui_spacer(UiContext* ui, float pixels) {
    ui->cursor_y += pixels;
}

void ui_label(UiContext* ui, const char* text, float r, float g, float b) {
    draw_text(ui, text, ui->cursor_x, ui->cursor_y, ui->text_scale, r, g, b);
    ui->cursor_y += 8.0f * ui->text_scale + 6.0f;
}

void ui_labelf(UiContext* ui, const char* fmt, ...) {
    char buf[256];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    ui_label(ui, buf);
}

bool ui_button(UiContext* ui, const char* label) {
    uint32_t id = fnv1a_hash(label);
    float x = ui->cursor_x;
    float y = ui->cursor_y;
    float w = ui->panel_w - ui->pad * 2.0f;
    float h = 24.0f;

    bool hovered = point_in_rect(ui->mouse_x, ui->mouse_y, x, y, w, h);
    if (hovered) {
        ui->hot_id = id;
        if (ui->mouse_pressed && ui->active_id == 0) {
            ui->active_id = id;
        }
    }

    bool clicked = false;
    if (ui->active_id == id && ui->mouse_released && hovered) {
        clicked = true;
    }

    float br = 0.19f, bg = 0.25f, bb = 0.35f;
    if (ui->active_id == id) {
        br = 0.14f; bg = 0.42f; bb = 0.68f;
    } else if (hovered) {
        br = 0.25f; bg = 0.34f; bb = 0.48f;
    }

    draw_rect(ui, x, y, w, h, br, bg, bb, 0.95f);
    draw_rect(ui, x, y, w, 1.0f, 0.42f, 0.55f, 0.72f, 0.6f);

    float text_w = static_cast<float>(std::strlen(label)) * 8.0f * ui->text_scale;
    float tx = x + (w - text_w) * 0.5f;
    float ty = y + (h - 8.0f * ui->text_scale) * 0.5f;
    draw_text(ui, label, tx, ty, ui->text_scale, 0.96f, 0.98f, 1.0f);

    ui->cursor_y += h + 6.0f;
    return clicked;
}

bool ui_checkbox(UiContext* ui, const char* label, bool* value) {
    uint32_t id = fnv1a_hash(label);
    float x = ui->cursor_x;
    float y = ui->cursor_y;
    float box = 16.0f;
    float w = ui->panel_w - ui->pad * 2.0f;
    float h = 20.0f;

    bool hovered = point_in_rect(ui->mouse_x, ui->mouse_y, x, y, w, h);
    if (hovered) {
        ui->hot_id = id;
        if (ui->mouse_pressed && ui->active_id == 0) {
            ui->active_id = id;
        }
    }

    bool changed = false;
    if (ui->active_id == id && ui->mouse_released && hovered) {
        *value = !(*value);
        changed = true;
    }

    draw_rect(ui, x, y + 2.0f, box, box,
              hovered ? 0.28f : 0.18f, hovered ? 0.34f : 0.22f, hovered ? 0.44f : 0.29f, 0.95f);
    if (*value) {
        draw_rect(ui, x + 3.0f, y + 5.0f, box - 6.0f, box - 6.0f, 0.32f, 0.78f, 0.52f, 1.0f);
    }

    draw_text(ui, label, x + box + 8.0f, y + 4.0f, ui->text_scale, 0.92f, 0.94f, 0.97f);
    ui->cursor_y += h + 5.0f;
    return changed;
}

bool ui_slider_float(UiContext* ui, const char* label, float* value, float min_v, float max_v) {
    uint32_t id = fnv1a_hash(label);
    float x = ui->cursor_x;
    float y = ui->cursor_y;
    float w = ui->panel_w - ui->pad * 2.0f;

    char text[128];
    std::snprintf(text, sizeof(text), "%s: %.2f", label, *value);
    draw_text(ui, text, x, y, ui->text_scale, 0.88f, 0.91f, 0.96f);

    float track_y = y + 8.0f * ui->text_scale + 4.0f;
    float track_h = 12.0f;

    bool hovered = point_in_rect(ui->mouse_x, ui->mouse_y, x, track_y - 3.0f, w, track_h + 6.0f);
    if (hovered) {
        ui->hot_id = id;
        if (ui->mouse_pressed && ui->active_id == 0) {
            ui->active_id = id;
        }
    }

    bool changed = false;
    if (ui->active_id == id && ui->mouse_down) {
        float t = clampf((ui->mouse_x - x) / w, 0.0f, 1.0f);
        float new_v = lerpf(min_v, max_v, t);
        if (new_v != *value) {
            *value = new_v;
            changed = true;
        }
    }

    float norm = (max_v > min_v) ? clampf((*value - min_v) / (max_v - min_v), 0.0f, 1.0f) : 0.0f;
    draw_rect(ui, x, track_y, w, track_h, 0.16f, 0.18f, 0.24f, 0.95f);
    draw_rect(ui, x, track_y, w * norm, track_h, 0.26f, 0.56f, 0.86f, 0.95f);

    float knob_x = x + w * norm - 3.0f;
    draw_rect(ui, knob_x, track_y - 2.0f, 6.0f, track_h + 4.0f, 0.92f, 0.95f, 1.0f, 1.0f);

    ui->cursor_y = track_y + track_h + 8.0f;
    return changed;
}

bool ui_slider_int(UiContext* ui, const char* label, int* value, int min_v, int max_v) {
    uint32_t id = fnv1a_hash(label);
    float x = ui->cursor_x;
    float y = ui->cursor_y;
    float w = ui->panel_w - ui->pad * 2.0f;

    char text[128];
    std::snprintf(text, sizeof(text), "%s: %d", label, *value);
    draw_text(ui, text, x, y, ui->text_scale, 0.88f, 0.91f, 0.96f);

    float track_y = y + 8.0f * ui->text_scale + 4.0f;
    float track_h = 12.0f;

    bool hovered = point_in_rect(ui->mouse_x, ui->mouse_y, x, track_y - 3.0f, w, track_h + 6.0f);
    if (hovered) {
        ui->hot_id = id;
        if (ui->mouse_pressed && ui->active_id == 0) {
            ui->active_id = id;
        }
    }

    bool changed = false;
    if (ui->active_id == id && ui->mouse_down) {
        float t = clampf((ui->mouse_x - x) / w, 0.0f, 1.0f);
        int new_v = min_v + static_cast<int>(t * static_cast<float>(max_v - min_v) + 0.5f);
        new_v = clampi(new_v, min_v, max_v);
        if (new_v != *value) {
            *value = new_v;
            changed = true;
        }
    }

    float norm = (max_v > min_v) ? clampf(static_cast<float>(*value - min_v) / static_cast<float>(max_v - min_v), 0.0f, 1.0f) : 0.0f;
    draw_rect(ui, x, track_y, w, track_h, 0.16f, 0.18f, 0.24f, 0.95f);
    draw_rect(ui, x, track_y, w * norm, track_h, 0.26f, 0.56f, 0.86f, 0.95f);

    float knob_x = x + w * norm - 3.0f;
    draw_rect(ui, knob_x, track_y - 2.0f, 6.0f, track_h + 4.0f, 0.92f, 0.95f, 1.0f, 1.0f);

    ui->cursor_y = track_y + track_h + 8.0f;
    return changed;
}

} // namespace rt
