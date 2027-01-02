#include "io/ground_gen.h"
#include "io/cjk_stencils.h"
#include "io/deflate.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#ifndef __wasm__
#include <fstream>
#endif
#include <limits>
#include <map>
#ifndef __wasm__
#include <thread>
#endif
#include <vector>

namespace rt {
namespace {

constexpr uint32_t kRtgVersion = 1u;
constexpr uint32_t kRtgFlagZlib = 1u;
constexpr float kPi = 3.14159265358979323846f;

struct RgbF {
    float r, g, b;
};

[[nodiscard]] constexpr float clamp01(float x) noexcept {
    return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x);
}

[[nodiscard]] constexpr float smoothstep(float e0, float e1, float x) noexcept {
    const float t = clamp01((x - e0) / std::max(e1 - e0, 1e-6f));
    return t * t * (3.0f - 2.0f * t);
}

[[nodiscard]] constexpr RgbF lerp_rgb(const RgbF& a, const RgbF& b, float t) noexcept {
    return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
}

[[nodiscard]] inline uint8_t to_byte(float v) noexcept {
    if (v <= 0.0f) return 0u;
    if (v >= 255.0f) return 255u;
    return static_cast<uint8_t>(v + 0.5f);
}

[[nodiscard]] inline float hash2f(int x, int y) noexcept {
    uint32_t n = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u;
    n = (n ^ (n >> 13u)) * 1274126177u;
    return static_cast<float>((n ^ (n >> 16u)) & 0xFFFFu) * (1.0f / 65535.0f);
}

[[nodiscard]] inline float smooth_noise2(float x, float y) noexcept {
    const float fx = std::floor(x);
    const float fy = std::floor(y);
    const int ix = static_cast<int>(fx);
    const int iy = static_cast<int>(fy);
    const float tx = x - fx;
    const float ty = y - fy;
    const float ux = tx * tx * (3.0f - 2.0f * tx);
    const float uy = ty * ty * (3.0f - 2.0f * ty);
    const float a = hash2f(ix, iy);
    const float b = hash2f(ix + 1, iy);
    const float c = hash2f(ix, iy + 1);
    const float d = hash2f(ix + 1, iy + 1);
    return (a * (1.0f - ux) + b * ux) * (1.0f - uy) + (c * (1.0f - ux) + d * ux) * uy;
}

inline void blend_px(uint8_t* rgba, int w, int h, int x, int y, float r, float g, float b, float a) noexcept {
    if (x < 0 || x >= w || y < 0 || y >= h || a <= 0.001f) return;
    const size_t off = (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4u;
    const float ca = std::min(1.0f, a);
    const float ia = 1.0f - ca;
    rgba[off + 0u] = to_byte(static_cast<float>(rgba[off + 0u]) * ia + r * ca);
    rgba[off + 1u] = to_byte(static_cast<float>(rgba[off + 1u]) * ia + g * ca);
    rgba[off + 2u] = to_byte(static_cast<float>(rgba[off + 2u]) * ia + b * ca);
    rgba[off + 3u] = 255u;
}

[[nodiscard]] inline float seg_dist_sq(float fx, float fy, float x0, float y0, float dx, float dy, float inv_l2) noexcept {
    if (inv_l2 > 0.0f) {
        const float t = clamp01(((fx - x0) * dx + (fy - y0) * dy) * inv_l2);
        const float ex = fx - (x0 + t * dx);
        const float ey = fy - (y0 + t * dy);
        return ex * ex + ey * ey;
    }
    const float ex = fx - x0;
    const float ey = fy - y0;
    return ex * ex + ey * ey;
}

void draw_capsule_aa(uint8_t* rgba, int w, int h,
                     int clip_y0, int clip_y1,
                     float x0, float y0, float x1, float y1,
                     float half_w, float r, float g, float b, float alpha = 1.0f) noexcept {
    const float pad = half_w + 1.0f;
    const float max_d = half_w + 0.49f;
    const float max_d2 = max_d * max_d;
    const int min_x = std::max(0, static_cast<int>(std::floor(std::min(x0, x1) - pad)));
    const int max_x = std::min(w - 1, static_cast<int>(std::ceil(std::max(x0, x1) + pad)));
    const int min_y = std::max(clip_y0, static_cast<int>(std::floor(std::min(y0, y1) - pad)));
    const int max_y = std::min(clip_y1 - 1, static_cast<int>(std::ceil(std::max(y0, y1) + pad)));
    if (min_x > max_x || min_y > max_y) return;

    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float l2 = dx * dx + dy * dy;
    const float inv_l2 = (l2 > 1e-6f) ? (1.0f / l2) : 0.0f;

    for (int py = min_y; py <= max_y; ++py) {
        const float fy = static_cast<float>(py) + 0.5f;
        for (int px = min_x; px <= max_x; ++px) {
            const float d2 = seg_dist_sq(static_cast<float>(px) + 0.5f, fy, x0, y0, dx, dy, inv_l2);
            if (d2 >= max_d2) continue;
            const float cov = clamp01(half_w + 0.5f - std::sqrt(d2));
            if (cov > 0.01f) {
                blend_px(rgba, w, h, px, py, r, g, b, cov * alpha);
            }
        }
    }
}

void draw_capsule_aa_masked(uint8_t* rgba, int w, int h,
                            int clip_y0, int clip_y1,
                            float x0, float y0, float x1, float y1,
                            float half_w, float r, float g, float b, float alpha,
                            const uint16_t* owner, int owner_row_off, uint16_t my_id) noexcept {
    const float pad = half_w + 1.0f;
    const float max_d = half_w + 0.49f;
    const float max_d2 = max_d * max_d;
    const int min_x = std::max(0, static_cast<int>(std::floor(std::min(x0, x1) - pad)));
    const int max_x = std::min(w - 1, static_cast<int>(std::ceil(std::max(x0, x1) + pad)));
    const int min_y = std::max(clip_y0, static_cast<int>(std::floor(std::min(y0, y1) - pad)));
    const int max_y = std::min(clip_y1 - 1, static_cast<int>(std::ceil(std::max(y0, y1) + pad)));
    if (min_x > max_x || min_y > max_y) return;

    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float l2 = dx * dx + dy * dy;
    const float inv_l2 = (l2 > 1e-6f) ? (1.0f / l2) : 0.0f;

    for (int py = min_y; py <= max_y; ++py) {
        const float fy = static_cast<float>(py) + 0.5f;
        const size_t row_i = static_cast<size_t>(py - owner_row_off) * static_cast<size_t>(w);
        for (int px = min_x; px <= max_x; ++px) {
            if (owner != nullptr) {
                const uint16_t cur = owner[row_i + static_cast<size_t>(px)];
                if (cur != 0u && cur != my_id) continue;
            }
            const float d2 = seg_dist_sq(static_cast<float>(px) + 0.5f, fy, x0, y0, dx, dy, inv_l2);
            if (d2 >= max_d2) continue;
            const float cov = clamp01(half_w + 0.5f - std::sqrt(d2));
            if (cov > 0.01f) {
                blend_px(rgba, w, h, px, py, r, g, b, cov * alpha);
            }
        }
    }
}

void draw_capsule_world_tex(uint8_t* rgba, int w, int h,
                            int clip_y0, int clip_y1,
                            float x0, float y0, float x1, float y1,
                            float half_w, float sub_x0, float sub_z0, float px_to_world,
                            bool is_paver, bool is_asphalt, float base_tone,
                            uint16_t* owner = nullptr, int owner_row_off = 0,
                            uint16_t my_id = 0u, float inner_hw = 0.0f) noexcept {
    const float pad = half_w + 1.0f;
    const float max_d = half_w + 0.49f;
    const float max_d2 = max_d * max_d;
    const int min_x = std::max(0, static_cast<int>(std::floor(std::min(x0, x1) - pad)));
    const int max_x = std::min(w - 1, static_cast<int>(std::ceil(std::max(x0, x1) + pad)));
    const int min_y = std::max(clip_y0, static_cast<int>(std::floor(std::min(y0, y1) - pad)));
    const int max_y = std::min(clip_y1 - 1, static_cast<int>(std::ceil(std::max(y0, y1) + pad)));
    if (min_x > max_x || min_y > max_y) return;

    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float l2 = dx * dx + dy * dy;
    const float inv_l2 = (l2 > 1e-6f) ? (1.0f / l2) : 0.0f;
    const float inv_hw = 1.0f / std::max(half_w, 1e-4f);

    for (int py = min_y; py <= max_y; ++py) {
        const float fy = static_cast<float>(py) + 0.5f;
        const float wz_m = (sub_z0 + fy * px_to_world) * 100.0f;
        const size_t row_i = static_cast<size_t>(py - owner_row_off) * static_cast<size_t>(w);
        for (int px = min_x; px <= max_x; ++px) {
            const float fx = static_cast<float>(px) + 0.5f;
            const float d2 = seg_dist_sq(fx, fy, x0, y0, dx, dy, inv_l2);
            if (d2 >= max_d2) continue;
            const float d = std::sqrt(d2);
            const float cov = clamp01(half_w + 0.5f - d);
            if (cov <= 0.01f) continue;

            if (owner != nullptr && inner_hw > 0.0f && d < inner_hw) {
                uint16_t& cur = owner[row_i + static_cast<size_t>(px)];
                cur = (cur == 0u || cur == my_id) ? my_id : 0xFFFFu;
            }

            const float wx_m = (sub_x0 + fx * px_to_world) * 100.0f;
            if (is_paver) {
                // World-locked 60 cm running-bond Taipei granite sidewalk slabs (anti-aliased joints to prevent Moiré)
                const float px_m = px_to_world * 100.0f;
                const float j_fade = clamp01(1.0f - (px_m - 0.10f) / 0.28f);
                const float jw = std::max(0.022f, px_m * 0.38f);
                const int ry = static_cast<int>(std::floor(wz_m / 0.60f));
                const float shift = (ry & 1) ? 0.30f : 0.0f;
                const float lx = (wx_m + shift) - std::floor((wx_m + shift) / 0.60f) * 0.60f;
                const float lz = wz_m - static_cast<float>(ry) * 0.60f;
                const int rx = static_cast<int>(std::floor((wx_m + shift) / 0.60f));
                const float ht = hash2f(rx, ry);
                const float grit = (smooth_noise2(wx_m * 5.0f, wz_m * 5.0f) - 0.5f) * 9.0f;
                const float warm = (ht - 0.5f) * 5.0f;
                float tone = 140.0f + (ht - 0.5f) * 18.0f + grit;
                if (j_fade > 0.02f && (lx < jw || lz < jw)) {
                    tone -= 16.0f * j_fade;
                }
                blend_px(rgba, w, h, px, py, tone + warm, tone + warm * 0.4f, tone - warm * 0.6f, cov * 0.96f);
            } else if (is_asphalt) {
                // World-locked weathered asphalt aggregate + subtle tire-wear tracks
                const float u = d * inv_hw; // 0 centerline .. 1 edge
                const float wear = 10.0f * (std::exp(-((u - 0.32f) / 0.16f) * ((u - 0.32f) / 0.16f)) +
                                            std::exp(-((u - 0.72f) / 0.16f) * ((u - 0.72f) / 0.16f)));
                const float g1 = (smooth_noise2(wx_m * 5.0f, wz_m * 5.0f) - 0.5f) * 16.0f;
                const float g2 = (smooth_noise2(wx_m * 1.4f, wz_m * 1.4f) - 0.5f) * 12.0f;
                const float patch = 6.0f * std::sin(wx_m * 0.25f + wz_m * 0.17f);
                const float b = base_tone + g1 + g2 + wear + patch;
                blend_px(rgba, w, h, px, py, b * 0.98f, b * 0.99f, b * 1.03f, cov);
            }
        }
    }
}

void draw_disc_asphalt(uint8_t* rgba, int w, int h,
                       int clip_y0, int clip_y1,
                       float cx, float cy, float rad,
                       float sub_x0, float sub_z0, float px_to_world, float base_tone) noexcept {
    const float pad = rad + 1.0f;
    const int min_x = std::max(0, static_cast<int>(std::floor(cx - pad)));
    const int max_x = std::min(w - 1, static_cast<int>(std::ceil(cx + pad)));
    const int min_y = std::max(clip_y0, static_cast<int>(std::floor(cy - pad)));
    const int max_y = std::min(clip_y1 - 1, static_cast<int>(std::ceil(cy + pad)));
    if (min_x > max_x || min_y > max_y) return;
    const float max_d = rad + 0.49f;
    const float max_d2 = max_d * max_d;
    for (int py = min_y; py <= max_y; ++py) {
        const float fy = static_cast<float>(py) + 0.5f;
        const float dy_c = fy - cy;
        const float wz_m = (sub_z0 + fy * px_to_world) * 100.0f;
        for (int px = min_x; px <= max_x; ++px) {
            const float fx = static_cast<float>(px) + 0.5f;
            const float dx_c = fx - cx;
            const float d2 = dx_c * dx_c + dy_c * dy_c;
            if (d2 >= max_d2) continue;
            const float d = std::sqrt(d2);
            const float cov = clamp01(rad + 0.5f - d);
            if (cov <= 0.01f) continue;
            const float wx_m = (sub_x0 + fx * px_to_world) * 100.0f;
            const float g1 = (hash2f(static_cast<int>(wx_m * 12.0f), static_cast<int>(wz_m * 12.0f)) - 0.5f) * 22.0f;
            const float g2 = (hash2f(static_cast<int>(wx_m * 3.0f), static_cast<int>(wz_m * 3.0f)) - 0.5f) * 14.0f;
            const float patch = 6.0f * std::sin(wx_m * 0.25f + wz_m * 0.17f);
            const float b = base_tone + g1 + g2 + patch;
            blend_px(rgba, w, h, px, py, b * 0.98f, b * 0.99f, b * 1.03f, cov);
        }
    }
}

void draw_oriented_rect_aa(uint8_t* rgba, int w, int h,
                           int clip_y0, int clip_y1,
                           float cx, float cy, float ux, float uy,
                           float s0, float s1, float t0, float t1,
                           float r, float g, float b, float alpha = 1.0f) noexcept {
    const float rx = -uy;
    const float ry = ux;
    const float sc = 0.5f * (s0 + s1);
    const float hs = 0.5f * std::fabs(s1 - s0);
    const float tc = 0.5f * (t0 + t1);
    const float ht = 0.5f * std::fabs(t1 - t0);
    const float mx = cx + ux * sc + rx * tc;
    const float my = cy + uy * sc + ry * tc;
    const float ext = std::hypot(hs, ht) + 2.0f;
    const int min_x = std::max(0, static_cast<int>(std::floor(mx - ext)));
    const int max_x = std::min(w - 1, static_cast<int>(std::ceil(mx + ext)));
    const int min_y = std::max(clip_y0, static_cast<int>(std::floor(my - ext)));
    const int max_y = std::min(clip_y1 - 1, static_cast<int>(std::ceil(my + ext)));
    if (min_x > max_x || min_y > max_y) return;

    for (int py = min_y; py <= max_y; ++py) {
        const float dy = (static_cast<float>(py) + 0.5f) - my;
        for (int px = min_x; px <= max_x; ++px) {
            const float dx = (static_cast<float>(px) + 0.5f) - mx;
            const float ds = std::fabs(dx * ux + dy * uy) - hs;
            const float dt = std::fabs(dx * rx + dy * ry) - ht;
            const float sdf = std::max(ds, dt);
            const float cov = clamp01(0.5f - sdf);
            if (cov > 0.01f) {
                blend_px(rgba, w, h, px, py, r, g, b, cov * alpha);
            }
        }
    }
}

void draw_dashed_line(uint8_t* rgba, int w, int h,
                      int clip_y0, int clip_y1,
                      float x0, float y0, float x1, float y1,
                      float dash_len, float gap_len, float half_w,
                      float r, float g, float b, float alpha = 0.85f) noexcept {
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float seg_len = std::hypot(dx, dy);
    if (seg_len < dash_len * 0.5f) return;
    const float ux = dx / seg_len;
    const float uy = dy / seg_len;
    const float period = dash_len + gap_len;
    for (float s = 0.0f; s < seg_len; s += period) {
        const float s1 = std::min(seg_len, s + dash_len);
        draw_capsule_aa(rgba, w, h, clip_y0, clip_y1,
                        x0 + ux * s, y0 + uy * s,
                        x0 + ux * s1, y0 + uy * s1,
                        half_w, r, g, b, alpha);
    }
}

void draw_oriented_rect_aa_masked(uint8_t* rgba, int w, int h,
                                  int clip_y0, int clip_y1,
                                  float cx, float cy, float ux, float uy,
                                  float s0, float s1, float t0, float t1,
                                  float r, float g, float b, float alpha,
                                  const uint16_t* owner, int owner_row_off, uint16_t my_id) noexcept {
    const float rx = -uy;
    const float ry = ux;
    const float sc = 0.5f * (s0 + s1);
    const float hs = 0.5f * std::fabs(s1 - s0);
    const float tc = 0.5f * (t0 + t1);
    const float ht = 0.5f * std::fabs(t1 - t0);
    const float mx = cx + ux * sc + rx * tc;
    const float my = cy + uy * sc + ry * tc;
    const float ext = std::hypot(hs, ht) + 2.0f;
    const int min_x = std::max(0, static_cast<int>(std::floor(mx - ext)));
    const int max_x = std::min(w - 1, static_cast<int>(std::ceil(mx + ext)));
    const int min_y = std::max(clip_y0, static_cast<int>(std::floor(my - ext)));
    const int max_y = std::min(clip_y1 - 1, static_cast<int>(std::ceil(my + ext)));
    if (min_x > max_x || min_y > max_y) return;

    for (int py = min_y; py <= max_y; ++py) {
        const float dy = (static_cast<float>(py) + 0.5f) - my;
        const size_t row_i = static_cast<size_t>(py - owner_row_off) * static_cast<size_t>(w);
        for (int px = min_x; px <= max_x; ++px) {
            if (owner != nullptr) {
                const uint16_t cur = owner[row_i + static_cast<size_t>(px)];
                if (cur != 0u && cur != my_id) continue;
            }
            const float dx = (static_cast<float>(px) + 0.5f) - mx;
            const float ds = std::fabs(dx * ux + dy * uy) - hs;
            const float dt = std::fabs(dx * rx + dy * ry) - ht;
            const float cov = clamp01(0.5f - std::max(ds, dt));
            if (cov > 0.01f) blend_px(rgba, w, h, px, py, r, g, b, cov * alpha);
        }
    }
}

// MOTC Art. 188: 4.5 m white directional lane arrow pointing along (-ux, -uy) (toward intersection)
// kind: 0 = straight, 1 = left, 2 = straight + right
void draw_lane_arrow_aa(uint8_t* rgba, int w, int h,
                        int clip_y0, int clip_y1,
                        float cx, float cy, float ux, float uy,
                        float s_center, float t_center, float ppm, int kind) noexcept {
    const float rx = -uy;
    const float ry = ux;
    const float fx = -ux; // forward toward intersection
    const float fy = -uy;
    const float ax = cx + ux * s_center + rx * t_center;
    const float ay = cy + uy * s_center + ry * t_center;
    const float sw = std::max(0.55f, 0.14f * ppm); // stem half-width (28 cm total)
    const float r = 234.0f, g = 234.0f, b = 228.0f, a = 0.90f;
    // Main stem
    draw_oriented_rect_aa(rgba, w, h, clip_y0, clip_y1, ax, ay, fx, fy,
                          -2.2f * ppm, (kind == 1 ? 0.6f : 1.0f) * ppm, -sw, sw, r, g, b, a);
    if (kind == 0 || kind == 2) {
        // Straight chevron arrowhead pointing along (fx, fy)
        for (int k = 0; k < 5; ++k) {
            const float u0 = (0.95f + static_cast<float>(k) * 0.25f) * ppm;
            const float u1 = u0 + 0.30f * ppm;
            const float hw_k = (0.58f - static_cast<float>(k) * 0.105f) * ppm;
            draw_oriented_rect_aa(rgba, w, h, clip_y0, clip_y1, ax, ay, fx, fy,
                                  u0, u1, -hw_k, hw_k, r, g, b, a);
        }
    }
    if (kind == 1) {
        // Left-turn arm (facing oncoming traffic along (fx, fy), +t is driver's RIGHT, -t is driver's LEFT)
        draw_oriented_rect_aa(rgba, w, h, clip_y0, clip_y1, ax, ay, fx, fy,
                              0.2f * ppm, 0.85f * ppm, -0.85f * ppm, 0.0f, r, g, b, a);
        for (int k = 0; k < 4; ++k) {
            const float v0 = (-0.80f - static_cast<float>(k) * 0.18f) * ppm;
            const float v1 = v0 - 0.22f * ppm;
            const float hh = (0.52f - static_cast<float>(k) * 0.11f) * ppm;
            draw_oriented_rect_aa(rgba, w, h, clip_y0, clip_y1, ax, ay, fx, fy,
                                  0.52f * ppm - hh, 0.52f * ppm + hh, v1, v0, r, g, b, a);
        }
    } else if (kind == 2) {
        // Right-turn branch (facing oncoming traffic along (fx, fy), +t is driver's RIGHT)
        draw_oriented_rect_aa(rgba, w, h, clip_y0, clip_y1, ax, ay, fx, fy,
                              -0.45f * ppm, 0.12f * ppm, 0.0f, 0.82f * ppm, r, g, b, a);
        for (int k = 0; k < 4; ++k) {
            const float v0 = (0.82f + static_cast<float>(k) * 0.18f) * ppm;
            const float v1 = v0 + 0.22f * ppm;
            const float hh = (0.48f - static_cast<float>(k) * 0.10f) * ppm;
            draw_oriented_rect_aa(rgba, w, h, clip_y0, clip_y1, ax, ay, fx, fy,
                                  -0.16f * ppm - hh, -0.16f * ppm + hh, v0, v1, r, g, b, a);
        }
    }
}

// Texture-first curbside slotted cast-iron storm-drain grate (側溝水溝蓋: 1.20 m x 0.42 m)
void draw_drain_grate_aa(uint8_t* rgba, int w, int h,
                         int clip_y0, int clip_y1,
                         float cx, float cy, float ux, float uy,
                         float s_center, float t_center, float ppm,
                         const uint16_t* owner = nullptr, int owner_row_off = 0, uint16_t my_id = 0u) noexcept {
    if (ppm < 3.5f) return;
    const float hs = 0.60f * ppm;
    const float ht = 0.21f * ppm;
    if (owner != nullptr) {
        draw_oriented_rect_aa_masked(rgba, w, h, clip_y0, clip_y1, cx, cy, ux, uy,
                                     s_center - hs, s_center + hs, t_center - ht, t_center + ht,
                                     52.0f, 54.0f, 56.0f, 0.96f, owner, owner_row_off, my_id);
        for (int si = -2; si <= 2; ++si) {
            const float ss = s_center + static_cast<float>(si) * 0.20f * ppm;
            const float sh = 0.042f * ppm;
            draw_oriented_rect_aa_masked(rgba, w, h, clip_y0, clip_y1, cx, cy, ux, uy,
                                         ss - sh, ss + sh, t_center - ht * 0.72f, t_center + ht * 0.72f,
                                         20.0f, 21.0f, 23.0f, 0.95f, owner, owner_row_off, my_id);
        }
    } else {
        draw_oriented_rect_aa(rgba, w, h, clip_y0, clip_y1, cx, cy, ux, uy,
                              s_center - hs, s_center + hs, t_center - ht, t_center + ht,
                              52.0f, 54.0f, 56.0f, 0.96f);
        for (int si = -2; si <= 2; ++si) {
            const float ss = s_center + static_cast<float>(si) * 0.20f * ppm;
            const float sh = 0.042f * ppm;
            draw_oriented_rect_aa(rgba, w, h, clip_y0, clip_y1, cx, cy, ux, uy,
                                  ss - sh, ss + sh, t_center - ht * 0.72f, t_center + ht * 0.72f,
                                  20.0f, 21.0f, 23.0f, 0.95f);
        }
    }
}

// Texture-first circular cast-iron street manhole cover (人孔蓋: 0.78 m dia)
void draw_manhole_cover_aa(uint8_t* rgba, int w, int h,
                           int clip_y0, int clip_y1,
                           float mx, float my, float ppm,
                           const uint16_t* owner = nullptr, int owner_row_off = 0, uint16_t my_id = 0u) noexcept {
    if (ppm < 3.5f) return;
    const float r_out = 0.39f * ppm;
    const float r_mid = 0.31f * ppm;
    const float r_in = 0.14f * ppm;
    const int min_x = std::max(0, static_cast<int>(std::floor(mx - r_out - 1.5f)));
    const int max_x = std::min(w - 1, static_cast<int>(std::ceil(mx + r_out + 1.5f)));
    const int min_y = std::max(clip_y0, static_cast<int>(std::floor(my - r_out - 1.5f)));
    const int max_y = std::min(clip_y1 - 1, static_cast<int>(std::ceil(my + r_out + 1.5f)));
    if (min_x > max_x || min_y > max_y) return;
    for (int py = min_y; py <= max_y; ++py) {
        const float dy = (static_cast<float>(py) + 0.5f) - my;
        const size_t row_i = (owner != nullptr) ? static_cast<size_t>(py - owner_row_off) * static_cast<size_t>(w) : 0u;
        for (int px = min_x; px <= max_x; ++px) {
            if (owner != nullptr) {
                const uint16_t cur = owner[row_i + static_cast<size_t>(px)];
                if (cur != 0u && cur != my_id) continue;
            }
            const float dx = (static_cast<float>(px) + 0.5f) - mx;
            const float dist = std::hypot(dx, dy);
            const float cov = clamp01(r_out + 0.5f - dist);
            if (cov <= 0.01f) continue;
            float cr = 58.0f, cg = 60.0f, cb = 62.0f;
            if (dist > r_mid) {
                cr = 34.0f; cg = 36.0f; cb = 38.0f; // dark collar ring
            } else if (std::fabs(dist - r_in) < std::max(0.45f, 0.03f * ppm) ||
                       (dist > r_in && (std::fabs(dx) < 0.035f * ppm || std::fabs(dy) < 0.035f * ppm))) {
                cr = 74.0f; cg = 76.0f; cb = 78.0f; // cast relief rib
            }
            blend_px(rgba, w, h, px, py, cr, cg, cb, cov * 0.94f);
        }
    }
}

void draw_pavement_cjk_glyph_aa(uint8_t* rgba, int w, int h,
                                int clip_y0, int clip_y1,
                                std::span<const cjk::Stroke> strokes,
                                float ax, float ay, float fx, float fy,
                                float char_h_px, float char_w_px, float stroke_hw,
                                float r, float g, float b, float alpha,
                                const uint16_t* owner = nullptr,
                                int owner_row_off = 0,
                                uint16_t my_id = 0u) noexcept {
    // World XZ (+X East, +Z South, +Y Up): facing (fx, fy), viewer RIGHT is (-fy, fx).
    const float rx = -fy;
    const float ry = fx;
    for (const auto& st : strokes) {
        const float s0 = (0.5f - st.y0) * char_h_px;
        const float t0 = (st.x0 - 0.5f) * char_w_px;
        const float s1 = (0.5f - st.y1) * char_h_px;
        const float t1 = (st.x1 - 0.5f) * char_w_px;
        const float px0 = ax + fx * s0 + rx * t0;
        const float py0 = ay + fy * s0 + ry * t0;
        const float px1 = ax + fx * s1 + rx * t1;
        const float py1 = ay + fy * s1 + ry * t1;
        if (owner != nullptr) {
            draw_capsule_aa_masked(rgba, w, h, clip_y0, clip_y1, px0, py0, px1, py1,
                                   stroke_hw, r, g, b, alpha, owner, owner_row_off, my_id);
        } else {
            draw_capsule_aa(rgba, w, h, clip_y0, clip_y1, px0, py0, px1, py1,
                            stroke_hw, r, g, b, alpha);
        }
    }
}

// MOTC Art. 163: Elongated white vector-stroke stencil "慢" facing oncoming traffic (-ux, -uy)
void draw_pavement_stencil_slow(uint8_t* rgba, int w, int h,
                                int clip_y0, int clip_y1,
                                float cx, float cy, float ux, float uy,
                                float s_center, float t_center, float ppm) noexcept {
    const float fx = -ux;
    const float fy = -uy;
    const float ax = cx + ux * s_center + (-uy) * t_center;
    const float ay = cy + uy * s_center + ux * t_center;
    draw_pavement_cjk_glyph_aa(rgba, w, h, clip_y0, clip_y1, cjk::kGlyphSlow,
                               ax, ay, fx, fy, 2.50f * ppm, 1.65f * ppm,
                               std::max(0.50f, 0.085f * ppm), 234.0f, 234.0f, 228.0f, 0.90f);
}

// MOTC Art. 178: Elongated yellow 4-character vector-stroke stencil "禁行機車" on fast inner lanes
void draw_pavement_stencil_no_moto(uint8_t* rgba, int w, int h,
                                   int clip_y0, int clip_y1,
                                   float cx, float cy, float ux, float uy,
                                   float s_center, float t_center, float ppm) noexcept {
    const float fx = -ux;
    const float fy = -uy;
    const float ax = cx + ux * s_center + (-uy) * t_center;
    const float ay = cy + uy * s_center + ux * t_center;
    const float stroke_hw = std::max(0.45f, 0.062f * ppm);
    // 4 stacked elongated character bands (禁 / 行 / 機 / 車) reading forward along road toward intersection
    static constexpr float kBands[4] = {2.70f, 0.90f, -0.90f, -2.70f};
    for (int i = 0; i < 4; ++i) {
        const float sc = kBands[i] * ppm;
        draw_pavement_cjk_glyph_aa(rgba, w, h, clip_y0, clip_y1, cjk::kNoMotoChars[i],
                                   ax + fx * sc, ay + fy * sc, fx, fy,
                                   1.45f * ppm, 1.15f * ppm, stroke_hw,
                                   232.0f, 186.0f, 42.0f, 0.90f);
    }
}

[[nodiscard]] bool checked_mul_add(size_t count, size_t elem_size, size_t& acc) noexcept {
    if (count > 0u && elem_size > (std::numeric_limits<size_t>::max() / count)) return false;
    const size_t bytes = count * elem_size;
    if (bytes > (std::numeric_limits<size_t>::max() - acc)) return false;
    acc += bytes;
    return true;
}

[[nodiscard]] float ang_diff(float a, float b) noexcept {
    float d = std::fabs(std::fmod(a - b, 2.0f * kPi));
    if (d > kPi) d = 2.0f * kPi - d;
    return d;
}

struct LocalArm {
    float angle;
    float width_m;
    uint8_t cls;
    bool oneway;
    int8_t oneway_dir; // 0=two-way, +1=outgoing from center, -1=incoming toward center
    bool has_median = false;
};

struct LocalJunc {
    float wx, wz;
    float score;
    std::vector<LocalArm> arms;
};

std::vector<LocalArm> cluster_local_arms(const std::vector<LocalArm>& raw) {
    if (raw.empty()) return {};
    std::vector<LocalArm> ord = raw;
    std::sort(ord.begin(), ord.end(), [](const LocalArm& a, const LocalArm& b) {
        return (a.cls != b.cls) ? (a.cls > b.cls) : (a.width_m > b.width_m);
    });
    const float merge_rad = 30.0f * kPi / 180.0f;
    std::vector<std::vector<LocalArm>> cls_groups;
    for (const auto& a : ord) {
        bool hit = false;
        for (auto& g : cls_groups) {
            if (ang_diff(a.angle, g[0].angle) <= merge_rad) {
                g.push_back(a);
                hit = true;
                break;
            }
        }
        if (!hit) cls_groups.push_back({a});
    }
    std::vector<LocalArm> out;
    out.reserve(cls_groups.size());
    for (const auto& g : cls_groups) {
        float sx = 0.0f, sz = 0.0f;
        uint8_t max_c = 0u;
        int ow_cnt = 0;
        bool has_out = false;
        bool has_in = false;
        bool any_med = false;
        float max_w = 0.0f;
        for (const auto& a : g) {
            const float wt = static_cast<float>(a.cls + 1u);
            sx += std::cos(a.angle) * wt;
            sz += std::sin(a.angle) * wt;
            max_c = std::max(max_c, a.cls);
            max_w = std::max(max_w, a.width_m);
            if (a.has_median) any_med = true;
            if (a.oneway) {
                ++ow_cnt;
                if (a.oneway_dir > 0) has_out = true;
                else if (a.oneway_dir < 0) has_in = true;
            }
        }
        float w_m = max_w;
        bool ow = false;
        int8_t ow_dir = 0;
        if (g.size() >= 2u && ow_cnt >= 2 && has_out && has_in) {
            w_m = std::min(38.0f, g[0].width_m + g[1].width_m + 3.0f);
            ow = false;
            ow_dir = 0;
            any_med = true;
        } else if (ow_cnt == static_cast<int>(g.size()) && (has_out != has_in)) {
            ow = true;
            ow_dir = has_out ? static_cast<int8_t>(1) : static_cast<int8_t>(-1);
        }
        out.push_back(LocalArm{std::atan2(sz, sx), w_m, max_c, ow, ow_dir, any_med});
    }
    std::sort(out.begin(), out.end(), [](const LocalArm& a, const LocalArm& b) {
        return a.angle < b.angle;
    });
    return out;
}

} // namespace

RoadLaneLayout compute_road_lane_layout(uint8_t hw_class,
                                        float width_m,
                                        float half_w_m,
                                        uint8_t flags) noexcept {
    RoadLaneLayout out{};
    const float eff_half = std::max(half_w_m, 2.0f);
    const float eff_w = std::max(width_m, eff_half * 2.0f);
    if (hw_class <= 1u || hw_class >= 7u) {
        out.total_lanes = (eff_w >= 6.4f) ? 2 : 1;
        out.lanes_per_dir = out.total_lanes;
        out.lane_width_m = eff_w / static_cast<float>(out.total_lanes);
        return out;
    }

    const bool oneway = (flags & 2u) != 0u;
    const bool has_median = (flags & 4u) != 0u;

    if (oneway) {
        out.center_kind = RoadCenterKind::None;
        if (eff_w >= 14.0f) {
            out.total_lanes = 4;
            out.dash_count = 3;
            out.dash_offsets_m[0] = -0.50f * eff_half;
            out.dash_offsets_m[1] = 0.0f;
            out.dash_offsets_m[2] = 0.50f * eff_half;
        } else if (eff_w >= 10.0f) {
            out.total_lanes = 3;
            out.dash_count = 2;
            out.dash_offsets_m[0] = -(1.0f / 3.0f) * eff_half;
            out.dash_offsets_m[1] = (1.0f / 3.0f) * eff_half;
        } else if (eff_w >= 6.4f) {
            out.total_lanes = 2;
            out.dash_count = 1;
            out.dash_offsets_m[0] = 0.0f;
        } else {
            out.total_lanes = 1;
            out.dash_count = 0;
        }
        out.lanes_per_dir = out.total_lanes;
        out.lane_width_m = eff_w / static_cast<float>(out.total_lanes);
        return out;
    }

    if (has_median && eff_half >= 8.5f) {
        out.center_kind = RoadCenterKind::GreenMedian;
        out.center_half_w_m = 0.65f;
    } else if (hw_class >= 3u) {
        out.center_kind = RoadCenterKind::DoubleYellow;
        out.center_half_w_m = 0.15f;
    } else if (hw_class == 2u && eff_half >= 3.8f) {
        out.center_kind = RoadCenterKind::DashedYellow;
        out.center_half_w_m = 0.05f;
    } else {
        out.center_kind = RoadCenterKind::None;
        out.center_half_w_m = 0.0f;
    }

    const float dir_w = std::max(2.5f, eff_half - out.center_half_w_m);
    out.lanes_per_dir = (dir_w >= 9.6f) ? 3 : ((eff_w >= 13.0f) ? 2 : 1);
    out.total_lanes = out.lanes_per_dir * 2;
    out.lane_width_m = dir_w / static_cast<float>(out.lanes_per_dir);

    int di = 0;
    for (const float side : {-1.0f, 1.0f}) {
        for (int k = 1; k < out.lanes_per_dir && di < 6; ++k) {
            const float frac = static_cast<float>(k) / static_cast<float>(out.lanes_per_dir);
            out.dash_offsets_m[static_cast<size_t>(di++)] = side * (out.center_half_w_m + dir_w * frac);
        }
    }
    out.dash_count = di;
    return out;
}

std::shared_ptr<const RtgDecoded> decode_rtg_bytes(std::span<const uint8_t> bytes,
                                                   std::string* out_error) {
    if (bytes.size() < sizeof(RtgHeader)) {
        if (out_error) *out_error = "RTG file too small for header";
        return nullptr;
    }

    auto out = std::make_shared<RtgDecoded>();
    std::memcpy(&out->hdr, bytes.data(), sizeof(RtgHeader));
    const RtgHeader& hdr = out->hdr;
    if (std::memcmp(hdr.magic, "RTG1", 4) != 0) {
        if (out_error) *out_error = "Invalid RTG magic (expected RTG1)";
        return nullptr;
    }
    if (hdr.version != kRtgVersion) {
        if (out_error) *out_error = "Unsupported RTG version";
        return nullptr;
    }
    if (hdr.dem_nx < 2u || hdr.dem_nz < 2u || hdr.x1 <= hdr.x0 || hdr.z1 <= hdr.z0) {
        if (out_error) *out_error = "Invalid RTG DEM dimensions or bounds";
        return nullptr;
    }

    const size_t dem_cells = static_cast<size_t>(hdr.dem_nx) * static_cast<size_t>(hdr.dem_nz);
    size_t expected_raw = 0u;
    const bool size_ok =
        checked_mul_add(dem_cells, sizeof(uint16_t), expected_raw) &&
        checked_mul_add(hdr.park_count, sizeof(RtgPoly), expected_raw) &&
        checked_mul_add(hdr.river_count, sizeof(RtgRiver), expected_raw) &&
        checked_mul_add(hdr.road_count, sizeof(RtgRoad), expected_raw) &&
        checked_mul_add(hdr.total_points, sizeof(uint16_t) * 2u, expected_raw);
    if (!size_ok || expected_raw != hdr.payload_raw_size) {
        if (out_error) *out_error = "RTG payload size mismatch";
        return nullptr;
    }

    std::vector<uint8_t> inflated;
    std::span<const uint8_t> payload;
    if ((hdr.flags & kRtgFlagZlib) != 0u) {
        if (!inflate_zlib(bytes.subspan(sizeof(RtgHeader)), inflated, expected_raw) ||
            inflated.size() != expected_raw) {
            if (out_error) *out_error = "Failed to inflate RTG zlib payload";
            return nullptr;
        }
        payload = inflated;
    } else {
        if (bytes.size() - sizeof(RtgHeader) < expected_raw) {
            if (out_error) *out_error = "Truncated RTG raw payload";
            return nullptr;
        }
        payload = bytes.subspan(sizeof(RtgHeader), expected_raw);
    }

    size_t off = 0u;
    out->dem_dm.resize(dem_cells);
    std::memcpy(out->dem_dm.data(), payload.data() + off, dem_cells * sizeof(uint16_t));
    off += dem_cells * sizeof(uint16_t);

    out->parks.resize(hdr.park_count);
    if (hdr.park_count > 0u) {
        std::memcpy(out->parks.data(), payload.data() + off, hdr.park_count * sizeof(RtgPoly));
        off += hdr.park_count * sizeof(RtgPoly);
    }

    out->rivers.resize(hdr.river_count);
    if (hdr.river_count > 0u) {
        std::memcpy(out->rivers.data(), payload.data() + off, hdr.river_count * sizeof(RtgRiver));
        off += hdr.river_count * sizeof(RtgRiver);
    }

    out->roads.resize(hdr.road_count);
    if (hdr.road_count > 0u) {
        std::memcpy(out->roads.data(), payload.data() + off, hdr.road_count * sizeof(RtgRoad));
        off += hdr.road_count * sizeof(RtgRoad);
    }

    out->pts_q.resize(static_cast<size_t>(hdr.total_points) * 2u);
    if (hdr.total_points > 0u) {
        std::memcpy(out->pts_q.data(), payload.data() + off, out->pts_q.size() * sizeof(uint16_t));
    }

    return out;
}

float sample_rtg_dem_m(const RtgDecoded& rtg, float local_x, float local_z) noexcept {
    const RtgHeader& hdr = rtg.hdr;
    if (hdr.dem_nx < 2u || hdr.dem_nz < 2u || hdr.x1 <= hdr.x0 || hdr.z1 <= hdr.z0 || rtg.dem_dm.empty()) {
        return 0.0f;
    }
    const int dnx = static_cast<int>(hdr.dem_nx);
    const int dnz = static_cast<int>(hdr.dem_nz);
    const float fx = clamp01((local_x - hdr.x0) / (hdr.x1 - hdr.x0));
    const float fz = clamp01((local_z - hdr.z0) / (hdr.z1 - hdr.z0));
    const float gx = fx * static_cast<float>(dnx - 1);
    const float gz = fz * static_cast<float>(dnz - 1);
    const int i0 = std::clamp(static_cast<int>(std::floor(gx)), 0, dnx - 2);
    const int j0 = std::clamp(static_cast<int>(std::floor(gz)), 0, dnz - 2);
    const float tx = gx - static_cast<float>(i0);
    const float tz = gz - static_cast<float>(j0);
    const auto& dem = rtg.dem_dm;
    const float h00 = static_cast<float>(dem[static_cast<size_t>(j0 * dnx + i0)]) * 0.1f;
    const float h10 = static_cast<float>(dem[static_cast<size_t>(j0 * dnx + i0 + 1)]) * 0.1f;
    const float h01 = static_cast<float>(dem[static_cast<size_t>((j0 + 1) * dnx + i0)]) * 0.1f;
    const float h11 = static_cast<float>(dem[static_cast<size_t>((j0 + 1) * dnx + i0 + 1)]) * 0.1f;
    return (h00 * (1.0f - tx) + h10 * tx) * (1.0f - tz) +
           (h01 * (1.0f - tx) + h11 * tx) * tz;
}

float sample_rtg_tiles_dem_m(std::span<const RtgTileSlice> tiles, float wx, float wz) noexcept {
    const RtgTileSlice* best = nullptr;
    float best_d2 = std::numeric_limits<float>::max();
    for (const auto& sl : tiles) {
        if (sl.rtg == nullptr) continue;
        const RtgHeader& h = sl.rtg->hdr;
        if (h.dem_nx < 2u || h.dem_nz < 2u || h.x1 <= h.x0 || h.z1 <= h.z0) continue;
        const float lx = wx - sl.offset_x;
        const float lz = wz - sl.offset_z;
        if (lx >= h.x0 && lx <= h.x1 && lz >= h.z0 && lz <= h.z1) {
            return sample_rtg_dem_m(*sl.rtg, lx, lz);
        }
        const float cx = std::clamp(lx, h.x0, h.x1);
        const float cz = std::clamp(lz, h.z0, h.z1);
        const float d2 = (lx - cx) * (lx - cx) + (lz - cz) * (lz - cz);
        if (d2 < best_d2) {
            best_d2 = d2;
            best = &sl;
        }
    }
    return best ? sample_rtg_dem_m(*best->rtg, wx - best->offset_x, wz - best->offset_z) : 0.0f;
}

std::optional<ImageRgba8> rasterize_rtg_decoded_multi(std::span<const RtgTileSlice> tiles_in,
                                                      int resolution,
                                                      float sub_x0,
                                                      float sub_x1,
                                                      float sub_z0,
                                                      float sub_z1,
                                                      std::string* out_error,
                                                      unsigned int max_threads) {
    struct ValidTile {
        const RtgDecoded* rtg;
        float ox, oz;
        float x0, x1, z0, z1;
        float q_to_wx, q_to_wz;
        float step_w;
    };
    std::vector<ValidTile> tiles;
    tiles.reserve(tiles_in.size());
    float union_x0 = 1e30f, union_x1 = -1e30f, union_z0 = 1e30f, union_z1 = -1e30f;
    float min_step_w = 1e30f;
    for (const auto& sl : tiles_in) {
        if (sl.rtg == nullptr) continue;
        const RtgHeader& h = sl.rtg->hdr;
        if (h.dem_nx < 2u || h.dem_nz < 2u || h.x1 <= h.x0 || h.z1 <= h.z0) continue;
        const float sx = h.x1 - h.x0;
        const float sz_h = h.z1 - h.z0;
        const float st = std::min(sx / static_cast<float>(h.dem_nx - 1u),
                                  sz_h / static_cast<float>(h.dem_nz - 1u));
        min_step_w = std::min(min_step_w, st);
        const float tx0 = h.x0 + sl.offset_x;
        const float tx1 = h.x1 + sl.offset_x;
        const float tz0 = h.z0 + sl.offset_z;
        const float tz1 = h.z1 + sl.offset_z;
        union_x0 = std::min(union_x0, tx0);
        union_x1 = std::max(union_x1, tx1);
        union_z0 = std::min(union_z0, tz0);
        union_z1 = std::max(union_z1, tz1);
        tiles.push_back(ValidTile{
            sl.rtg, sl.offset_x, sl.offset_z, tx0, tx1, tz0, tz1,
            sx / 65535.0f, sz_h / 65535.0f, st,
        });
    }
    if (tiles.empty()) {
        if (out_error) *out_error = "No valid decoded RTG tiles provided";
        return std::nullopt;
    }
    if (sub_x1 <= sub_x0 || sub_z1 <= sub_z0) {
        sub_x0 = union_x0; sub_x1 = union_x1;
        sub_z0 = union_z0; sub_z1 = union_z1;
    }

    const int sz = std::clamp(resolution, 256, 4096);
    ImageRgba8 img{};
    img.width = sz;
    img.height = sz;
    img.pixels.assign(static_cast<size_t>(sz) * static_cast<size_t>(sz) * 4u, 255u);
    uint8_t* rgba = img.pixels.data();

    const float sub_span_x = sub_x1 - sub_x0;
    const float sub_span_z = sub_z1 - sub_z0;
    const float px_per_world_x = static_cast<float>(sz) / sub_span_x;
    const float px_per_world_z = static_cast<float>(sz) / sub_span_z;
    const float px_per_meter = px_per_world_x * 0.01f;
    const float px_to_world = sub_span_x / static_cast<float>(sz);

    // Multi-LOD rasterization quality tiers based on texel density (px/m).
    // Why: Ring T1 Fine (1536px / 1200m = 1.28 px/m) must enter street_mode alongside T0 (6.83 px/m)
    //      so road curves, lane counts, centerlines, and crosswalks match seamlessly across the T0/T1 boundary.
    const bool fine_street_mode = (px_per_meter >= 4.0f);
    const bool med_street_mode = (px_per_meter >= 0.90f);
    const bool street_mode = fine_street_mode || med_street_mode;
    const int min_road_cls = (px_per_meter >= 0.90f) ? 0 : ((px_per_meter >= 0.35f) ? 1 : 2);
    const float dem_eps_w = std::max(min_step_w, 1e-4f);

    auto sample_h_m_world = [&](float wx, float wz) noexcept -> float {
        if (tiles.size() == 1u) {
            return sample_rtg_dem_m(*tiles[0].rtg, wx - tiles[0].ox, wz - tiles[0].oz);
        }
        return sample_rtg_tiles_dem_m(tiles_in, wx, wz);
    };

    auto get_world = [&](size_t ti, uint32_t idx) noexcept -> std::pair<float, float> {
        const auto& vt = tiles[ti];
        const auto& pts_q = vt.rtg->pts_q;
        return {
            vt.x0 + static_cast<float>(pts_q[static_cast<size_t>(idx) * 2u + 0u]) * vt.q_to_wx,
            vt.z0 + static_cast<float>(pts_q[static_cast<size_t>(idx) * 2u + 1u]) * vt.q_to_wz,
        };
    };
    auto world_to_px = [&](float wx, float wz) noexcept -> std::pair<float, float> {
        return {
            (wx - sub_x0) * px_per_world_x,
            (wz - sub_z0) * px_per_world_z,
        };
    };
    auto seg_in_view = [&](float ax, float az, float bx, float bz, float pad_w) noexcept -> bool {
        return (std::max(ax, bx) >= sub_x0 - pad_w && std::min(ax, bx) <= sub_x1 + pad_w &&
                std::max(az, bz) >= sub_z0 - pad_w && std::min(az, bz) <= sub_z1 + pad_w);
    };

    auto park_turf_rgb = [](float wx, float wz) noexcept -> RgbF {
        const float stripe = 0.5f + 0.5f * std::sin((wx * 0.72f + wz * 0.45f) * 18.0f);
        const float patch = std::sin(wx * 3.1f + wz * 2.4f) * 0.5f + std::cos(wx * 5.7f - wz * 4.3f) * 0.5f;
        const float n1 = (smooth_noise2(wx * 42.0f, wz * 42.0f) - 0.5f) * 7.0f;
        const float n2 = (smooth_noise2(wx * 170.0f, wz * 170.0f) - 0.5f) * 5.0f;
        const float grit = n1 + n2;
        return {
            58.0f + stripe * 6.0f + patch * 5.0f + grit * 0.6f,
            88.0f + stripe * 9.0f + patch * 7.0f + grit,
            48.0f + stripe * 4.0f + patch * 4.0f + grit * 0.5f,
        };
    };

    // Pre-cull visible primitives once across all overlapping tiles before parallelizing horizontal strips
    bool has_osm_bikeways = false;
    for (const auto& vt : tiles) {
        for (const auto& rd : vt.rtg->roads) {
            if (rd.hw_class == 8u) {
                has_osm_bikeways = true;
                break;
            }
        }
        if (has_osm_bikeways) break;
    }

    struct VisRiverSeg { float x0, y0, x1, y1, half_px; int py0, py1; };
    struct VisBikeSeg { float x0, y0, x1, y1; int py0, py1; };
    struct VisPark { size_t tile_idx; uint32_t pt_offset, pt_count; int y0i, y1i; };
    struct VisRoadSeg {
        float x0, y0, x1, y1;
        float half_w_m, half_px, sw_m;
        int py0, py1;
        uint16_t my_id;
        uint8_t cls, flags;
        float width_m;
    };

    std::vector<VisRiverSeg> vis_rivers;
    std::vector<VisBikeSeg> vis_fallback_bikes;
    for (size_t ti = 0u; ti < tiles.size(); ++ti) {
        const auto& vt = tiles[ti];
        const auto& hdr = vt.rtg->hdr;
        for (const auto& rv : vt.rtg->rivers) {
            if (static_cast<uint64_t>(rv.pt_offset) + rv.pt_count > hdr.total_points || rv.pt_count < 2u) continue;
            const float pad_w = rv.half_width + 0.70f;
            const float half_px = (rv.half_width + 0.55f) * px_per_world_x;
            const float pad_px = half_px + 1.0f;
            for (uint32_t i = 0u; i + 1u < rv.pt_count; ++i) {
                const auto [ax, az] = get_world(ti, rv.pt_offset + i);
                const auto [bx, bz] = get_world(ti, rv.pt_offset + i + 1u);
                if (!seg_in_view(ax, az, bx, bz, pad_w)) continue;
                const auto [x0, y0] = world_to_px(ax, az);
                const auto [x1, y1] = world_to_px(bx, bz);
                const int py0 = std::max(0, static_cast<int>(std::floor(std::min(y0, y1) - pad_px)));
                const int py1 = std::min(sz - 1, static_cast<int>(std::ceil(std::max(y0, y1) + pad_px)));
                if (py0 <= py1) vis_rivers.push_back(VisRiverSeg{x0, y0, x1, y1, half_px, py0, py1});
            }
            if (!has_osm_bikeways) {
                const float bike_off_w = rv.half_width + 0.48f;
                const float bike_hw = std::max(0.75f, 0.019f * px_per_world_x);
                std::vector<std::pair<float, float>> rpts;
                rpts.reserve(rv.pt_count);
                for (uint32_t i = 0u; i < rv.pt_count; ++i) rpts.push_back(get_world(ti, rv.pt_offset + i));
                std::vector<std::pair<float, float>> miter(rv.pt_count, {1.0f, 0.0f});
                for (uint32_t i = 0u; i < rv.pt_count; ++i) {
                    auto seg_n = [&](uint32_t k) -> std::pair<float, float> {
                        const float dx = rpts[k + 1u].first - rpts[k].first;
                        const float dz = rpts[k + 1u].second - rpts[k].second;
                        const float l = std::hypot(dx, dz);
                        return (l > 1e-6f) ? std::make_pair(-dz / l, dx / l) : std::make_pair(1.0f, 0.0f);
                    };
                    if (i == 0u) miter[i] = seg_n(0u);
                    else if (i + 1u == rv.pt_count) miter[i] = seg_n(rv.pt_count - 2u);
                    else {
                        const auto n0 = seg_n(i - 1u);
                        const auto n1 = seg_n(i);
                        const float bx = n0.first + n1.first;
                        const float bz = n0.second + n1.second;
                        const float bl = std::hypot(bx, bz);
                        if (bl < 1e-4f) miter[i] = n1;
                        else {
                            const float mx = bx / bl, mz = bz / bl;
                            const float sc = std::min(1.8f, 1.0f / std::max(0.55f, mx * n1.first + mz * n1.second));
                            miter[i] = {mx * sc, mz * sc};
                        }
                    }
                }
                for (const float side : {-1.0f, 1.0f}) {
                    for (uint32_t i = 0u; i + 1u < rv.pt_count; ++i) {
                        const float ax = rpts[i].first + miter[i].first * bike_off_w * side;
                        const float az = rpts[i].second + miter[i].second * bike_off_w * side;
                        const float bx = rpts[i + 1u].first + miter[i + 1u].first * bike_off_w * side;
                        const float bz = rpts[i + 1u].second + miter[i + 1u].second * bike_off_w * side;
                        if (!seg_in_view(ax, az, bx, bz, 0.25f)) continue;
                        const auto [x0, y0] = world_to_px(ax, az);
                        const auto [x1, y1] = world_to_px(bx, bz);
                        const int py0 = std::max(0, static_cast<int>(std::floor(std::min(y0, y1) - bike_hw - 1.0f)));
                        const int py1 = std::min(sz - 1, static_cast<int>(std::ceil(std::max(y0, y1) + bike_hw + 1.0f)));
                        if (py0 <= py1) vis_fallback_bikes.push_back(VisBikeSeg{x0, y0, x1, y1, py0, py1});
                    }
                }
            }
        }
    }

    std::vector<VisPark> vis_parks;
    for (size_t ti = 0u; ti < tiles.size(); ++ti) {
        const auto& vt = tiles[ti];
        const auto& hdr = vt.rtg->hdr;
        for (const auto& pk : vt.rtg->parks) {
            if (static_cast<uint64_t>(pk.pt_offset) + pk.pt_count > hdr.total_points || pk.pt_count < 3u) continue;
            float min_wx = 1e9f, max_wx = -1e9f, min_wz = 1e9f, max_wz = -1e9f;
            for (uint32_t i = 0u; i < pk.pt_count; ++i) {
                const auto [wx, wz] = get_world(ti, pk.pt_offset + i);
                min_wx = std::min(min_wx, wx); max_wx = std::max(max_wx, wx);
                min_wz = std::min(min_wz, wz); max_wz = std::max(max_wz, wz);
            }
            if (max_wx < sub_x0 || min_wx > sub_x1 || max_wz < sub_z0 || min_wz > sub_z1) continue;
            const int y0i = std::max(0, static_cast<int>(std::floor(world_to_px(min_wx, min_wz).second)));
            const int y1i = std::min(sz - 1, static_cast<int>(std::ceil(world_to_px(max_wx, max_wz).second)));
            if (y0i <= y1i) vis_parks.push_back(VisPark{ti, pk.pt_offset, pk.pt_count, y0i, y1i});
        }
    }

    // Adaptive 2D centripetal Catmull-Rom smoother for curved ground roads & bikeways.
    auto subdivide_road_2d = [](const std::vector<std::pair<float, float>>& pts,
                                std::vector<std::pair<float, float>>& out,
                                float target_deg = 3.5f,
                                int max_subdiv = 6) {
    out.clear();
    const size_t n = pts.size();
    if (n < 3u) {
        out = pts;
        return;
    }
    std::vector<float> bend_deg(n, 0.0f);
    std::vector<uint8_t> is_break(n, 0u);
    if (!is_break.empty()) {
        is_break.front() = 1u;
        is_break.back() = 1u;
    }
    for (size_t i = 1u; i + 1u < n; ++i) {
        const float dx0 = pts[i].first - pts[i - 1u].first;
        const float dz0 = pts[i].second - pts[i - 1u].second;
        const float l0 = std::hypot(dx0, dz0);
        const float dx1 = pts[i + 1u].first - pts[i].first;
        const float dz1 = pts[i + 1u].second - pts[i].second;
        const float l1 = std::hypot(dx1, dz1);
        if (l0 < 1e-5f || l1 < 1e-5f) {
            is_break[i] = 1u;
            continue;
        }
        const float c = std::clamp((dx0 * dx1 + dz0 * dz1) / (l0 * l1), -1.0f, 1.0f);
        if (c < 0.31f) is_break[i] = 1u;
        else bend_deg[i] = std::acos(c) * (180.0f / kPi);
    }
    auto lerpp = [](std::pair<float, float> a, std::pair<float, float> b,
                    float ta, float tb, float tv) -> std::pair<float, float> {
        const float d = tb - ta;
        if (d < 1e-6f) return a;
        const float u = (tv - ta) / d;
        return {a.first + (b.first - a.first) * u, a.second + (b.second - a.second) * u};
    };
    out.reserve(n * 2u);
    out.push_back(pts[0]);
    for (size_t i = 0u; i + 1u < n; ++i) {
        const float seg_turn = std::max(is_break[i] ? 0.0f : bend_deg[i],
                                        is_break[i + 1u] ? 0.0f : bend_deg[i + 1u]);
        if (seg_turn < 2.5f) {
            out.push_back(pts[i + 1u]);
            continue;
        }
        const int steps = std::clamp(static_cast<int>(std::ceil(seg_turn / target_deg)), 2, max_subdiv);
        const auto p1 = pts[i];
        const auto p2 = pts[i + 1u];
        const bool mp = (i == 0u || is_break[i] != 0u);
        const bool mn = (i + 2u >= n || is_break[i + 1u] != 0u);
        const std::pair<float, float> p0 = mp ? std::make_pair(p1.first - (p2.first - p1.first), p1.second - (p2.second - p1.second)) : pts[i - 1u];
        const std::pair<float, float> p3 = mn ? std::make_pair(p2.first + (p2.first - p1.first), p2.second + (p2.second - p1.second)) : pts[i + 2u];
        const float d1 = std::max(1e-4f, std::hypot(p2.first - p1.first, p2.second - p1.second));
        const float d0 = mp ? d1 : std::max(1e-4f, std::hypot(p1.first - p0.first, p1.second - p0.second));
        const float d2 = mn ? d1 : std::max(1e-4f, std::hypot(p3.first - p2.first, p3.second - p2.second));
        const float t0 = 0.0f, t1 = t0 + std::sqrt(d0), t2 = t1 + std::sqrt(d1), t3 = t2 + std::sqrt(d2);
        for (int k = 1; k < steps; ++k) {
            const float tv = t1 + (t2 - t1) * (static_cast<float>(k) / static_cast<float>(steps));
            const auto a1 = lerpp(p0, p1, t0, t1, tv);
            const auto a2 = lerpp(p1, p2, t1, t2, tv);
            const auto a3 = lerpp(p2, p3, t2, t3, tv);
            out.push_back(lerpp(lerpp(a1, a2, t0, t2, tv), lerpp(a2, a3, t1, t3, tv), t1, t2, tv));
        }
        out.push_back(p2);
    }
    };

    std::array<std::vector<VisRoadSeg>, 9> vis_roads_by_cls;
    std::vector<std::pair<float, float>> raw_rpts, smooth_rpts;
    size_t road_serial = 0u;
    for (size_t ti = 0u; ti < tiles.size(); ++ti) {
        const auto& vt = tiles[ti];
        const auto& hdr = vt.rtg->hdr;
        for (const auto& rd : vt.rtg->roads) {
            const size_t rd_idx = road_serial++;
            const uint8_t cls = rd.hw_class;
            if (cls > 8u) continue;
            if (cls < 7u && static_cast<int>(cls) < min_road_cls) continue;
            if (street_mode && cls <= 6u && (rd.flags & 1u) != 0u) continue;
            if (static_cast<uint64_t>(rd.pt_offset) + rd.pt_count > hdr.total_points || rd.pt_count < 2u) continue;
            const float half_w_m = (cls == 8u)
                ? (((rd.flags & 8u) == 0u) ? std::clamp(rd.width_m * 0.5f, 1.75f, 2.4f)
                                           : std::clamp(rd.width_m * 0.5f, 1.25f, 2.0f))
                : std::max(cls <= 1u ? 2.2f : 2.5f, rd.width_m * 0.5f);
            const float sw_m = (cls >= 4u) ? 3.4f : (cls == 3u ? 2.4f : (cls == 2u ? 1.8f : 1.5f));
            const float pad_w = (cls == 7u) ? 2.6f : (half_w_m + (fine_street_mode && cls >= 1u && cls <= 5u ? sw_m : 0.0f) + 2.0f) * 0.01f;
            const float min_hw = (cls <= 1u) ? 0.38f : ((cls == 8u) ? 0.45f : 0.55f);
            const float half_px = std::max(min_hw, half_w_m * px_per_meter);
            const float max_pad_px = (cls == 7u)
                ? (170.0f * px_per_meter + 2.0f)
                : (half_px + (fine_street_mode && cls >= 1u && cls <= 5u ? sw_m * px_per_meter : 2.0f) + 2.0f);
            const uint16_t my_id = static_cast<uint16_t>((rd_idx % 65534u) + 1u);
            auto push_seg = [&](float ax, float az, float bx, float bz) {
                if (!seg_in_view(ax, az, bx, bz, pad_w)) return;
                const auto [x0, y0] = world_to_px(ax, az);
                const auto [x1, y1] = world_to_px(bx, bz);
                const int py0 = std::max(0, static_cast<int>(std::floor(std::min(y0, y1) - max_pad_px)));
                const int py1 = std::min(sz - 1, static_cast<int>(std::ceil(std::max(y0, y1) + max_pad_px)));
                if (py0 <= py1) {
                    vis_roads_by_cls[cls].push_back(VisRoadSeg{
                        x0, y0, x1, y1, half_w_m, half_px, sw_m, py0, py1, my_id, cls, rd.flags, rd.width_m
                    });
                }
            };
            if (street_mode && cls != 7u && rd.pt_count >= 3u) {
                raw_rpts.resize(rd.pt_count);
                bool any_vis = false;
                for (uint16_t i = 0u; i < rd.pt_count; ++i) {
                    raw_rpts[i] = get_world(ti, rd.pt_offset + i);
                    if (raw_rpts[i].first >= sub_x0 - pad_w && raw_rpts[i].first <= sub_x1 + pad_w &&
                        raw_rpts[i].second >= sub_z0 - pad_w && raw_rpts[i].second <= sub_z1 + pad_w) {
                        any_vis = true;
                    }
                }
                if (!any_vis) {
                    for (uint16_t i = 0u; i + 1u < rd.pt_count; ++i) {
                        if (seg_in_view(raw_rpts[i].first, raw_rpts[i].second,
                                        raw_rpts[i + 1u].first, raw_rpts[i + 1u].second, pad_w)) {
                            any_vis = true;
                            break;
                        }
                    }
                }
                if (!any_vis) continue;
                subdivide_road_2d(raw_rpts, smooth_rpts, 3.5f, 6);
                for (size_t i = 0u; i + 1u < smooth_rpts.size(); ++i) {
                    push_seg(smooth_rpts[i].first, smooth_rpts[i].second,
                             smooth_rpts[i + 1u].first, smooth_rpts[i + 1u].second);
                }
            } else {
                for (uint16_t i = 0u; i + 1u < rd.pt_count; ++i) {
                    const auto [ax, az] = get_world(ti, rd.pt_offset + i);
                    const auto [bx, bz] = get_world(ti, rd.pt_offset + i + 1u);
                    push_seg(ax, az, bx, bz);
                }
            }
        }
    }

    // Precompute Pass 3D intersection clusters once (read-only across worker strips)
    struct PreJunc {
        float cx, cy, apron_m;
        int py0, py1;
        uint8_t max_c;
        std::vector<LocalArm> arms;
    };
    std::vector<PreJunc> pre_juncs;
    if (street_mode) {
        // Shared OSM junction vertices are pinned in RTG1 (quantization <= 0.35 m), so a tight 1.2 m
        // bucket matches true shared-node crossings without falsely bucketing parallel lanes 3–5 m apart.
        constexpr float kCell = 0.012f;
        std::map<std::pair<int, int>, std::vector<LocalArm>> buckets;
        std::map<std::pair<int, int>, std::array<float, 3>> sums;
        const float pad_j = 0.65f;

        auto push_arm = [&](float wx, float wz, float dx, float dz, const RtgRoad& rd, int8_t ow_dir) {
            const float el = std::hypot(dx, dz);
            if (el < 0.020f) return;
            const auto key = std::make_pair(static_cast<int>(std::lround(wx / kCell)),
                                            static_cast<int>(std::lround(wz / kCell)));
            buckets[key].push_back(LocalArm{
                std::atan2(dz, dx), rd.width_m, rd.hw_class, (rd.flags & 2u) != 0u, ow_dir, (rd.flags & 4u) != 0u
            });
            auto& s = sums[key];
            s[0] += wx; s[1] += wz; s[2] += 1.0f;
        };

        for (size_t ti = 0u; ti < tiles.size(); ++ti) {
            const auto& vt = tiles[ti];
            const auto& hdr = vt.rtg->hdr;
            for (const auto& rd : vt.rtg->roads) {
                if (rd.hw_class < 1u || rd.hw_class > 6u || (rd.flags & 1u) != 0u) continue;
                if (static_cast<uint64_t>(rd.pt_offset) + rd.pt_count > hdr.total_points || rd.pt_count < 2u) continue;
                const bool is_ow = (rd.flags & 2u) != 0u;
                for (uint16_t i = 0u; i < rd.pt_count; ++i) {
                    const auto [wx, wz] = get_world(ti, rd.pt_offset + i);
                    if (wx < sub_x0 - pad_j || wx > sub_x1 + pad_j || wz < sub_z0 - pad_j || wz > sub_z1 + pad_j) continue;
                    if (i + 1u < rd.pt_count) {
                        const auto [nx, nz] = get_world(ti, rd.pt_offset + i + 1u);
                        push_arm(wx, wz, nx - wx, nz - wz, rd, is_ow ? static_cast<int8_t>(1) : static_cast<int8_t>(0));
                    }
                    if (i > 0u) {
                        const auto [px, pz] = get_world(ti, rd.pt_offset + i - 1u);
                        push_arm(wx, wz, px - wx, pz - wz, rd, is_ow ? static_cast<int8_t>(-1) : static_cast<int8_t>(0));
                    }
                }
            }
        }

        struct RawJ { float score, wx, wz; uint8_t max_c; std::vector<LocalArm> arms; };
        std::vector<RawJ> raws;
        for (const auto& kv : buckets) {
            if (kv.second.size() < 2u) continue;
            auto cl = cluster_local_arms(kv.second);
            if (cl.size() < 3u) continue;
            const auto& s = sums[kv.first];
            float sc = 0.0f;
            uint8_t mc = 0u;
            for (const auto& a : cl) {
                sc += static_cast<float>(a.cls) * 10.0f + a.width_m;
                mc = std::max(mc, a.cls);
            }
            raws.push_back(RawJ{sc, s[0] / s[2], s[1] / s[2], mc, std::move(cl)});
        }
        std::sort(raws.begin(), raws.end(), [](const RawJ& a, const RawJ& b) { return a.score > b.score; });

        std::vector<LocalJunc> juncs;
        std::vector<uint8_t> junc_max_c;
        for (auto& rj : raws) {
            bool merged = false;
            for (size_t ji = 0u; ji < juncs.size(); ++ji) {
                auto& ex = juncs[ji];
                const uint8_t pair_c = std::max(rj.max_c, junc_max_c[ji]);
                // Keep arterial divided-carriageway merge <= 22 m and minor street merge <= 10 m
                const float mr = (pair_c >= 3u) ? 0.22f : 0.10f;
                if (std::hypot(rj.wx - ex.wx, rj.wz - ex.wz) <= mr) {
                    const float w0 = std::max(ex.score, 1.0f);
                    const float w1 = std::max(rj.score, 1.0f);
                    ex.wx = (ex.wx * w0 + rj.wx * w1) / (w0 + w1);
                    ex.wz = (ex.wz * w0 + rj.wz * w1) / (w0 + w1);
                    ex.score += rj.score * 0.25f;
                    junc_max_c[ji] = pair_c;
                    ex.arms.insert(ex.arms.end(), rj.arms.begin(), rj.arms.end());
                    merged = true;
                    break;
                }
            }
            if (!merged && juncs.size() < 250u) {
                juncs.push_back(LocalJunc{rj.wx, rj.wz, rj.score, std::move(rj.arms)});
                junc_max_c.push_back(rj.max_c);
            }
        }

        for (auto& jc : juncs) {
            auto arms = cluster_local_arms(jc.arms);
            if (arms.size() < 3u) continue;
            uint8_t max_c = 0u;
            float max_hw_m = 5.5f;
            for (const auto& a : arms) {
                max_c = std::max(max_c, a.cls);
                max_hw_m = std::max(max_hw_m, std::max(5.5f, a.width_m * 0.5f));
            }
            if (max_c < 1u) continue;
            const auto [cx, cy] = world_to_px(jc.wx, jc.wz);
            const float apron_m = (max_c >= 3u) ? (max_hw_m + 5.6f) : (max_c == 2u ? (max_hw_m + 3.2f) : (max_hw_m + 1.8f));
            const float bound_px = (apron_m + (max_c >= 3u ? max_hw_m + 36.0f : 9.0f)) * px_per_meter + 2.0f;
            const int py0 = std::max(0, static_cast<int>(std::floor(cy - bound_px)));
            const int py1 = std::min(sz - 1, static_cast<int>(std::ceil(cy + bound_px)));
            if (py0 <= py1) {
                pre_juncs.push_back(PreJunc{cx, cy, apron_m, py0, py1, max_c, std::move(arms)});
            }
        }
    }

    static constexpr RgbF kUrban{146.0f, 144.0f, 139.0f};
    static constexpr RgbF kUrbanAlt{132.0f, 131.0f, 127.0f};
    static constexpr RgbF kFoothill{80.0f, 110.0f, 66.0f};
    static constexpr RgbF kMountain{46.0f, 82.0f, 44.0f};
    static constexpr RgbF kPeak{64.0f, 94.0f, 56.0f};
    static constexpr std::array<RgbF, 9> kRoadRgb = {{
        {126.0f, 124.0f, 120.0f}, // 0 living/alley
        {116.0f, 115.0f, 112.0f}, // 1 residential/unclassified
        {104.0f, 104.0f, 105.0f}, // 2 tertiary
        {94.0f, 95.0f, 98.0f},    // 3 secondary
        {88.0f, 90.0f, 94.0f},    // 4 primary
        {84.0f, 86.0f, 90.0f},    // 5 trunk
        {86.0f, 84.0f, 80.0f},    // 6 motorway
        {78.0f, 80.0f, 84.0f},    // 7 airport runway
        {138.0f, 66.0f, 56.0f},   // 8 bikeways (matte terracotta PU-asphalt)
    }};

#ifndef __wasm__
    unsigned int nthreads = (max_threads > 0u) ? max_threads : std::thread::hardware_concurrency();
    if (nthreads == 0u) nthreads = 4u;
    nthreads = std::min(nthreads, static_cast<unsigned int>(std::max(1, sz / 32)));
    if (nthreads == 0u) nthreads = 1u;
#else
    (void)max_threads;
    unsigned int nthreads = 1u;
#endif

    const auto worker = [&](unsigned int tid) {
        const int y0_strip = static_cast<int>((static_cast<uint64_t>(tid) * static_cast<uint64_t>(sz)) / nthreads);
        const int y1_strip = static_cast<int>((static_cast<uint64_t>(tid + 1u) * static_cast<uint64_t>(sz)) / nthreads);
        if (y0_strip >= y1_strip) return;
        const float inv_sz = 1.0f / static_cast<float>(sz);

        // Pass 1: DEM terrain shading
        for (int py = y0_strip; py < y1_strip; ++py) {
            const float fz_sub = (static_cast<float>(py) + 0.5f) * inv_sz;
            const float z = sub_z0 + fz_sub * sub_span_z;
            const size_t row_off = static_cast<size_t>(py) * static_cast<size_t>(sz) * 4u;
            for (int px = 0; px < sz; ++px) {
                const float fx_sub = (static_cast<float>(px) + 0.5f) * inv_sz;
                const float x = sub_x0 + fx_sub * sub_span_x;
                const float h_m = sample_h_m_world(x, z);

                const float hx = sample_h_m_world(x + dem_eps_w, z) - sample_h_m_world(x - dem_eps_w, z);
                const float hz = sample_h_m_world(x, z + dem_eps_w) - sample_h_m_world(x, z - dem_eps_w);
                const float slope = std::hypot(hx, hz) * 0.01f;
                const float nx = -hx * 0.015f;
                const float ny = 1.0f;
                const float nz = -hz * 0.015f;
                const float inv_nl = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
                const float shade = 0.80f + 0.28f * std::max(0.0f, (nx * -0.5f + ny * 0.72f + nz * 0.48f) * inv_nl);

                RgbF col = kUrban;
                if (fine_street_mode) {
                    const float n1 = (smooth_noise2(x * 75.0f, z * 75.0f) - 0.5f) * 8.0f;
                    const float n2 = (smooth_noise2(x * 260.0f, z * 260.0f) - 0.5f) * 5.0f;
                    const float jx = std::fabs((x * 50.0f) - std::floor(x * 50.0f));
                    const float jz = std::fabs((z * 50.0f) - std::floor(z * 50.0f));
                    const float px_m = px_to_world * 100.0f;
                    const float j_fade = clamp01(1.0f - (px_m - 0.10f) / 0.28f);
                    const int cx_p = static_cast<int>(std::floor(x * 50.0f));
                    const int cz_p = static_cast<int>(std::floor(z * 50.0f));
                    const float pave_var = (hash2f(cx_p, cz_p) - 0.5f) * 6.0f;
                    const float joint = (j_fade > 0.02f && (jx < 0.025f || jz < 0.025f)) ? (-6.0f * j_fade) : 0.0f;
                    const float tone = 141.0f + n1 + n2 + pave_var + joint;
                    col = {tone, tone - 1.6f, tone - 5.0f};
                } else if (med_street_mode) {
                    const float n1 = (smooth_noise2(x * 55.0f, z * 55.0f) - 0.5f) * 6.0f;
                    const float tone = 142.0f + n1;
                    col = {tone, tone - 1.5f, tone - 5.0f};
                } else {
                    const float bx = x * 2.1f - std::floor(x * 2.1f);
                    const float bz = z * 2.1f - std::floor(z * 2.1f);
                    const bool micro = (std::fabs(bx - 0.5f) > 0.44f) || (std::fabs(bz - 0.5f) > 0.44f);
                    col = micro ? kUrbanAlt : kUrban;
                }

                const float t_foot = smoothstep(18.0f, 48.0f, h_m);
                const float t_mtn = smoothstep(55.0f, 180.0f, h_m);
                const float t_peak = smoothstep(420.0f, 980.0f, h_m);
                const float t_slope = smoothstep(0.08f, 0.28f, slope);
                const float t_veg = std::max(t_foot, t_slope * 0.92f);

                col = lerp_rgb(col, kFoothill, t_veg);
                col = lerp_rgb(col, kMountain, t_mtn);
                col = lerp_rgb(col, kPeak, t_peak * 0.55f);

                if (t_veg > 0.15f) {
                    const float c1 = std::sin(x * 1.9f + z * 1.3f + std::cos(x * 0.7f - z * 0.9f) * 1.8f);
                    const float c2 = std::sin(x * 5.3f - z * 4.7f);
                    const float c3 = std::cos(x * 11.7f + z * 9.3f);
                    const float canopy = 1.0f + t_veg * (0.11f * c1 + 0.06f * c2 + 0.03f * c3);
                    col.r *= canopy;
                    col.g *= canopy * 1.02f;
                    col.b *= canopy * 0.96f;
                }

                const size_t off_px = row_off + static_cast<size_t>(px) * 4u;
                rgba[off_px + 0u] = to_byte(col.r * shade);
                rgba[off_px + 1u] = to_byte(col.g * shade);
                rgba[off_px + 2u] = to_byte(col.b * shade);
                rgba[off_px + 3u] = 255u;
            }
        }

        // Pass 2a: Riverside park lawns
        for (const auto& rs : vis_rivers) {
            if (rs.py1 < y0_strip || rs.py0 >= y1_strip) continue;
            const float pad = rs.half_px + 1.0f;
            const int min_x = std::max(0, static_cast<int>(std::floor(std::min(rs.x0, rs.x1) - pad)));
            const int max_x = std::min(sz - 1, static_cast<int>(std::ceil(std::max(rs.x0, rs.x1) + pad)));
            const int min_y = std::max(y0_strip, rs.py0);
            const int max_y = std::min(y1_strip - 1, rs.py1);
            if (min_x > max_x || min_y > max_y) continue;
            const float dx = rs.x1 - rs.x0;
            const float dy = rs.y1 - rs.y0;
            const float l2 = dx * dx + dy * dy;
            const float inv_l2 = (l2 > 1e-6f) ? (1.0f / l2) : 0.0f;
            const float max_d = rs.half_px + 0.49f;
            const float max_d2 = max_d * max_d;
            for (int py = min_y; py <= max_y; ++py) {
                const float fy = static_cast<float>(py) + 0.5f;
                const float wz = sub_z0 + fy * px_to_world;
                for (int px = min_x; px <= max_x; ++px) {
                    const float fx = static_cast<float>(px) + 0.5f;
                    const float d2 = seg_dist_sq(fx, fy, rs.x0, rs.y0, dx, dy, inv_l2);
                    if (d2 >= max_d2) continue;
                    const float cov = clamp01(rs.half_px + 0.5f - std::sqrt(d2));
                    if (cov <= 0.01f) continue;
                    const float wx = sub_x0 + fx * px_to_world;
                    const RgbF c = park_turf_rgb(wx, wz);
                    blend_px(rgba, sz, sz, px, py, c.r, c.g, c.b, cov);
                }
            }
        }
        if (!has_osm_bikeways) {
            const float bike_hw = std::max(0.75f, 0.019f * px_per_world_x);
            for (const auto& bs : vis_fallback_bikes) {
                if (bs.py1 < y0_strip || bs.py0 >= y1_strip) continue;
                draw_capsule_aa(rgba, sz, sz, y0_strip, y1_strip, bs.x0, bs.y0, bs.x1, bs.y1,
                                bike_hw, 138.0f, 66.0f, 56.0f, 0.92f);
            }
        }

        // Pass 2b: Scanline-fill OSM park polygons clipped to strip
        std::vector<float> xs;
        for (const auto& pk : vis_parks) {
            if (pk.y1i < y0_strip || pk.y0i >= y1_strip) continue;
            const int py0 = std::max(y0_strip, pk.y0i);
            const int py1 = std::min(y1_strip - 1, pk.y1i);
            for (int py = py0; py <= py1; ++py) {
                const float yf = static_cast<float>(py) + 0.5f;
                xs.clear();
                for (uint32_t i = 0u; i < pk.pt_count; ++i) {
                    const auto [awx, awz] = get_world(pk.tile_idx, pk.pt_offset + i);
                    const auto [bwx, bwz] = get_world(pk.tile_idx, pk.pt_offset + ((i + 1u) % pk.pt_count));
                    const auto [ax, ay] = world_to_px(awx, awz);
                    const auto [bx, by] = world_to_px(bwx, bwz);
                    if ((ay <= yf && yf < by) || (by <= yf && yf < ay)) {
                        xs.push_back(ax + (yf - ay) * (bx - ax) / (by - ay));
                    }
                }
                std::sort(xs.begin(), xs.end());
                for (size_t k = 0u; k + 1u < xs.size(); k += 2u) {
                    const int xa = std::max(0, static_cast<int>(std::ceil(xs[k])));
                    const int xb = std::min(sz - 1, static_cast<int>(std::floor(xs[k + 1u])));
                    for (int px = xa; px <= xb; ++px) {
                        const float wx = sub_x0 + (static_cast<float>(px) + 0.5f) * px_to_world;
                        const float wz = sub_z0 + yf * px_to_world;
                        const RgbF c = park_turf_rgb(wx, wz);
                        blend_px(rgba, sz, sz, px, py, c.r, c.g, c.b, 1.0f);
                    }
                }
            }
        }

        // Layer 3A1 (fine_street_mode only): Sidewalk pavers
        if (fine_street_mode) {
            for (uint8_t cls = 1u; cls <= 5u; ++cls) {
                for (const auto& rs : vis_roads_by_cls[cls]) {
                    if (rs.py1 < y0_strip || rs.py0 >= y1_strip) continue;
                    draw_capsule_world_tex(rgba, sz, sz, y0_strip, y1_strip, rs.x0, rs.y0, rs.x1, rs.y1,
                                           rs.half_px + rs.sw_m * px_per_meter,
                                           sub_x0, sub_z0, px_to_world, true, false, 0.0f);
                }
            }
        }

        // Layer 3A0: Airport safety grass infield & parallel taxiway (hw_class == 7)
        for (const auto& rs : vis_roads_by_cls[7u]) {
            if (rs.py1 < y0_strip || rs.py0 >= y1_strip) continue;
            const float dx = rs.x1 - rs.x0;
            const float dy = rs.y1 - rs.y0;
            const float len_px = std::hypot(dx, dy);
            if (len_px < 1.0f) continue;
            const float ux = dx / len_px;
            const float uy = dy / len_px;
            const float mx = 0.5f * (rs.x0 + rs.x1);
            const float my = 0.5f * (rs.y0 + rs.y1);
            const float hs = 0.5f * len_px;
            draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, mx, my, ux, uy,
                                  -hs - 80.0f * px_per_meter, hs + 80.0f * px_per_meter,
                                  -165.0f * px_per_meter, 165.0f * px_per_meter,
                                  66.0f, 102.0f, 54.0f, 0.96f);
            draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, mx, my, ux, uy,
                                  -hs, hs,
                                  83.0f * px_per_meter, 107.0f * px_per_meter,
                                  112.0f, 114.0f, 116.0f, 0.96f);
            draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, mx, my, ux, uy,
                                  -hs, hs,
                                  94.0f * px_per_meter, 96.0f * px_per_meter,
                                  224.0f, 180.0f, 46.0f, 0.92f);
        }

        // Layer 3A2: Granite curb casing across non-bridge roads
        for (uint8_t cls = 1u; cls <= 6u; ++cls) {
            if (!street_mode && cls == 1u) continue;
            for (const auto& rs : vis_roads_by_cls[cls]) {
                if (rs.py1 < y0_strip || rs.py0 >= y1_strip) continue;
                if ((rs.flags & 1u) != 0u) continue;
                if (!street_mode && rs.half_px < 1.15f) continue;
                if (street_mode && cls <= 5u) {
                    const float curb_ext = (cls == 1u ? 0.16f : 0.25f) * px_per_meter;
                    draw_capsule_aa(rgba, sz, sz, y0_strip, y1_strip, rs.x0, rs.y0, rs.x1, rs.y1,
                                    rs.half_px + curb_ext, 96.0f, 96.0f, 92.0f, 0.96f);
                } else {
                    draw_capsule_aa(rgba, sz, sz, y0_strip, y1_strip, rs.x0, rs.y0, rs.x1, rs.y1,
                                    rs.half_px + 0.65f, 172.0f, 170.0f, 164.0f, 0.88f);
                }
            }
        }

        // Strip-local road ownership mask (fine_street_mode only — zero locking!)
        std::vector<uint16_t> strip_owner;
        if (fine_street_mode) {
            strip_owner.assign(static_cast<size_t>(y1_strip - y0_strip) * static_cast<size_t>(sz), 0u);
        }
        uint16_t* owner_ptr = fine_street_mode ? strip_owner.data() : nullptr;

        // Layer 3B: Asphalt carriageways across classes 0..7
        for (uint8_t cls = 0u; cls <= 7u; ++cls) {
            const RgbF base_col = kRoadRgb[cls];
            const float alpha = (cls <= 1u && !street_mode) ? 0.72f : 0.98f;
            for (const auto& rs : vis_roads_by_cls[cls]) {
                if (rs.py1 < y0_strip || rs.py0 >= y1_strip) continue;
                if (cls == 7u) {
                    const float dx = rs.x1 - rs.x0;
                    const float dy = rs.y1 - rs.y0;
                    const float len_px = std::hypot(dx, dy);
                    if (len_px >= 1.0f) {
                        const float ux = dx / len_px;
                        const float uy = dy / len_px;
                        const float mx = 0.5f * (rs.x0 + rs.x1);
                        const float my = 0.5f * (rs.y0 + rs.y1);
                        const float hs = 0.5f * len_px;
                        draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, mx, my, ux, uy,
                                              -hs, hs, -rs.half_px, rs.half_px,
                                              74.0f, 77.0f, 82.0f, 0.99f);
                    }
                } else if (fine_street_mode) {
                    const float inner_hw = (cls <= 6u) ? std::max(0.0f, rs.half_px - 0.15f * px_per_meter) : 0.0f;
                    draw_capsule_world_tex(rgba, sz, sz, y0_strip, y1_strip, rs.x0, rs.y0, rs.x1, rs.y1,
                                           rs.half_px, sub_x0, sub_z0, px_to_world, false, true, base_col.r,
                                           (cls <= 6u) ? owner_ptr : nullptr, y0_strip, rs.my_id, inner_hw);
                } else {
                    draw_capsule_aa(rgba, sz, sz, y0_strip, y1_strip, rs.x0, rs.y0, rs.x1, rs.y1,
                                    rs.half_px, base_col.r, base_col.g, base_col.b, alpha);
                }
            }
        }

        // Mask out intersection crosswalk & apron zones in strip_owner so red/white curb lines stop crisply outside crosswalks
        if (fine_street_mode && owner_ptr != nullptr) {
            for (const auto& jc : pre_juncs) {
                if (jc.py1 < y0_strip || jc.py0 >= y1_strip) continue;
                const float mask_rad = (jc.max_c >= 3u ? (jc.apron_m + 5.5f) : (jc.apron_m + 1.0f)) * px_per_meter;
                const float mask_rad2 = mask_rad * mask_rad;
                const int min_x = std::max(0, static_cast<int>(std::floor(jc.cx - mask_rad - 1.0f)));
                const int max_x = std::min(sz - 1, static_cast<int>(std::ceil(jc.cx + mask_rad + 1.0f)));
                const int min_y = std::max(y0_strip, static_cast<int>(std::floor(jc.cy - mask_rad - 1.0f)));
                const int max_y = std::min(y1_strip - 1, static_cast<int>(std::ceil(jc.cy + mask_rad + 1.0f)));
                for (int py = min_y; py <= max_y; ++py) {
                    const float dy = (static_cast<float>(py) + 0.5f) - jc.cy;
                    const float dy2 = dy * dy;
                    uint16_t* row_p = owner_ptr + static_cast<size_t>(py - y0_strip) * static_cast<size_t>(sz);
                    for (int px = min_x; px <= max_x; ++px) {
                        const float dx = (static_cast<float>(px) + 0.5f) - jc.cx;
                        if (dx * dx + dy2 <= mask_rad2) {
                            row_p[px] = 0xFFFFu;
                        }
                    }
                }
            }
        }

        // Layer 3C: Red curb edges, white shoulders, medians, double-yellow & lane dashes
        for (uint8_t cls = 1u; cls <= 7u; ++cls) {
            if (!street_mode && cls == 1u) continue;
            for (const auto& rs : vis_roads_by_cls[cls]) {
                if (rs.py1 < y0_strip || rs.py0 >= y1_strip) continue;
                const float dx = rs.x1 - rs.x0;
                const float dy = rs.y1 - rs.y0;
                const float len = std::hypot(dx, dy);
                if (len < 0.5f) continue;
                const float nx = -dy / len;
                const float ny = dx / len;
                const bool oneway = (rs.flags & 2u) != 0u;
                const RoadLaneLayout layout = compute_road_lane_layout(cls, rs.width_m, rs.half_w_m, rs.flags);

                if (cls == 7u) {
                    const float ux = dx / len;
                    const float uy = dy / len;
                    const float mx = 0.5f * (rs.x0 + rs.x1);
                    const float my = 0.5f * (rs.y0 + rs.y1);
                    const float hs = 0.5f * len;
                    const float ew = std::max(0.55f, 0.65f * px_per_meter);
                    for (const float side : {-1.0f, 1.0f}) {
                        const float et = side * (rs.half_w_m - 1.8f) * px_per_meter;
                        draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, mx, my, ux, uy,
                                              -hs, hs, et - ew, et + ew,
                                              238.0f, 238.0f, 232.0f, 0.95f);
                    }
                    const float bar_hw = std::max(0.45f, 0.9f * px_per_meter);
                    for (const float end_s : {-1.0f, 1.0f}) {
                        const float s_a = end_s * (hs - 40.0f * px_per_meter);
                        const float s_b = end_s * (hs - 8.0f * px_per_meter);
                        for (int bi = 0; bi < 8; ++bi) {
                            const float ft = -0.78f + 1.56f * ((static_cast<float>(bi) + 0.5f) / 8.0f);
                            const float tc = ft * rs.half_px;
                            draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, mx, my, ux, uy,
                                                  std::min(s_a, s_b), std::max(s_a, s_b),
                                                  tc - bar_hw, tc + bar_hw,
                                                  242.0f, 242.0f, 236.0f, 0.96f);
                        }
                        if (len > 700.0f * px_per_meter) {
                            const float ap_a = end_s * (hs - 305.0f * px_per_meter);
                            const float ap_b = end_s * (hs - 255.0f * px_per_meter);
                            for (const float side : {-1.0f, 1.0f}) {
                                const float at = side * 11.0f * px_per_meter;
                                draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, mx, my, ux, uy,
                                                      std::min(ap_a, ap_b), std::max(ap_a, ap_b),
                                                      at - 3.0f * px_per_meter, at + 3.0f * px_per_meter,
                                                      242.0f, 242.0f, 236.0f, 0.96f);
                            }
                        }
                    }
                    const float trim = std::min(hs * 0.25f, 55.0f * px_per_meter);
                    draw_dashed_line(rgba, sz, sz, y0_strip, y1_strip,
                                     rs.x0 + ux * trim, rs.y0 + uy * trim,
                                     rs.x1 - ux * trim, rs.y1 - uy * trim,
                                     std::max(4.0f, 24.0f * px_per_meter),
                                     std::max(3.0f, 18.0f * px_per_meter),
                                     std::max(0.55f, 0.9f * px_per_meter),
                                     238.0f, 238.0f, 232.0f, 0.95f);
                } else if (street_mode) {
                    // MOTC Art. 168/169: 10 cm red/yellow curb lines; Art. 111 / Taipei policy: 10 m corner red vs mid-block yellow loading curb
                    const float edge_w = std::max(0.48f, 0.055f * px_per_meter);
                    const float edge_inset = (cls == 1u) ? 0.09f : 0.11f;
                    bool use_yellow_curb = false;
                    bool near_corner_j = false;
                    if (fine_street_mode && (cls == 2u || cls == 3u)) {
                        for (const auto& jc : pre_juncs) {
                            const float cr = (jc.apron_m + 14.5f) * px_per_meter;
                            const float cr2 = cr * cr;
                            const float d0x = rs.x0 - jc.cx, d0y = rs.y0 - jc.cy;
                            const float d1x = rs.x1 - jc.cx, d1y = rs.y1 - jc.cy;
                            if (d0x * d0x + d0y * d0y <= cr2 || d1x * d1x + d1y * d1y <= cr2) {
                                near_corner_j = true;
                                break;
                            }
                        }
                        if ((rs.my_id % 4u) == 1u) use_yellow_curb = !near_corner_j;
                    }
                    const float curb_r = use_yellow_curb ? 228.0f : 196.0f;
                    const float curb_g = use_yellow_curb ? 178.0f : 44.0f;
                    const float curb_b = use_yellow_curb ? 42.0f  : 40.0f;
                    if (fine_street_mode || cls >= 2u) {
                        for (const float side : {-1.0f, 1.0f}) {
                            if (cls <= 5u) {
                                const bool skip_median_red = (oneway && cls >= 3u && side < 0.0f);
                                if (skip_median_red) {
                                    // Inner median side of divided dual-carriageway: crisp 15 cm white road edge line
                                    const float off_me = (rs.half_w_m - 0.30f) * px_per_meter * side;
                                    draw_capsule_aa_masked(rgba, sz, sz, y0_strip, y1_strip,
                                                           rs.x0 + nx * off_me, rs.y0 + ny * off_me,
                                                           rs.x1 + nx * off_me, rs.y1 + ny * off_me,
                                                           std::max(0.50f, 0.075f * px_per_meter),
                                                           232.0f, 232.0f, 226.0f, 0.88f,
                                                           owner_ptr, y0_strip, rs.my_id);
                                } else {
                                    const float off_r = (rs.half_w_m - edge_inset) * px_per_meter * side;
                                    draw_capsule_aa_masked(rgba, sz, sz, y0_strip, y1_strip,
                                                           rs.x0 + nx * off_r, rs.y0 + ny * off_r,
                                                           rs.x1 + nx * off_r, rs.y1 + ny * off_r,
                                                           edge_w, curb_r, curb_g, curb_b, 0.90f,
                                                           owner_ptr, y0_strip, rs.my_id);
                                }
                            }
                            if (fine_street_mode && cls >= 3u && !(oneway && side < 0.0f)) {
                                // MOTC 路面邊線: 15 cm white shoulder edge line
                                const float off_w = (rs.half_w_m - 0.36f) * px_per_meter * side;
                                draw_capsule_aa_masked(rgba, sz, sz, y0_strip, y1_strip,
                                                       rs.x0 + nx * off_w, rs.y0 + ny * off_w,
                                                       rs.x1 + nx * off_w, rs.y1 + ny * off_w,
                                                       std::max(0.50f, 0.075f * px_per_meter),
                                                       232.0f, 232.0f, 226.0f, 0.88f,
                                                       owner_ptr, y0_strip, rs.my_id);
                            }
                        }
                    }
                    if (cls == 1u) {
                        // Authentic Taipei marked green pedestrian walkway (標線型人行道: 0.90–1.15 m green + 10 cm white border)
                        if (fine_street_mode && rs.half_w_m >= 3.0f) {
                            const float pw_m = (rs.half_w_m >= 3.4f) ? 1.15f : 0.90f;
                            const float pw_off = (rs.half_w_m - 0.14f - pw_m * 0.5f) * px_per_meter;
                            draw_capsule_aa_masked(rgba, sz, sz, y0_strip, y1_strip,
                                                   rs.x0 + nx * pw_off, rs.y0 + ny * pw_off,
                                                   rs.x1 + nx * pw_off, rs.y1 + ny * pw_off,
                                                   (pw_m * 0.5f) * px_per_meter, 56.0f, 128.0f, 82.0f, 0.88f,
                                                   owner_ptr, y0_strip, rs.my_id);
                            const float bw_off = (rs.half_w_m - 0.14f - pw_m - 0.05f) * px_per_meter;
                            draw_capsule_aa_masked(rgba, sz, sz, y0_strip, y1_strip,
                                                   rs.x0 + nx * bw_off, rs.y0 + ny * bw_off,
                                                   rs.x1 + nx * bw_off, rs.y1 + ny * bw_off,
                                                   std::max(0.45f, 0.05f * px_per_meter),
                                                   232.0f, 232.0f, 226.0f, 0.92f,
                                                   owner_ptr, y0_strip, rs.my_id);
                        }
                        continue;
                    }
                    if (fine_street_mode && (cls == 3u || cls == 4u) && rs.half_w_m >= 6.5f &&
                        len >= 22.0f * px_per_meter && (rs.my_id % 7u) == 2u) {
                        // MOTC Art. 177: Curbside bus stop bay (公共汽車停靠區: 15 m x 3.0 m white frame + lettering blocks)
                        const float ux = dx / len, uy = dy / len;
                        const float mx = 0.5f * (rs.x0 + rs.x1), my = 0.5f * (rs.y0 + rs.y1);
                        const float bs_hs = 7.5f * px_per_meter;
                        const float t_out = (rs.half_w_m - 0.36f) * px_per_meter;
                        const float t_in = (rs.half_w_m - 3.36f) * px_per_meter;
                        const float bfw = std::max(0.55f, 0.20f * px_per_meter);
                        draw_oriented_rect_aa_masked(rgba, sz, sz, y0_strip, y1_strip, mx, my, ux, uy, -bs_hs, -bs_hs + bfw, t_in, t_out, 234.0f, 234.0f, 228.0f, 0.92f, owner_ptr, y0_strip, rs.my_id);
                        draw_oriented_rect_aa_masked(rgba, sz, sz, y0_strip, y1_strip, mx, my, ux, uy, bs_hs - bfw, bs_hs, t_in, t_out, 234.0f, 234.0f, 228.0f, 0.92f, owner_ptr, y0_strip, rs.my_id);
                        draw_oriented_rect_aa_masked(rgba, sz, sz, y0_strip, y1_strip, mx, my, ux, uy, -bs_hs, bs_hs, t_in, t_in + bfw, 234.0f, 234.0f, 228.0f, 0.92f, owner_ptr, y0_strip, rs.my_id);
                        draw_oriented_rect_aa_masked(rgba, sz, sz, y0_strip, y1_strip, mx, my, ux, uy, -bs_hs, bs_hs, t_out - bfw, t_out, 234.0f, 234.0f, 228.0f, 0.92f, owner_ptr, y0_strip, rs.my_id);
                        // White vector-stroke CJK stencil "公車停靠區" facing traffic lane (reads L->R from road toward curb)
                        const float t_mid = 0.5f * (t_in + t_out);
                        const float bus_sw = std::max(0.45f, 0.068f * px_per_meter);
                        for (int ci = 0; ci < 5; ++ci) {
                            const float sc = (2.0f - static_cast<float>(ci)) * 2.15f * px_per_meter;
                            draw_pavement_cjk_glyph_aa(rgba, sz, sz, y0_strip, y1_strip,
                                                       cjk::kBusStopChars[ci],
                                                       mx + ux * sc + nx * t_mid,
                                                       my + uy * sc + ny * t_mid,
                                                       nx, ny,
                                                       1.65f * px_per_meter, 1.45f * px_per_meter, bus_sw,
                                                       234.0f, 234.0f, 228.0f, 0.90f,
                                                       owner_ptr, y0_strip, rs.my_id);
                        }
                    }
                    if (fine_street_mode && cls == 2u && rs.half_w_m >= 5.2f && !near_corner_j &&
                        len >= 12.0f * px_per_meter && (rs.my_id % 4u) == 2u) {
                        // MOTC Art. 190: Curbside parallel car bays (+side, 2.1x5.5 m) & scooter bays (-side, 1.0x2.0 m)
                        const float ux = dx / len, uy = dy / len;
                        const float pw_hw = std::max(0.45f, 0.052f * px_per_meter);
                        const float pad_end = 2.0f * px_per_meter;
                        // Car bays (+side)
                        const float ct_out = (rs.half_w_m - 0.25f) * px_per_meter;
                        const float ct_in = (rs.half_w_m - 2.35f) * px_per_meter;
                        draw_oriented_rect_aa_masked(rgba, sz, sz, y0_strip, y1_strip, rs.x0, rs.y0, ux, uy, pad_end, len - pad_end, ct_in, ct_in + pw_hw * 2.0f, 232.0f, 232.0f, 226.0f, 0.88f, owner_ptr, y0_strip, rs.my_id);
                        for (float s = pad_end; s <= len - pad_end + 0.1f; s += 5.5f * px_per_meter) {
                            draw_oriented_rect_aa_masked(rgba, sz, sz, y0_strip, y1_strip, rs.x0, rs.y0, ux, uy, s - pw_hw, s + pw_hw, ct_in, ct_out, 232.0f, 232.0f, 226.0f, 0.88f, owner_ptr, y0_strip, rs.my_id);
                        }
                        // Scooter bays (-side)
                        const float st_out = -(rs.half_w_m - 0.25f) * px_per_meter;
                        const float st_in = -(rs.half_w_m - 2.25f) * px_per_meter;
                        draw_oriented_rect_aa_masked(rgba, sz, sz, y0_strip, y1_strip, rs.x0, rs.y0, ux, uy, pad_end, len - pad_end, st_in - pw_hw * 2.0f, st_in, 232.0f, 232.0f, 226.0f, 0.86f, owner_ptr, y0_strip, rs.my_id);
                        for (float s = pad_end; s <= len - pad_end + 0.1f; s += 1.0f * px_per_meter) {
                            draw_oriented_rect_aa_masked(rgba, sz, sz, y0_strip, y1_strip, rs.x0, rs.y0, ux, uy, s - pw_hw, s + pw_hw, st_out, st_in, 232.0f, 232.0f, 226.0f, 0.82f, owner_ptr, y0_strip, rs.my_id);
                        }
                    }
                    if (fine_street_mode && cls >= 2u && cls <= 5u && len >= 14.0f * px_per_meter) {
                        // Texture-first curbside storm-drain grates (every 28 m) & manhole covers (every 44 m)
                        const float ux_d = dx / len, uy_d = dy / len;
                        const float dg_step = 28.0f * px_per_meter;
                        const float dg_off0 = (static_cast<float>(rs.my_id % 7u) * 3.0f + 7.0f) * px_per_meter;
                        for (float sd = dg_off0; sd <= len - 5.0f * px_per_meter; sd += dg_step) {
                            for (const float side_d : {-1.0f, 1.0f}) {
                                if (oneway && cls >= 3u && side_d < 0.0f) continue;
                                const float tc_d = side_d * (rs.half_w_m - 0.34f) * px_per_meter;
                                draw_drain_grate_aa(rgba, sz, sz, y0_strip, y1_strip, rs.x0, rs.y0, ux_d, uy_d,
                                                    sd, tc_d, px_per_meter, owner_ptr, y0_strip, rs.my_id);
                            }
                        }
                        const float mh_step = 44.0f * px_per_meter;
                        const float mh_off0 = (static_cast<float>(rs.my_id % 11u) * 3.5f + 10.0f) * px_per_meter;
                        const float mh_side = ((rs.my_id & 1u) == 0u) ? 1.0f : -1.0f;
                        const float mh_t = mh_side * (rs.half_w_m * 0.22f) * px_per_meter;
                        for (float sm = mh_off0; sm <= len - 6.0f * px_per_meter; sm += mh_step) {
                            draw_manhole_cover_aa(rgba, sz, sz, y0_strip, y1_strip,
                                                  rs.x0 + ux_d * sm + nx * mh_t,
                                                  rs.y0 + uy_d * sm + ny * mh_t,
                                                  px_per_meter, owner_ptr, y0_strip, rs.my_id);
                        }
                    }
                }

                // Unified LOD-invariant centerline, median, and intra-direction dashed lane dividers
                // (shared across T0 Fine, T0 Draft, T1 Fine, T1 Draft, T2, and Global ground LODs).
                if (cls >= 2u && cls <= 6u) {
                    switch (layout.center_kind) {
                        case RoadCenterKind::GreenMedian:
                            if (rs.half_px >= 2.2f) {
                                if (street_mode) {
                                    draw_capsule_aa(rgba, sz, sz, y0_strip, y1_strip, rs.x0, rs.y0, rs.x1, rs.y1,
                                                    std::max(1.0f, 0.65f * px_per_meter),
                                                    118.0f, 122.0f, 114.0f, 0.95f);
                                }
                                draw_capsule_aa(rgba, sz, sz, y0_strip, y1_strip, rs.x0, rs.y0, rs.x1, rs.y1,
                                                std::max(0.65f, 0.42f * px_per_meter),
                                                76.0f, 126.0f, 66.0f, 0.94f);
                            }
                            break;
                        case RoadCenterKind::DoubleYellow:
                            if (rs.half_px >= 1.6f) {
                                const float y_off = 0.10f * px_per_meter;
                                if (y_off >= 0.45f) {
                                    // MOTC 分向限制線: double 10 cm solid yellow lines with 10 cm gap
                                    const float y_hw = std::max(0.45f, 0.052f * px_per_meter);
                                    for (const float side : {-1.0f, 1.0f}) {
                                        draw_capsule_aa(rgba, sz, sz, y0_strip, y1_strip,
                                                        rs.x0 + nx * y_off * side, rs.y0 + ny * y_off * side,
                                                        rs.x1 + nx * y_off * side, rs.y1 + ny * y_off * side,
                                                        y_hw, 228.0f, 178.0f, 42.0f, 0.94f);
                                    }
                                } else {
                                    // Coarse LOD: keep solid yellow (never degrade solid double-yellow into dashed)
                                    const float c_alpha = 0.90f * smoothstep(1.6f, 3.0f, rs.half_px);
                                    draw_capsule_aa(rgba, sz, sz, y0_strip, y1_strip,
                                                    rs.x0, rs.y0, rs.x1, rs.y1,
                                                    std::max(0.42f, 0.12f * px_per_meter),
                                                    228.0f, 178.0f, 42.0f, c_alpha);
                                }
                            }
                            break;
                        case RoadCenterKind::DashedYellow:
                            if (rs.half_px >= 1.6f) {
                                // MOTC Art. 165: single dashed yellow centerline (4 m dash, 6 m gap)
                                const float dy_alpha = 0.92f * smoothstep(1.6f, 2.8f, rs.half_px);
                                draw_dashed_line(rgba, sz, sz, y0_strip, y1_strip,
                                                 rs.x0, rs.y0, rs.x1, rs.y1,
                                                 std::max(2.0f, 4.0f * px_per_meter),
                                                 std::max(2.5f, 6.0f * px_per_meter),
                                                 std::max(0.42f, 0.052f * px_per_meter),
                                                 228.0f, 178.0f, 42.0f, dy_alpha);
                            }
                            break;
                        case RoadCenterKind::None:
                            break;
                    }

                    // MOTC 車道線: draw ALL layout.dash_count dividers at identical meter offsets across
                    // every LOD where individual lanes physically resolve (>= 2.2 px/lane), fading cleanly
                    // together below that threshold so lane counts never mutate across LOD transitions.
                    const float lane_px = layout.lane_width_m * px_per_meter;
                    if (layout.dash_count > 0 && lane_px >= 2.2f) {
                        const float d_len = std::max(2.0f, 4.0f * px_per_meter);
                        const float g_len = std::max(2.5f, 6.0f * px_per_meter);
                        const float l_hw = std::max(0.42f, 0.052f * px_per_meter);
                        const float l_alpha = 0.88f * smoothstep(2.2f, 3.6f, lane_px);
                        for (int di = 0; di < layout.dash_count; ++di) {
                            const float lo = layout.dash_offsets_m[static_cast<size_t>(di)] * px_per_meter;
                            draw_dashed_line(rgba, sz, sz, y0_strip, y1_strip,
                                             rs.x0 + nx * lo, rs.y0 + ny * lo,
                                             rs.x1 + nx * lo, rs.y1 + ny * lo,
                                             d_len, g_len, l_hw, 232.0f, 232.0f, 226.0f, l_alpha);
                        }
                    }
                }
            }
        }

        // Pass 3D (street_mode): Intersection asphalt clearing + MOTC crosswalks, stop bars, hook-turn boxes, refuge islands & yellow boxes
        if (street_mode) {
            for (const auto& jc : pre_juncs) {
                if (jc.py1 < y0_strip || jc.py0 >= y1_strip) continue;
                draw_disc_asphalt(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy,
                                  jc.apron_m * px_per_meter, sub_x0, sub_z0, px_to_world, 88.0f);
                // Art. 173: Yellow crisscross no-blocking box (黃色網狀線) at unsignalized minor junctions (max_c == 2)
                if (fine_street_mode && jc.max_c == 2u && !jc.arms.empty()) {
                    const float ux = std::cos(jc.arms[0].angle);
                    const float uy = std::sin(jc.arms[0].angle);
                    const float rx = -uy, ry = ux;
                    const float br = std::min(jc.apron_m * 0.58f, 4.8f) * px_per_meter;
                    if (br >= 1.8f * px_per_meter) {
                        const float fw = 0.20f * px_per_meter; // 20 cm outer frame
                        draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy, -br, -br + fw, -br, br, 228.0f, 178.0f, 42.0f, 0.90f);
                        draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,  br - fw, br, -br, br, 228.0f, 178.0f, 42.0f, 0.90f);
                        draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy, -br, br, -br, -br + fw, 228.0f, 178.0f, 42.0f, 0.90f);
                        draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy, -br, br,  br - fw, br, 228.0f, 178.0f, 42.0f, 0.90f);
                        // 10 cm diagonal 45-degree yellow lattice clipped strictly to interior [-lim, +lim]^2
                        const float lim = br - 0.15f * px_per_meter;
                        const float l_step = 1.5f * px_per_meter;
                        const float l_hw = std::max(0.45f, 0.052f * px_per_meter);
                        for (const float slope_s : {-1.0f, 1.0f}) {
                            for (float c = -lim * 2.0f; c <= lim * 2.0f; c += l_step) {
                                // Line r = slope_s * s + c clipped to s in [-lim, lim], r in [-lim, lim]
                                float s_a = -lim, s_b = lim;
                                if (slope_s > 0.0f) {
                                    s_a = std::max(s_a, -lim - c);
                                    s_b = std::min(s_b,  lim - c);
                                } else {
                                    s_a = std::max(s_a, c - lim);
                                    s_b = std::min(s_b, c + lim);
                                }
                                if (s_b - s_a < 0.2f * px_per_meter) continue;
                                const float r_a = slope_s * s_a + c;
                                const float r_b = slope_s * s_b + c;
                                draw_capsule_aa(rgba, sz, sz, y0_strip, y1_strip,
                                                jc.cx + ux * s_a + rx * r_a, jc.cy + uy * s_a + ry * r_a,
                                                jc.cx + ux * s_b + rx * r_b, jc.cy + uy * s_b + ry * r_b,
                                                l_hw, 228.0f, 178.0f, 42.0f, 0.88f);
                            }
                        }
                    }
                }
                if (jc.max_c < 3u) {
                    // MOTC Art. 163 & Art. 159-1: White "慢" stencil + visual speed-reduction bars (視覺化減速標線)
                    if (fine_street_mode && jc.max_c == 2u) {
                        for (const auto& a : jc.arms) {
                            if (a.oneway && a.oneway_dir > 0) continue; // outgoing one-way exit leg
                            const float ux = std::cos(a.angle);
                            const float uy = std::sin(a.angle);
                            const float rx = -uy, ry = ux;
                            const float hw_m = std::max(3.5f, a.width_m * 0.5f);
                            const float t_mid = a.oneway ? 0.0f : (-hw_m * 0.48f * px_per_meter);
                            const float l_hw = a.oneway ? (hw_m - 0.35f) : (hw_m * 0.48f - 0.20f);
                            draw_pavement_stencil_slow(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy,
                                                       ux, uy, (jc.apron_m + 4.5f) * px_per_meter, t_mid, px_per_meter);
                            // 5 paired sets of 45-degree white optical-narrowing bars (s = apron_m + 7.0..15.0 m)
                            const float bw = std::max(0.45f, 0.15f * px_per_meter);
                            for (int k = 0; k < 5; ++k) {
                                const float sk = (jc.apron_m + 7.5f + static_cast<float>(k) * 1.5f) * px_per_meter;
                                for (const float es : {-1.0f, 1.0f}) {
                                    const float t_out = t_mid + es * l_hw * px_per_meter;
                                    const float t_in  = t_out - es * 0.45f * px_per_meter;
                                    draw_capsule_aa(rgba, sz, sz, y0_strip, y1_strip,
                                                    jc.cx + ux * sk + rx * t_out,
                                                    jc.cy + uy * sk + ry * t_out,
                                                    jc.cx + ux * (sk - 0.42f * px_per_meter) + rx * t_in,
                                                    jc.cy + uy * (sk - 0.42f * px_per_meter) + ry * t_in,
                                                    bw, 234.0f, 234.0f, 228.0f, 0.88f);
                                }
                            }
                        }
                    }
                    continue;
                }
                bool first_arm_mh = true;
                for (const auto& a : jc.arms) {
                    const float ux = std::cos(a.angle);
                    const float uy = std::sin(a.angle);
                    const float rx = -uy, ry = ux;
                    const float hw_m = std::max(5.0f, a.width_m * 0.5f);
                    // Crosswalk setback (行穿線退縮): 4.0 m long, set back 1.2 m from apron edge (aligned with 3D props)
                    const float s0 = (jc.apron_m + 1.2f) * px_per_meter;
                    const float s1 = (jc.apron_m + 5.2f) * px_per_meter;
                    const float hpx = hw_m * px_per_meter;
                    draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                          s0, s1, -hpx + 0.35f * px_per_meter, hpx - 0.35f * px_per_meter,
                                          38.0f, 122.0f, 68.0f, 0.94f);
                    // MOTC Art. 185: 40 cm white zebra stripes (bar_hw = 20 cm), 1.00 m pitch (60 cm emerald gap)
                    const int n_bars = std::clamp(static_cast<int>((hw_m * 2.0f - 0.8f) / 1.00f), 4, 24);
                    const float bar_hw = 0.20f * px_per_meter;
                    const float bar_span = (hw_m * 2.0f - 1.2f) * px_per_meter;
                    for (int bi = 0; bi < n_bars; ++bi) {
                        const float tc = -0.5f * bar_span + bar_span * ((static_cast<float>(bi) + 0.5f) / static_cast<float>(n_bars));
                        draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                              s0 + 0.28f * px_per_meter, s1 - 0.28f * px_per_meter,
                                              tc - bar_hw, tc + bar_hw,
                                              234.0f, 234.0f, 228.0f, 0.96f);
                    }
                    if (fine_street_mode) {
                        // Taipei policy: Pedestrian refuge island (行人庇護島) on wide divided crossings (>= 18 m)
                        if (jc.max_c >= 4u && !a.oneway && hw_m >= 9.0f) {
                            const float ihw = 0.80f * px_per_meter; // 1.6 m wide refuge island
                            // Flush dark-granite cut-through resting pocket across crosswalk
                            draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                                  s0, s1, -ihw, ihw, 128.0f, 128.0f, 124.0f, 0.98f);
                            // Concrete raised island nose ahead & rear median tail with dark curb borders
                            const float nf0 = s0 - 1.1f * px_per_meter, nf1 = s0 - 0.10f * px_per_meter;
                            const float nr0 = s1 + 0.15f * px_per_meter, nr1 = s1 + 2.6f * px_per_meter;
                            if (nf0 > 0.2f * px_per_meter) {
                                draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                                      nf0 - 0.08f * px_per_meter, nf1 + 0.08f * px_per_meter, -ihw - 0.08f * px_per_meter, ihw + 0.08f * px_per_meter, 92.0f, 92.0f, 88.0f, 0.96f);
                                draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                                      nf0, nf1, -ihw, ihw, 144.0f, 144.0f, 138.0f, 0.98f);
                                // Yellow/black hazard chevron stripe at front island nose
                                draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                                      nf0 + 0.10f * px_per_meter, nf0 + 0.34f * px_per_meter, -ihw * 0.72f, ihw * 0.72f, 232.0f, 192.0f, 40.0f, 0.98f);
                                draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                                      nf0 + 0.34f * px_per_meter, nf0 + 0.54f * px_per_meter, -ihw * 0.58f, ihw * 0.58f, 44.0f, 44.0f, 46.0f, 0.96f);
                            }
                            draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                                  nr0 - 0.08f * px_per_meter, nr1 + 0.08f * px_per_meter, -ihw - 0.08f * px_per_meter, ihw + 0.08f * px_per_meter, 92.0f, 92.0f, 88.0f, 0.96f);
                            draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                                  nr0, nr1, -ihw, ihw, 144.0f, 144.0f, 138.0f, 0.98f);
                            // MOTC Art. 171: Yellow tapering channelizing V-nose & diagonal chevrons (槽化線)
                            const float ch0 = nr1;
                            const float ch1 = nr1 + 6.0f * px_per_meter;
                            const float ch_hw = std::max(0.45f, 0.075f * px_per_meter);
                            draw_capsule_aa(rgba, sz, sz, y0_strip, y1_strip,
                                            jc.cx + ux * ch0 - rx * ihw, jc.cy + uy * ch0 - ry * ihw,
                                            jc.cx + ux * ch1, jc.cy + uy * ch1,
                                            ch_hw, 228.0f, 178.0f, 42.0f, 0.92f);
                            draw_capsule_aa(rgba, sz, sz, y0_strip, y1_strip,
                                            jc.cx + ux * ch0 + rx * ihw, jc.cy + uy * ch0 + ry * ihw,
                                            jc.cx + ux * ch1, jc.cy + uy * ch1,
                                            ch_hw, 228.0f, 178.0f, 42.0f, 0.92f);
                            for (int ci = 0; ci < 4; ++ci) {
                                const float fs = 0.2f + static_cast<float>(ci) * 0.20f;
                                const float s_c = ch0 + (ch1 - ch0) * fs;
                                const float t_c = ihw * (1.0f - fs);
                                draw_capsule_aa(rgba, sz, sz, y0_strip, y1_strip,
                                                jc.cx + ux * (s_c - 0.55f * px_per_meter) - rx * t_c, jc.cy + uy * (s_c - 0.55f * px_per_meter) - ry * t_c,
                                                jc.cx + ux * (s_c + 0.15f * px_per_meter), jc.cy + uy * (s_c + 0.15f * px_per_meter),
                                                ch_hw, 228.0f, 178.0f, 42.0f, 0.88f);
                                draw_capsule_aa(rgba, sz, sz, y0_strip, y1_strip,
                                                jc.cx + ux * (s_c - 0.55f * px_per_meter) + rx * t_c, jc.cy + uy * (s_c - 0.55f * px_per_meter) + ry * t_c,
                                                jc.cx + ux * (s_c + 0.15f * px_per_meter), jc.cy + uy * (s_c + 0.15f * px_per_meter),
                                                ch_hw, 228.0f, 178.0f, 42.0f, 0.88f);
                            }
                        }

                        // MOTC Art. 191: Two-stage left-turn hook-turn box (機慢車兩段式左轉待轉區) ahead of crosswalk
                        if (hw_m >= 6.0f) {
                            const float sb1 = s0 - 0.60f * px_per_meter; // >= 50 cm ahead of crosswalk
                            const float sb0 = s0 - 3.20f * px_per_meter;
                            const float tb0 = std::max(0.5f * px_per_meter, (hw_m - 3.6f) * px_per_meter);
                            const float tb1 = (hw_m - 0.55f) * px_per_meter;
                            if (sb0 > 0.5f * px_per_meter && (tb1 - tb0) >= 1.6f * px_per_meter) {
                                const float hbw = 0.15f * px_per_meter; // 15 cm white border
                                draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy, sb0, sb0 + hbw, tb0, tb1, 234.0f, 234.0f, 228.0f, 0.92f);
                                draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy, sb1 - hbw, sb1, tb0, tb1, 234.0f, 234.0f, 228.0f, 0.92f);
                                draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy, sb0, sb1, tb0, tb0 + hbw, 234.0f, 234.0f, 228.0f, 0.92f);
                                draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy, sb0, sb1, tb1 - hbw, tb1, 234.0f, 234.0f, 228.0f, 0.92f);
                            }
                        }

                        // Curbside yellow tactile curb-ramp strips flanking crosswalk
                        for (const float side : {-1.0f, 1.0f}) {
                            const float tw0 = side * (hw_m + 0.55f) * px_per_meter;
                            const float tw1 = side * (hw_m + 1.15f) * px_per_meter;
                            draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                                  s0 + 0.4f * px_per_meter, s1 - 0.4f * px_per_meter,
                                                  std::min(tw0, tw1), std::max(tw0, tw1),
                                                  232.0f, 198.0f, 44.0f, 0.92f);
                            // Texture-first curb storm-drain grate just outside crosswalk
                            draw_drain_grate_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                                (jc.apron_m + 5.9f) * px_per_meter,
                                                side * (hw_m - 0.34f) * px_per_meter, px_per_meter);
                        }
                        if (first_arm_mh) {
                            first_arm_mh = false;
                            draw_manhole_cover_aa(rgba, sz, sz, y0_strip, y1_strip,
                                                  jc.cx + ux * (jc.apron_m + 14.0f) * px_per_meter + rx * (hw_m * 0.18f) * px_per_meter,
                                                  jc.cy + uy * (jc.apron_m + 14.0f) * px_per_meter + ry * (hw_m * 0.18f) * px_per_meter,
                                                  px_per_meter);
                        }

                        // Skip approach-only markings on strictly outgoing one-way exit legs
                        if (a.oneway && a.oneway_dir > 0) continue;

                        // MOTC Art. 174-2 & Art. 170: Scooter waiting box (機車停等區, 3.5 m deep, 20 cm front) + 40 cm stop line (停止線)
                        const float sc0 = (jc.apron_m + 6.7f) * px_per_meter;
                        const float sc1 = (jc.apron_m + 6.9f) * px_per_meter; // 20 cm front transverse bar (1.5 m buffer)
                        const float st0 = (jc.apron_m + 10.2f) * px_per_meter;
                        const float st1 = (jc.apron_m + 10.6f) * px_per_meter; // 40 cm stop line
                        const float t_st_l = -hpx + 0.45f * px_per_meter;
                        const float t_st_end = a.oneway ? (hpx - 0.45f * px_per_meter) : (-0.30f * px_per_meter);
                        draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                              sc0, sc1, t_st_l, t_st_end,
                                              234.0f, 234.0f, 228.0f, 0.94f);
                        draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                              st0, st1, t_st_l, t_st_end,
                                              234.0f, 234.0f, 228.0f, 0.96f);
                        const float bw = 0.15f * px_per_meter; // 15 cm longitudinal side borders
                        draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                              sc0, st1, t_st_l, t_st_l + bw,
                                              234.0f, 234.0f, 228.0f, 0.90f);
                        draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                              sc0, st1, t_st_end - bw, t_st_end,
                                              234.0f, 234.0f, 228.0f, 0.90f);
                        // Subtle white scooter symbol glyph centered inside waiting box
                        const float s_mid = (jc.apron_m + 8.6f) * px_per_meter;
                        const float t_mid = 0.5f * (t_st_l + t_st_end);
                        draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                              s_mid + 0.18f * px_per_meter, s_mid + 0.72f * px_per_meter, t_mid - 0.10f * px_per_meter, t_mid + 0.10f * px_per_meter, 234.0f, 234.0f, 228.0f, 0.78f);
                        draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                              s_mid - 0.42f * px_per_meter, s_mid + 0.22f * px_per_meter, t_mid - 0.14f * px_per_meter, t_mid + 0.14f * px_per_meter, 234.0f, 234.0f, 228.0f, 0.78f);
                        draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                              s_mid - 0.65f * px_per_meter, s_mid - 0.36f * px_per_meter, t_mid - 0.10f * px_per_meter, t_mid + 0.10f * px_per_meter, 234.0f, 234.0f, 228.0f, 0.78f);
                        draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                              s_mid - 0.48f * px_per_meter, s_mid - 0.30f * px_per_meter, t_mid - 0.42f * px_per_meter, t_mid + 0.42f * px_per_meter, 234.0f, 234.0f, 228.0f, 0.78f);

                        // MOTC Art. 167: Solid white 10 cm no-lane-change approach lines (禁止變換車道線, 18 m from stop line)
                        // Uses the SSOT compute_road_lane_layout() so approach lines align 1:1 with mid-block lane dividers.
                        const uint8_t arm_flags = static_cast<uint8_t>((a.oneway ? 2u : 0u) | (a.has_median ? 4u : 0u));
                        const RoadLaneLayout arm_layout = compute_road_lane_layout(a.cls, a.width_m, hw_m, arm_flags);
                        const float nlc_s0 = st1;
                        const float nlc_s1 = (jc.apron_m + 28.6f) * px_per_meter;
                        const float nlc_hw = std::max(0.45f, 0.052f * px_per_meter);
                        for (int di = 0; di < arm_layout.dash_count; ++di) {
                            const float off_m = arm_layout.dash_offsets_m[static_cast<size_t>(di)];
                            if (!a.oneway && off_m >= 0.0f) continue; // approaching half only (-side)
                            const float lo = off_m * px_per_meter;
                            draw_capsule_aa(rgba, sz, sz, y0_strip, y1_strip,
                                            jc.cx + ux * nlc_s0 + rx * lo, jc.cy + uy * nlc_s0 + ry * lo,
                                            jc.cx + ux * nlc_s1 + rx * lo, jc.cy + uy * nlc_s1 + ry * lo,
                                            nlc_hw, 232.0f, 232.0f, 226.0f, 0.90f);
                        }

                        // MOTC Art. 172: Inverted white yield triangles (讓路線) on minor arms entering major arterials
                        // Flat base closest to intersection (ys), sharp apex pointing toward approaching driver (+s)
                        if (a.cls < jc.max_c) {
                            const float ys = (jc.apron_m + 11.4f) * px_per_meter;
                            for (float yt = t_st_l + 0.55f * px_per_meter; yt <= t_st_end - 0.55f * px_per_meter; yt += 1.05f * px_per_meter) {
                                for (int k = 0; k < 4; ++k) {
                                    const float s_k = ys + static_cast<float>(k) * 0.22f * px_per_meter;
                                    const float hw_k = (0.305f - static_cast<float>(k) * 0.075f) * px_per_meter;
                                    draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                                          s_k, s_k + 0.24f * px_per_meter, yt - hw_k, yt + hw_k,
                                                          234.0f, 234.0f, 228.0f, 0.94f);
                                }
                            }
                        }

                        // MOTC Art. 188: Directional lane arrows (指向線) at s = apron_m + 15.0 m, centered per SSOT lane
                        const float arr_s = (jc.apron_m + 15.0f) * px_per_meter;
                        const int n_app_lanes = std::max(1, arm_layout.lanes_per_dir);
                        const float app_lo_m = -hw_m;
                        const float app_hi_m = a.oneway ? hw_m : -arm_layout.center_half_w_m;
                        const float app_span_m = std::max(1.5f, app_hi_m - app_lo_m);
                        for (int li = 0; li < n_app_lanes; ++li) {
                            const float lane_c_m = app_lo_m + app_span_m * ((static_cast<float>(li) + 0.5f) / static_cast<float>(n_app_lanes));
                            const int akind = (n_app_lanes == 1) ? 0 : ((li == 0) ? 2 : ((li + 1 == n_app_lanes) ? 1 : 0));
                            draw_lane_arrow_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                               arr_s, lane_c_m * px_per_meter, px_per_meter, akind);
                        }

                        // MOTC Art. 178: Yellow "禁行機車" stencil on fast inner lanes (centered inside left lane, not on dash!)
                        if ((!a.oneway && a.width_m >= 14.0f) || (a.oneway && a.width_m >= 12.0f)) {
                            const float nm_t = a.oneway ? (0.60f * hpx) : (-0.30f * hpx);
                            draw_pavement_stencil_no_moto(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                                          (jc.apron_m + 21.5f) * px_per_meter, nm_t, px_per_meter);
                        }

                        // MOTC Art. 163: White "慢" warning stencil ahead of arterial crosswalks
                        draw_pavement_stencil_slow(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                                   (jc.apron_m + 26.5f) * px_per_meter,
                                                   a.oneway ? (-0.60f * hpx) : (-0.72f * hpx), px_per_meter);

                        // MOTC Art. 159: Speed reduction transverse bars (減速標線: 6 x 10 cm white bars, 20 cm gap)
                        if (jc.max_c >= 4u && a.width_m >= 12.0f) {
                            const float red_s0 = (jc.apron_m + 31.0f) * px_per_meter;
                            for (int bi = 0; bi < 6; ++bi) {
                                const float bs0 = red_s0 + static_cast<float>(bi) * 0.30f * px_per_meter;
                                draw_oriented_rect_aa(rgba, sz, sz, y0_strip, y1_strip, jc.cx, jc.cy, ux, uy,
                                                      bs0, bs0 + 0.10f * px_per_meter, t_st_l, t_st_end,
                                                      234.0f, 234.0f, 228.0f, 0.88f);
                            }
                        }
                    }
                }
            }
        }

        // Layer 3E: Dedicated real OSM bikeways (hw_class == 8)
        if (px_per_meter >= 0.5f) {
            for (const auto& rs : vis_roads_by_cls[8u]) {
                if (rs.py1 < y0_strip || rs.py0 >= y1_strip) continue;
                const float edge_px = rs.half_px + std::max(0.35f, 0.35f * px_per_meter);
                draw_capsule_aa(rgba, sz, sz, y0_strip, y1_strip, rs.x0, rs.y0, rs.x1, rs.y1,
                                edge_px, 162.0f, 162.0f, 156.0f, 0.86f);
            }
        }
        for (const auto& rs : vis_roads_by_cls[8u]) {
            if (rs.py1 < y0_strip || rs.py0 >= y1_strip) continue;
            const bool is_urban_red = (rs.flags & 8u) != 0u;
            const float cr = is_urban_red ? 138.0f : 78.0f;
            const float cg = is_urban_red ? 66.0f : 82.0f;
            const float cb = is_urban_red ? 56.0f : 86.0f;
            const float yr = is_urban_red ? 232.0f : 228.0f;
            const float yg = is_urban_red ? 232.0f : 184.0f;
            const float yb = is_urban_red ? 226.0f : 52.0f;
            draw_capsule_aa(rgba, sz, sz, y0_strip, y1_strip, rs.x0, rs.y0, rs.x1, rs.y1,
                            std::max(0.45f, rs.half_px), cr, cg, cb, 0.94f);
            if (rs.half_px >= 1.5f) {
                const float dx = rs.x1 - rs.x0;
                const float dy = rs.y1 - rs.y0;
                const float len = std::hypot(dx, dy);
                if (len >= 0.5f) {
                    const float nx = -dy / len;
                    const float ny = dx / len;
                    const float line_hw = std::max(0.35f, 0.055f * px_per_meter);
                    const float edge_off = std::max(0.8f, (rs.half_w_m - 0.08f) * px_per_meter);
                    for (const float side : {-1.0f, 1.0f}) {
                        const float ox = nx * edge_off * side;
                        const float oy = ny * edge_off * side;
                        draw_capsule_aa(rgba, sz, sz, y0_strip, y1_strip,
                                        rs.x0 + ox, rs.y0 + oy, rs.x1 + ox, rs.y1 + oy,
                                        line_hw, 232.0f, 232.0f, 226.0f, 0.92f);
                    }
                    draw_dashed_line(rgba, sz, sz, y0_strip, y1_strip, rs.x0, rs.y0, rs.x1, rs.y1,
                                     std::max(1.5f, 2.0f * px_per_meter),
                                     std::max(2.0f, 3.0f * px_per_meter),
                                     line_hw, yr, yg, yb, 0.92f);
                }
            }
        }
    };

