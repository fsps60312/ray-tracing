#include "ui/ui.h"
#include "math/math.h"
#include "ui/font8x8.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <span>
#include <string>

namespace rt {

[[nodiscard]] static constexpr uint32_t fnv1a_hash(std::string_view str) noexcept {
    uint32_t h = 2166136261u;
    for (const char ch : str) {
        h ^= static_cast<uint8_t>(ch);
        h *= 16777619u;
    }
    return h;
}

[[nodiscard]] static constexpr bool point_in_rect(float px, float py, float x, float y, float w, float h) noexcept {
    return px >= x && px <= x + w && py >= y && py <= y + h;
}

static void push_quad(UiContext& ui, float x, float y, float w, float h,
                      float u0, float v0, float u1, float v1,
                      float r, float g, float b, float a) {
    const std::array<UiVertex, 6> v = {{
        {x,     y,     u0, v0, r, g, b, a},
        {x + w, y,     u1, v0, r, g, b, a},
        {x + w, y + h, u1, v1, r, g, b, a},
        {x,     y,     u0, v0, r, g, b, a},
        {x + w, y + h, u1, v1, r, g, b, a},
        {x,     y + h, u0, v1, r, g, b, a},
    }};
    ui.verts.insert(ui.verts.end(), v.begin(), v.end());
}

static void draw_rect(UiContext& ui, float x, float y, float w, float h,
                      float r, float g, float b, float a) {
    constexpr float kSolidUV = 127.5f / static_cast<float>(kFontAtlasSize);
    push_quad(ui, x, y, w, h, kSolidUV, kSolidUV, kSolidUV, kSolidUV, r, g, b, a);
}

static void draw_text(UiContext& ui, std::string_view text, float x, float y,
                      float scale, float r, float g, float b, float a = 1.0f) {
    float cx = x;
    float cy = y;
    const float glyph_size = 8.0f * scale;
    constexpr float kInvAtlas = 1.0f / static_cast<float>(kFontAtlasSize);

    for (const char ch : text) {
        if (ch == '\n') {
            cx = x;
            cy += glyph_size + 4.0f;
            continue;
        }
        int idx = static_cast<int>(ch) - 32;
        if (idx < 0 || idx >= static_cast<int>(kFont8x8.size())) {
            idx = 0;
        }
        if (idx > 0) {
            const float gx = static_cast<float>((idx % 16) * 8);
            const float gy = static_cast<float>((idx / 16) * 8);
            const float u0 = gx * kInvAtlas;
            const float v0 = gy * kInvAtlas;
            const float u1 = (gx + 8.0f) * kInvAtlas;
            const float v1 = (gy + 8.0f) * kInvAtlas;
            push_quad(ui, cx, cy, glyph_size, glyph_size, u0, v0, u1, v1, r, g, b, a);
        }
        cx += glyph_size;
    }
}

void ui_init(UiContext& ui, GfxContext& gfx) {
    static constexpr auto kAtlas = build_font_atlas();
    gfx_init_ui_font(gfx, std::span<const uint8_t>{kAtlas}, kFontAtlasSize, kFontAtlasSize);
    ui.verts.reserve(8192);
    ui.text_scale = 1.5f;
}

void ui_begin(UiContext& ui, const InputState& input) {
    ui.verts.clear();
    ui.panel_rects.clear();
    ui.mouse_x = input.mouse_x;
    ui.mouse_y = input.mouse_y;
    ui.mouse_down = input.mouse_down(MouseButton::Left);
    ui.mouse_pressed = input.mouse_pressed(MouseButton::Left);
    ui.mouse_released = input.mouse_released(MouseButton::Left);
    ui.hot_id = 0;
    ui.in_panel = false;
}

void ui_end(UiContext& ui, GfxContext& gfx, int fb_width, int fb_height) {
    if (ui.mouse_released) {
        ui.active_id = 0;
    }
    bool over_panel = false;
    for (const auto& r : ui.panel_rects) {
        if (point_in_rect(ui.mouse_x, ui.mouse_y, r.x, r.y, r.w, r.h)) {
            over_panel = true;
            break;
        }
    }
    ui.prev_wants_mouse = over_panel || (ui.active_id != 0);
    gfx_draw_ui(gfx, std::span<const UiVertex>{ui.verts}, fb_width, fb_height);
}

bool ui_wants_mouse(const UiContext& ui) noexcept {
    return ui.prev_wants_mouse || ui.active_id != 0;
}

void ui_begin_panel(UiContext& ui, std::string_view title, float x, float y, float w, float h) {
    ui.panel_x = x;
    ui.panel_y = y;
    ui.panel_w = w;
    ui.cursor_x = x + ui.pad;
    ui.cursor_y = y + ui.pad;
    ui.in_panel = true;
    ui.panel_rects.push_back({x, y, w, h});

    // Panel body
    draw_rect(ui, x, y, w, h, 0.08f, 0.09f, 0.12f, 0.86f);
    // Title bar
    constexpr float kTitleH = 28.0f;
    draw_rect(ui, x, y, w, kTitleH, 0.16f, 0.21f, 0.30f, 0.96f);
    // Thin border
    draw_rect(ui, x, y, w, 1.0f, 0.35f, 0.45f, 0.62f, 0.8f);
    draw_rect(ui, x, y + h - 1.0f, w, 1.0f, 0.35f, 0.45f, 0.62f, 0.8f);
    draw_rect(ui, x, y, 1.0f, h, 0.35f, 0.45f, 0.62f, 0.8f);
    draw_rect(ui, x + w - 1.0f, y, 1.0f, h, 0.35f, 0.45f, 0.62f, 0.8f);

    draw_text(ui, title, x + ui.pad, y + 8.0f, ui.text_scale, 0.95f, 0.97f, 1.0f);
    ui.cursor_y = y + kTitleH + ui.pad;
}

void ui_end_panel(UiContext& ui) noexcept {
    ui.in_panel = false;
}

void ui_spacer(UiContext& ui, float pixels) noexcept {
    ui.cursor_y += pixels;
}

void ui_label(UiContext& ui, std::string_view text, float r, float g, float b) {
    draw_text(ui, text, ui.cursor_x, ui.cursor_y, ui.text_scale, r, g, b);
    ui.cursor_y += 8.0f * ui.text_scale + 6.0f;
}

void ui_labelf(UiContext& ui, const char* fmt, ...) {
    std::array<char, 256> buf{};
    va_list args;
    va_start(args, fmt);
    const int n = std::vsnprintf(buf.data(), buf.size(), fmt, args);
    va_end(args);
    if (n > 0) {
        const size_t len = std::min(static_cast<size_t>(n), buf.size() - 1u);
        ui_label(ui, std::string_view(buf.data(), len));
    }
}

bool ui_button(UiContext& ui, std::string_view label) {
    const uint32_t id = fnv1a_hash(label);
    const float x = ui.cursor_x;
    const float y = ui.cursor_y;
    const float w = ui.panel_w - ui.pad * 2.0f;
    constexpr float kH = 24.0f;

    const bool hovered = point_in_rect(ui.mouse_x, ui.mouse_y, x, y, w, kH);
    if (hovered) {
        ui.hot_id = id;
        if (ui.mouse_pressed && ui.active_id == 0) {
            ui.active_id = id;
        }
    }

    const bool clicked = (ui.active_id == id && ui.mouse_released && hovered);

    float br = 0.19f, bg = 0.25f, bb = 0.35f;
    if (ui.active_id == id) {
        br = 0.14f; bg = 0.42f; bb = 0.68f;
    } else if (hovered) {
        br = 0.25f; bg = 0.34f; bb = 0.48f;
    }

    draw_rect(ui, x, y, w, kH, br, bg, bb, 0.95f);
    draw_rect(ui, x, y, w, 1.0f, 0.42f, 0.55f, 0.72f, 0.6f);

    const float text_w = static_cast<float>(label.size()) * 8.0f * ui.text_scale;
    const float tx = x + (w - text_w) * 0.5f;
    const float ty = y + (kH - 8.0f * ui.text_scale) * 0.5f;
    draw_text(ui, label, tx, ty, ui.text_scale, 0.96f, 0.98f, 1.0f);

    ui.cursor_y += kH + 6.0f;
    return clicked;
}

bool ui_checkbox(UiContext& ui, std::string_view label, bool& value) {
    const uint32_t id = fnv1a_hash(label);
    const float x = ui.cursor_x;
    const float y = ui.cursor_y;
    constexpr float kBox = 16.0f;
    const float w = ui.panel_w - ui.pad * 2.0f;
    constexpr float kH = 20.0f;

    const bool hovered = point_in_rect(ui.mouse_x, ui.mouse_y, x, y, w, kH);
    if (hovered) {
        ui.hot_id = id;
        if (ui.mouse_pressed && ui.active_id == 0) {
            ui.active_id = id;
        }
    }

    bool changed = false;
    if (ui.active_id == id && ui.mouse_released && hovered) {
        value = !value;
        changed = true;
    }

    draw_rect(ui, x, y + 2.0f, kBox, kBox,
              hovered ? 0.28f : 0.18f, hovered ? 0.34f : 0.22f, hovered ? 0.44f : 0.29f, 0.95f);
    if (value) {
        draw_rect(ui, x + 3.0f, y + 5.0f, kBox - 6.0f, kBox - 6.0f, 0.32f, 0.78f, 0.52f, 1.0f);
    }

    draw_text(ui, label, x + kBox + 8.0f, y + 4.0f, ui.text_scale, 0.92f, 0.94f, 0.97f);
    ui.cursor_y += kH + 5.0f;
    return changed;
}

bool ui_slider_float(UiContext& ui, std::string_view label, float& value, float min_v, float max_v) {
    const uint32_t id = fnv1a_hash(label);
    const float x = ui.cursor_x;
    const float y = ui.cursor_y;
    const float w = ui.panel_w - ui.pad * 2.0f;

    std::array<char, 128> text{};
    const int n = std::snprintf(text.data(), text.size(), "%.*s: %.2f",
                                static_cast<int>(label.size()), label.data(), static_cast<double>(value));
    if (n > 0) {
        const size_t len = std::min(static_cast<size_t>(n), text.size() - 1u);
        draw_text(ui, std::string_view(text.data(), len), x, y, ui.text_scale, 0.88f, 0.91f, 0.96f);
    }

    const float track_y = y + 8.0f * ui.text_scale + 4.0f;
    constexpr float kTrackH = 12.0f;

    const bool hovered = point_in_rect(ui.mouse_x, ui.mouse_y, x, track_y - 3.0f, w, kTrackH + 6.0f);
    if (hovered) {
        ui.hot_id = id;
        if (ui.mouse_pressed && ui.active_id == 0) {
            ui.active_id = id;
        }
    }

    bool changed = false;
    if (ui.active_id == id && ui.mouse_down) {
        const float t = clampf((ui.mouse_x - x) / w, 0.0f, 1.0f);
        const float new_v = lerpf(min_v, max_v, t);
        if (new_v != value) {
            value = new_v;
            changed = true;
        }
    }

    const float norm = (max_v > min_v) ? clampf((value - min_v) / (max_v - min_v), 0.0f, 1.0f) : 0.0f;
    draw_rect(ui, x, track_y, w, kTrackH, 0.16f, 0.18f, 0.24f, 0.95f);
    draw_rect(ui, x, track_y, w * norm, kTrackH, 0.26f, 0.56f, 0.86f, 0.95f);

    const float knob_x = x + w * norm - 3.0f;
    draw_rect(ui, knob_x, track_y - 2.0f, 6.0f, kTrackH + 4.0f, 0.92f, 0.95f, 1.0f, 1.0f);

    ui.cursor_y = track_y + kTrackH + 8.0f;
    return changed;
}

bool ui_slider_int(UiContext& ui, std::string_view label, int& value, int min_v, int max_v) {
    const uint32_t id = fnv1a_hash(label);
    const float x = ui.cursor_x;
    const float y = ui.cursor_y;
    const float w = ui.panel_w - ui.pad * 2.0f;

    std::array<char, 128> text{};
    const int n = std::snprintf(text.data(), text.size(), "%.*s: %d",
                                static_cast<int>(label.size()), label.data(), value);
    if (n > 0) {
        const size_t len = std::min(static_cast<size_t>(n), text.size() - 1u);
        draw_text(ui, std::string_view(text.data(), len), x, y, ui.text_scale, 0.88f, 0.91f, 0.96f);
    }

    const float track_y = y + 8.0f * ui.text_scale + 4.0f;
    constexpr float kTrackH = 12.0f;

    const bool hovered = point_in_rect(ui.mouse_x, ui.mouse_y, x, track_y - 3.0f, w, kTrackH + 6.0f);
    if (hovered) {
        ui.hot_id = id;
        if (ui.mouse_pressed && ui.active_id == 0) {
            ui.active_id = id;
        }
    }

    bool changed = false;
    if (ui.active_id == id && ui.mouse_down) {
        const float t = clampf((ui.mouse_x - x) / w, 0.0f, 1.0f);
        int new_v = min_v + static_cast<int>(t * static_cast<float>(max_v - min_v) + 0.5f);
        new_v = clampi(new_v, min_v, max_v);
        if (new_v != value) {
            value = new_v;
            changed = true;
        }
    }

    const float norm = (max_v > min_v)
                           ? clampf(static_cast<float>(value - min_v) / static_cast<float>(max_v - min_v), 0.0f, 1.0f)
                           : 0.0f;
    draw_rect(ui, x, track_y, w, kTrackH, 0.16f, 0.18f, 0.24f, 0.95f);
    draw_rect(ui, x, track_y, w * norm, kTrackH, 0.26f, 0.56f, 0.86f, 0.95f);

    const float knob_x = x + w * norm - 3.0f;
    draw_rect(ui, knob_x, track_y - 2.0f, 6.0f, kTrackH + 4.0f, 0.92f, 0.95f, 1.0f, 1.0f);

    ui.cursor_y = track_y + kTrackH + 8.0f;
    return changed;
}

void ui_draw_rect(UiContext& ui, float x, float y, float w, float h,
                  float r, float g, float b, float a) {
    draw_rect(ui, x, y, w, h, r, g, b, a);
}

void ui_draw_tri(UiContext& ui, float x0, float y0, float x1, float y1, float x2, float y2,
                 float r, float g, float b, float a) {
    constexpr float kSolidUV = 127.5f / static_cast<float>(kFontAtlasSize);
    ui.verts.push_back({x0, y0, kSolidUV, kSolidUV, r, g, b, a});
    ui.verts.push_back({x1, y1, kSolidUV, kSolidUV, r, g, b, a});
    ui.verts.push_back({x2, y2, kSolidUV, kSolidUV, r, g, b, a});
}

void ui_draw_line(UiContext& ui, float x0, float y0, float x1, float y1, float thickness,
                  float r, float g, float b, float a) {
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-4f) return;
    const float hw = thickness * 0.5f;
    const float nx = (-dy / len) * hw;
    const float ny = (dx / len) * hw;
    constexpr float kSolidUV = 127.5f / static_cast<float>(kFontAtlasSize);
    const std::array<UiVertex, 6> v = {{
        {x0 + nx, y0 + ny, kSolidUV, kSolidUV, r, g, b, a},
        {x1 + nx, y1 + ny, kSolidUV, kSolidUV, r, g, b, a},
        {x1 - nx, y1 - ny, kSolidUV, kSolidUV, r, g, b, a},
        {x0 + nx, y0 + ny, kSolidUV, kSolidUV, r, g, b, a},
        {x1 - nx, y1 - ny, kSolidUV, kSolidUV, r, g, b, a},
        {x0 - nx, y0 - ny, kSolidUV, kSolidUV, r, g, b, a},
    }};
    ui.verts.insert(ui.verts.end(), v.begin(), v.end());
}

