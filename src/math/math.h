#pragma once

#include <cmath>
#include <cstdint>

namespace rt {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;

inline float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline int clampi(int v, int lo, int hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

inline float lerpf(float a, float b, float t) {
    return a + (b - a) * t;
}

inline float deg_to_rad(float deg) {
    return deg * (kPi / 180.0f);
}

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    Vec2() = default;
    Vec2(float x_, float y_) : x(x_), y(y_) {}

    Vec2 operator+(const Vec2& o) const { return {x + o.x, y + o.y}; }
    Vec2 operator-(const Vec2& o) const { return {x - o.x, y - o.y}; }
    Vec2 operator*(float s) const { return {x * s, y * s}; }
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    Vec3() = default;
    explicit Vec3(float s) : x(s), y(s), z(s) {}
    Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}

    Vec3 operator-() const { return {-x, -y, -z}; }
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(const Vec3& o) const { return {x * o.x, y * o.y, z * o.z}; }
    Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    Vec3 operator/(float s) const {
        float inv = 1.0f / s;
        return {x * inv, y * inv, z * inv};
    }

    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    Vec3& operator*=(const Vec3& o) { x *= o.x; y *= o.y; z *= o.z; return *this; }
    Vec3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }
};

inline Vec3 operator*(float s, const Vec3& v) { return v * s; }

inline float dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}

inline float length_sq(const Vec3& v) { return dot(v, v); }
inline float length(const Vec3& v) { return std::sqrt(length_sq(v)); }

inline Vec3 normalize(const Vec3& v) {
    float len = length(v);
    if (len > 1e-8f) {
        return v * (1.0f / len);
    }
    return {0.0f, 0.0f, 0.0f};
}

inline Vec3 lerp(const Vec3& a, const Vec3& b, float t) {
    return a + (b - a) * t;
}

inline Vec3 reflect(const Vec3& v, const Vec3& n) {
    return v - n * (2.0f * dot(v, n));
}

inline Vec3 refract(const Vec3& uv, const Vec3& n, float etai_over_etat) {
    float cos_theta = clampf(dot(-uv, n), -1.0f, 1.0f);
    Vec3 r_out_perp = (uv + n * cos_theta) * etai_over_etat;
    float k = 1.0f - length_sq(r_out_perp);
    Vec3 r_out_parallel = n * (-std::sqrt(k > 0.0f ? k : 0.0f));
    return r_out_perp + r_out_parallel;
}

inline bool is_finite_vec3(const Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

struct Vec4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;

    Vec4() = default;
    Vec4(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}
    Vec4(const Vec3& v, float w_) : x(v.x), y(v.y), z(v.z), w(w_) {}

    Vec3 xyz() const { return {x, y, z}; }
};

// Deterministic PCG hash matching the GLSL compute shader RNG.
inline uint32_t pcg_hash(uint32_t input) {
    uint32_t state = input * 747796405u + 2891336453u;
    uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

struct Rng {
    uint32_t state = 1u;

    explicit Rng(uint32_t seed = 1u) : state(seed) {}

    uint32_t next_u32() {
        state = state * 747796405u + 2891336453u;
        uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
        return (word >> 22u) ^ word;
    }

    float next_float() {
        return static_cast<float>(next_u32()) * (1.0f / 4294967296.0f);
    }

    Vec3 random_in_unit_sphere() {
        for (int i = 0; i < 8; ++i) {
            Vec3 p(next_float() * 2.0f - 1.0f,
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

    Vec3 random_unit_vector() {
        float z = next_float() * 2.0f - 1.0f;
        float a = next_float() * kTwoPi;
        float r = std::sqrt(clampf(1.0f - z * z, 0.0f, 1.0f));
        return {r * std::cos(a), r * std::sin(a), z};
    }
};

} // namespace rt