#ifndef __wasm__
    std::vector<std::thread> threads;
    if (nthreads > 1u) {
        threads.reserve(nthreads - 1u);
        for (unsigned int i = 1u; i < nthreads; ++i) threads.emplace_back(worker, i);
    }
    worker(0u);
    for (auto& t : threads) t.join();
#else
    worker(0u);
#endif

    return img;
}

std::optional<ImageRgba8> rasterize_rtg_decoded(const RtgDecoded& decoded,
                                                int resolution,
                                                float sub_x0,
                                                float sub_x1,
                                                float sub_z0,
                                                float sub_z1,
                                                std::string* out_error,
                                                unsigned int max_threads) {
    const RtgTileSlice slice{&decoded, 0.0f, 0.0f};
    return rasterize_rtg_decoded_multi(std::span<const RtgTileSlice>{&slice, 1u},
                                         resolution, sub_x0, sub_x1, sub_z0, sub_z1,
                                         out_error, max_threads);
}

std::optional<ImageRgba8> rasterize_rtg_region(std::span<const uint8_t> bytes,
                                               int resolution,
                                               float sub_x0,
                                               float sub_x1,
                                               float sub_z0,
                                               float sub_z1,
                                               std::string* out_error) {
    auto decoded = decode_rtg_bytes(bytes, out_error);
    if (!decoded) return std::nullopt;
    return rasterize_rtg_decoded(*decoded, resolution, sub_x0, sub_x1, sub_z0, sub_z1, out_error);
}

