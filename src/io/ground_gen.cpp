#include "io/ground_gen.h"
#include "io/deflate.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <thread>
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

void draw_capsule_aa(uint8_t* rgba, int w, int h,
                     float x0, float y0, float x1, float y1,
                     float half_w, float r, float g, float b, float alpha = 1.0f) noexcept {
    const float pad = half_w + 1.0f;
    const int min_x = std::max(0, static_cast<int>(std::floor(std::min(x0, x1) - pad)));
    const int max_x = std::min(w - 1, static_cast<int>(std::ceil(std::max(x0, x1) + pad)));
    const int min_y = std::max(0, static_cast<int>(std::floor(std::min(y0, y1) - pad)));
    const int max_y = std::min(h - 1, static_cast<int>(std::ceil(std::max(y0, y1) + pad)));
    if (min_x > max_x || min_y > max_y) return;

    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float l2 = dx * dx + dy * dy;
    const float inv_l2 = (l2 > 1e-6f) ? (1.0f / l2) : 0.0f;

    for (int py = min_y; py <= max_y; ++py) {
        const float fy = static_cast<float>(py) + 0.5f;
        for (int px = min_x; px <= max_x; ++px) {
            const float fx = static_cast<float>(px) + 0.5f;
            float d = 0.0f;
            if (inv_l2 > 0.0f) {
                const float t = clamp01(((fx - x0) * dx + (fy - y0) * dy) * inv_l2);
                d = std::hypot(fx - (x0 + t * dx), fy - (y0 + t * dy));
            } else {
                d = std::hypot(fx - x0, fy - y0);
            }
            const float cov = clamp01(half_w + 0.5f - d);
            if (cov > 0.01f) {
                blend_px(rgba, w, h, px, py, r, g, b, cov * alpha);
            }
        }
    }
}

void draw_capsule_aa_masked(uint8_t* rgba, int w, int h,
                            float x0, float y0, float x1, float y1,
                            float half_w, float r, float g, float b, float alpha,
                            const std::vector<uint16_t>& owner, uint16_t my_id) noexcept {
    const float pad = half_w + 1.0f;
    const int min_x = std::max(0, static_cast<int>(std::floor(std::min(x0, x1) - pad)));
    const int max_x = std::min(w - 1, static_cast<int>(std::ceil(std::max(x0, x1) + pad)));
    const int min_y = std::max(0, static_cast<int>(std::floor(std::min(y0, y1) - pad)));
    const int max_y = std::min(h - 1, static_cast<int>(std::ceil(std::max(y0, y1) + pad)));
    if (min_x > max_x || min_y > max_y) return;

    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float l2 = dx * dx + dy * dy;
    const float inv_l2 = (l2 > 1e-6f) ? (1.0f / l2) : 0.0f;
    const bool use_mask = (owner.size() == static_cast<size_t>(w) * static_cast<size_t>(h));

    for (int py = min_y; py <= max_y; ++py) {
        const float fy = static_cast<float>(py) + 0.5f;
        const size_t row_i = static_cast<size_t>(py) * static_cast<size_t>(w);
        for (int px = min_x; px <= max_x; ++px) {
            if (use_mask) {
                const uint16_t cur = owner[row_i + static_cast<size_t>(px)];
                if (cur != 0u && cur != my_id) continue;
            }
            const float fx = static_cast<float>(px) + 0.5f;
            float d = 0.0f;
            if (inv_l2 > 0.0f) {
                const float t = clamp01(((fx - x0) * dx + (fy - y0) * dy) * inv_l2);
                d = std::hypot(fx - (x0 + t * dx), fy - (y0 + t * dy));
            } else {
                d = std::hypot(fx - x0, fy - y0);
            }
            const float cov = clamp01(half_w + 0.5f - d);
            if (cov > 0.01f) {
                blend_px(rgba, w, h, px, py, r, g, b, cov * alpha);
            }
        }
    }
}

