#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace rt {

inline constexpr float kPi = std::numbers::pi_v<float>;
inline constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;

[[nodiscard]] constexpr float clampf(float v, float lo, float hi) noexcept {
    return std::clamp(v, lo, hi);
}

[[nodiscard]] constexpr int clampi(int v, int lo, int hi) noexcept {
    return std::clamp(v, lo, hi);
}

[[nodiscard]] constexpr float lerpf(float a, float b, float t) noexcept {
    return std::lerp(a, b, t);
}

[[nodiscard]] constexpr float deg_to_rad(float deg) noexcept {
    return deg * (kPi / 180.0f);
}

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    constexpr Vec2() noexcept = default;
    constexpr Vec2(float x_, float y_) noexcept : x(x_), y(y_) {}

    [[nodiscard]] constexpr bool operator==(const Vec2&) const noexcept = default;
    [[nodiscard]] constexpr Vec2 operator+(const Vec2& o) const noexcept { return {x + o.x, y + o.y}; }
    [[nodiscard]] constexpr Vec2 operator-(const Vec2& o) const noexcept { return {x - o.x, y - o.y}; }
    [[nodiscard]] constexpr Vec2 operator*(float s) const noexcept { return {x * s, y * s}; }
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    constexpr Vec3() noexcept = default;
    constexpr explicit Vec3(float s) noexcept : x(s), y(s), z(s) {}
    constexpr Vec3(float x_, float y_, float z_) noexcept : x(x_), y(y_), z(z_) {}

    [[nodiscard]] constexpr bool operator==(const Vec3&) const noexcept = default;
    [[nodiscard]] constexpr Vec3 operator-() const noexcept { return {-x, -y, -z}; }
    [[nodiscard]] constexpr Vec3 operator+(const Vec3& o) const noexcept { return {x + o.x, y + o.y, z + o.z}; }
    [[nodiscard]] constexpr Vec3 operator-(const Vec3& o) const noexcept { return {x - o.x, y - o.y, z - o.z}; }
    [[nodiscard]] constexpr Vec3 operator*(const Vec3& o) const noexcept { return {x * o.x, y * o.y, z * o.z}; }
    [[nodiscard]] constexpr Vec3 operator*(float s) const noexcept { return {x * s, y * s, z * s}; }
    [[nodiscard]] constexpr Vec3 operator/(float s) const noexcept {
        const float inv = 1.0f / s;
        return {x * inv, y * inv, z * inv};
    }

    constexpr Vec3& operator+=(const Vec3& o) noexcept { x += o.x; y += o.y; z += o.z; return *this; }
    constexpr Vec3& operator-=(const Vec3& o) noexcept { x -= o.x; y -= o.y; z -= o.z; return *this; }
    constexpr Vec3& operator*=(const Vec3& o) noexcept { x *= o.x; y *= o.y; z *= o.z; return *this; }
    constexpr Vec3& operator*=(float s) noexcept { x *= s; y *= s; z *= s; return *this; }
};

[[nodiscard]] constexpr Vec3 operator*(float s, const Vec3& v) noexcept { return v * s; }

[[nodiscard]] constexpr float dot(const Vec3& a, const Vec3& b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

[[nodiscard]] constexpr Vec3 cross(const Vec3& a, const Vec3& b) noexcept {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}

[[nodiscard]] constexpr float length_sq(const Vec3& v) noexcept { return dot(v, v); }
[[nodiscard]] inline float length(const Vec3& v) noexcept { return std::sqrt(length_sq(v)); }

[[nodiscard]] inline Vec3 normalize(const Vec3& v) noexcept {
    const float len = length(v);
    if (len > 1e-8f) {
        return v * (1.0f / len);
    }
    return {0.0f, 0.0f, 0.0f};
}

[[nodiscard]] constexpr Vec3 lerp(const Vec3& a, const Vec3& b, float t) noexcept {
    return {lerpf(a.x, b.x, t), lerpf(a.y, b.y, t), lerpf(a.z, b.z, t)};
}

[[nodiscard]] constexpr Vec3 reflect(const Vec3& v, const Vec3& n) noexcept {
    return v - n * (2.0f * dot(v, n));
}

[[nodiscard]] inline Vec3 refract(const Vec3& uv, const Vec3& n, float etai_over_etat) noexcept {
    const float cos_theta = clampf(dot(-uv, n), -1.0f, 1.0f);
    const Vec3 r_out_perp = (uv + n * cos_theta) * etai_over_etat;
    const float k = 1.0f - length_sq(r_out_perp);
    const Vec3 r_out_parallel = n * (-std::sqrt(k > 0.0f ? k : 0.0f));
    return r_out_perp + r_out_parallel;
}

[[nodiscard]] inline bool is_finite_vec3(const Vec3& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

struct Vec4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;

    constexpr Vec4() noexcept = default;
    constexpr Vec4(float x_, float y_, float z_, float w_) noexcept : x(x_), y(y_), z(z_), w(w_) {}
    constexpr Vec4(const Vec3& v, float w_) noexcept : x(v.x), y(v.y), z(v.z), w(w_) {}

    [[nodiscard]] constexpr bool operator==(const Vec4&) const noexcept = default;
    [[nodiscard]] constexpr Vec3 xyz() const noexcept { return {x, y, z}; }
};

// Deterministic PCG hash matching the GLSL compute shader RNG.
[[nodiscard]] constexpr uint32_t pcg_hash(uint32_t input) noexcept {
    const uint32_t state = input * 747796405u + 2891336453u;
    const uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

struct Rng {
    uint32_t state = 1u;

    constexpr explicit Rng(uint32_t seed = 1u) noexcept : state(seed) {}

    constexpr uint32_t next_u32() noexcept {
        state = state * 747796405u + 2891336453u;
        const uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
        return (word >> 22u) ^ word;
    }

    [[nodiscard]] constexpr float next_float() noexcept {
        return static_cast<float>(next_u32()) * (1.0f / 4294967296.0f);
    }

    [[nodiscard]] inline Vec3 random_in_unit_sphere() noexcept {
        for (int i = 0; i < 8; ++i) {
            const Vec3 p(next_float() * 2.0f - 1.0f,
                         next_float() * 2.0f - 1.0f,
                         next_float() * 2.0f - 1.0f);
            if (length_sq(p) < 1.0f) {
                return p;
            }
        }
        return normalize(Vec3(next_float() * 2.0f - 1.0f,
                              next_float() * 2.0f - 1.0f,
                              next_float() * 2.0f - 1.0f));
    }

    [[nodiscard]] inline Vec3 random_unit_vector() noexcept {
        // Marsaglia unit-disk projection: exact uniform sphere distribution, zero trig calls.
        for (int i = 0; i < 16; ++i) {
            const float x = next_float() * 2.0f - 1.0f;
            const float y = next_float() * 2.0f - 1.0f;
            const float s = x * x + y * y;
            if (s > 1e-8f && s < 1.0f) {
                const float k = 2.0f * std::sqrt(1.0f - s);
                return {x * k, y * k, 1.0f - 2.0f * s};
            }
        }
        return {0.0f, 1.0f, 0.0f};
    }
};

// Compile-time math sanity checks
static_assert(dot(Vec3{1.0f, 2.0f, 3.0f}, Vec3{4.0f, 5.0f, 6.0f}) == 32.0f);
static_assert(cross(Vec3{1.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}) == Vec3{0.0f, 0.0f, 1.0f});
static_assert(reflect(Vec3{1.0f, -1.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}) == Vec3{1.0f, 1.0f, 0.0f});
static_assert(pcg_hash(0u) != pcg_hash(1u));

} // namespace rt
