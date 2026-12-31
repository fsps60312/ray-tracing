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
#include <thread>
#include <vector>

namespace rt {
namespace {

constexpr uint32_t kRtgVersion = 1u;
constexpr uint32_t kRtgFlagZlib = 1u;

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
                const float cx = x0 + t * dx;
                const float cy = y0 + t * dy;
                d = std::hypot(fx - cx, fy - cy);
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

} // namespace

std::optional<ImageRgba8> rasterize_rtg_bytes(std::span<const uint8_t> bytes,
                                              int resolution,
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

    // Pass 1: Multi-threaded DEM + slope + NW hillshade + forest canopy shading
    const int dnx = static_cast<int>(hdr.dem_nx);
    const int dnz = static_cast<int>(hdr.dem_nz);
    const float span_x = hdr.x1 - hdr.x0;
    const float span_z = hdr.z1 - hdr.z0;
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
            const float fz = (static_cast<float>(py) + 0.5f) * inv_sz;
            const float z = hdr.z0 + fz * span_z;
            const size_t row_off = static_cast<size_t>(py) * static_cast<size_t>(sz) * 4u;
            for (int px = 0; px < sz; ++px) {
                const float fx = (static_cast<float>(px) + 0.5f) * inv_sz;
                const float x = hdr.x0 + fx * span_x;
                const float h_m = sample_h_m(fx, fz);

                const float hx = sample_h_m(fx + eps, fz) - sample_h_m(fx - eps, fz);
                const float hz = sample_h_m(fx, fz + eps) - sample_h_m(fx, fz - eps);
                const float slope = std::hypot(hx, hz) * 0.01f;
                const float nx = -hx * 0.015f;
                const float ny = 1.0f;
                const float nz = -hz * 0.015f;
                const float inv_nl = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
                const float shade = 0.80f + 0.28f * std::max(0.0f, (nx * -0.5f + ny * 0.72f + nz * 0.48f) * inv_nl);

                // Subtle urban block variation inside basin
                const float bx = x * 2.1f - std::floor(x * 2.1f);
                const float bz = z * 2.1f - std::floor(z * 2.1f);
                const bool micro = (std::fabs(bx - 0.5f) > 0.44f) || (std::fabs(bz - 0.5f) > 0.44f);
                RgbF col = micro ? kUrbanAlt : kUrban;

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

    const float q_to_px = static_cast<float>(sz) / 65535.0f;
    const float px_per_meter = static_cast<float>(sz) / (span_x * 100.0f);

    auto get_px = [&](uint32_t idx) noexcept -> std::pair<float, float> {
        return {
            static_cast<float>(pts_q[static_cast<size_t>(idx) * 2u + 0u]) * q_to_px,
            static_cast<float>(pts_q[static_cast<size_t>(idx) * 2u + 1u]) * q_to_px,
        };
    };

    // Pass 2a: Riverside park strips, terracotta bike paths (河濱自行車道), & concrete floodwalls (堤防)
    const float w_to_px = static_cast<float>(sz) / span_x;
    for (const auto& rv : rivers) {
        if (static_cast<uint64_t>(rv.pt_offset) + rv.pt_count > hdr.total_points || rv.pt_count < 2u) continue;
        const float half_px = (rv.half_width + 1.45f) * w_to_px;
        for (uint32_t i = 0u; i + 1u < rv.pt_count; ++i) {
            const auto [x0, y0] = get_px(rv.pt_offset + i);
            const auto [x1, y1] = get_px(rv.pt_offset + i + 1u);
            draw_capsule_aa(rgba, sz, sz, x0, y0, x1, y1, half_px, 72.0f, 108.0f, 62.0f, 0.90f);
        }
        const float bike_off_px = (rv.half_width + 0.48f) * w_to_px;
        const float wall_off_px = (rv.half_width + 1.32f) * w_to_px;
        const float bike_hw = std::max(0.85f, 0.07f * w_to_px);
        const float wall_hw = std::max(1.1f, 0.11f * w_to_px);
        for (uint32_t i = 0u; i + 1u < rv.pt_count; ++i) {
            const auto [x0, y0] = get_px(rv.pt_offset + i);
            const auto [x1, y1] = get_px(rv.pt_offset + i + 1u);
            const float dx = x1 - x0;
            const float dy = y1 - y0;
            const float len = std::hypot(dx, dy);
            if (len < 1e-3f) continue;
            const float nx = -dy / len;
            const float ny = dx / len;
            for (const float side : {-1.0f, 1.0f}) {
                const float bx = nx * bike_off_px * side;
                const float by = ny * bike_off_px * side;
                draw_capsule_aa(rgba, sz, sz, x0 + bx, y0 + by, x1 + bx, y1 + by,
                                bike_hw, 164.0f, 78.0f, 68.0f, 0.88f);
                const float wx = nx * wall_off_px * side;
                const float wy = ny * wall_off_px * side;
                draw_capsule_aa(rgba, sz, sz, x0 + wx, y0 + wy, x1 + wx, y1 + wy,
                                wall_hw, 172.0f, 170.0f, 164.0f, 0.92f);
            }
        }
    }

    // Pass 2b: Scanline-fill OSM park polygons
    std::vector<float> xs;
    for (const auto& pk : parks) {
        if (static_cast<uint64_t>(pk.pt_offset) + pk.pt_count > hdr.total_points || pk.pt_count < 3u) continue;
        float min_y = static_cast<float>(sz);
        float max_y = 0.0f;
        for (uint32_t i = 0u; i < pk.pt_count; ++i) {
            const float py = get_px(pk.pt_offset + i).second;
            min_y = std::min(min_y, py);
            max_y = std::max(max_y, py);
        }
        const int y0i = std::max(0, static_cast<int>(std::floor(min_y)));
        const int y1i = std::min(sz - 1, static_cast<int>(std::ceil(max_y)));
        for (int py = y0i; py <= y1i; ++py) {
            const float yf = static_cast<float>(py) + 0.5f;
            xs.clear();
            for (uint32_t i = 0u; i < pk.pt_count; ++i) {
                const auto [ax, ay] = get_px(pk.pt_offset + i);
                const auto [bx, by] = get_px(pk.pt_offset + ((i + 1u) % pk.pt_count));
                if ((ay <= yf && yf < by) || (by <= yf && yf < ay)) {
                    xs.push_back(ax + (yf - ay) * (bx - ax) / (by - ay));
                }
            }
            std::sort(xs.begin(), xs.end());
            for (size_t k = 0u; k + 1u < xs.size(); k += 2u) {
                const int xa = std::max(0, static_cast<int>(std::ceil(xs[k])));
                const int xb = std::min(sz - 1, static_cast<int>(std::floor(xs[k + 1u])));
                for (int px = xa; px <= xb; ++px) {
                    blend_px(rgba, sz, sz, px, py, 68.0f, 118.0f, 60.0f, 0.84f);
                }
            }
        }
    }

    // Pass 3: Detailed layered OSM roads (0=alley -> 6=motorway -> 7=runway)
    static constexpr std::array<RgbF, 8> kRoadRgb = {{
        {130.0f, 128.0f, 124.0f}, // 0 living/alley
        {120.0f, 119.0f, 116.0f}, // 1 residential/unclassified
        {108.0f, 108.0f, 108.0f}, // 2 tertiary
        {96.0f, 97.0f, 100.0f},   // 3 secondary
        {86.0f, 88.0f, 92.0f},    // 4 primary
        {80.0f, 82.0f, 86.0f},    // 5 trunk
        {88.0f, 86.0f, 82.0f},    // 6 motorway
        {78.0f, 80.0f, 84.0f},    // 7 airport runway
    }};

    for (uint8_t cls = 0u; cls <= 7u; ++cls) {
        const RgbF base_col = kRoadRgb[cls];
        // Sub-pass A: light curb/sidewalk or bridge guardrail casing
        if (cls >= 2u && cls <= 6u) {
            for (const auto& rd : roads) {
                if (rd.hw_class != cls) continue;
                if (static_cast<uint64_t>(rd.pt_offset) + rd.pt_count > hdr.total_points || rd.pt_count < 2u) continue;
                const float half_px = std::max(0.55f, rd.width_m * 0.5f * px_per_meter);
                if (half_px < 1.15f) continue;
                const bool is_bridge = (rd.flags & 1u) != 0u;
                const float cr = is_bridge ? 186.0f : 172.0f;
                const float cg = is_bridge ? 184.0f : 170.0f;
                const float cb = is_bridge ? 178.0f : 164.0f;
                const float case_hw = half_px + (is_bridge ? 0.85f : 0.65f);
                for (uint16_t i = 0u; i + 1u < rd.pt_count; ++i) {
                    const auto [x0, y0] = get_px(rd.pt_offset + i);
                    const auto [x1, y1] = get_px(rd.pt_offset + i + 1u);
                    draw_capsule_aa(rgba, sz, sz, x0, y0, x1, y1, case_hw, cr, cg, cb, 0.88f);
                }
            }
        }

        // Sub-pass B: asphalt surface
        for (const auto& rd : roads) {
            if (rd.hw_class != cls) continue;
            if (static_cast<uint64_t>(rd.pt_offset) + rd.pt_count > hdr.total_points || rd.pt_count < 2u) continue;
            const float min_hw = (cls <= 1u) ? 0.38f : 0.55f;
            const float half_px = std::max(min_hw, rd.width_m * 0.5f * px_per_meter);
            const float alpha = (cls <= 1u) ? 0.72f : 0.96f;
            for (uint16_t i = 0u; i + 1u < rd.pt_count; ++i) {
                const auto [x0, y0] = get_px(rd.pt_offset + i);
                const auto [x1, y1] = get_px(rd.pt_offset + i + 1u);
                draw_capsule_aa(rgba, sz, sz, x0, y0, x1, y1, half_px,
                                base_col.r, base_col.g, base_col.b, alpha);
            }
        }

        // Sub-pass C: tree-lined boulevard medians & dashed centerlines / runway markings
        if (cls >= 3u) {
            for (const auto& rd : roads) {
                if (rd.hw_class != cls) continue;
                if (static_cast<uint64_t>(rd.pt_offset) + rd.pt_count > hdr.total_points || rd.pt_count < 2u) continue;
                const float half_px = std::max(0.55f, rd.width_m * 0.5f * px_per_meter);
                const bool has_median = (rd.flags & 4u) != 0u;
                for (uint16_t i = 0u; i + 1u < rd.pt_count; ++i) {
                    const auto [x0, y0] = get_px(rd.pt_offset + i);
                    const auto [x1, y1] = get_px(rd.pt_offset + i + 1u);
                    if (cls == 7u) {
                        draw_dashed_line(rgba, sz, sz, x0, y0, x1, y1,
                                         std::max(4.0f, 16.0f * px_per_meter),
                                         std::max(3.0f, 14.0f * px_per_meter),
                                         std::max(0.55f, 0.9f * px_per_meter),
                                         236.0f, 236.0f, 230.0f, 0.95f);
                    } else if (has_median && half_px >= 2.2f) {
                        draw_capsule_aa(rgba, sz, sz, x0, y0, x1, y1,
                                        std::max(0.65f, half_px * 0.16f),
                                        76.0f, 126.0f, 66.0f, 0.92f);
                    } else if (half_px >= 1.6f) {
                        const bool yellow = (cls >= 4u && (rd.flags & 2u) == 0u);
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

    return img;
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
