#pragma once

namespace rt {

enum Key {
    KEY_W = 0,
    KEY_A,
    KEY_S,
    KEY_D,
    KEY_Q,
    KEY_E,
    KEY_R,
    KEY_SHIFT,
    KEY_ESCAPE,
    KEY_COUNT
};

struct InputState {
    float mouse_x = 0.0f;
    float mouse_y = 0.0f;
    float mouse_dx = 0.0f;
    float mouse_dy = 0.0f;
    float scroll_y = 0.0f;
    bool mouse_down[3] = {false, false, false};     // 0=left, 1=right, 2=middle
    bool mouse_pressed[3] = {false, false, false};
    bool mouse_released[3] = {false, false, false};
    bool keys[KEY_COUNT] = {};
    bool keys_pressed[KEY_COUNT] = {};
    bool resized = false;
    int fb_width = 1280;
    int fb_height = 720;
};

struct PlatformWindow;

PlatformWindow* platform_create_window(const char* title, int width, int height);
void platform_destroy_window(PlatformWindow* win);
bool platform_poll_events(PlatformWindow* win, InputState* input);
void platform_swap_buffers(PlatformWindow* win);
void platform_set_vsync(PlatformWindow* win, bool enabled);
double platform_get_time();
void platform_show_error(const char* title, const char* message);

} // namespace rt