void draw_capsule_world_tex(uint8_t* rgba, int w, int h,
                            float x0, float y0, float x1, float y1,
                            float half_w, float sub_x0, float sub_z0, float px_to_world,
                            bool is_paver, bool is_asphalt, float base_tone,
                            uint16_t* owner = nullptr, uint16_t my_id = 0u, float inner_hw = 0.0f) noexcept {
    const float pad = half_w + 1.0f;
    const int min_x = std::max(0, static_cast<int>(std::floor(std::min(x0, x1) - pad)));
    const int max_x = std::min(w - 1, static_cast<int>(std::ceil(std::max(x0, x1) + pad)));
    const int min_y = std::max(0, static_cast<int>(std::floor(std::min(y0, y1) - pad)));
    const int max_y = std::min(h - 1, static_cast<int>(std::ceil(std::max(y0, y1) + pad)));
    if (min_x > max_x || min_y > max_y) return;

    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float l2 = dx * dx + dy * dy;
    const float inv_l2 = (l2 > 1e-6f) ? (1.0f / l2) : 0.0f;
    const float inv_hw = 1.0f / std::max(half_w, 1e-4f);

    for (int py = min_y; py <= max_y; ++py) {
        const float fy = static_cast<float>(py) + 0.5f;
        const float wz_m = (sub_z0 + fy * px_to_world) * 100.0f;
        const size_t row_i = static_cast<size_t>(py) * static_cast<size_t>(w);
        for (int px = min_x; px <= max_x; ++px) {
            const float fx = static_cast<float>(px) + 0.5f;
            float d = 0.0f;
            if (inv_l2 > 0.0f) {
                const float t = clamp01(((fx - x0) * dx + (fy - y0) * dy) * inv_l2);
                d = std::hypot(fx - (x0 + t * dx), fy - (y0 + t * dy));
            } else {
                d = std::hypot(fx - x0, fy - y0);
            }
            const float cov = clamp01(half_w + 0.5f - d);
            if (cov <= 0.01f) continue;

            if (owner != nullptr && inner_hw > 0.0f && d < inner_hw) {
                uint16_t& cur = owner[row_i + static_cast<size_t>(px)];
                cur = (cur == 0u || cur == my_id) ? my_id : 0xFFFFu;
            }

            const float wx_m = (sub_x0 + fx * px_to_world) * 100.0f;
            if (is_paver) {
                // World-locked 30 cm running-bond Taipei sidewalk pavers
                const int ry = static_cast<int>(std::floor(wz_m / 0.30f));
                const float shift = (ry & 1) ? 0.15f : 0.0f;
                const float lx = (wx_m + shift) - std::floor((wx_m + shift) / 0.30f) * 0.30f;
                const float lz = wz_m - static_cast<float>(ry) * 0.30f;
                const int rx = static_cast<int>(std::floor((wx_m + shift) / 0.30f));
                if (lx < 0.022f || lz < 0.022f) {
                    blend_px(rgba, w, h, px, py, 78.0f, 78.0f, 76.0f, cov * 0.96f);
                } else {
                    const float ht = hash2f(rx, ry);
                    const float grit = (smooth_noise2(wx_m * 6.0f, wz_m * 6.0f) - 0.5f) * 10.0f;
                    const float tone = 132.0f + (ht - 0.5f) * 24.0f + grit;
                    const float warm = (ht - 0.5f) * 6.0f;
                    blend_px(rgba, w, h, px, py, tone + warm, tone + warm * 0.4f, tone - warm * 0.6f, cov * 0.96f);
                }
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
                       float cx, float cy, float rad,
                       float sub_x0, float sub_z0, float px_to_world, float base_tone) noexcept {
    const float pad = rad + 1.0f;
    const int min_x = std::max(0, static_cast<int>(std::floor(cx - pad)));
    const int max_x = std::min(w - 1, static_cast<int>(std::ceil(cx + pad)));
    const int min_y = std::max(0, static_cast<int>(std::floor(cy - pad)));
    const int max_y = std::min(h - 1, static_cast<int>(std::ceil(cy + pad)));
    if (min_x > max_x || min_y > max_y) return;
    for (int py = min_y; py <= max_y; ++py) {
        const float fy = static_cast<float>(py) + 0.5f;
        const float wz_m = (sub_z0 + fy * px_to_world) * 100.0f;
        for (int px = min_x; px <= max_x; ++px) {
            const float fx = static_cast<float>(px) + 0.5f;
            const float d = std::hypot(fx - cx, fy - cy);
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
    const int min_y = std::max(0, static_cast<int>(std::floor(my - ext)));
    const int max_y = std::min(h - 1, static_cast<int>(std::ceil(my + ext)));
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
        draw_capsule_aa(rgba, w, h,
                        x0 + ux * s, y0 + uy * s,
                        x0 + ux * s1, y0 + uy * s1,
                        half_w, r, g, b, alpha);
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
        float max_w = 0.0f;
        for (const auto& a : g) {
            const float wt = static_cast<float>(a.cls + 1u);
            sx += std::cos(a.angle) * wt;
            sz += std::sin(a.angle) * wt;
            max_c = std::max(max_c, a.cls);
            max_w = std::max(max_w, a.width_m);
            if (a.oneway) ++ow_cnt;
        }
        float w_m = max_w;
        bool ow = (ow_cnt == static_cast<int>(g.size()));
        if (g.size() >= 2u && ow_cnt >= 2) {
            w_m = std::min(38.0f, g[0].width_m + g[1].width_m + 3.0f);
            ow = false;
        }
        out.push_back(LocalArm{std::atan2(sz, sx), w_m, max_c, ow});
    }
    std::sort(out.begin(), out.end(), [](const LocalArm& a, const LocalArm& b) {
        return a.angle < b.angle;
    });
    return out;
}

} // namespace

std::optional<ImageRgba8> rasterize_rtg_region(std::span<const uint8_t> bytes,
                                               int resolution,
                                               float sub_x0,
                                               float sub_x1,
                                               float sub_z0,
                                               float sub_z1,
                                               std::string* out_error) {
    if (bytes.size() < sizeof(RtgHeader)) {
        if (out_error) *out_error = "RTG file too small for header";
        return std::nullopt;
    }

    RtgHeader hdr{};
    std::memcpy(&hdr, bytes.data(), sizeof(RtgHeader));
    if (std::memcmp(hdr.magic, "RTG1", 4) != 0) {
        if (out_error) *out_error = "Invalid RTG magic (expected RTG1)";
        return std::nullopt;
    }
    if (hdr.version != kRtgVersion) {
        if (out_error) *out_error = "Unsupported RTG version";
        return std::nullopt;
    }
    if (hdr.dem_nx < 2u || hdr.dem_nz < 2u || hdr.x1 <= hdr.x0 || hdr.z1 <= hdr.z0) {
        if (out_error) *out_error = "Invalid RTG DEM dimensions or bounds";
        return std::nullopt;
    }
    if (sub_x1 <= sub_x0 || sub_z1 <= sub_z0) {
        sub_x0 = hdr.x0; sub_x1 = hdr.x1;
        sub_z0 = hdr.z0; sub_z1 = hdr.z1;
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
        return std::nullopt;
    }

    std::vector<uint8_t> inflated;
    std::span<const uint8_t> payload;
    if ((hdr.flags & kRtgFlagZlib) != 0u) {
        if (!inflate_zlib(bytes.subspan(sizeof(RtgHeader)), inflated, expected_raw) ||
            inflated.size() != expected_raw) {
            if (out_error) *out_error = "Failed to inflate RTG zlib payload";
            return std::nullopt;
        }
        payload = inflated;
    } else {
        if (bytes.size() - sizeof(RtgHeader) < expected_raw) {
            if (out_error) *out_error = "Truncated RTG raw payload";
            return std::nullopt;
        }
        payload = bytes.subspan(sizeof(RtgHeader), expected_raw);
    }

    size_t off = 0u;
    std::vector<uint16_t> dem_dm(dem_cells);
    std::memcpy(dem_dm.data(), payload.data() + off, dem_cells * sizeof(uint16_t));
    off += dem_cells * sizeof(uint16_t);

    std::vector<RtgPoly> parks(hdr.park_count);
    if (hdr.park_count > 0u) {
        std::memcpy(parks.data(), payload.data() + off, hdr.park_count * sizeof(RtgPoly));
        off += hdr.park_count * sizeof(RtgPoly);
    }

    std::vector<RtgRiver> rivers(hdr.river_count);
    if (hdr.river_count > 0u) {
        std::memcpy(rivers.data(), payload.data() + off, hdr.river_count * sizeof(RtgRiver));
        off += hdr.river_count * sizeof(RtgRiver);
    }

    std::vector<RtgRoad> roads(hdr.road_count);
    if (hdr.road_count > 0u) {
        std::memcpy(roads.data(), payload.data() + off, hdr.road_count * sizeof(RtgRoad));
        off += hdr.road_count * sizeof(RtgRoad);
    }

    std::vector<uint16_t> pts_q(static_cast<size_t>(hdr.total_points) * 2u);
    if (hdr.total_points > 0u) {
        std::memcpy(pts_q.data(), payload.data() + off, pts_q.size() * sizeof(uint16_t));
    }

    const int sz = std::clamp(resolution, 256, 4096);
    ImageRgba8 img{};
    img.width = sz;
    img.height = sz;
    img.pixels.assign(static_cast<size_t>(sz) * static_cast<size_t>(sz) * 4u, 255u);
    uint8_t* rgba = img.pixels.data();

    const int dnx = static_cast<int>(hdr.dem_nx);
    const int dnz = static_cast<int>(hdr.dem_nz);
    const float hdr_span_x = hdr.x1 - hdr.x0;
    const float hdr_span_z = hdr.z1 - hdr.z0;
    const float sub_span_x = sub_x1 - sub_x0;
    const float sub_span_z = sub_z1 - sub_z0;
    const float px_per_world_x = static_cast<float>(sz) / sub_span_x;
    const float px_per_world_z = static_cast<float>(sz) / sub_span_z;
    const float px_per_meter = px_per_world_x * 0.01f;
    const float px_to_world = sub_span_x / static_cast<float>(sz);
    const bool street_mode = (px_per_meter >= 2.0f);
    const float eps = 1.0f / static_cast<float>(std::max(dnx, dnz) - 1);

    auto sample_h_m = [&](float fx, float fz) noexcept -> float {
        const float gx = clamp01(fx) * static_cast<float>(dnx - 1);
        const float gz = clamp01(fz) * static_cast<float>(dnz - 1);
        const int i0 = std::clamp(static_cast<int>(std::floor(gx)), 0, dnx - 2);
        const int j0 = std::clamp(static_cast<int>(std::floor(gz)), 0, dnz - 2);
        const float tx = gx - static_cast<float>(i0);
        const float tz = gz - static_cast<float>(j0);
        const float h00 = static_cast<float>(dem_dm[static_cast<size_t>(j0 * dnx + i0)]) * 0.1f;
        const float h10 = static_cast<float>(dem_dm[static_cast<size_t>(j0 * dnx + i0 + 1)]) * 0.1f;
        const float h01 = static_cast<float>(dem_dm[static_cast<size_t>((j0 + 1) * dnx + i0)]) * 0.1f;
        const float h11 = static_cast<float>(dem_dm[static_cast<size_t>((j0 + 1) * dnx + i0 + 1)]) * 0.1f;
        return (h00 * (1.0f - tx) + h10 * tx) * (1.0f - tz) +
               (h01 * (1.0f - tx) + h11 * tx) * tz;
    };

    static constexpr RgbF kUrban{146.0f, 144.0f, 139.0f};
    static constexpr RgbF kUrbanAlt{132.0f, 131.0f, 127.0f};
    static constexpr RgbF kFoothill{80.0f, 110.0f, 66.0f};
    static constexpr RgbF kMountain{46.0f, 82.0f, 44.0f};
    static constexpr RgbF kPeak{64.0f, 94.0f, 56.0f};

    std::atomic<int> next_row{0};
    unsigned int nthreads = std::thread::hardware_concurrency();
    if (nthreads == 0u) nthreads = 4u;
    nthreads = std::min(nthreads, static_cast<unsigned int>(sz));

    const auto worker = [&]() {
        const float inv_sz = 1.0f / static_cast<float>(sz);
        while (true) {
            const int py = next_row.fetch_add(1, std::memory_order_relaxed);
            if (py >= sz) break;
            const float fz_sub = (static_cast<float>(py) + 0.5f) * inv_sz;
            const float z = sub_z0 + fz_sub * sub_span_z;
            const float fz = (z - hdr.z0) / hdr_span_z;
            const size_t row_off = static_cast<size_t>(py) * static_cast<size_t>(sz) * 4u;
            for (int px = 0; px < sz; ++px) {
                const float fx_sub = (static_cast<float>(px) + 0.5f) * inv_sz;
                const float x = sub_x0 + fx_sub * sub_span_x;
                const float fx = (x - hdr.x0) / hdr_span_x;
                const float h_m = sample_h_m(fx, fz);

                const float hx = sample_h_m(fx + eps, fz) - sample_h_m(fx - eps, fz);
                const float hz = sample_h_m(fx, fz + eps) - sample_h_m(fx, fz - eps);
                const float slope = std::hypot(hx, hz) * 0.01f;
                const float nx = -hx * 0.015f;
                const float ny = 1.0f;
                const float nz = -hz * 0.015f;
                const float inv_nl = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
                const float shade = 0.80f + 0.28f * std::max(0.0f, (nx * -0.5f + ny * 0.72f + nz * 0.48f) * inv_nl);

                RgbF col = kUrban;
                if (street_mode) {
                    const float n1 = (smooth_noise2(x * 75.0f, z * 75.0f) - 0.5f) * 8.0f;
                    const float n2 = (smooth_noise2(x * 260.0f, z * 260.0f) - 0.5f) * 5.0f;
                    const float jx = std::fabs((x * 50.0f) - std::floor(x * 50.0f));
                    const float jz = std::fabs((z * 50.0f) - std::floor(z * 50.0f));
                    const float joint = (jx < 0.025f || jz < 0.025f) ? -7.0f : 0.0f;
                    const float tone = 142.0f + n1 + n2 + joint;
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
    };

    std::vector<std::thread> threads;
    if (nthreads > 1u) {
        threads.reserve(nthreads - 1u);
        for (unsigned int i = 1u; i < nthreads; ++i) threads.emplace_back(worker);
    }
    worker();
    for (auto& t : threads) t.join();

    const float q_to_wx = hdr_span_x / 65535.0f;
    const float q_to_wz = hdr_span_z / 65535.0f;

    auto get_world = [&](uint32_t idx) noexcept -> std::pair<float, float> {
        return {
            hdr.x0 + static_cast<float>(pts_q[static_cast<size_t>(idx) * 2u + 0u]) * q_to_wx,
            hdr.z0 + static_cast<float>(pts_q[static_cast<size_t>(idx) * 2u + 1u]) * q_to_wz,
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

    // Pass 2a: Riverside park lawns (opaque deterministic world-space grass) + mitered fallback bikeway only if no OSM cycleways
    bool has_osm_bikeways = false;
    for (const auto& rd : roads) {
        if (rd.hw_class == 8u) {
            has_osm_bikeways = true;
            break;
        }
    }
    for (const auto& rv : rivers) {
        if (static_cast<uint64_t>(rv.pt_offset) + rv.pt_count > hdr.total_points || rv.pt_count < 2u) continue;
        const float pad_w = rv.half_width + 0.70f;
        const float half_px = (rv.half_width + 0.55f) * px_per_world_x;
        for (uint32_t i = 0u; i + 1u < rv.pt_count; ++i) {
            const auto [ax, az] = get_world(rv.pt_offset + i);
            const auto [bx, bz] = get_world(rv.pt_offset + i + 1u);
            if (!seg_in_view(ax, az, bx, bz, pad_w)) continue;
            const auto [x0, y0] = world_to_px(ax, az);
            const auto [x1, y1] = world_to_px(bx, bz);
            const float pad = half_px + 1.0f;
            const int min_x = std::max(0, static_cast<int>(std::floor(std::min(x0, x1) - pad)));
            const int max_x = std::min(sz - 1, static_cast<int>(std::ceil(std::max(x0, x1) + pad)));
            const int min_y = std::max(0, static_cast<int>(std::floor(std::min(y0, y1) - pad)));
            const int max_y = std::min(sz - 1, static_cast<int>(std::ceil(std::max(y0, y1) + pad)));
            if (min_x > max_x || min_y > max_y) continue;
            const float dx = x1 - x0;
            const float dy = y1 - y0;
            const float l2 = dx * dx + dy * dy;
            const float inv_l2 = (l2 > 1e-6f) ? (1.0f / l2) : 0.0f;
            for (int py = min_y; py <= max_y; ++py) {
                const float fy = static_cast<float>(py) + 0.5f;
                const float wz = sub_z0 + fy * px_to_world;
                for (int px = min_x; px <= max_x; ++px) {
                    const float fx = static_cast<float>(px) + 0.5f;
                    float d = 0.0f;
                    if (inv_l2 > 0.0f) {
                        const float t = clamp01(((fx - x0) * dx + (fy - y0) * dy) * inv_l2);
                        d = std::hypot(fx - (x0 + t * dx), fy - (y0 + t * dy));
                    } else {
                        d = std::hypot(fx - x0, fy - y0);
                    }
                    const float cov = clamp01(half_px + 0.5f - d);
                    if (cov <= 0.01f) continue;
                    const float wx = sub_x0 + fx * px_to_world;
                    // Opaque deterministic subtropical Taipei park olive-emerald turf (no overlap/detail-tile seams)
                    const RgbF c = park_turf_rgb(wx, wz);
                    blend_px(rgba, sz, sz, px, py, c.r, c.g, c.b, cov);
                }
            }
        }
        if (!has_osm_bikeways) {
            // Backward-compatible miter-joined continuous 3.8 m terracotta bike path for older RTG1 files
            const float bike_off_w = rv.half_width + 0.48f;
            const float bike_hw = std::max(0.75f, 0.019f * px_per_world_x);
            std::vector<std::pair<float, float>> rpts;
            rpts.reserve(rv.pt_count);
            for (uint32_t i = 0u; i < rv.pt_count; ++i) rpts.push_back(get_world(rv.pt_offset + i));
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
                    draw_capsule_aa(rgba, sz, sz, x0, y0, x1, y1, bike_hw, 138.0f, 66.0f, 56.0f, 0.92f);
                }
            }
        }
    }

    // Pass 2b: Scanline-fill OSM park polygons (culled against sub-region)
    std::vector<float> xs;
    for (const auto& pk : parks) {
        if (static_cast<uint64_t>(pk.pt_offset) + pk.pt_count > hdr.total_points || pk.pt_count < 3u) continue;
        float min_wx = 1e9f, max_wx = -1e9f, min_wz = 1e9f, max_wz = -1e9f;
        for (uint32_t i = 0u; i < pk.pt_count; ++i) {
            const auto [wx, wz] = get_world(pk.pt_offset + i);
            min_wx = std::min(min_wx, wx); max_wx = std::max(max_wx, wx);
            min_wz = std::min(min_wz, wz); max_wz = std::max(max_wz, wz);
        }
        if (max_wx < sub_x0 || min_wx > sub_x1 || max_wz < sub_z0 || min_wz > sub_z1) continue;
        const float min_y = world_to_px(min_wx, min_wz).second;
        const float max_y = world_to_px(max_wx, max_wz).second;
        const int y0i = std::max(0, static_cast<int>(std::floor(min_y)));
        const int y1i = std::min(sz - 1, static_cast<int>(std::ceil(max_y)));
        for (int py = y0i; py <= y1i; ++py) {
            const float yf = static_cast<float>(py) + 0.5f;
            xs.clear();
            for (uint32_t i = 0u; i < pk.pt_count; ++i) {
                const auto [awx, awz] = get_world(pk.pt_offset + i);
                const auto [bwx, bwz] = get_world(pk.pt_offset + ((i + 1u) % pk.pt_count));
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
                    // Opaque deterministic world-space turf (eliminates overlapping park & detail-tile seams)
                    const RgbF c = park_turf_rgb(wx, wz);
                    blend_px(rgba, sz, sz, px, py, c.r, c.g, c.b, 1.0f);
                }
            }
        }
    }

    // Pass 3: Detailed layered OSM roads (0=alley -> 6=motorway -> 7=runway -> 8=bikeways)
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

    // Layer 3A1 (street_mode): Sidewalk pavers across all non-bridge roads BEFORE any curb/asphalt
    if (street_mode) {
        for (uint8_t cls = 1u; cls <= 5u; ++cls) {
            for (const auto& rd : roads) {
                if (rd.hw_class != cls) continue;
                if ((rd.flags & 1u) != 0u) continue; // elevated viaducts are real 3D meshes!
                if (static_cast<uint64_t>(rd.pt_offset) + rd.pt_count > hdr.total_points || rd.pt_count < 2u) continue;
                const float half_w_m = std::max(cls == 1u ? 2.2f : 2.5f, rd.width_m * 0.5f);
                const float sw_m = (cls >= 4u) ? 3.4f : (cls == 3u ? 2.4f : (cls == 2u ? 1.8f : 1.5f));
                const float pad_w = (half_w_m + sw_m + 1.0f) * 0.01f;
                const float half_px = std::max(0.55f, half_w_m * px_per_meter);
                for (uint16_t i = 0u; i + 1u < rd.pt_count; ++i) {
                    const auto [ax, az] = get_world(rd.pt_offset + i);
                    const auto [bx, bz] = get_world(rd.pt_offset + i + 1u);
                    if (!seg_in_view(ax, az, bx, bz, pad_w)) continue;
                    const auto [x0, y0] = world_to_px(ax, az);
                    const auto [x1, y1] = world_to_px(bx, bz);
                    draw_capsule_world_tex(rgba, sz, sz, x0, y0, x1, y1,
                                           half_px + sw_m * px_per_meter,
                                           sub_x0, sub_z0, px_to_world, true, false, 0.0f);
                }
            }
        }
    }

    // Layer 3A0: Airport safety grass infield & parallel taxiway for hw_class == 7 (runways)
    for (const auto& rd : roads) {
        if (rd.hw_class != 7u) continue;
        if (static_cast<uint64_t>(rd.pt_offset) + rd.pt_count > hdr.total_points || rd.pt_count < 2u) continue;
        for (uint16_t i = 0u; i + 1u < rd.pt_count; ++i) {
            const auto [ax, az] = get_world(rd.pt_offset + i);
            const auto [bx, bz] = get_world(rd.pt_offset + i + 1u);
            if (!seg_in_view(ax, az, bx, bz, 2.6f)) continue;
            const auto [x0, y0] = world_to_px(ax, az);
            const auto [x1, y1] = world_to_px(bx, bz);
            const float dx = x1 - x0;
            const float dy = y1 - y0;
            const float len_px = std::hypot(dx, dy);
            if (len_px < 1.0f) continue;
            const float ux = dx / len_px;
            const float uy = dy / len_px;
            const float mx = 0.5f * (x0 + x1);
            const float my = 0.5f * (y0 + y1);
            const float hs = 0.5f * len_px;
            // Wide mown green airfield turf safety strip
            draw_oriented_rect_aa(rgba, sz, sz, mx, my, ux, uy,
                                  -hs - 80.0f * px_per_meter, hs + 80.0f * px_per_meter,
                                  -165.0f * px_per_meter, 165.0f * px_per_meter,
                                  66.0f, 102.0f, 54.0f, 0.96f);
            // Parallel concrete taxiway offset +95 m south with golden centerline
            draw_oriented_rect_aa(rgba, sz, sz, mx, my, ux, uy,
                                  -hs, hs,
                                  83.0f * px_per_meter, 107.0f * px_per_meter,
                                  112.0f, 114.0f, 116.0f, 0.96f);
            draw_oriented_rect_aa(rgba, sz, sz, mx, my, ux, uy,
                                  -hs, hs,
                                  94.0f * px_per_meter, 96.0f * px_per_meter,
                                  224.0f, 180.0f, 46.0f, 0.92f);
        }
    }

    // Layer 3A2: Granite curb casing across all non-bridge roads BEFORE any asphalt (never slices across crossings!)
    for (uint8_t cls = 1u; cls <= 6u; ++cls) {
        if (!street_mode && cls == 1u) continue;
        for (const auto& rd : roads) {
            if (rd.hw_class != cls) continue;
            if ((rd.flags & 1u) != 0u) continue;
            if (static_cast<uint64_t>(rd.pt_offset) + rd.pt_count > hdr.total_points || rd.pt_count < 2u) continue;
            const float half_w_m = std::max(cls == 1u ? 2.2f : 2.5f, rd.width_m * 0.5f);
            const float pad_w = (half_w_m + 2.0f) * 0.01f;
            const float half_px = std::max(0.55f, half_w_m * px_per_meter);
            if (!street_mode && half_px < 1.15f) continue;
            for (uint16_t i = 0u; i + 1u < rd.pt_count; ++i) {
                const auto [ax, az] = get_world(rd.pt_offset + i);
                const auto [bx, bz] = get_world(rd.pt_offset + i + 1u);
                if (!seg_in_view(ax, az, bx, bz, pad_w)) continue;
                const auto [x0, y0] = world_to_px(ax, az);
                const auto [x1, y1] = world_to_px(bx, bz);
                if (street_mode && cls <= 5u) {
                    const float curb_ext = (cls == 1u ? 0.16f : 0.25f) * px_per_meter;
                    draw_capsule_aa(rgba, sz, sz, x0, y0, x1, y1,
                                    half_px + curb_ext, 96.0f, 96.0f, 92.0f, 0.96f);
                } else {
                    draw_capsule_aa(rgba, sz, sz, x0, y0, x1, y1,
                                    half_px + 0.65f, 172.0f, 170.0f, 164.0f, 0.88f);
                }
            }
        }
    }

    // Road interior ownership mask (street_mode only) prevents overlapping red/white curb lines slicing across lanes!
    std::vector<uint16_t> road_owner;
    if (street_mode) {
        road_owner.assign(static_cast<size_t>(sz) * static_cast<size_t>(sz), 0u);
    }

    // Layer 3B: Asphalt carriageways across ALL classes 0..7 (no curb/paver can ever cross asphalt!)
    for (uint8_t cls = 0u; cls <= 7u; ++cls) {
        const RgbF base_col = kRoadRgb[cls];
        for (size_t rd_idx = 0u; rd_idx < roads.size(); ++rd_idx) {
            const auto& rd = roads[rd_idx];
            if (rd.hw_class != cls) continue;
            if (street_mode && (rd.flags & 1u) != 0u) continue;
            if (static_cast<uint64_t>(rd.pt_offset) + rd.pt_count > hdr.total_points || rd.pt_count < 2u) continue;
            const float half_w_m = std::max(2.2f, rd.width_m * 0.5f);
            const float pad_w = (half_w_m + 1.0f) * 0.01f;
            const float min_hw = (cls <= 1u) ? 0.38f : 0.55f;
            const float half_px = std::max(min_hw, half_w_m * px_per_meter);
            const float alpha = (cls <= 1u && !street_mode) ? 0.72f : 0.98f;
            const uint16_t my_id = static_cast<uint16_t>((rd_idx % 65534u) + 1u);
            const float inner_hw = (street_mode && cls <= 6u) ? std::max(0.0f, half_px - 0.55f * px_per_meter) : 0.0f;
            uint16_t* owner_ptr = (street_mode && cls <= 6u) ? road_owner.data() : nullptr;
            for (uint16_t i = 0u; i + 1u < rd.pt_count; ++i) {
                const auto [ax, az] = get_world(rd.pt_offset + i);
                const auto [bx, bz] = get_world(rd.pt_offset + i + 1u);
                if (!seg_in_view(ax, az, bx, bz, pad_w)) continue;
                const auto [x0, y0] = world_to_px(ax, az);
                const auto [x1, y1] = world_to_px(bx, bz);
                if (cls == 7u) {
                    const float dx = x1 - x0;
                    const float dy = y1 - y0;
                    const float len_px = std::hypot(dx, dy);
                    if (len_px >= 1.0f) {
                        const float ux = dx / len_px;
                        const float uy = dy / len_px;
                        const float mx = 0.5f * (x0 + x1);
                        const float my = 0.5f * (y0 + y1);
                        const float hs = 0.5f * len_px;
                        draw_oriented_rect_aa(rgba, sz, sz, mx, my, ux, uy,
                                              -hs, hs, -half_px, half_px,
                                              74.0f, 77.0f, 82.0f, 0.99f);
                    }
                } else if (street_mode) {
                    draw_capsule_world_tex(rgba, sz, sz, x0, y0, x1, y1, half_px,
                                           sub_x0, sub_z0, px_to_world, false, true, base_col.r,
                                           owner_ptr, my_id, inner_hw);
                } else {
                    draw_capsule_aa(rgba, sz, sz, x0, y0, x1, y1, half_px,
                                    base_col.r, base_col.g, base_col.b, alpha);
                }
            }
        }
    }

    // Layer 3C: Red curb edges, white shoulders, medians, double-yellow & lane dashes (cls 1..7)
    for (uint8_t cls = 1u; cls <= 7u; ++cls) {
        if (!street_mode && cls == 1u) continue;
        {
            for (size_t rd_idx = 0u; rd_idx < roads.size(); ++rd_idx) {
                const auto& rd = roads[rd_idx];
                if (rd.hw_class != cls) continue;
                if (street_mode && (rd.flags & 1u) != 0u) continue;
                if (static_cast<uint64_t>(rd.pt_offset) + rd.pt_count > hdr.total_points || rd.pt_count < 2u) continue;
                const float half_w_m = std::max(cls == 1u ? 2.2f : 2.5f, rd.width_m * 0.5f);
                const float pad_w = (half_w_m + 1.0f) * 0.01f;
                const float half_px = std::max(0.55f, half_w_m * px_per_meter);
                const bool has_median = (rd.flags & 4u) != 0u;
                const bool oneway = (rd.flags & 2u) != 0u;
                const uint16_t my_id = static_cast<uint16_t>((rd_idx % 65534u) + 1u);

                for (uint16_t i = 0u; i + 1u < rd.pt_count; ++i) {
                    const auto [ax, az] = get_world(rd.pt_offset + i);
                    const auto [bx, bz] = get_world(rd.pt_offset + i + 1u);
                    if (!seg_in_view(ax, az, bx, bz, pad_w)) continue;
                    const auto [x0, y0] = world_to_px(ax, az);
                    const auto [x1, y1] = world_to_px(bx, bz);
                    const float dx = x1 - x0;
                    const float dy = y1 - y0;
                    const float len = std::hypot(dx, dy);
                    if (len < 0.5f) continue;
                    const float nx = -dy / len;
                    const float ny = dx / len;

                    if (cls == 7u) {
                        const float ux = dx / len;
                        const float uy = dy / len;
                        const float mx = 0.5f * (x0 + x1);
                        const float my = 0.5f * (y0 + y1);
                        const float hs = 0.5f * len;
                        const float ew = std::max(0.55f, 0.65f * px_per_meter);
                        // Solid white runway edge lines
                        for (const float side : {-1.0f, 1.0f}) {
                            const float et = side * (half_w_m - 1.8f) * px_per_meter;
                            draw_oriented_rect_aa(rgba, sz, sz, mx, my, ux, uy,
                                                  -hs, hs, et - ew, et + ew,
                                                  238.0f, 238.0f, 232.0f, 0.95f);
                        }
                        // 8-bar white piano-key threshold markings at both ends
                        const float bar_hw = std::max(0.45f, 0.9f * px_per_meter);
                        for (const float end_s : {-1.0f, 1.0f}) {
                            const float s_a = end_s * (hs - 40.0f * px_per_meter);
                            const float s_b = end_s * (hs - 8.0f * px_per_meter);
                            for (int bi = 0; bi < 8; ++bi) {
                                const float ft = -0.78f + 1.56f * ((static_cast<float>(bi) + 0.5f) / 8.0f);
                                const float tc = ft * half_px;
                                draw_oriented_rect_aa(rgba, sz, sz, mx, my, ux, uy,
                                                      std::min(s_a, s_b), std::max(s_a, s_b),
                                                      tc - bar_hw, tc + bar_hw,
                                                      242.0f, 242.0f, 236.0f, 0.96f);
                            }
                            // Twin white aiming-point blocks 280 m inward from each threshold
                            if (len > 700.0f * px_per_meter) {
                                const float ap_a = end_s * (hs - 305.0f * px_per_meter);
                                const float ap_b = end_s * (hs - 255.0f * px_per_meter);
                                for (const float side : {-1.0f, 1.0f}) {
                                    const float at = side * 11.0f * px_per_meter;
                                    draw_oriented_rect_aa(rgba, sz, sz, mx, my, ux, uy,
                                                          std::min(ap_a, ap_b), std::max(ap_a, ap_b),
                                                          at - 3.0f * px_per_meter, at + 3.0f * px_per_meter,
                                                          242.0f, 242.0f, 236.0f, 0.96f);
                                }
                            }
                        }
                        // Dashed white centerline between threshold zones
                        const float trim = std::min(hs * 0.25f, 55.0f * px_per_meter);
                        draw_dashed_line(rgba, sz, sz,
                                         x0 + ux * trim, y0 + uy * trim,
                                         x1 - ux * trim, y1 - uy * trim,
                                         std::max(4.0f, 24.0f * px_per_meter),
                                         std::max(3.0f, 18.0f * px_per_meter),
                                         std::max(0.55f, 0.9f * px_per_meter),
                                         238.0f, 238.0f, 232.0f, 0.95f);
                    } else if (street_mode) {
                        // Crisp red no-parking curb lines (cls 1..5) + white shoulder lines (cls 3..6), masked against overlaps
                        const float edge_w = (cls == 1u) ? std::max(0.50f, 0.075f * px_per_meter)
                                                         : std::max(0.55f, 0.09f * px_per_meter);
                        const float edge_inset = (cls == 1u) ? 0.10f : 0.12f;
                        for (const float side : {-1.0f, 1.0f}) {
                            if (cls <= 5u) {
                                const float off_r = (half_w_m - edge_inset) * px_per_meter * side;
                                draw_capsule_aa_masked(rgba, sz, sz, x0 + nx * off_r, y0 + ny * off_r,
                                                       x1 + nx * off_r, y1 + ny * off_r,
                                                       edge_w, 196.0f, 44.0f, 40.0f, 0.90f,
                                                       road_owner, my_id);
                            }
                            if (cls >= 3u) {
                                const float off_w = (half_w_m - 0.42f) * px_per_meter * side;
                                draw_capsule_aa_masked(rgba, sz, sz, x0 + nx * off_w, y0 + ny * off_w,
                                                       x1 + nx * off_w, y1 + ny * off_w,
                                                       std::max(0.50f, 0.07f * px_per_meter),
                                                       232.0f, 232.0f, 226.0f, 0.88f,
                                                       road_owner, my_id);
                            }
                        }
                        if (cls == 1u) continue;
                        if (has_median && half_w_m >= 8.5f) {
                            draw_capsule_aa(rgba, sz, sz, x0, y0, x1, y1,
                                            std::max(1.2f, 0.65f * px_per_meter),
                                            118.0f, 122.0f, 114.0f, 0.95f);
                            draw_capsule_aa(rgba, sz, sz, x0, y0, x1, y1,
                                            std::max(0.8f, 0.42f * px_per_meter),
                                            76.0f, 126.0f, 66.0f, 0.94f);
                        } else if (!oneway && cls >= 3u) {
                            const float y_off = 0.14f * px_per_meter;
                            const float y_hw = std::max(0.45f, 0.06f * px_per_meter);
                            for (const float side : {-1.0f, 1.0f}) {
                                draw_capsule_aa(rgba, sz, sz, x0 + nx * y_off * side, y0 + ny * y_off * side,
                                                x1 + nx * y_off * side, y1 + ny * y_off * side,
                                                y_hw, 228.0f, 178.0f, 42.0f, 0.94f);
                            }
                        }
                        // White dashed lane dividers
                        const float d_len = 4.0f * px_per_meter;
                        const float g_len = 6.0f * px_per_meter;
                        const float l_hw = std::max(0.45f, 0.065f * px_per_meter);
                        if (oneway && rd.width_m >= 10.0f) {
                            for (const float frac : {-0.33f, 0.33f}) {
                                const float lo = half_w_m * frac * px_per_meter;
                                draw_dashed_line(rgba, sz, sz, x0 + nx * lo, y0 + ny * lo,
                                                 x1 + nx * lo, y1 + ny * lo,
                                                 d_len, g_len, l_hw, 232.0f, 232.0f, 226.0f, 0.88f);
                            }
                        } else if (!oneway && rd.width_m >= 13.0f) {
                            for (const float frac : {-0.5f, 0.5f}) {
                                const float lo = half_w_m * frac * px_per_meter;
                                draw_dashed_line(rgba, sz, sz, x0 + nx * lo, y0 + ny * lo,
                                                 x1 + nx * lo, y1 + ny * lo,
                                                 d_len, g_len, l_hw, 232.0f, 232.0f, 226.0f, 0.88f);
                            }
                        }
                    } else if (cls >= 3u) {
                        if (has_median && half_px >= 2.2f) {
                            draw_capsule_aa(rgba, sz, sz, x0, y0, x1, y1,
                                            std::max(0.65f, half_px * 0.16f),
                                            76.0f, 126.0f, 66.0f, 0.92f);
                        } else if (half_px >= 1.6f) {
                            const bool yellow = (cls >= 4u && !oneway);
                            draw_dashed_line(rgba, sz, sz, x0, y0, x1, y1,
                                             std::max(2.5f, 6.0f * px_per_meter),
                                             std::max(2.5f, 7.0f * px_per_meter),
                                             0.42f,
                                             yellow ? 216.0f : 226.0f,
                                             yellow ? 190.0f : 226.0f,
                                             yellow ? 98.0f : 222.0f,
                                             0.78f);
                        }
                    }
                }
            }
        }
    }

    // Pass 3D (street_mode only): Automatic intersection asphalt clearing + emerald zebra crosswalks + stop bars
    if (street_mode) {
        constexpr float kCell = 0.05f;
        std::map<std::pair<int, int>, std::vector<LocalArm>> buckets;
        std::map<std::pair<int, int>, std::array<float, 3>> sums;
        const float pad_j = 0.65f;

        auto push_arm = [&](float wx, float wz, float dx, float dz, const RtgRoad& rd) {
            const float el = std::hypot(dx, dz);
            if (el < 0.025f) return;
            const auto key = std::make_pair(static_cast<int>(std::lround(wx / kCell)),
                                            static_cast<int>(std::lround(wz / kCell)));
            buckets[key].push_back(LocalArm{std::atan2(dz, dx), rd.width_m, rd.hw_class, (rd.flags & 2u) != 0u});
            auto& s = sums[key];
            s[0] += wx; s[1] += wz; s[2] += 1.0f;
        };

        for (const auto& rd : roads) {
            if (rd.hw_class < 1u || rd.hw_class >= 6u || (rd.flags & 1u) != 0u) continue;
            if (static_cast<uint64_t>(rd.pt_offset) + rd.pt_count > hdr.total_points || rd.pt_count < 2u) continue;
            for (uint16_t i = 0u; i < rd.pt_count; ++i) {
                const auto [wx, wz] = get_world(rd.pt_offset + i);
                if (wx < sub_x0 - pad_j || wx > sub_x1 + pad_j || wz < sub_z0 - pad_j || wz > sub_z1 + pad_j) continue;
                if (i + 1u < rd.pt_count) {
                    const auto [nx, nz] = get_world(rd.pt_offset + i + 1u);
                    push_arm(wx, wz, nx - wx, nz - wz, rd);
                }
                if (i > 0u) {
                    const auto [px, pz] = get_world(rd.pt_offset + i - 1u);
                    push_arm(wx, wz, px - wx, pz - wz, rd);
                }
            }
        }

        struct RawJ { float score, wx, wz; std::vector<LocalArm> arms; };
        std::vector<RawJ> raws;
        for (const auto& kv : buckets) {
            if (kv.second.size() < 2u) continue;
            auto cl = cluster_local_arms(kv.second);
            if (cl.size() < 3u) continue;
            const auto& s = sums[kv.first];
            float sc = 0.0f;
            for (const auto& a : cl) sc += static_cast<float>(a.cls) * 10.0f + a.width_m;
            raws.push_back(RawJ{sc, s[0] / s[2], s[1] / s[2], std::move(cl)});
        }
        std::sort(raws.begin(), raws.end(), [](const RawJ& a, const RawJ& b) { return a.score > b.score; });

        std::vector<LocalJunc> juncs;
        for (auto& rj : raws) {
            bool merged = false;
            for (auto& ex : juncs) {
                if (std::hypot(rj.wx - ex.wx, rj.wz - ex.wz) <= 0.34f) {
                    const float w0 = std::max(ex.score, 1.0f);
                    const float w1 = std::max(rj.score, 1.0f);
                    ex.wx = (ex.wx * w0 + rj.wx * w1) / (w0 + w1);
                    ex.wz = (ex.wz * w0 + rj.wz * w1) / (w0 + w1);
                    ex.score += rj.score * 0.25f;
                    ex.arms.insert(ex.arms.end(), rj.arms.begin(), rj.arms.end());
                    merged = true;
                    break;
                }
            }
            if (!merged) juncs.push_back(LocalJunc{rj.wx, rj.wz, rj.score, std::move(rj.arms)});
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
            draw_disc_asphalt(rgba, sz, sz, cx, cy, apron_m * px_per_meter,
                              sub_x0, sub_z0, px_to_world, 88.0f);
            if (max_c < 3u) continue;

            for (const auto& a : arms) {
                const float ux = std::cos(a.angle);
                const float uy = std::sin(a.angle);
                const float hw_m = std::max(5.0f, a.width_m * 0.5f);
                const float s0 = (apron_m + 0.4f) * px_per_meter;
                const float s1 = (apron_m + 4.4f) * px_per_meter;
                const float hpx = hw_m * px_per_meter;
                // Emerald-green Taipei crosswalk band
                draw_oriented_rect_aa(rgba, sz, sz, cx, cy, ux, uy,
                                      s0, s1, -hpx + 0.35f * px_per_meter, hpx - 0.35f * px_per_meter,
                                      38.0f, 122.0f, 68.0f, 0.94f);
                // Crisp white zebra stripes
                const int n_bars = std::clamp(static_cast<int>((hw_m * 2.0f) / 1.35f), 4, 12);
                const float bar_hw = 0.28f * px_per_meter;
                for (int bi = 0; bi < n_bars; ++bi) {
                    const float ft = -0.82f + 1.64f * ((static_cast<float>(bi) + 0.5f) / static_cast<float>(n_bars));
                    const float tc = ft * hpx;
                    draw_oriented_rect_aa(rgba, sz, sz, cx, cy, ux, uy,
                                          s0 + 0.30f * px_per_meter, s1 - 0.30f * px_per_meter,
                                          tc - bar_hw, tc + bar_hw,
                                          234.0f, 234.0f, 228.0f, 0.96f);
                }
                // Solid white stop bar (right-hand approaching lanes in Taiwan = -r side)
                const float st0 = (apron_m + 5.8f) * px_per_meter;
                const float st1 = (apron_m + 6.3f) * px_per_meter;
                const float t_st_end = a.oneway ? (hpx - 0.4f * px_per_meter) : (-0.3f * px_per_meter);
                draw_oriented_rect_aa(rgba, sz, sz, cx, cy, ux, uy,
                                      st0, st1, -hpx + 0.4f * px_per_meter, t_st_end,
                                      234.0f, 234.0f, 228.0f, 0.95f);
                // Yellow tactile warning strips on flanking sidewalks
                for (const float side : {-1.0f, 1.0f}) {
                    const float tw0 = side * (hw_m + 0.55f) * px_per_meter;
                    const float tw1 = side * (hw_m + 1.15f) * px_per_meter;
                    draw_oriented_rect_aa(rgba, sz, sz, cx, cy, ux, uy,
                                          s0 + 0.4f * px_per_meter, s1 - 0.4f * px_per_meter,
                                          std::min(tw0, tw1), std::max(tw0, tw1),
                                          232.0f, 198.0f, 44.0f, 0.92f);
                }
            }
        }
    }

    // Layer 3E: Dedicated real OSM bikeways (hw_class == 8) drawn cleanly after intersections
    //   flags == 0: riverside/park dark charcoal asphalt + light edge + white edges + yellow dashed center
    //   flags & 8 : urban street matte brick-terracotta + white edges + white dashed center
    if (px_per_meter >= 0.5f) {
        for (const auto& rd : roads) {
            if (rd.hw_class != 8u) continue;
            if (static_cast<uint64_t>(rd.pt_offset) + rd.pt_count > hdr.total_points || rd.pt_count < 2u) continue;
            const float half_w_m = std::clamp(rd.width_m * 0.5f, 1.5f, 2.4f);
            const float pad_w = (half_w_m + 1.0f) * 0.01f;
            const float half_px = std::max(0.50f, half_w_m * px_per_meter);
            const float edge_px = half_px + std::max(0.35f, 0.35f * px_per_meter);
            for (uint16_t i = 0u; i + 1u < rd.pt_count; ++i) {
                const auto [ax, az] = get_world(rd.pt_offset + i);
                const auto [bx, bz] = get_world(rd.pt_offset + i + 1u);
                if (!seg_in_view(ax, az, bx, bz, pad_w)) continue;
                const auto [x0, y0] = world_to_px(ax, az);
                const auto [x1, y1] = world_to_px(bx, bz);
                draw_capsule_aa(rgba, sz, sz, x0, y0, x1, y1, edge_px, 162.0f, 162.0f, 156.0f, 0.86f);
            }
        }
    }
    for (const auto& rd : roads) {
        if (rd.hw_class != 8u) continue;
        if (static_cast<uint64_t>(rd.pt_offset) + rd.pt_count > hdr.total_points || rd.pt_count < 2u) continue;
        const bool is_urban_red = (rd.flags & 8u) != 0u;
        const float cr = is_urban_red ? 138.0f : 78.0f;
        const float cg = is_urban_red ? 66.0f : 82.0f;
        const float cb = is_urban_red ? 56.0f : 86.0f;
        const float yr = is_urban_red ? 232.0f : 228.0f;
        const float yg = is_urban_red ? 232.0f : 184.0f;
        const float yb = is_urban_red ? 226.0f : 52.0f;
        const float half_w_m = std::clamp(rd.width_m * 0.5f, 1.5f, 2.4f);
        const float pad_w = (half_w_m + 1.0f) * 0.01f;
        const float half_px = std::max(0.45f, half_w_m * px_per_meter);
        for (uint16_t i = 0u; i + 1u < rd.pt_count; ++i) {
            const auto [ax, az] = get_world(rd.pt_offset + i);
            const auto [bx, bz] = get_world(rd.pt_offset + i + 1u);
            if (!seg_in_view(ax, az, bx, bz, pad_w)) continue;
            const auto [x0, y0] = world_to_px(ax, az);
            const auto [x1, y1] = world_to_px(bx, bz);
            draw_capsule_aa(rgba, sz, sz, x0, y0, x1, y1, half_px, cr, cg, cb, 0.94f);
            if (half_px >= 1.5f) {
                const float dx = x1 - x0;
                const float dy = y1 - y0;
                const float len = std::hypot(dx, dy);
                if (len >= 0.5f) {
                    const float nx = -dy / len;
                    const float ny = dx / len;
                    const float line_hw = std::max(0.35f, 0.055f * px_per_meter);
                    const float edge_off = std::max(0.8f, (half_w_m - 0.08f) * px_per_meter);
                    for (const float side : {-1.0f, 1.0f}) {
                        const float ox = nx * edge_off * side;
                        const float oy = ny * edge_off * side;
                        draw_capsule_aa(rgba, sz, sz, x0 + ox, y0 + oy, x1 + ox, y1 + oy,
                                        line_hw, 232.0f, 232.0f, 226.0f, 0.92f);
                    }
                    draw_dashed_line(rgba, sz, sz, x0, y0, x1, y1,
                                     std::max(1.5f, 2.0f * px_per_meter),
                                     std::max(2.0f, 3.0f * px_per_meter),
                                     line_hw, yr, yg, yb, 0.92f);
                }
            }
        }
    }

    return img;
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

} // namespace rt
