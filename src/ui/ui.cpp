#include "ui/ui.h"
#include "math/math.h"
#include "ui/font8x8.h"
#include "ui/ttf_font.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <span>
#include <string>

namespace rt {
namespace {

constexpr int kUiAtlasSize = 1024;
constexpr float kInvUiAtlas = 1.0f / static_cast<float>(kUiAtlasSize);
constexpr float kSolidUV = 1022.0f / static_cast<float>(kUiAtlasSize);
constexpr int kAsciiCellStep = 10; // 1-px transparent padding around 8x8 glyphs prevents GL_LINEAR bleed
constexpr int kShelfStartY = 80;
constexpr int kShelfMaxY = 1016;

void fill_base_ui_atlas(std::vector<uint8_t>& out) {
    out.assign(static_cast<size_t>(kUiAtlasSize) * static_cast<size_t>(kUiAtlasSize), 0u);
    for (size_t i = 0u; i < kFont8x8.size(); ++i) {
        const size_t gx = (i % 16u) * static_cast<size_t>(kAsciiCellStep) + 1u;
        const size_t gy = (i / 16u) * static_cast<size_t>(kAsciiCellStep) + 1u;
        for (size_t row = 0u; row < 8u; ++row) {
            const uint8_t bits = kFont8x8[i][row];
            for (size_t col = 0u; col < 8u; ++col) {
                if ((bits & (0x80u >> col)) != 0u) {
                    out[(gy + row) * static_cast<size_t>(kUiAtlasSize) + (gx + col)] = 255u;
                }
            }
        }
    }
    for (int y = kUiAtlasSize - 4; y < kUiAtlasSize; ++y) {
        for (int x = kUiAtlasSize - 4; x < kUiAtlasSize; ++x) {
            out[static_cast<size_t>(y) * static_cast<size_t>(kUiAtlasSize) + static_cast<size_t>(x)] = 255u;
        }
    }
}

[[nodiscard]] int scale_to_ttf_px(float scale) noexcept {
    return std::clamp(static_cast<int>(std::lround(11.5f * scale)), 12, 36);
}

} // namespace

void UiGlyphAtlas::reset(GfxContext& gfx) {
    std::vector<uint8_t> atlas;
    fill_base_ui_atlas(atlas);
    gfx_init_ui_font(gfx, std::span<const uint8_t>{atlas}, kUiAtlasSize, kUiAtlasSize);
    cache_.clear();
    pending_.clear();
    shelf_x_ = 2;
    shelf_y_ = kShelfStartY;
    shelf_row_h_ = 0;
    reset_pending_ = false;
}

const UiCachedGlyph& UiGlyphAtlas::get_or_cache(uint32_t cp, int px_h) {
    const uint64_t key = (static_cast<uint64_t>(cp) << 16u) | static_cast<uint64_t>(px_h);
    if (const auto it = cache_.find(key); it != cache_.end()) {
        return it->second;
    }
    const TtfFont& font = TtfFont::shared_cjk();
    UiCachedGlyph entry{};
    TtfFont::GlyphBitmap bmp;
    if (font.loaded() && font.rasterize_glyph(cp, static_cast<float>(px_h), bmp)) {
        entry.advance = bmp.advance;
        if (bmp.w > 0 && bmp.h > 0 && bmp.w < kUiAtlasSize - 8 && bmp.h < kShelfMaxY - kShelfStartY) {
            const int pw = bmp.w + 2;
            const int ph = bmp.h + 2;
            if (shelf_x_ + pw >= kUiAtlasSize - 2) {
                shelf_x_ = 2;
                shelf_y_ += shelf_row_h_;
                shelf_row_h_ = 0;
            }
            if (shelf_y_ + ph >= kShelfMaxY) {
                // Full shelf reset — rare, keeps memory strictly bounded to 1 MB R8
                cache_.clear();
                pending_.clear();
                shelf_x_ = 2;
                shelf_y_ = kShelfStartY;
                shelf_row_h_ = 0;
                reset_pending_ = true;
            }
            const int ox = shelf_x_ + 1;
            const int oy = shelf_y_ + 1;
            shelf_x_ += pw;
            shelf_row_h_ = std::max(shelf_row_h_, ph);

            UiGlyphUpload up{};
            up.x = ox - 1;
            up.y = oy - 1;
            up.w = pw;
            up.h = ph;
            up.alpha.assign(static_cast<size_t>(pw) * static_cast<size_t>(ph), 0u);
            for (int row = 0; row < bmp.h; ++row) {
                const size_t src = static_cast<size_t>(row) * static_cast<size_t>(bmp.w);
                const size_t dst = static_cast<size_t>(row + 1) * static_cast<size_t>(pw) + 1u;
                std::copy_n(bmp.alpha.data() + src, static_cast<size_t>(bmp.w), up.alpha.data() + dst);
            }
            pending_.push_back(std::move(up));

            entry.u0 = static_cast<float>(ox) * kInvUiAtlas;
            entry.v0 = static_cast<float>(oy) * kInvUiAtlas;
            entry.u1 = static_cast<float>(ox + bmp.w) * kInvUiAtlas;
            entry.v1 = static_cast<float>(oy + bmp.h) * kInvUiAtlas;
            entry.w = static_cast<float>(bmp.w);
            entry.h = static_cast<float>(bmp.h);
            entry.bearing_x = static_cast<float>(bmp.bearing_x);
            entry.bearing_y = static_cast<float>(bmp.bearing_y);
            entry.has_bitmap = true;
        }
    } else {
        entry.advance = static_cast<float>(px_h) * 0.55f;
    }
    return cache_.emplace(key, entry).first->second;
}

void UiGlyphAtlas::flush_to_gpu(GfxContext& gfx) {
    if (reset_pending_) {
        std::vector<uint8_t> atlas;
        fill_base_ui_atlas(atlas);
        gfx_init_ui_font(gfx, std::span<const uint8_t>{atlas}, kUiAtlasSize, kUiAtlasSize);
        reset_pending_ = false;
    }
    if (!pending_.empty()) {
        for (const auto& up : pending_) {
            gfx_update_ui_font_region(gfx, up.x, up.y, up.w, up.h, std::span<const uint8_t>{up.alpha});
        }
        pending_.clear();
    }
}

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
    push_quad(ui, x, y, w, h, kSolidUV, kSolidUV, kSolidUV, kSolidUV, r, g, b, a);
}

