#pragma once

#include <array>
#include <cstddef>
#include <memory>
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
    O,
    V,
    U,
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
    Escape,
    Count
};

enum class MouseButton : size_t {
    Left = 0,
    Right,
    Middle,
    Count
};

struct InputState {
    float mouse_x = 0.0f;
    float mouse_y = 0.0f;
    float mouse_dx = 0.0f;
    float mouse_dy = 0.0f;
    float scroll_x = 0.0f;
    float scroll_y = 0.0f;
    std::array<bool, std::to_underlying(MouseButton::Count)> mouse_down_bits{};
    std::array<bool, std::to_underlying(MouseButton::Count)> mouse_pressed_bits{};
    std::array<bool, std::to_underlying(MouseButton::Count)> mouse_released_bits{};
    std::array<bool, std::to_underlying(Key::Count)> key_down_bits{};
    std::array<bool, std::to_underlying(Key::Count)> key_pressed_bits{};
    bool resized = false;
    int fb_width = 1280;
    int fb_height = 720;

    [[nodiscard]] bool key_down(Key k) const noexcept { return key_down_bits[std::to_underlying(k)]; }
    [[nodiscard]] bool key_pressed(Key k) const noexcept { return key_pressed_bits[std::to_underlying(k)]; }
    [[nodiscard]] bool mouse_down(MouseButton b) const noexcept { return mouse_down_bits[std::to_underlying(b)]; }
    [[nodiscard]] bool mouse_pressed(MouseButton b) const noexcept { return mouse_pressed_bits[std::to_underlying(b)]; }
    [[nodiscard]] bool mouse_released(MouseButton b) const noexcept { return mouse_released_bits[std::to_underlying(b)]; }

    void set_key(Key k, bool down) noexcept {
        const size_t idx = std::to_underlying(k);
        if (down && !key_down_bits[idx]) {
            key_pressed_bits[idx] = true;
        }
        key_down_bits[idx] = down;
    }

    void set_mouse_button(MouseButton b, bool down) noexcept {
        const size_t idx = std::to_underlying(b);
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
        resized = false;
        mouse_pressed_bits.fill(false);
        mouse_released_bits.fill(false);
        key_pressed_bits.fill(false);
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
void platform_show_error(std::string_view title, std::string_view message);

} // namespace rt
