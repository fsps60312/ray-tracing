#pragma once

#include "math/math.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace rt {

// ACES Filmic approximation (matches GLSL aces_tonemap in src/tracer/shader_sources.h).
[[nodiscard]] inline float aces_tonemap_channel(float x) noexcept {
    constexpr float a = 2.51f;
    constexpr float b = 0.03f;
    constexpr float c = 2.43f;
    constexpr float d = 0.59f;
    constexpr float e = 0.14f;
    return clampf((x * (a * x + b)) / (x * (c * x + d) + e), 0.0f, 1.0f);
}

[[nodiscard]] inline Vec3 aces_tonemap(const Vec3& c) noexcept {
    return {
        aces_tonemap_channel(c.x),
        aces_tonemap_channel(c.y),
        aces_tonemap_channel(c.z),
    };
}

[[nodiscard]] inline uint8_t linear_to_srgb_byte(float linear, float exposure) noexcept {
    const float exposed = std::max(linear, 0.0f) * exposure;
    const float mapped = aces_tonemap_channel(exposed);
    const float gamma = std::pow(mapped, 1.0f / 2.2f);
    return static_cast<uint8_t>(clampf(gamma * 255.0f + 0.5f, 0.0f, 255.0f));
}

} // namespace rt
