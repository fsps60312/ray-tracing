#pragma once

#ifdef __wasm__
#error "src/platform/touch_gesture.h is desktop touch-input only and must not be included in WebAssembly builds."
#endif

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace rt {

// Single-source-of-truth 2-finger touch gesture recognizer (pan, uniform pixel-delta pinch,
// and dead-zone-filtered twist rotation for movement / official-motion speed adjustment).
// Why: Eliminates OS-captured 3-finger gestures on Windows while giving identical ergonomic
//      2-finger pan/pinch/twist feel across Win32 WM_POINTER, Linux XInput2, and Web controls.js.
// Depends on: Standard C++23 math only (zero OS headers; unit-testable headless).
// Used by: src/platform/platform_win32.cpp, src/platform/platform_linux.cpp, src/main.cpp, tests/test_cpu_tracer.cpp.

inline constexpr float kTwoFingerMinSepPx = 28.0f;
inline constexpr float kTwoFingerTwistDeadzoneRad = 0.22f; // ~12.6 deg deliberate twist before engaging
inline constexpr float kTwoFingerTwistSpeedGain = 0.85f;   // 90 deg clockwise ~= 3.8x faster
inline constexpr float kTwoFingerPinchExpGain = 0.0055f;   // uniform per-pixel exponential zoom

struct TouchGestureDelta {
    float pan_x = 0.0f;
    float pan_y = 0.0f;
    float pinch_px = 0.0f;
    float rotate_rad = 0.0f;
};

class TwoFingerTracker {
public:
    static constexpr size_t kMaxFingers = 8u;

    void clear() noexcept {
        for (auto& f : fingers_) f = Finger{};
        anchored_ = false;
        twist_accum_ = 0.0f;
        twist_engaged_ = false;
    }

    [[nodiscard]] size_t active_count() const noexcept {
        size_t n = 0u;
        for (const auto& f : fingers_) {
            if (f.active) ++n;
        }
        return n;
    }

    void on_down(uint32_t id, float x, float y) noexcept {
        for (auto& f : fingers_) {
            if (f.active && f.id == id) {
                f.x = x;
                f.y = y;
                reanchor();
                return;
            }
        }
        for (auto& f : fingers_) {
            if (!f.active) {
                f = Finger{id, x, y, true};
                reanchor();
                return;
            }
        }
    }

    void on_up(uint32_t id) noexcept {
        for (auto& f : fingers_) {
            if (f.active && f.id == id) {
                f = Finger{};
                break;
            }
        }
        reanchor();
    }

    [[nodiscard]] TouchGestureDelta on_move(uint32_t id, float x, float y) noexcept {
        TouchGestureDelta out{};
        bool found = false;
        for (auto& f : fingers_) {
            if (f.active && f.id == id) {
                f.x = x;
                f.y = y;
                found = true;
                break;
            }
        }
        if (!found) return out;

        const Finger* a = nullptr;
        const Finger* b = nullptr;
        if (!first_two(a, b)) {
            anchored_ = false;
            return out;
        }

        const float mid_x = 0.5f * (a->x + b->x);
        const float mid_y = 0.5f * (a->y + b->y);
        const float dx = b->x - a->x;
        const float dy = b->y - a->y;
        const float dist = std::hypot(dx, dy);
        const float ang = std::atan2(dy, dx);

        if (!anchored_) {
            prev_mid_x_ = mid_x;
            prev_mid_y_ = mid_y;
            prev_dist_ = dist;
            prev_ang_ = ang;
            anchored_ = true;
            twist_accum_ = 0.0f;
            twist_engaged_ = false;
            return out;
        }

        out.pan_x = mid_x - prev_mid_x_;
        out.pan_y = mid_y - prev_mid_y_;

        const float d_dist = dist - prev_dist_;
        if (std::fabs(d_dist) > 0.25f) {
            out.pinch_px = d_dist;
        }

        if (dist >= kTwoFingerMinSepPx && prev_dist_ >= kTwoFingerMinSepPx) {
            const float d_ang = wrap_pi(ang - prev_ang_);
            if (!twist_engaged_) {
                twist_accum_ += d_ang;
                if (std::fabs(twist_accum_) >= kTwoFingerTwistDeadzoneRad) {
                    twist_engaged_ = true;
                    out.rotate_rad = (twist_accum_ > 0.0f)
                        ? (twist_accum_ - kTwoFingerTwistDeadzoneRad)
                        : (twist_accum_ + kTwoFingerTwistDeadzoneRad);
                }
            } else {
                out.rotate_rad = d_ang;
            }
        }

        prev_mid_x_ = mid_x;
        prev_mid_y_ = mid_y;
        prev_dist_ = dist;
        prev_ang_ = ang;
        return out;
    }

private:
    struct Finger {
        uint32_t id = 0u;
        float x = 0.0f;
        float y = 0.0f;
        bool active = false;
    };

    [[nodiscard]] static float wrap_pi(float a) noexcept {
        constexpr float kHalfTurn = 3.14159265358979323846f;
        constexpr float kFullTurn = 2.0f * kHalfTurn;
        while (a > kHalfTurn) a -= kFullTurn;
        while (a <= -kHalfTurn) a += kFullTurn;
        return a;
    }

    [[nodiscard]] bool first_two(const Finger*& a, const Finger*& b) const noexcept {
        a = nullptr;
        b = nullptr;
        for (const auto& f : fingers_) {
            if (!f.active) continue;
            if (!a) a = &f;
            else {
                b = &f;
                return true;
            }
        }
        return false;
    }

    void reanchor() noexcept {
        const Finger* a = nullptr;
        const Finger* b = nullptr;
        if (!first_two(a, b)) {
            anchored_ = false;
            twist_accum_ = 0.0f;
            twist_engaged_ = false;
            return;
        }
        prev_mid_x_ = 0.5f * (a->x + b->x);
        prev_mid_y_ = 0.5f * (a->y + b->y);
        prev_dist_ = std::hypot(b->x - a->x, b->y - a->y);
        prev_ang_ = std::atan2(b->y - a->y, b->x - a->x);
        anchored_ = true;
        twist_accum_ = 0.0f;
        twist_engaged_ = false;
    }

    std::array<Finger, kMaxFingers> fingers_{};
    float prev_mid_x_ = 0.0f;
    float prev_mid_y_ = 0.0f;
    float prev_dist_ = 0.0f;
    float prev_ang_ = 0.0f;
    float twist_accum_ = 0.0f;
    bool anchored_ = false;
    bool twist_engaged_ = false;
};

} // namespace rt
