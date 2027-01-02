#pragma once

#ifdef __wasm__
#error "src/platform/platform.h is desktop windowing-only and must not be included in WebAssembly builds."
#endif

#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace rt {

enum class Key : size_t {
    W = 0,
    A,
    S,
    D,
    Q,
    E,
    R,
    N,
    M,
    P,
    C,
    G,
    O,
    V,
    U,
    Grave,
    Slash,
    Enter,
    Backspace,
    Tab,
    Up,
    Down,
    Left,
    Right,
    Plus,
    Minus,
    BracketLeft,
    BracketRight,
    Space,
    Shift,
    Ctrl,
    Insert,
    Escape,
    Count
};

enum class MouseButton : size_t {
    Left = 0,
    Right,
    Middle,
    Count
};

static_assert(std::to_underlying(Key::Count) > 0, "Key enum must be non-empty");
static_assert(std::to_underlying(MouseButton::Count) == 3, "MouseButton must have Left/Right/Middle");

struct InputState {
    float mouse_x = 0.0f;
    float mouse_y = 0.0f;
    float mouse_dx = 0.0f;
    float mouse_dy = 0.0f;
    float scroll_x = 0.0f;
    float scroll_y = 0.0f;
    float touch_pan_x = 0.0f;
    float touch_pan_y = 0.0f;
    float touch_pinch_px = 0.0f;
    float touch_rotate_rad = 0.0f;
    bool pointer_is_touch = false;
    bool touch_active = false;
    bool touch_suppress_single = false;
    bool touch_entered_multi = false;
    std::array<bool, std::to_underlying(MouseButton::Count)> mouse_down_bits{};
    std::array<bool, std::to_underlying(MouseButton::Count)> mouse_pressed_bits{};
    std::array<bool, std::to_underlying(MouseButton::Count)> mouse_released_bits{};
    std::array<bool, std::to_underlying(Key::Count)> key_down_bits{};
    std::array<bool, std::to_underlying(Key::Count)> key_pressed_bits{};
    std::string typed_chars;
    bool resized = false;
    int fb_width = 1280;
    int fb_height = 720;

    [[nodiscard]] bool key_down(Key k) const noexcept {
        const size_t idx = std::to_underlying(k);
        return idx < key_down_bits.size() && key_down_bits[idx];
    }
    [[nodiscard]] bool key_pressed(Key k) const noexcept {
        const size_t idx = std::to_underlying(k);
        return idx < key_pressed_bits.size() && key_pressed_bits[idx];
    }
    [[nodiscard]] bool mouse_down(MouseButton b) const noexcept {
        const size_t idx = std::to_underlying(b);
        return idx < mouse_down_bits.size() && mouse_down_bits[idx];
    }
    [[nodiscard]] bool mouse_pressed(MouseButton b) const noexcept {
        const size_t idx = std::to_underlying(b);
        return idx < mouse_pressed_bits.size() && mouse_pressed_bits[idx];
    }
    [[nodiscard]] bool mouse_released(MouseButton b) const noexcept {
        const size_t idx = std::to_underlying(b);
        return idx < mouse_released_bits.size() && mouse_released_bits[idx];
    }

    void set_key(Key k, bool down) noexcept {
        const size_t idx = std::to_underlying(k);
        if (idx >= key_down_bits.size()) return;
        if (down && !key_down_bits[idx]) {
            key_pressed_bits[idx] = true;
        }
        key_down_bits[idx] = down;
    }

    void set_mouse_button(MouseButton b, bool down) noexcept {
        const size_t idx = std::to_underlying(b);
        if (idx >= mouse_down_bits.size()) return;
        if (down) {
            mouse_down_bits[idx] = true;
            mouse_pressed_bits[idx] = true;
        } else {
            mouse_down_bits[idx] = false;
            mouse_released_bits[idx] = true;
        }
    }

    void begin_frame() noexcept {
        mouse_dx = 0.0f;
        mouse_dy = 0.0f;
        scroll_x = 0.0f;
        scroll_y = 0.0f;
        touch_pan_x = 0.0f;
        touch_pan_y = 0.0f;
        touch_pinch_px = 0.0f;
        touch_rotate_rad = 0.0f;
        touch_entered_multi = false;
        resized = false;
        mouse_pressed_bits.fill(false);
        mouse_released_bits.fill(false);
        key_pressed_bits.fill(false);
        typed_chars.clear();
    }
};

struct PlatformWindow;

struct PlatformWindowDeleter {
    void operator()(PlatformWindow* win) const noexcept;
};

using WindowPtr = std::unique_ptr<PlatformWindow, PlatformWindowDeleter>;

[[nodiscard]] WindowPtr platform_create_window(std::string_view title, int width, int height);
void platform_destroy_window(PlatformWindow* win) noexcept;
[[nodiscard]] bool platform_poll_events(PlatformWindow& win, InputState& input);
void platform_swap_buffers(PlatformWindow& win) noexcept;
void platform_set_vsync(PlatformWindow& win, bool enabled) noexcept;
[[nodiscard]] double platform_get_time() noexcept;
[[nodiscard]] std::string platform_get_clipboard_text(PlatformWindow& win);
void platform_show_error(std::string_view title, std::string_view message);

} // namespace rt