std::optional<ImageRgba8> rasterize_rtg_bytes(std::span<const uint8_t> bytes,
                                              int resolution,
                                              std::string* out_error) {
    if (bytes.size() < sizeof(RtgHeader)) {
        if (out_error) *out_error = "RTG file too small for header";
        return std::nullopt;
    }
    RtgHeader hdr{};
    std::memcpy(&hdr, bytes.data(), sizeof(RtgHeader));
    return rasterize_rtg_region(bytes, resolution, hdr.x0, hdr.x1, hdr.z0, hdr.z1, out_error);
}

#ifndef __wasm__
std::optional<ImageRgba8> rasterize_rtg_file(const std::filesystem::path& path,
                                             int resolution,
                                             std::string* out_error) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        if (out_error) *out_error = "Failed to open RTG file: " + path.string();
        return std::nullopt;
    }
    const std::streamsize sz = in.tellg();
    if (sz < static_cast<std::streamsize>(sizeof(RtgHeader))) {
        if (out_error) *out_error = "RTG file too small: " + path.string();
        return std::nullopt;
    }
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    if (!in.read(reinterpret_cast<char*>(buf.data()), sz)) {
        if (out_error) *out_error = "Failed to read RTG file: " + path.string();
        return std::nullopt;
    }
    return rasterize_rtg_bytes(buf, resolution, out_error);
}
#endif

} // namespace rt