void ui_draw_text(UiContext& ui, std::string_view text, float x, float y,
                  float scale, float r, float g, float b, float a) {
    draw_text(ui, text, x, y, scale, r, g, b, a);
}

void ui_draw_badge(UiContext& ui, float cx, float bottom_y, std::string_view text, float scale) {
    if (text.empty()) return;
    const float gw = 8.0f * scale;
    const float tw = static_cast<float>(text.size()) * gw;
    const float pad_x = 6.0f;
    const float pad_y = 4.0f;
    const float w = tw + pad_x * 2.0f;
    const float h = gw + pad_y * 2.0f;
    const float x = cx - w * 0.5f;
    const float y = bottom_y - h;
    draw_rect(ui, x, y, w, h, 0.05f, 0.06f, 0.09f, 0.80f);
    draw_rect(ui, x, y, w, 1.0f, 0.49f, 0.82f, 0.99f, 0.55f);
    draw_rect(ui, x, y + h - 1.0f, w, 1.0f, 0.49f, 0.82f, 0.99f, 0.55f);
    draw_rect(ui, x, y, 1.0f, h, 0.49f, 0.82f, 0.99f, 0.55f);
    draw_rect(ui, x + w - 1.0f, y, 1.0f, h, 0.49f, 0.82f, 0.99f, 0.55f);
    draw_text(ui, text, x + pad_x, y + pad_y, scale, 0.96f, 0.98f, 1.0f, 1.0f);
}

