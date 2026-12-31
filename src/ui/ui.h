#pragma once

#include "gfx/gfx.h"
#include "platform/platform.h"

#include <cstdint>
#include <vector>

namespace rt {

struct UiRect {
    float x, y, w, h;
};

struct UiContext {
    std::vector<UiVertex> verts;
    std::vector<UiRect> panel_rects;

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

void ui_init(UiContext* ui, GfxContext* gfx);
void ui_begin(UiContext* ui, const InputState& input);
void ui_end(UiContext* ui, GfxContext* gfx, int fb_width, int fb_height);
bool ui_wants_mouse(const UiContext* ui);

void ui_begin_panel(UiContext* ui, const char* title, float x, float y, float w, float h);
void ui_end_panel(UiContext* ui);
void ui_spacer(UiContext* ui, float pixels);
void ui_label(UiContext* ui, const char* text, float r = 0.90f, float g = 0.92f, float b = 0.95f);
void ui_labelf(UiContext* ui, const char* fmt, ...);
bool ui_button(UiContext* ui, const char* label);
bool ui_checkbox(UiContext* ui, const char* label, bool* value);
bool ui_slider_float(UiContext* ui, const char* label, float* value, float min_v, float max_v);
bool ui_slider_int(UiContext* ui, const char* label, int* value, int min_v, int max_v);

} // namespace rt