static void draw_text_utf8(UiContext& ui, std::string_view text, float x, float y,
                           float scale, float r, float g, float b, float a = 1.0f) {
    const int px_h = scale_to_ttf_px(scale);
    float pen_x = x;
    float base_y = y + static_cast<float>(px_h) * 0.86f;
    size_t pos = 0u;
    while (pos < text.size()) {
        const uint32_t cp = decode_utf8(text, pos);
        if (cp == '\n') {
            pen_x = x;
            base_y += static_cast<float>(px_h) + 4.0f;
            continue;
        }
        const UiCachedGlyph& g_info = ui.glyph_atlas.get_or_cache(cp, px_h);
        if (g_info.has_bitmap) {
            const float gx = std::round(pen_x) + g_info.bearing_x;
            const float gy = std::round(base_y) - g_info.bearing_y;
            push_quad(ui, gx, gy, g_info.w, g_info.h,
                      g_info.u0, g_info.v0, g_info.u1, g_info.v1,
                      r, g, b, a);
        }
        pen_x += g_info.advance;
    }
}

static void draw_text(UiContext& ui, std::string_view text, float x, float y,
                      float scale, float r, float g, float b, float a = 1.0f) {
    if (has_non_ascii_utf8(text) && TtfFont::shared_cjk().loaded()) {
        draw_text_utf8(ui, text, x, y, scale, r, g, b, a);
        return;
    }
    float cx = x;
    float cy = y;
    const float glyph_size = 8.0f * scale;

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
            const float gx = static_cast<float>((idx % 16) * kAsciiCellStep + 1);
            const float gy = static_cast<float>((idx / 16) * kAsciiCellStep + 1);
            const float u0 = gx * kInvUiAtlas;
            const float v0 = gy * kInvUiAtlas;
            const float u1 = (gx + 8.0f) * kInvUiAtlas;
            const float v1 = (gy + 8.0f) * kInvUiAtlas;
            push_quad(ui, cx, cy, glyph_size, glyph_size, u0, v0, u1, v1, r, g, b, a);
        }
        cx += glyph_size;
    }
}