void ui_draw_badge_rotated(UiContext& ui, float cx, float cy, std::string_view text,
                           float angle_rad, float scale, bool highlighted) {
    if (text.empty()) return;
    const float gw = 8.0f * scale;
    const float tw = static_cast<float>(text.size()) * gw;
    const float pad_x = 6.0f;
    const float pad_y = 4.0f;
    const float hw = (tw + pad_x * 2.0f) * 0.5f;
    const float hh = (gw + pad_y * 2.0f) * 0.5f;
    const float c = std::cos(angle_rad);
    const float s = std::sin(angle_rad);

    auto push_rot_quad = [&](float lx0, float ly0, float lx1, float ly1,
                             float u0, float v0, float u1, float v1,
                             float r, float g, float b, float a) {
        const float x00 = cx + lx0 * c - ly0 * s, y00 = cy + lx0 * s + ly0 * c;
        const float x10 = cx + lx1 * c - ly0 * s, y10 = cy + lx1 * s + ly0 * c;
        const float x11 = cx + lx1 * c - ly1 * s, y11 = cy + lx1 * s + ly1 * c;
        const float x01 = cx + lx0 * c - ly1 * s, y01 = cy + lx0 * s + ly1 * c;
        const std::array<UiVertex, 6> v = {{
            {x00, y00, u0, v0, r, g, b, a},
            {x10, y10, u1, v0, r, g, b, a},
            {x11, y11, u1, v1, r, g, b, a},
            {x00, y00, u0, v0, r, g, b, a},
            {x11, y11, u1, v1, r, g, b, a},
            {x01, y01, u0, v1, r, g, b, a},
        }};
        ui.verts.insert(ui.verts.end(), v.begin(), v.end());
    };

    constexpr float kSolidUV = 127.5f / static_cast<float>(kFontAtlasSize);
    const float bg_r = highlighted ? 0.14f : 0.05f;
    const float bg_g = highlighted ? 0.10f : 0.06f;
    const float bg_b = highlighted ? 0.03f : 0.09f;
    const float bg_a = highlighted ? 0.92f : 0.80f;
    const float bd_r = highlighted ? 0.98f : 0.49f;
    const float bd_g = highlighted ? 0.75f : 0.82f;
    const float bd_b = highlighted ? 0.14f : 0.99f;
    const float bd_a = highlighted ? 0.96f : 0.55f;
    const float bt = highlighted ? 1.5f : 1.0f;

    push_rot_quad(-hw, -hh, hw, hh, kSolidUV, kSolidUV, kSolidUV, kSolidUV, bg_r, bg_g, bg_b, bg_a);
    push_rot_quad(-hw, -hh, hw, -hh + bt, kSolidUV, kSolidUV, kSolidUV, kSolidUV, bd_r, bd_g, bd_b, bd_a);
    push_rot_quad(-hw, hh - bt, hw, hh, kSolidUV, kSolidUV, kSolidUV, kSolidUV, bd_r, bd_g, bd_b, bd_a);
    push_rot_quad(-hw, -hh, -hw + bt, hh, kSolidUV, kSolidUV, kSolidUV, kSolidUV, bd_r, bd_g, bd_b, bd_a);
    push_rot_quad(hw - bt, -hh, hw, hh, kSolidUV, kSolidUV, kSolidUV, kSolidUV, bd_r, bd_g, bd_b, bd_a);

    constexpr float kInvAtlas = 1.0f / static_cast<float>(kFontAtlasSize);
    float lx = -hw + pad_x;
    const float ly = -hh + pad_y;
    const float tr = highlighted ? 1.0f : 0.96f;
    const float tg = highlighted ? 0.95f : 0.98f;
    const float tb = highlighted ? 0.78f : 1.0f;
    for (const char ch : text) {
        int idx = static_cast<int>(ch) - 32;
        if (idx < 0 || idx >= static_cast<int>(kFont8x8.size())) idx = 0;
        if (idx > 0) {
            const float gx = static_cast<float>((idx % 16) * 8);
            const float gy = static_cast<float>((idx / 16) * 8);
            push_rot_quad(lx, ly, lx + gw, ly + gw,
                          gx * kInvAtlas, gy * kInvAtlas,
                          (gx + 8.0f) * kInvAtlas, (gy + 8.0f) * kInvAtlas,
                          tr, tg, tb, 1.0f);
        }
        lx += gw;
    }
}

} // namespace rt