void ui_init(UiContext& ui, GfxContext& gfx) {
    ui.glyph_atlas.reset(gfx);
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
    ui.glyph_atlas.flush_to_gpu(gfx);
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

UiButtonPairResult ui_button_pair(UiContext& ui, std::string_view left_label, std::string_view right_label) {
    UiButtonPairResult res{};
    constexpr float kH = 24.0f;
    constexpr float kGap = 6.0f;
    const float total_w = ui.panel_w - ui.pad * 2.0f;
    const float bw = (total_w - kGap) * 0.5f;
    const float y = ui.cursor_y;

    const auto draw_one = [&](std::string_view label, float x, uint32_t salt) -> bool {
        const uint32_t id = fnv1a_hash(label) ^ salt;
        const bool hovered = point_in_rect(ui.mouse_x, ui.mouse_y, x, y, bw, kH);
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
        draw_rect(ui, x, y, bw, kH, br, bg, bb, 0.95f);
        draw_rect(ui, x, y, bw, 1.0f, 0.42f, 0.55f, 0.72f, 0.6f);

        const float text_w = static_cast<float>(label.size()) * 8.0f * ui.text_scale;
        const float tx = x + (bw - text_w) * 0.5f;
        const float ty = y + (kH - 8.0f * ui.text_scale) * 0.5f;
        draw_text(ui, label, tx, ty, ui.text_scale, 0.96f, 0.98f, 1.0f);
        return clicked;
    };

    const uint32_t row_salt = static_cast<uint32_t>(std::max(0, static_cast<int>(std::lround(y)))) * 2654435761u;
    res.left = draw_one(left_label, ui.cursor_x, 0x9E3779B9u ^ row_salt);
    res.right = draw_one(right_label, ui.cursor_x + bw + kGap, 0x85EBCA6Bu ^ row_salt);
    ui.cursor_y += kH + 6.0f;
    return res;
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

float ui_measure_text(std::string_view text, float scale) {
    if (has_non_ascii_utf8(text) && TtfFont::shared_cjk().loaded()) {
        return TtfFont::shared_cjk().measure_text_width(text, static_cast<float>(scale_to_ttf_px(scale)));
    }
    return static_cast<float>(text.size()) * 8.0f * scale;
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

    float lx = -hw + pad_x;
    const float ly = -hh + pad_y;
    const float tr = highlighted ? 1.0f : 0.96f;
    const float tg = highlighted ? 0.95f : 0.98f;
    const float tb = highlighted ? 0.78f : 1.0f;
    for (const char ch : text) {
        int idx = static_cast<int>(ch) - 32;
        if (idx < 0 || idx >= static_cast<int>(kFont8x8.size())) idx = 0;
        if (idx > 0) {
            const float gx = static_cast<float>((idx % 16) * kAsciiCellStep + 1);
            const float gy = static_cast<float>((idx / 16) * kAsciiCellStep + 1);
            push_rot_quad(lx, ly, lx + gw, ly + gw,
                          gx * kInvUiAtlas, gy * kInvUiAtlas,
                          (gx + 8.0f) * kInvUiAtlas, (gy + 8.0f) * kInvUiAtlas,
                          tr, tg, tb, 1.0f);
        }
        lx += gw;
    }
}

} // namespace rt
