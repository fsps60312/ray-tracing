#include "io/proc_mesh.h"
#include "io/deflate.h"
#include "io/ground_gen.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#ifndef __wasm__
#include <thread>
#endif

namespace rt {
namespace {

constexpr float kUvMin = 0.008f;
constexpr float kUvMax = 0.992f;
constexpr float kPi = 3.14159265358979323846f;

void emit_tri(std::vector<GpuTriangle>& out,
              int mat_idx,
              const Vec3& p0,
              const Vec3& p1,
              const Vec3& p2,
              const Vec2& uv0,
              const Vec2& uv1,
              const Vec2& uv2) {
    const Vec3 e1 = p1 - p0;
    const Vec3 e2 = p2 - p0;
    const Vec3 c = cross(e1, e2);
    const float len = length(c);
    if (len < 1e-10f) return;
    const Vec3 n = c * (1.0f / len);
    out.push_back(GpuTriangle{
        .v0_u0 = Vec4(p0, uv0.x),
        .e1_v0 = Vec4(e1, uv0.y),
        .e2_u1 = Vec4(e2, uv1.x),
        .n0_v1 = Vec4(n, uv1.y),
        .n1_u2 = Vec4(n, uv2.x),
        .n2_v2 = Vec4(n, uv2.y),
        .mat_pad = Vec4(static_cast<float>(mat_idx), 0.0f, 0.0f, 0.0f),
    });
}

// Emits a quad with true geometric outward normal derived from (p1-p0) x (p2-p0).
void emit_quad(std::vector<GpuTriangle>& out,
               int mat_idx,
               const Vec3& p0,
               const Vec3& p1,
               const Vec3& p2,
               const Vec3& p3,
               const Vec2& uv0,
               const Vec2& uv1,
               const Vec2& uv2,
               const Vec2& uv3) {
    emit_tri(out, mat_idx, p0, p1, p2, uv0, uv1, uv2);
    emit_tri(out, mat_idx, p0, p2, p3, uv0, uv2, uv3);
}

// Emits a ribbon strip between left/right point arrays at matching segment indices.
void emit_ribbon(std::vector<GpuTriangle>& out,
                 int mat_idx,
                 const std::vector<Vec3>& left_pts,
                 const std::vector<Vec3>& right_pts,
                 const std::vector<float>& s_cum,
                 float u0,
                 float u1,
                 float v_scale,
                 bool flip_winding = false) {
    const size_t n = left_pts.size();
    for (size_t i = 0u; i + 1u < n; ++i) {
        const float v0 = s_cum[i] * v_scale;
        const float v1 = s_cum[i + 1u] * v_scale;
        if (!flip_winding) {
            emit_quad(out, mat_idx,
                      left_pts[i], right_pts[i], right_pts[i + 1u], left_pts[i + 1u],
                      {u0, v0}, {u1, v0}, {u1, v1}, {u0, v1});
        } else {
            emit_quad(out, mat_idx,
                      right_pts[i], left_pts[i], left_pts[i + 1u], right_pts[i + 1u],
                      {u1, v0}, {u0, v0}, {u0, v1}, {u1, v1});
        }
    }
}

// Emits a thick rectangular strip extruded along a polyline between lateral offsets [off_l, off_r]
// and vertical heights [y_bot, y_top] relative to each centerline point.
void emit_curb_strip(std::vector<GpuTriangle>& out,
                     int mat_idx,
                     const std::vector<Vec3>& pts,
                     const std::vector<Vec2>& miter_xz,
                     const std::vector<float>& s_cum,
                     float off_l,
                     float off_r,
                     float y_bot,
                     float y_top,
                     float v_scale,
                     bool cap_ends = true) {
    const size_t n = pts.size();
    std::vector<Vec3> lb(n), rb(n), lt(n), rt(n);
    for (size_t i = 0u; i < n; ++i) {
        const Vec3& p = pts[i];
        const Vec2& m = miter_xz[i];
        lb[i] = {p.x + m.x * off_l, p.y + y_bot, p.z + m.y * off_l};
        rb[i] = {p.x + m.x * off_r, p.y + y_bot, p.z + m.y * off_r};
        lt[i] = {p.x + m.x * off_l, p.y + y_top, p.z + m.y * off_l};
        rt[i] = {p.x + m.x * off_r, p.y + y_top, p.z + m.y * off_r};
    }
    const float us = std::max(0.15f, std::fabs(off_r - off_l) * 20.0f);
    // Top face (+Y), left outer wall (-right), right outer wall (+right)
    emit_ribbon(out, mat_idx, lt, rt, s_cum, 0.0f, us, v_scale, false);
    emit_ribbon(out, mat_idx, lb, lt, s_cum, 0.0f, 1.0f, v_scale, false);
    emit_ribbon(out, mat_idx, rt, rb, s_cum, 0.0f, 1.0f, v_scale, false);
    if (cap_ends && n >= 2u) {
        emit_quad(out, mat_idx, rb[0], lb[0], lt[0], rt[0], {0.0f, 0.0f}, {us, 0.0f}, {us, 1.0f}, {0.0f, 1.0f});
        const size_t e = n - 1u;
        emit_quad(out, mat_idx, lb[e], rb[e], rt[e], lt[e], {0.0f, 0.0f}, {us, 0.0f}, {us, 1.0f}, {0.0f, 1.0f});
    }
}

void compute_miter_and_s(const std::vector<Vec3>& pts,
                         std::vector<Vec2>& out_miter_xz,
                         std::vector<float>& out_s_cum) {
    const size_t n = pts.size();
    out_miter_xz.assign(n, {1.0f, 0.0f});
    out_s_cum.assign(n, 0.0f);
    for (size_t i = 0u; i + 1u < n; ++i) {
        const float dx = pts[i + 1u].x - pts[i].x;
        const float dz = pts[i + 1u].z - pts[i].z;
        out_s_cum[i + 1u] = out_s_cum[i] + std::sqrt(dx * dx + dz * dz);
    }

    auto seg_right = [&](size_t i) -> Vec2 {
        const float dx = pts[i + 1u].x - pts[i].x;
        const float dz = pts[i + 1u].z - pts[i].z;
        const float l = std::sqrt(dx * dx + dz * dz);
        if (l < 1e-6f) return {1.0f, 0.0f};
        // Facing forward (dx, dz) in +Y-up XZ: right-hand normal is (-dz, dx)
        return {-dz / l, dx / l};
    };

    for (size_t i = 0u; i < n; ++i) {
        if (i == 0u) {
            out_miter_xz[i] = seg_right(0u);
        } else if (i + 1u == n) {
            out_miter_xz[i] = seg_right(n - 2u);
        } else {
            const Vec2 n0 = seg_right(i - 1u);
            const Vec2 n1 = seg_right(i);
            const float bx = n0.x + n1.x;
            const float bz = n0.y + n1.y;
            const float bl = std::sqrt(bx * bx + bz * bz);
            if (bl < 1e-4f) {
                out_miter_xz[i] = n1;
            } else {
                const float mx = bx / bl;
                const float mz = bz / bl;
                const float denom = std::max(0.55f, mx * n1.x + mz * n1.y);
                const float scale = std::min(1.8f, 1.0f / denom);
                out_miter_xz[i] = {mx * scale, mz * scale};
            }
        }
    }
}

void emit_box_local(std::vector<GpuTriangle>& out,
                    int mat_idx,
                    float x0, float x1,
                    float y0, float y1,
                    float z0, float z1) {
    const float u = std::max(0.25f, (x1 - x0) * 18.0f);
    const float w = std::max(0.25f, (z1 - z0) * 18.0f);
    const float v = std::max(0.25f, (y1 - y0) * 18.0f);
    // +Z, -Z, +X, -X, +Y, -Y (CCW outward)
    emit_quad(out, mat_idx, {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}, {0, 0}, {u, 0}, {u, v}, {0, v});
    emit_quad(out, mat_idx, {x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}, {0, 0}, {u, 0}, {u, v}, {0, v});
    emit_quad(out, mat_idx, {x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {0, 0}, {w, 0}, {w, v}, {0, v});
    emit_quad(out, mat_idx, {x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}, {0, 0}, {w, 0}, {w, v}, {0, v});
    emit_quad(out, mat_idx, {x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0}, {0, 0}, {u, 0}, {u, w}, {0, w});
    emit_quad(out, mat_idx, {x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}, {0, 0}, {u, 0}, {u, w}, {0, w});
}

void emit_prism_local(std::vector<GpuTriangle>& out,
                      int mat_idx,
                      float cx, float cz,
                      float y0, float y1,
                      float r0, float r1,
                      int segs,
                      bool cap_top,
                      bool cap_bot) {
    const float v_s = std::max(0.25f, (y1 - y0) * 18.0f);
    for (int i = 0; i < segs; ++i) {
        const float a0 = (2.0f * kPi * static_cast<float>(i)) / static_cast<float>(segs);
        const float a1 = (2.0f * kPi * static_cast<float>(i + 1)) / static_cast<float>(segs);
        const float c0 = std::cos(a0), s0 = std::sin(a0);
        const float c1 = std::cos(a1), s1 = std::sin(a1);
        const Vec3 p0{cx + r0 * c0, y0, cz + r0 * s0};
        const Vec3 p1{cx + r0 * c1, y0, cz + r0 * s1};
        const Vec3 p2{cx + r1 * c1, y1, cz + r1 * s1};
        const Vec3 p3{cx + r1 * c0, y1, cz + r1 * s0};
        // Outward side normal: note CCW in +Y-up XZ uses (p0, p3, p2, p1)
        emit_quad(out, mat_idx, p1, p0, p3, p2, {0, 0}, {1, 0}, {1, v_s}, {0, v_s});
        if (cap_top) {
            emit_tri(out, mat_idx, {cx, y1, cz}, p2, p3, {0.5f, 0.5f}, {0.5f + 0.5f * c1, 0.5f + 0.5f * s1}, {0.5f + 0.5f * c0, 0.5f + 0.5f * s0});
        }
        if (cap_bot) {
            emit_tri(out, mat_idx, {cx, y0, cz}, p0, p1, {0.5f, 0.5f}, {0.5f + 0.5f * c0, 0.5f + 0.5f * s0}, {0.5f + 0.5f * c1, 0.5f + 0.5f * s1});
        }
    }
}

void emit_chamfered_girder(std::vector<GpuTriangle>& out,
                           int mat_side,
                           const std::vector<Vec3>& pts,
                           const std::vector<Vec2>& miter,
                           const std::vector<float>& s_cum,
                           float hw,
                           float depth,
                           float bottom_inset) {
    const size_t n = pts.size();
    const float hwb = std::max(0.008f, hw * (1.0f - bottom_inset));
    std::vector<Vec3> lt(n), rt(n), lb(n), rb(n);
    for (size_t i = 0u; i < n; ++i) {
        const Vec3& p = pts[i];
        const Vec2& m = miter[i];
        lt[i] = {p.x - m.x * hw, p.y, p.z - m.y * hw};
        rt[i] = {p.x + m.x * hw, p.y, p.z + m.y * hw};
        lb[i] = {p.x - m.x * hwb, p.y - depth, p.z - m.y * hwb};
        rb[i] = {p.x + m.x * hwb, p.y - depth, p.z + m.y * hwb};
    }
    // Left chamfered web, right chamfered web, bottom soffit
    emit_ribbon(out, mat_side, lb, lt, s_cum, 0.0f, 1.0f, 4.0f, false);
    emit_ribbon(out, mat_side, rt, rb, s_cum, 0.0f, 1.0f, 4.0f, false);
    emit_ribbon(out, mat_side, lb, rb, s_cum, 0.0f, 1.0f, 3.0f, true);
    if (n >= 2u) {
        emit_quad(out, mat_side, rb[0], lb[0], lt[0], rt[0], {0, 0}, {1, 0}, {1, 1}, {0, 1});
        const size_t e = n - 1u;
        emit_quad(out, mat_side, lb[e], rb[e], rt[e], lt[e], {0, 0}, {1, 0}, {1, 1}, {0, 1});
    }
}

void emit_dual_wall_panels(std::vector<GpuTriangle>& out,
                           int mat_panel,
                           const std::vector<Vec3>& pts,
                           const std::vector<Vec2>& miter,
                           const std::vector<float>& s_cum,
                           float off,
                           float thick,
                           float y_bot,
                           float y_top) {
    emit_curb_strip(out, mat_panel, pts, miter, s_cum, -off, -off + thick, y_bot, y_top, 8.0f, true);
    emit_curb_strip(out, mat_panel, pts, miter, s_cum, off - thick, off, y_bot, y_top, 8.0f, true);
}

// Lightweight double-sided vertical panel sheet (4 tris/seg instead of 12 for thin glass/acoustic walls).
void emit_double_panel(std::vector<GpuTriangle>& out,
                       int mat_panel,
                       const std::vector<Vec3>& pts,
                       const std::vector<Vec2>& miter,
                       const std::vector<float>& s_cum,
                       float off,
                       float y_bot,
                       float y_top,
                       float v_scale) {
    const size_t n = pts.size();
    std::vector<Vec3> b(n), t(n);
    for (size_t i = 0u; i < n; ++i) {
        b[i] = {pts[i].x + miter[i].x * off, pts[i].y + y_bot, pts[i].z + miter[i].y * off};
        t[i] = {pts[i].x + miter[i].x * off, pts[i].y + y_top, pts[i].z + miter[i].y * off};
    }
    for (size_t i = 0u; i + 1u < n; ++i) {
        const float u0 = s_cum[i] * v_scale;
        const float u1 = s_cum[i + 1u] * v_scale;
        emit_quad(out, mat_panel, b[i], b[i + 1u], t[i + 1u], t[i],
                  {u0, kUvMin}, {u1, kUvMin}, {u1, kUvMax}, {u0, kUvMax});
        emit_quad(out, mat_panel, b[i + 1u], b[i], t[i], t[i + 1u],
                  {u1, kUvMin}, {u0, kUvMin}, {u0, kUvMax}, {u1, kUvMax});
    }
}

// Lightweight flat ribbon strip (2 tris/seg for thin running rails / handrail caps).
void emit_flat_strip(std::vector<GpuTriangle>& out,
                     int mat_idx,
                     const std::vector<Vec3>& pts,
                     const std::vector<Vec2>& miter,
                     const std::vector<float>& s_cum,
                     float off_l,
                     float off_r,
                     float y_off,
                     float v_scale) {
    const size_t n = pts.size();
    std::vector<Vec3> l(n), r(n);
    for (size_t i = 0u; i < n; ++i) {
        l[i] = {pts[i].x + miter[i].x * off_l, pts[i].y + y_off, pts[i].z + miter[i].y * off_l};
        r[i] = {pts[i].x + miter[i].x * off_r, pts[i].y + y_off, pts[i].z + miter[i].y * off_r};
    }
    emit_ribbon(out, mat_idx, l, r, s_cum, 0.0f, 1.0f, v_scale, false);
}

void emit_portal_ribs(std::vector<GpuTriangle>& out,
                      int mat_rail,
                      const std::vector<Vec3>& pts,
                      const std::vector<Vec2>& miter,
                      const std::vector<float>& s_cum,
                      float hw,
                      float y_top,
                      float spacing) {
    if (pts.size() < 2u || s_cum.back() < 0.01f) return;
    const float rib_hw = 0.0014f;
    const float rib_hd = 0.0014f;
    auto emit_rib_at = [&](const Vec3& p, const Vec2& m) {
        const float ml = std::sqrt(m.x * m.x + m.y * m.y);
        const float rx = (ml > 1e-5f) ? m.x / ml : 1.0f;
        const float rz = (ml > 1e-5f) ? m.y / ml : 0.0f;
        const float fx = -rz, fz = rx; // tangent perpendicular to right normal
        const float x_span = hw + 0.0015f;
        // Build vertical left/right posts + overhead lintel aligned with deck
        auto post = [&](float sx) {
            const float cx = p.x + rx * sx;
            const float cz = p.z + rz * sx;
            const Vec3 b0{cx - rx * rib_hw - fx * rib_hd, p.y, cz - rz * rib_hw - fz * rib_hd};
            const Vec3 b1{cx + rx * rib_hw - fx * rib_hd, p.y, cz + rz * rib_hw - fz * rib_hd};
            const Vec3 b2{cx + rx * rib_hw + fx * rib_hd, p.y, cz + rz * rib_hw + fz * rib_hd};
            const Vec3 b3{cx - rx * rib_hw + fx * rib_hd, p.y, cz - rz * rib_hw + fz * rib_hd};
            const Vec3 t0{b0.x, p.y + y_top, b0.z};
            const Vec3 t1{b1.x, p.y + y_top, b1.z};
            const Vec3 t2{b2.x, p.y + y_top, b2.z};
            const Vec3 t3{b3.x, p.y + y_top, b3.z};
            emit_quad(out, mat_rail, b0, b1, t1, t0, {0, 0}, {1, 0}, {1, 1}, {0, 1});
            emit_quad(out, mat_rail, b1, b2, t2, t1, {0, 0}, {1, 0}, {1, 1}, {0, 1});
            emit_quad(out, mat_rail, b2, b3, t3, t2, {0, 0}, {1, 0}, {1, 1}, {0, 1});
            emit_quad(out, mat_rail, b3, b0, t0, t3, {0, 0}, {1, 0}, {1, 1}, {0, 1});
        };
        post(-x_span);
        post(x_span);
    };

    float next_s = 0.0f;
    for (size_t i = 0u; i + 1u < pts.size(); ++i) {
        const float s0 = s_cum[i], s1 = s_cum[i + 1u];
        if (s1 <= s0 + 1e-5f) continue;
        while (next_s <= s1) {
            const float t = (next_s - s0) / (s1 - s0);
            const Vec3 p = lerp(pts[i], pts[i + 1u], t);
            const Vec2 m{
                miter[i].x + (miter[i + 1u].x - miter[i].x) * t,
                miter[i].y + (miter[i + 1u].y - miter[i].y) * t,
            };
            emit_rib_at(p, m);
            next_s += spacing;
        }
    }
}

} // namespace

// Adaptive centripetal Catmull-Rom (alpha = 0.5) polyline smoother.
// Straight segments (turn < 1.5 deg) emit 0 extra vertices; sharp corners (> 72 deg) stay crisp.
std::vector<Vec3> subdivide_smooth_polyline(const std::vector<Vec3>& in_pts,
                                            float target_deg,
                                            int max_subdiv) {
    std::vector<Vec3> pts;
    pts.reserve(in_pts.size());
    for (const Vec3& p : in_pts) {
        if (pts.empty()) {
            pts.push_back(p);
        } else {
            const Vec3 d = p - pts.back();
            if (d.x * d.x + d.y * d.y + d.z * d.z >= 1e-6f) {
                pts.push_back(p);
            }
        }
    }
    const size_t n = pts.size();
    if (n < 3u || max_subdiv <= 1 || target_deg <= 0.1f) {
        return pts;
    }

    std::vector<float> bend_deg(n, 0.0f);
    std::vector<uint8_t> is_break(n, 0u);
    if (!is_break.empty()) {
        is_break.front() = 1u;
        is_break.back() = 1u;
    }
    for (size_t i = 1u; i + 1u < n; ++i) {
        const float dx0 = pts[i].x - pts[i - 1u].x;
        const float dz0 = pts[i].z - pts[i - 1u].z;
        const float l0 = std::hypot(dx0, dz0);
        const float dx1 = pts[i + 1u].x - pts[i].x;
        const float dz1 = pts[i + 1u].z - pts[i].z;
        const float l1 = std::hypot(dx1, dz1);
        if (l0 < 1e-5f || l1 < 1e-5f) {
            is_break[i] = 1u;
            continue;
        }
        const float c = clampf((dx0 * dx1 + dz0 * dz1) / (l0 * l1), -1.0f, 1.0f);
        if (c < 0.31f) { // > ~72 deg corner stays sharp
            is_break[i] = 1u;
            bend_deg[i] = 0.0f;
        } else {
            bend_deg[i] = std::acos(c) * (180.0f / 3.14159265358979323846f);
        }
    }

    auto eval_centripetal = [](const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& p3,
                               float t0, float t1, float t2, float t3, float t) -> Vec3 {
        auto lerpv = [](const Vec3& a, const Vec3& b, float ta, float tb, float tv) -> Vec3 {
            const float denom = tb - ta;
            if (denom < 1e-6f) return a;
            const float u = (tv - ta) / denom;
            return {a.x + (b.x - a.x) * u, a.y + (b.y - a.y) * u, a.z + (b.z - a.z) * u};
        };
        const Vec3 a1 = lerpv(p0, p1, t0, t1, t);
        const Vec3 a2 = lerpv(p1, p2, t1, t2, t);
        const Vec3 a3 = lerpv(p2, p3, t2, t3, t);
        const Vec3 b1 = lerpv(a1, a2, t0, t2, t);
        const Vec3 b2 = lerpv(a2, a3, t1, t3, t);
        return lerpv(b1, b2, t1, t2, t);
    };

    std::vector<Vec3> out;
    out.reserve(n * 2u);
    out.push_back(pts[0]);
    for (size_t i = 0u; i + 1u < n; ++i) {
        const float turn_a = is_break[i] ? 0.0f : bend_deg[i];
        const float turn_b = is_break[i + 1u] ? 0.0f : bend_deg[i + 1u];
        const float seg_turn = std::max(turn_a, turn_b);
        if (seg_turn < 1.5f) {
            out.push_back(pts[i + 1u]);
            continue;
        }
        const int steps = std::clamp(static_cast<int>(std::ceil(seg_turn / target_deg)), 2, max_subdiv);
        const Vec3& p1 = pts[i];
        const Vec3& p2 = pts[i + 1u];
        const bool mirror_prev = (i == 0u || is_break[i] != 0u);
        const bool mirror_next = (i + 2u >= n || is_break[i + 1u] != 0u);
        const Vec3 p0 = mirror_prev ? (p1 - (p2 - p1)) : pts[i - 1u];
        const Vec3 p3 = mirror_next ? (p2 + (p2 - p1)) : pts[i + 2u];
        const float d1 = std::max(1e-4f, std::hypot(p2.x - p1.x, p2.z - p1.z));
        const float d0 = mirror_prev ? d1 : std::max(1e-4f, std::hypot(p1.x - p0.x, p1.z - p0.z));
        const float d2 = mirror_next ? d1 : std::max(1e-4f, std::hypot(p3.x - p2.x, p3.z - p2.z));
        const float t0 = 0.0f;
        const float t1 = t0 + std::sqrt(d0);
        const float t2 = t1 + std::sqrt(d1);
        const float t3 = t2 + std::sqrt(d2);
        const float ymin = std::min(p1.y, p2.y) - 0.004f;
        const float ymax = std::max(p1.y, p2.y) + 0.004f;
        for (int k = 1; k < steps; ++k) {
            const float u = static_cast<float>(k) / static_cast<float>(steps);
            const float tv = t1 + (t2 - t1) * u;
            Vec3 q = eval_centripetal(p0, p1, p2, p3, t0, t1, t2, t3, tv);
            q.y = clampf(q.y, ymin, ymax);
            out.push_back(q);
        }
        out.push_back(p2);
    }
    return out;
}

void generate_proc_sweep(Scene& scene, const ProcSweepDesc& desc) {
    if (desc.pts.size() < 2u || desc.width <= 1e-4f) return;

    // Smooth curved corridors adaptively while leaving straight segments and sharp corners untouched
    const float smooth_deg = (desc.profile == ProcSweepDesc::Profile::Skybridge) ? 4.0f : 2.8f;
    const int smooth_max = (desc.profile == ProcSweepDesc::Profile::Skybridge) ? 6 : 10;
    const std::vector<Vec3> pts = subdivide_smooth_polyline(desc.pts, smooth_deg, smooth_max);
    if (pts.size() < 2u) return;

    std::vector<Vec2> miter;
    std::vector<float> s_cum;
    compute_miter_and_s(pts, miter, s_cum);
    if (s_cum.back() < 0.005f) return;

    auto& tris = scene.triangles;
    const size_t n = pts.size();
    const float hw = desc.width * 0.5f;

    if (desc.profile == ProcSweepDesc::Profile::BoxDeck) {
        std::vector<Vec3> lp(n), rp(n);
        for (size_t i = 0u; i < n; ++i) {
            lp[i] = {pts[i].x - miter[i].x * hw, pts[i].y, pts[i].z - miter[i].y * hw};
            rp[i] = {pts[i].x + miter[i].x * hw, pts[i].y, pts[i].z + miter[i].y * hw};
        }
        emit_ribbon(tris, desc.mat_top, lp, rp, s_cum, kUvMin, kUvMax, desc.uv_v, false);
        emit_chamfered_girder(tris, desc.mat_side, pts, miter, s_cum, hw, std::max(0.008f, desc.depth), 0.16f);

        const float pw = std::min(0.0038f, desc.width * 0.08f);
        // Highway Bridge Code & Urban Road Code: min 70 cm crash parapet (85–100 cm urban expressway)
        const float ph = std::max(0.0085f, desc.wall_h);
        emit_dual_wall_panels(tris, desc.mat_parapet, pts, miter, s_cum, hw + pw * 0.25f, pw, -0.002f, ph);

        if (desc.barrier_h > 0.001f) {
            const float cb = hw + pw * 0.25f;
            emit_double_panel(tris, desc.mat_glass, pts, miter, s_cum, -cb, ph, ph + desc.barrier_h, 22.0f);
            emit_double_panel(tris, desc.mat_glass, pts, miter, s_cum,  cb, ph, ph + desc.barrier_h, 22.0f);
            // Galvanized steel top coping rails framing acoustic sound barriers
            emit_flat_strip(tris, desc.mat_rail, pts, miter, s_cum, -cb - 0.0014f, -cb + 0.0014f, ph + desc.barrier_h, 8.0f);
            emit_flat_strip(tris, desc.mat_rail, pts, miter, s_cum,  cb - 0.0014f,  cb + 0.0014f, ph + desc.barrier_h, 8.0f);
        }
    } else if (desc.profile == ProcSweepDesc::Profile::UGuideway) {
        std::vector<Vec3> lp(n), rp(n);
        for (size_t i = 0u; i < n; ++i) {
            lp[i] = {pts[i].x - miter[i].x * hw, pts[i].y, pts[i].z - miter[i].y * hw};
            rp[i] = {pts[i].x + miter[i].x * hw, pts[i].y, pts[i].z + miter[i].y * hw};
        }
        // Concrete track bed top + chamfered box-girder underside
        emit_ribbon(tris, desc.mat_top, lp, rp, s_cum, 0.0f, 1.0f, 4.0f, false);
        emit_chamfered_girder(tris, desc.mat_side, pts, miter, s_cum, hw, std::max(0.012f, desc.depth), 0.18f);

        // Taipei Metro viaduct criteria: min 1.20 m acoustic U-trough sidewalls + metallic top coping strips
        const float ww = std::min(0.0046f, desc.width * 0.10f);
        const float wh = std::max(0.012f, desc.wall_h);
        emit_dual_wall_panels(tris, desc.mat_parapet, pts, miter, s_cum, hw, ww, -0.003f, wh);
        emit_flat_strip(tris, desc.mat_rail, pts, miter, s_cum, -hw - ww * 0.5f, -hw + ww * 0.5f, wh + 0.0004f, 6.0f);
        emit_flat_strip(tris, desc.mat_rail, pts, miter, s_cum,  hw - ww * 0.5f,  hw + ww * 0.5f, wh + 0.0004f, 6.0f);

        // Dual tracks (for >= 6.8 m viaducts) or single track steel running/guide rail ribbons
        const float rail_w = 0.0028f;
        const float rail_y = 0.0022f;
        if (desc.width >= 0.068f) {
            const float center_off = hw * 0.44f;
            const float gauge = std::min(0.010f, hw * 0.24f);
            for (float side : {-1.0f, 1.0f}) {
                const float tc = side * center_off;
                emit_flat_strip(tris, desc.mat_rail, pts, miter, s_cum, tc - gauge - rail_w * 0.5f, tc - gauge + rail_w * 0.5f, rail_y, 6.0f);
                emit_flat_strip(tris, desc.mat_rail, pts, miter, s_cum, tc + gauge - rail_w * 0.5f, tc + gauge + rail_w * 0.5f, rail_y, 6.0f);
            }
            // Central 0.90 m elevated emergency evacuation & maintenance walkway + safety rail strip
            emit_curb_strip(tris, desc.mat_parapet, pts, miter, s_cum, -0.0045f, 0.0045f, 0.0f, wh * 0.42f, 4.0f, false);
            emit_flat_strip(tris, desc.mat_rail, pts, miter, s_cum, -0.0010f, 0.0010f, wh * 0.42f + 0.0004f, 6.0f);
        } else {
            const float gauge = std::min(0.010f, hw * 0.35f);
            emit_flat_strip(tris, desc.mat_rail, pts, miter, s_cum, -gauge - rail_w * 0.5f, -gauge + rail_w * 0.5f, rail_y, 6.0f);
            emit_flat_strip(tris, desc.mat_rail, pts, miter, s_cum, gauge - rail_w * 0.5f, gauge + rail_w * 0.5f, rail_y, 6.0f);
        }
    } else if (desc.profile == ProcSweepDesc::Profile::Skybridge) {
        std::vector<Vec3> lp(n), rp(n);
        for (size_t i = 0u; i < n; ++i) {
            lp[i] = {pts[i].x - miter[i].x * hw, pts[i].y, pts[i].z - miter[i].y * hw};
            rp[i] = {pts[i].x + miter[i].x * hw, pts[i].y, pts[i].z + miter[i].y * hw};
        }
        emit_ribbon(tris, desc.mat_top, lp, rp, s_cum, 0.0f, std::max(1.0f, desc.width * 35.0f), 14.0f, false);
        emit_chamfered_girder(tris, desc.mat_side, pts, miter, s_cum, hw, std::max(0.0045f, desc.depth), 0.08f);
        // Urban Road Code: 12 cm deck-edge kickplate curbs (防護緣, >= 5 cm min)
        emit_curb_strip(tris, desc.mat_rail, pts, miter, s_cum, -hw, -hw + 0.0015f, 0.0f, 0.0012f, 6.0f, false);
        emit_curb_strip(tris, desc.mat_rail, pts, miter, s_cum,  hw - 0.0015f, hw, 0.0f, 0.0012f, 6.0f, false);

        if (desc.roof_h > 0.005f) {
            // Covered glass skywalk (e.g., Xinyi Skyway System): >= 2.40 m clear headroom (code min 2.1 m)
            const float rh = std::max(0.024f, desc.roof_h);
            emit_double_panel(tris, desc.mat_glass, pts, miter, s_cum, -hw, 0.0f, rh, 8.0f);
            emit_double_panel(tris, desc.mat_glass, pts, miter, s_cum, hw, 0.0f, rh, 8.0f);
            // Overhanging roof canopy slab
            const float rhw = hw + 0.004f;
            std::vector<Vec3> rlt(n), rrt(n), rlb(n), rrb(n);
            for (size_t i = 0u; i < n; ++i) {
                rlt[i] = {pts[i].x - miter[i].x * rhw, pts[i].y + rh + 0.0025f, pts[i].z - miter[i].y * rhw};
                rrt[i] = {pts[i].x + miter[i].x * rhw, pts[i].y + rh + 0.0025f, pts[i].z + miter[i].y * rhw};
                rlb[i] = {pts[i].x - miter[i].x * rhw, pts[i].y + rh, pts[i].z - miter[i].y * rhw};
                rrb[i] = {pts[i].x + miter[i].x * rhw, pts[i].y + rh, pts[i].z + miter[i].y * rhw};
            }
            emit_ribbon(tris, desc.mat_roof, rlt, rrt, s_cum, 0.0f, 1.0f, 6.0f, false);
            emit_ribbon(tris, desc.mat_side, rlb, rrb, s_cum, 0.0f, 1.0f, 6.0f, true);
            emit_ribbon(tris, desc.mat_rail, rlb, rlt, s_cum, 0.0f, 1.0f, 6.0f, false);
            emit_ribbon(tris, desc.mat_rail, rrt, rrb, s_cum, 0.0f, 1.0f, 6.0f, false);
            // End fascia caps
            emit_quad(tris, desc.mat_rail, rrb[0], rlb[0], rlt[0], rrt[0], {0, 0}, {1, 0}, {1, 1}, {0, 1});
            const size_t e = n - 1u;
            emit_quad(tris, desc.mat_rail, rlb[e], rrb[e], rrt[e], rlt[e], {0, 0}, {1, 0}, {1, 1}, {0, 1});
            // Steel portal frame ribs every ~6.5 m
            emit_portal_ribs(tris, desc.mat_rail, pts, miter, s_cum, hw, rh, 0.065f);
        } else {
            // Open pedestrian overpass: Urban Road Code 115 cm safety balustrades (110–140 cm rule) + handrails
            const float rh = std::max(0.0115f, desc.wall_h);
            emit_double_panel(tris, desc.mat_glass, pts, miter, s_cum, -hw, 0.0f, rh, 8.0f);
            emit_double_panel(tris, desc.mat_glass, pts, miter, s_cum, hw, 0.0f, rh, 8.0f);
            emit_flat_strip(tris, desc.mat_rail, pts, miter, s_cum, -hw - 0.0012f, -hw + 0.0012f, rh + 0.0005f, 6.0f);
            emit_flat_strip(tris, desc.mat_rail, pts, miter, s_cum, hw - 0.0012f, hw + 0.0012f, rh + 0.0005f, 6.0f);
        }
    } else if (desc.profile == ProcSweepDesc::Profile::Wall) {
        const bool is_low_median = (desc.wall_h <= 0.006f);
        const float wh = is_low_median ? std::max(0.0020f, desc.wall_h) : desc.wall_h;
        const float tw = (desc.top_width > 1e-4f)
                             ? desc.top_width
                             : (is_low_median ? (desc.width * 0.88f) : (desc.width * 0.45f));
        const float hwb = desc.width * 0.5f;
        const float hwt = tw * 0.5f;
        std::vector<Vec3> lb(n), rb(n), lt(n), rt(n);
        for (size_t i = 0u; i < n; ++i) {
            lb[i] = {pts[i].x - miter[i].x * hwb, pts[i].y - desc.depth, pts[i].z - miter[i].y * hwb};
            rb[i] = {pts[i].x + miter[i].x * hwb, pts[i].y - desc.depth, pts[i].z + miter[i].y * hwb};
            lt[i] = {pts[i].x - miter[i].x * hwt, pts[i].y + wh, pts[i].z - miter[i].y * hwt};
            rt[i] = {pts[i].x + miter[i].x * hwt, pts[i].y + wh, pts[i].z + miter[i].y * hwt};
        }
        emit_ribbon(tris, desc.mat_side, lb, lt, s_cum, 0.0f, 1.0f, 4.0f, false);
        emit_ribbon(tris, desc.mat_side, rt, rb, s_cum, 0.0f, 1.0f, 4.0f, false);
        emit_ribbon(tris, desc.mat_top, lt, rt, s_cum, 0.0f, 1.0f, 4.0f, false);
        emit_quad(tris, desc.mat_side, rb[0], lb[0], lt[0], rt[0], {0, 0}, {1, 0}, {1, 1}, {0, 1});
        const size_t e = n - 1u;
        emit_quad(tris, desc.mat_side, lb[e], rb[e], rt[e], lt[e], {0, 0}, {1, 0}, {1, 1}, {0, 1});
        // WRA river floodwall overhanging +8 cm concrete crown coping cap (堤頂壓頂)
        if (wh >= 0.015f) {
            emit_curb_strip(tris, desc.mat_top, pts, miter, s_cum, -(hwt + 0.0008f), hwt + 0.0008f, wh - 0.0012f, wh + 0.0008f, 4.0f, false);
        }
    } else if (desc.profile == ProcSweepDesc::Profile::Sidewalk) {
        // Raised 15 cm sidewalk slab: left edge (-hw) faces the road with a granite curb riser,
        // right edge (+hw) sits against buildings with a below-terrain embed skirt.
        // Smooth barrier-free tapered end ramps (15 cm -> 0 cm, 1:12 = 8.33%) + 1.5% legal drainage cross-slope.
        const float sw_h = (desc.wall_h > 1e-4f) ? desc.wall_h : 0.0015f;
        const float embed = std::max(0.0020f, desc.depth);
        const float tot_len = s_cum.back();
        const float ramp_l = std::min(0.018f, tot_len * 0.25f);
        std::vector<Vec3> lt(n), rt(n), lb(n), rb(n);
        for (size_t i = 0u; i < n; ++i) {
            const float s = s_cum[i];
            float f = 1.0f;
            if (ramp_l > 1e-4f) {
                f = std::min(f, std::clamp(s / ramp_l, 0.0f, 1.0f));
                f = std::min(f, std::clamp((tot_len - s) / ramp_l, 0.0f, 1.0f));
            }
            const float yt = pts[i].y + sw_h * f;
            const float slope_rise = desc.width * 0.015f * f; // Taipei legal 0.5–2.0% cross-slope toward road gutter
            const float yb = pts[i].y - embed;
            lt[i] = {pts[i].x - miter[i].x * hw, yt, pts[i].z - miter[i].y * hw};
            rt[i] = {pts[i].x + miter[i].x * hw, yt + slope_rise, pts[i].z + miter[i].y * hw};
            lb[i] = {pts[i].x - miter[i].x * hw, yb, pts[i].z - miter[i].y * hw};
            rb[i] = {pts[i].x + miter[i].x * hw, yb, pts[i].z + miter[i].y * hw};
        }
        // Top paver surface (world-locked scale), road-facing granite curb riser, outer building-side skirt
        emit_ribbon(tris, desc.mat_top, lt, rt, s_cum, 0.0f, std::max(0.5f, desc.width * 41.7f), 41.7f, false);
        emit_ribbon(tris, desc.mat_parapet, lb, lt, s_cum, 0.0f, 1.0f, 31.2f, false);
        emit_ribbon(tris, desc.mat_side, rt, rb, s_cum, 0.0f, 1.0f, 20.0f, false);
    }

    scene.dirty = true;
}

void generate_proc_pillar(Scene& scene, const ProcPillarDesc& desc, ProcBlasCache& cache) {
    // Quantize height to 1.0 m and cap_w to 2.0 m so city-wide piers reuse compact BLAS meshes.
    const float h_q = std::clamp(std::round(desc.height / 0.010f) * 0.010f, 0.020f, 0.28f);
    const float w_q = std::clamp(std::round(desc.cap_w / 0.020f) * 0.020f, 0.020f, 0.26f);
    const int style_i = static_cast<int>(desc.style);
    const int h_mm = static_cast<int>(std::round(h_q * 1000.0f));
    const int w_mm = static_cast<int>(std::round(w_q * 1000.0f));

    char key_buf[96];
    std::snprintf(key_buf, sizeof(key_buf), "%d|%d|%d|%d|%d", style_i, h_mm, w_mm, desc.mat_main, desc.mat_trim);
    const std::string key(key_buf);

    int blas_idx = -1;
    if (const auto it = cache.pillar_blas.find(key); it != cache.pillar_blas.end()) {
        blas_idx = it->second;
    } else {
        Scene::BlasMesh bm{};
        auto& out = bm.triangles;
        const float half_w = w_q * 0.5f;

        if (desc.style == ProcPillarDesc::Style::Hammerhead) {
            const float r_shaft = std::clamp(w_q * 0.14f, 0.0085f, 0.0135f);
            emit_box_local(out, desc.mat_main, -half_w, half_w, -0.009f, 0.0f, -0.0105f, 0.0105f);
            // Highway Bridge Code: twin dark seismic elastomeric bearing blocks (支承墊)
            for (float bs : {-1.0f, 1.0f}) {
                const float bx = bs * half_w * 0.55f;
                emit_box_local(out, desc.mat_trim, bx - 0.0055f, bx + 0.0055f, -0.0022f, 0.0002f, -0.0065f, 0.0065f);
            }
            emit_prism_local(out, desc.mat_main, 0.0f, 0.0f, -0.016f, -0.009f, r_shaft * 1.12f, std::min(half_w * 0.85f, r_shaft * 2.0f), 8, false, false);
            emit_prism_local(out, desc.mat_trim, 0.0f, 0.0f, -0.020f, -0.016f, r_shaft * 1.05f, r_shaft * 1.12f, 8, false, false);
            const float shaft_bot = -h_q;
            if (shaft_bot < -0.020f) {
                emit_prism_local(out, desc.mat_main, 0.0f, 0.0f, shaft_bot, -0.020f, r_shaft, r_shaft, 8, false, true);
            }
            // Anti-collision concrete collar (橋墩防撞礅): 2.5 m embed + 1.15 m tapered protection above ground
            const float collar_y1 = std::min(-0.020f, shaft_bot + 0.0365f);
            if (collar_y1 > shaft_bot + 0.001f) {
                emit_prism_local(out, desc.mat_trim, 0.0f, 0.0f, shaft_bot, collar_y1, r_shaft * 1.48f, r_shaft * 1.18f, 8, true, false);
            }
        } else if (desc.style == ProcPillarDesc::Style::Portal) {
            const float beam_hw = w_q * 0.52f;
            const float col_x = w_q * 0.40f;
            const float r_col = std::clamp(w_q * 0.068f, 0.0075f, 0.0125f);
            emit_box_local(out, desc.mat_main, -beam_hw, beam_hw, -0.011f, 0.0f, -0.0095f, 0.0095f);
            // Highway Bridge Code: twin dark seismic elastomeric bearing blocks (支承墊)
            for (float bs : {-1.0f, 1.0f}) {
                const float bx = bs * beam_hw * 0.55f;
                emit_box_local(out, desc.mat_trim, bx - 0.0060f, bx + 0.0060f, -0.0022f, 0.0002f, -0.0065f, 0.0065f);
            }
            const float shaft_bot = -h_q;
            const float collar_y1 = std::min(-0.015f, shaft_bot + 0.0365f);
            for (float side : {-1.0f, 1.0f}) {
                const float cx = side * col_x;
                emit_prism_local(out, desc.mat_trim, cx, 0.0f, -0.015f, -0.011f, r_col * 1.08f, r_col * 1.18f, 8, false, false);
                if (shaft_bot < -0.015f) {
                    emit_prism_local(out, desc.mat_main, cx, 0.0f, shaft_bot, -0.015f, r_col, r_col, 8, false, true);
                }
                if (collar_y1 > shaft_bot + 0.001f) {
                    emit_prism_local(out, desc.mat_trim, cx, 0.0f, shaft_bot, collar_y1, r_col * 1.48f, r_col * 1.18f, 8, true, false);
                }
            }
        } else {
            // Slim cylindrical steel/concrete column for skybridges & pedestrian overpasses
            const float r_col = std::clamp(w_q * 0.08f, 0.0022f, 0.0060f);
            const float sad_hw = std::clamp(w_q * 0.32f, r_col * 1.4f, 0.018f);
            emit_box_local(out, desc.mat_trim, -sad_hw, sad_hw, -0.003f, 0.0f, -r_col * 1.6f, r_col * 1.6f);
            emit_prism_local(out, desc.mat_main, 0.0f, 0.0f, -h_q, -0.003f, r_col, r_col, 8, false, true);
            const float base_y1 = std::min(-0.003f, -h_q + 0.004f);
            if (base_y1 > -h_q + 0.001f) {
                emit_prism_local(out, desc.mat_trim, 0.0f, 0.0f, -h_q, base_y1, r_col * 1.45f, r_col * 1.45f, 8, true, false);
            }
        }

        if (out.empty()) return;
        bm.bmin = {1e30f, 1e30f, 1e30f};
        bm.bmax = {-1e30f, -1e30f, -1e30f};
        for (const GpuTriangle& tri : out) {
            const Vec3 p0 = tri.v0_u0.xyz();
            const Vec3 p1 = p0 + tri.e1_v0.xyz();
            const Vec3 p2 = p0 + tri.e2_u1.xyz();
            for (const Vec3& p : {p0, p1, p2}) {
                bm.bmin.x = std::min(bm.bmin.x, p.x);
                bm.bmin.y = std::min(bm.bmin.y, p.y);
                bm.bmin.z = std::min(bm.bmin.z, p.z);
                bm.bmax.x = std::max(bm.bmax.x, p.x);
                bm.bmax.y = std::max(bm.bmax.y, p.y);
                bm.bmax.z = std::max(bm.bmax.z, p.z);
            }
        }
        blas_idx = static_cast<int>(scene.blas_meshes.size());
        scene.blas_meshes.push_back(std::move(bm));
        cache.pillar_blas[key] = blas_idx;
    }

    scene.pending_instances.push_back(Scene::PendingInstance{
        .blas_index = blas_idx,
        .pos = desc.top_pos,
        .scale = 1.0f,
        .rot_y_deg = desc.rot_y_deg,
        .mat_override = -1,
    });
    scene.dirty = true;
}

void generate_proc_station(Scene& scene, const ProcStationDesc& desc, ProcBlasCache& cache) {
    // Quantize station dimensions so all ~35 elevated MRT stations share only a handful of BLAS meshes.
    const float len_q = std::clamp(std::round(desc.length / 0.20f) * 0.20f, 0.60f, 1.20f);
    const float wid_q = std::clamp(std::round(desc.width / 0.04f) * 0.04f, 0.18f, 0.28f);
    const float dh_q = std::clamp(std::round(desc.deck_h / 0.02f) * 0.02f, 0.08f, 0.16f);

    char key_buf[128];
    std::snprintf(key_buf, sizeof(key_buf), "%d|%d|%d|%d|%d|%d|%d|%d|%d",
                  static_cast<int>(std::round(len_q * 100.0f)),
                  static_cast<int>(std::round(wid_q * 100.0f)),
                  static_cast<int>(std::round(dh_q * 100.0f)),
                  desc.mat_side, desc.mat_trim, desc.mat_glass,
                  desc.mat_roof, desc.mat_rail, desc.mat_accent);
    const std::string key(key_buf);

    int blas_idx = -1;
    if (const auto it = cache.station_blas.find(key); it != cache.station_blas.end()) {
        blas_idx = it->second;
    } else {
        Scene::BlasMesh bm{};
        auto& out = bm.triangles;
        const float hl = len_q * 0.5f;
        const float hw = wid_q * 0.5f;
        // Taipei Metro viaduct criteria: min 5.1 m vertical clearance under station concourse soffit
        const float conc_y = std::max(0.051f, dh_q - 0.042f);
        const float plat_y = dh_q;
        const float roof_y = plat_y + 0.056f;
        const float conc_hw = hw * 0.86f;

        // Heavy portal support piers descending -2.5 m into terrain with 1.15 m tapered anti-collision collars
        for (float zf : {-0.34f, 0.0f, 0.34f}) {
            const float pz = len_q * zf;
            emit_box_local(out, desc.mat_side, -hw * 0.72f, hw * 0.72f, conc_y - 0.012f, conc_y, pz - 0.010f, pz + 0.010f);
            for (float sx : {-1.0f, 1.0f}) {
                const float cx = sx * hw * 0.44f;
                emit_prism_local(out, desc.mat_side, cx, pz, -0.025f, conc_y - 0.012f, 0.011f, 0.011f, 8, false, true);
                emit_prism_local(out, desc.mat_trim, cx, pz, -0.025f, 0.0115f, 0.015f, 0.012f, 8, true, false);
            }
        }

        // Concourse deck slab & lower track-channel slab (stays below u_guideway rails at plat_y + 0.0022f)
        emit_box_local(out, desc.mat_side, -conc_hw, conc_hw, conc_y, conc_y + 0.009f, -hl * 0.90f, hl * 0.90f);
        emit_box_local(out, desc.mat_side, -hw, hw, plat_y - 0.009f, plat_y - 0.001f, -hl, hl);

        // Flanking side passenger platforms + 1.45 m Taipei Metro half-height glass platform screen doors (半高式月台門)
        const float track_hw = hw * 0.48f;
        for (float sx : {-1.0f, 1.0f}) {
            const float px0 = (sx < 0.0f) ? -hw : track_hw;
            const float px1 = (sx < 0.0f) ? -track_hw : hw;
            emit_box_local(out, desc.mat_roof, px0, px1, plat_y - 0.001f, plat_y + 0.011f, -hl * 0.96f, hl * 0.96f);
            // Platform-edge safety accent strip
            const float ex = sx * track_hw;
            const float ex0 = (sx < 0.0f) ? (ex - 0.003f) : ex;
            const float ex1 = (sx < 0.0f) ? ex : (ex + 0.003f);
            emit_box_local(out, desc.mat_accent, ex0, ex1, plat_y + 0.011f, plat_y + 0.012f, -hl * 0.96f, hl * 0.96f);
            // Half-height glass platform screen door barrier + top safety rail
            const float psd_x = sx * (track_hw + 0.0018f);
            emit_box_local(out, desc.mat_glass, psd_x - 0.0008f, psd_x + 0.0008f, plat_y + 0.011f, plat_y + 0.0255f, -hl * 0.94f, hl * 0.94f);
            emit_box_local(out, desc.mat_rail,  psd_x - 0.0012f, psd_x + 0.0012f, plat_y + 0.0255f, plat_y + 0.0270f, -hl * 0.94f, hl * 0.94f);
        }

        // Lower concourse glass enclosure + open-air sunlit upper platform parapet & handrail
        for (float sx : {-1.0f, 1.0f}) {
            const float gx_c = sx * (conc_hw - 0.002f);
            const float gx_p = sx * (hw - 0.002f);
            emit_box_local(out, desc.mat_glass, gx_c - 0.0018f, gx_c + 0.0018f, conc_y + 0.009f, plat_y - 0.009f, -hl * 0.88f, hl * 0.88f);
            // Low exterior safety parapet (1.1 m) + dark metal handrail; 3.1 m daylight bay stays open!
            emit_box_local(out, desc.mat_roof, gx_p - 0.0018f, gx_p + 0.0018f, plat_y + 0.011f, plat_y + 0.022f, -hl * 0.96f, hl * 0.96f);
            emit_box_local(out, desc.mat_rail, gx_p - 0.0024f, gx_p + 0.0024f, plat_y + 0.022f, plat_y + 0.0245f, -hl * 0.96f, hl * 0.96f);
        }

        // Dark steel structural portal ribs wrapping the platform hall (~9 m spacing)
        const int n_ribs = std::max(4, static_cast<int>(std::round(len_q / 0.14f)));
        for (int i = 0; i <= n_ribs; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(n_ribs);
            const float rz = -hl * 0.94f + (hl * 1.88f) * t;
            emit_box_local(out, desc.mat_rail, -hw - 0.004f, -hw + 0.002f, conc_y + 0.009f, roof_y, rz - 0.003f, rz + 0.003f);
            emit_box_local(out, desc.mat_rail, hw - 0.002f, hw + 0.004f, conc_y + 0.009f, roof_y, rz - 0.003f, rz + 0.003f);
            emit_box_local(out, desc.mat_rail, -hw - 0.014f, hw + 0.014f, roof_y - 0.004f, roof_y + 0.001f, rz - 0.003f, rz + 0.003f);
        }

        // Sleek overhanging white/silver station canopy roof + Metro accent fascia band
        const float rhw = hw + 0.018f;
        emit_box_local(out, desc.mat_roof, -rhw, rhw, roof_y, roof_y + 0.006f, -hl - 0.012f, hl + 0.012f);
        for (float sx : {-1.0f, 1.0f}) {
            const float fx = sx * (rhw + 0.001f);
            emit_box_local(out, desc.mat_accent, fx - 0.0015f, fx + 0.0015f, roof_y - 0.002f, roof_y + 0.005f, -hl - 0.013f, hl + 0.013f);
        }
        // End accent fascia strips
        for (float sz : {-1.0f, 1.0f}) {
            const float fz = sz * (hl + 0.013f);
            emit_box_local(out, desc.mat_accent, -rhw, rhw, roof_y - 0.002f, roof_y + 0.005f, fz - 0.0015f, fz + 0.0015f);
        }

        // Raised clerestory glass skylight ridge running down station roof centerline
        const float sky_hw = hw * 0.34f;
        const float sky_y1 = roof_y + 0.014f;
        emit_box_local(out, desc.mat_glass, -sky_hw, sky_hw, roof_y + 0.006f, sky_y1, -hl * 0.86f, hl * 0.86f);
        emit_box_local(out, desc.mat_rail, -sky_hw - 0.002f, sky_hw + 0.002f, sky_y1, sky_y1 + 0.0025f, -hl * 0.87f, hl * 0.87f);
        for (int i = 0; i <= n_ribs; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(n_ribs);
            const float rz = -hl * 0.84f + (hl * 1.68f) * t;
            emit_box_local(out, desc.mat_rail, -sky_hw - 0.002f, sky_hw + 0.002f, roof_y + 0.006f, sky_y1 + 0.001f, rz - 0.0022f, rz + 0.0022f);
        }

        // Twin glass-enclosed escalator/stairway shafts reaching ground level with entrance canopy visors & totems
        for (float sx : {-1.0f, 1.0f}) {
            const float ex = sx * (hw + 0.016f);
            const float ez = sx * (hl * 0.42f);
            emit_box_local(out, desc.mat_glass, ex - 0.014f, ex + 0.014f, 0.0f, conc_y + 0.018f, ez - 0.032f, ez + 0.032f);
            emit_box_local(out, desc.mat_rail, ex - 0.016f, ex + 0.016f, conc_y + 0.018f, conc_y + 0.023f, ez - 0.034f, ez + 0.034f);
            emit_box_local(out, desc.mat_accent, ex - 0.017f, ex + 0.017f, 0.026f, 0.030f, ez - 0.035f, ez + 0.035f);
            // Street-level cantilevered rain visor + line-colored Metro totem
            const float vx0 = (sx > 0.0f) ? (ex + 0.014f) : (ex - 0.032f);
            const float vx1 = (sx > 0.0f) ? (ex + 0.032f) : (ex - 0.014f);
            emit_box_local(out, desc.mat_roof, vx0, vx1, 0.028f, 0.032f, ez - 0.024f, ez + 0.024f);
            const float tx_p = (sx > 0.0f) ? (ex + 0.034f) : (ex - 0.034f);
            emit_box_local(out, desc.mat_rail, tx_p - 0.0022f, tx_p + 0.0022f, 0.0f, 0.039f, ez - 0.028f, ez - 0.023f);
            emit_box_local(out, desc.mat_accent, tx_p - 0.0025f, tx_p + 0.0025f, 0.028f, 0.037f, ez - 0.0285f, ez - 0.0225f);
        }

        if (out.empty()) return;
        bm.bmin = {1e30f, 1e30f, 1e30f};
        bm.bmax = {-1e30f, -1e30f, -1e30f};
        for (const GpuTriangle& tri : out) {
            const Vec3 p0 = tri.v0_u0.xyz();
            const Vec3 p1 = p0 + tri.e1_v0.xyz();
            const Vec3 p2 = p0 + tri.e2_u1.xyz();
            for (const Vec3& p : {p0, p1, p2}) {
                bm.bmin.x = std::min(bm.bmin.x, p.x);
                bm.bmin.y = std::min(bm.bmin.y, p.y);
                bm.bmin.z = std::min(bm.bmin.z, p.z);
                bm.bmax.x = std::max(bm.bmax.x, p.x);
                bm.bmax.y = std::max(bm.bmax.y, p.y);
                bm.bmax.z = std::max(bm.bmax.z, p.z);
            }
        }
        blas_idx = static_cast<int>(scene.blas_meshes.size());
        scene.blas_meshes.push_back(std::move(bm));
        cache.station_blas[key] = blas_idx;
    }

    scene.pending_instances.push_back(Scene::PendingInstance{
        .blas_index = blas_idx,
        .pos = desc.ground_pos,
        .scale = 1.0f,
        .rot_y_deg = desc.rot_y_deg,
        .mat_override = -1,
    });
    scene.dirty = true;
}

namespace {

[[nodiscard]] float signed_area_xz(const std::vector<Vec2>& pts) noexcept {
    const size_t n = pts.size();
    if (n < 3u) return 0.0f;
    double sum = 0.0;
    for (size_t i = 0u; i < n; ++i) {
        const Vec2& a = pts[i];
        const Vec2& b = pts[(i + 1u) % n];
        sum += static_cast<double>(a.x) * static_cast<double>(b.y) -
               static_cast<double>(b.x) * static_cast<double>(a.y);
    }
    return static_cast<float>(0.5 * sum);
}

[[nodiscard]] std::vector<Vec2> clean_poly_xz(const std::vector<Vec2>& raw, float min_edge = 0.004f) {
    if (raw.size() < 3u) return {};
    std::vector<Vec2> out;
    out.reserve(raw.size());
    for (const Vec2& p : raw) {
        if (out.empty() || std::hypot(p.x - out.back().x, p.y - out.back().y) >= min_edge) {
            out.push_back(p);
        }
    }
    if (out.size() >= 2u && std::hypot(out.front().x - out.back().x, out.front().y - out.back().y) < min_edge) {
        out.pop_back();
    }
    if (out.size() < 3u) return {};
    if (signed_area_xz(out) > 0.0f) {
        std::reverse(out.begin(), out.end());
    }
    return out;
}

[[nodiscard]] bool pt_in_tri_xz(const Vec2& p, const Vec2& a, const Vec2& b, const Vec2& c) noexcept {
    auto sgn = [](const Vec2& u, const Vec2& v, const Vec2& w) noexcept {
        return (u.x - w.x) * (v.y - w.y) - (v.x - w.x) * (u.y - w.y);
    };
    const float d1 = sgn(p, a, b);
    const float d2 = sgn(p, b, c);
    const float d3 = sgn(p, c, a);
    const bool has_neg = (d1 < -1e-9f) || (d2 < -1e-9f) || (d3 < -1e-9f);
    const bool has_pos = (d1 > 1e-9f) || (d2 > 1e-9f) || (d3 > 1e-9f);
    return !(has_neg && has_pos);
}

void triangulate_ccw_xz(const std::vector<Vec2>& pts, std::vector<int>& out_tris) {
    out_tris.clear();
    const int n = static_cast<int>(pts.size());
    if (n < 3) return;
    if (n == 3) {
        out_tris = {0, 1, 2};
        return;
    }
    if (n == 4) {
        out_tris = {0, 1, 2, 0, 2, 3};
        return;
    }
    std::vector<int> idx(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) idx[static_cast<size_t>(i)] = i;
    auto run_ear_clip = [&](float cross_tol) {
        int guard = n * n + 8;
        while (idx.size() > 3u && guard-- > 0) {
            const size_t m = idx.size();
            bool clipped = false;
            for (size_t i = 0u; i < m; ++i) {
                const int ia = idx[(i + m - 1u) % m];
                const int ib = idx[i];
                const int ic = idx[(i + 1u) % m];
                const Vec2& a = pts[static_cast<size_t>(ia)];
                const Vec2& b = pts[static_cast<size_t>(ib)];
                const Vec2& c = pts[static_cast<size_t>(ic)];
                // CCW in +Y-up XZ (signed_area < 0) means ear cross (b-a)x(c-a) < 0
                const float cross_z = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
                if (cross_z >= cross_tol) continue;
                bool inside = false;
                auto same_pt = [](const Vec2& u, const Vec2& v) noexcept {
                    return std::fabs(u.x - v.x) <= 1e-6f && std::fabs(u.y - v.y) <= 1e-6f;
                };
                for (size_t j = 0u; j < m; ++j) {
                    const int id = idx[j];
                    if (id == ia || id == ib || id == ic) continue;
                    const Vec2& d = pts[static_cast<size_t>(id)];
                    // Eberly bridge-cut duplicates bridge endpoints under distinct indices.
                    if (same_pt(d, a) || same_pt(d, b) || same_pt(d, c)) continue;
                    if (pt_in_tri_xz(d, a, b, c)) {
                        inside = true;
                        break;
                    }
                }
                if (!inside) {
                    out_tris.push_back(ia);
                    out_tris.push_back(ib);
                    out_tris.push_back(ic);
                    idx.erase(idx.begin() + static_cast<ptrdiff_t>(i));
                    clipped = true;
                    break;
                }
            }
            if (!clipped) break;
        }
    };
    run_ear_clip(-1e-9f);
    if (idx.size() > 3u) {
        // Retry with relaxed collinearity tolerance before falling back to fan (prevents self-overlapping concave roofs)
        run_ear_clip(1e-6f);
    }
    if (idx.size() == 3u) {
        out_tris.push_back(idx[0]);
        out_tris.push_back(idx[1]);
        out_tris.push_back(idx[2]);
    } else if (out_tris.empty()) {
        for (int i = 1; i + 1 < n; ++i) {
            out_tris.push_back(0);
            out_tris.push_back(i);
            out_tris.push_back(i + 1);
        }
    }
}

// Concave building LOD0 helpers (docs/CONCAVE_BUILDINGS.md):
//   - point_in_poly_xz / ensure_cw_hole / triangulate_ccw_with_holes_xz (Eberly bridge-cut)
//   - emit_building_holes (inward atrium/courtyard walls, optional floor/parapet/skylight)
//   - emit_carved_wall_edge (exact 2D (u,y) grid subtraction without 3D CSG)
//   - emit_building_recess (Arcade1F, Colonnade2F, BalconyGrid, ParkingPortal, SkybridgeDoor, PassagePortal)
//   - emit_through_void (paired opposite-edge open-ended tunnel sleeve)
bool point_in_poly_xz(const Vec2& p, const std::vector<Vec2>& poly) noexcept {
    bool inside = false;
    const size_t n = poly.size();
    for (size_t i = 0u, j = n - 1u; i < n; j = i++) {
        const Vec2& a = poly[i];
        const Vec2& b = poly[j];
        const bool cond = (a.y > p.y) != (b.y > p.y);
        if (cond) {
            const float denom = b.y - a.y;
            if (std::fabs(denom) > 1e-12f && p.x < (b.x - a.x) * (p.y - a.y) / denom + a.x) {
                inside = !inside;
            }
        }
    }
    return inside;
}

bool triangulate_ccw_with_holes_xz(const std::vector<Vec2>& outer,
                                   const std::vector<BuildingHoleDesc>& holes,
                                   std::vector<Vec2>& out_verts,
                                   std::vector<int>& out_tris) {
    out_verts = outer;
    if (holes.empty() || outer.size() < 3u) {
        triangulate_ccw_xz(outer, out_tris);
        return !out_tris.empty();
    }

    // Collect valid CW holes strictly inside the outer polygon, sorted by rightmost X descending.
    struct HoleOrder {
        size_t idx = 0u;
        float max_x = -1e30f;
        size_t max_vi = 0u;
        std::vector<Vec2> ring;
    };
    std::vector<HoleOrder> ordered;
    ordered.reserve(holes.size());
    for (size_t hi = 0u; hi < holes.size(); ++hi) {
        const auto& raw = holes[hi].poly_xz;
        if (raw.size() < 3u) continue;
        std::vector<Vec2> h = raw;
        const float area = signed_area_xz(h);
        if (std::fabs(area) < 1e-5f) continue;
        // Outer is CCW (area < 0) in +Y-up XZ => hole must be CW (area > 0).
        if (area < 0.0f) std::reverse(h.begin(), h.end());
        Vec2 centroid{0.0f, 0.0f};
        float mx = -1e30f;
        size_t mvi = 0u;
        for (size_t i = 0u; i < h.size(); ++i) {
            centroid.x += h[i].x;
            centroid.y += h[i].y;
            if (h[i].x > mx) { mx = h[i].x; mvi = i; }
        }
        centroid.x /= static_cast<float>(h.size());
        centroid.y /= static_cast<float>(h.size());
        if (!point_in_poly_xz(centroid, outer)) continue;
        ordered.push_back(HoleOrder{hi, mx, mvi, std::move(h)});
    }
    if (ordered.empty()) {
        triangulate_ccw_xz(outer, out_tris);
        return !out_tris.empty();
    }
    std::sort(ordered.begin(), ordered.end(), [](const HoleOrder& a, const HoleOrder& b) {
        return a.max_x > b.max_x;
    });

    // Eberly bridge-cut: splice each CW hole into the working CCW loop via a mutually visible bridge vertex.
    std::vector<Vec2> combined = outer;
    for (const auto& ho : ordered) {
        const Vec2& M = ho.ring[ho.max_vi];
        const size_t nc = combined.size();
        bool found_hit = false;
        float best_ix = 1e30f;
        size_t best_ei = 0u;
        Vec2 best_I{};
        for (size_t ei = 0u; ei < nc; ++ei) {
            const Vec2& a = combined[ei];
            const Vec2& b = combined[(ei + 1u) % nc];
            const bool spans_y = (a.y <= M.y && b.y >= M.y) || (b.y <= M.y && a.y >= M.y);
            if (!spans_y) continue;
            const float dy = b.y - a.y;
            if (std::fabs(dy) < 1e-8f) {
                if (std::fabs(a.y - M.y) < 1e-6f) {
                    for (const float cx : {a.x, b.x}) {
                        if (cx >= M.x - 1e-6f && cx < best_ix) {
                            best_ix = cx;
                            best_ei = ei;
                            best_I = {cx, M.y};
                            found_hit = true;
                        }
                    }
                }
                continue;
            }
            const float t = (M.y - a.y) / dy;
            const float ix = a.x + t * (b.x - a.x);
            if (ix >= M.x - 1e-6f && ix < best_ix) {
                best_ix = ix;
                best_ei = ei;
                best_I = {ix, M.y};
                found_hit = true;
            }
        }
        if (!found_hit) {
            // Safe fallback: drop unbridgeable hole rather than corrupting the outer roof mesh.
            out_verts = outer;
            triangulate_ccw_xz(outer, out_tris);
            return !out_tris.empty();
        }
        const Vec2& a = combined[best_ei];
        const Vec2& b = combined[(best_ei + 1u) % nc];
        size_t P_idx = (a.x >= b.x) ? best_ei : ((best_ei + 1u) % nc);
        const Vec2& P = combined[P_idx];

        // Check for any reflex vertex inside triangle (M, best_I, P) and pick the smallest-angle one.
        float best_cos = -2.0f;
        float best_dist2 = 1e30f;
        const bool check_tri = (std::hypot(P.x - M.x, P.y - M.y) > 1e-6f &&
                                std::hypot(best_I.x - M.x, best_I.y - M.y) > 1e-6f);
        if (check_tri) {
            for (size_t vi = 0u; vi < nc; ++vi) {
                if (vi == P_idx) continue;
                const Vec2& v = combined[vi];
                if (v.x < M.x - 1e-6f) continue;
                const Vec2& vp = combined[(vi + nc - 1u) % nc];
                const Vec2& vn = combined[(vi + 1u) % nc];
                // Reflex vertex in CCW XZ polygon has cross(v - vp, vn - v) >= 0.
                const float c_v = (v.x - vp.x) * (vn.y - v.y) - (v.y - vp.y) * (vn.x - v.x);
                if (c_v < -1e-7f) continue;
                if (pt_in_tri_xz(v, M, best_I, P) || pt_in_tri_xz(v, M, P, best_I)) {
                    const float dx = v.x - M.x;
                    const float dz = v.y - M.y;
                    const float d2 = dx * dx + dz * dz;
                    const float cos_a = (d2 > 1e-12f) ? (dx / std::sqrt(d2)) : 1.0f;
                    if (cos_a > best_cos + 1e-6f || (std::fabs(cos_a - best_cos) <= 1e-6f && d2 < best_dist2)) {
                        best_cos = cos_a;
                        best_dist2 = d2;
                        P_idx = vi;
                    }
                }
            }
        }

        // Splice: combined[0..P_idx] + hole[max_vi..end..max_vi] + combined[P_idx..end]
        std::vector<Vec2> next;
        const size_t nh = ho.ring.size();
        next.reserve(nc + nh + 2u);
        for (size_t i = 0u; i <= P_idx; ++i) next.push_back(combined[i]);
        for (size_t k = 0u; k <= nh; ++k) next.push_back(ho.ring[(ho.max_vi + k) % nh]);
        for (size_t i = P_idx; i < nc; ++i) next.push_back(combined[i]);
        combined = std::move(next);
    }

    out_verts = std::move(combined);
    triangulate_ccw_xz(out_verts, out_tris);
    if (out_tris.empty()) {
        out_verts = outer;
        triangulate_ccw_xz(outer, out_tris);
    }
    return !out_tris.empty();
}

void emit_building_holes(std::vector<GpuTriangle>& out, const ProcBuildingDesc& b, float uvs, float h) {
    for (const auto& hole : b.holes) {
        if (hole.poly_xz.size() < 3u) continue;
        std::vector<Vec2> hpts = hole.poly_xz;
        const float area = signed_area_xz(hpts);
        if (std::fabs(area) < 1e-5f) continue;
        if (area < 0.0f) std::reverse(hpts.begin(), hpts.end()); // CW => inward normals
        const float y0 = b.y_base + std::clamp(hole.y_floor_rel, 0.0f, std::max(0.0f, h - 0.005f));
        const float y1 = b.y_top;
        const int wmat = (hole.wall_mat >= 0) ? hole.wall_mat : b.wall_mat;
        const int fmat = (hole.floor_mat >= 0) ? hole.floor_mat : b.roof_mat;
        const float sv = std::max(0.35f, (y1 - y0) / std::max(0.05f, b.uv_v));
        const size_t m = hpts.size();
        for (size_t i = 0u; i < m; ++i) {
            const Vec2& a = hpts[i];
            const Vec2& c = hpts[(i + 1u) % m];
            const float elen = std::hypot(c.x - a.x, c.y - a.y);
            if (elen < 1e-4f) continue;
            const float su = std::max(0.25f, elen / uvs);
            emit_quad(out, wmat,
                      {a.x, y0, a.y}, {c.x, y0, c.y}, {c.x, y1, c.y}, {a.x, y1, a.y},
                      {0.0f, 0.0f}, {su, 0.0f}, {su, sv}, {0.0f, sv});
        }
        // Optional atrium floor slab (when raised above ground) or skylight cap
        if (hole.y_floor_rel > 0.001f || (hole.flags & 1u) != 0u) {
            std::vector<Vec2> ccw = hpts;
            std::reverse(ccw.begin(), ccw.end());
            std::vector<int> htris;
            triangulate_ccw_xz(ccw, htris);
            if (hole.y_floor_rel > 0.001f) {
                for (size_t i = 0u; i + 2u < htris.size(); i += 3u) {
                    const Vec2& a = ccw[static_cast<size_t>(htris[i])];
                    const Vec2& c = ccw[static_cast<size_t>(htris[i + 1u])];
                    const Vec2& d = ccw[static_cast<size_t>(htris[i + 2u])];
                    emit_tri(out, fmat, {a.x, y0, a.y}, {c.x, y0, c.y}, {d.x, y0, d.y},
                             {a.x * 0.25f, a.y * 0.25f}, {c.x * 0.25f, c.y * 0.25f}, {d.x * 0.25f, d.y * 0.25f});
                }
            }
            if ((hole.flags & 1u) != 0u) {
                for (size_t i = 0u; i + 2u < htris.size(); i += 3u) {
                    const Vec2& a = ccw[static_cast<size_t>(htris[i])];
                    const Vec2& c = ccw[static_cast<size_t>(htris[i + 1u])];
                    const Vec2& d = ccw[static_cast<size_t>(htris[i + 2u])];
                    emit_tri(out, fmat, {a.x, y1, a.y}, {c.x, y1, c.y}, {d.x, y1, d.y},
                             {a.x * 0.25f, a.y * 0.25f}, {c.x * 0.25f, c.y * 0.25f}, {d.x * 0.25f, d.y * 0.25f});
                }
            }
        }
        // Optional rim parapet along the courtyard roof edge (bit 1)
        if ((hole.flags & 2u) != 0u && h >= 0.08f) {
            const float par_h = 0.0110f;
            for (size_t i = 0u; i < m; ++i) {
                const Vec2& a = hpts[i];
                const Vec2& c = hpts[(i + 1u) % m];
                const float elen = std::hypot(c.x - a.x, c.y - a.y);
                if (elen < 1e-4f) continue;
                const float pu = std::max(0.25f, elen / uvs);
                emit_quad(out, wmat,
                          {a.x, y1, a.y}, {c.x, y1, c.y}, {c.x, y1 + par_h, c.y}, {a.x, y1 + par_h, a.y},
                          {0.0f, 0.005f}, {pu, 0.005f}, {pu, 0.035f}, {0.0f, 0.035f});
            }
        }
    }
}

struct EdgeCutout2D {
    float u0 = 0.0f; // [0..1]
    float u1 = 1.0f;
    float y0 = 0.0f; // absolute world Y
    float y1 = 0.0f;
};

void emit_carved_wall_edge(std::vector<GpuTriangle>& out,
                           int mat_idx,
                           const Vec2& a,
                           const Vec2& c,
                           float y_base,
                           float y_top,
                           float uvs,
                           float uv_v,
                           const std::vector<EdgeCutout2D>& cuts) {
    const float ex = c.x - a.x;
    const float ez = c.y - a.y;
    const float elen = std::hypot(ex, ez);
    if (elen < 1e-4f || y_top <= y_base + 1e-4f) return;
    const float h = y_top - y_base;
    const float sv = std::max(0.35f, h / std::max(0.05f, uv_v));
    const float su = std::max(0.25f, elen / uvs);
    if (cuts.empty()) {
        emit_quad(out, mat_idx,
                  {a.x, y_base, a.y}, {c.x, y_base, c.y}, {c.x, y_top, c.y}, {a.x, y_top, a.y},
                  {0.0f, 0.0f}, {su, 0.0f}, {su, sv}, {0.0f, sv});
        return;
    }
    std::vector<float> us{0.0f, 1.0f};
    std::vector<float> ys{y_base, y_top};
    for (const auto& ct : cuts) {
        us.push_back(std::clamp(ct.u0, 0.0f, 1.0f));
        us.push_back(std::clamp(ct.u1, 0.0f, 1.0f));
        ys.push_back(std::clamp(ct.y0, y_base, y_top));
        ys.push_back(std::clamp(ct.y1, y_base, y_top));
    }
    auto sort_unique = [](std::vector<float>& v, float eps) {
        std::sort(v.begin(), v.end());
        size_t w = 0u;
        for (float x : v) {
            if (w == 0u || x - v[w - 1u] > eps) v[w++] = x;
        }
        v.resize(w);
    };
    sort_unique(us, 1e-4f);
    sort_unique(ys, 1e-4f);
    for (size_t iu = 0u; iu + 1u < us.size(); ++iu) {
        const float u0 = us[iu], u1 = us[iu + 1u];
        const float um = 0.5f * (u0 + u1);
        const Vec2 p0{a.x + ex * u0, a.y + ez * u0};
        const Vec2 p1{a.x + ex * u1, a.y + ez * u1};
        for (size_t iy = 0u; iy + 1u < ys.size(); ++iy) {
            const float y0 = ys[iy], y1 = ys[iy + 1u];
            const float ym = 0.5f * (y0 + y1);
            bool inside_cut = false;
            for (const auto& ct : cuts) {
                if (um > ct.u0 && um < ct.u1 && ym > ct.y0 && ym < ct.y1) {
                    inside_cut = true;
                    break;
                }
            }
            if (inside_cut) continue;
            const float v0 = ((y0 - y_base) / h) * sv;
            const float v1 = ((y1 - y_base) / h) * sv;
            emit_quad(out, mat_idx,
                      {p0.x, y0, p0.y}, {p1.x, y0, p1.y}, {p1.x, y1, p1.y}, {p0.x, y1, p0.y},
                      {u0 * su, v0}, {u1 * su, v0}, {u1 * su, v1}, {u0 * su, v1});
        }
    }
}

void emit_recess_box(std::vector<GpuTriangle>& out,
                     int wall_mat,
                     int soffit_mat,
                     const Vec2& p0,
                     const Vec2& p1,
                     const Vec2& in_n,
                     float depth,
                     float y0,
                     float y1,
                     float uvs,
                     float uv_v,
                     bool open_back,
                     bool ramp_floor) {
    const Vec2 q0{p0.x + in_n.x * depth, p0.y + in_n.y * depth};
    const Vec2 q1{p1.x + in_n.x * depth, p1.y + in_n.y * depth};
    const float w_len = std::hypot(p1.x - p0.x, p1.y - p0.y);
    const float su = std::max(0.25f, w_len / uvs);
    const float sd = std::max(0.25f, depth / uvs);
    const float sv = std::max(0.35f, (y1 - y0) / std::max(0.05f, uv_v));
    const float y0_back = ramp_floor ? (y0 - std::min(depth * 0.25f, 0.022f)) : y0;
    // Floor (+Y normal) & soffit (-Y normal)
    emit_quad(out, soffit_mat,
              {p0.x, y0, p0.y}, {p1.x, y0, p1.y}, {q1.x, y0_back, q1.y}, {q0.x, y0_back, q0.y},
              {0.0f, 0.0f}, {su, 0.0f}, {su, sd}, {0.0f, sd});
    emit_quad(out, soffit_mat,
              {p0.x, y1, p0.y}, {q0.x, y1, q0.y}, {q1.x, y1, q1.y}, {p1.x, y1, p1.y},
              {0.0f, 0.0f}, {sd, 0.0f}, {sd, su}, {0.0f, su});
    // Left cheek (+u_hat) & right cheek (-u_hat)
    emit_quad(out, wall_mat,
              {p0.x, y0, p0.y}, {q0.x, y0_back, q0.y}, {q0.x, y1, q0.y}, {p0.x, y1, p0.y},
              {0.0f, 0.0f}, {sd, 0.0f}, {sd, sv}, {0.0f, sv});
    emit_quad(out, wall_mat,
              {q1.x, y0_back, q1.y}, {p1.x, y0, p1.y}, {p1.x, y1, p1.y}, {q1.x, y1, q1.y},
              {0.0f, 0.0f}, {sd, 0.0f}, {sd, sv}, {0.0f, sv});
    // Optional back wall (+out_n)
    if (!open_back) {
        emit_quad(out, wall_mat,
                  {q0.x, y0_back, q0.y}, {q1.x, y0_back, q1.y}, {q1.x, y1, q1.y}, {q0.x, y1, q0.y},
                  {0.0f, 0.0f}, {su, 0.0f}, {su, sv}, {0.0f, sv});
    }
}

void emit_building_recess(std::vector<GpuTriangle>& out,
                          const ProcBuildingDesc& b,
                          const BuildingRecessDesc& rc,
                          float uvs,
                          float h) {
    const size_t n = b.poly_xz.size();
    if (rc.edge_index >= n || rc.depth <= 0.002f) return;
    const float u0 = std::clamp(rc.u0_frac, 0.0f, 1.0f);
    const float u1 = std::clamp(rc.u1_frac, 0.0f, 1.0f);
    const float y0_r = std::clamp(rc.y0_rel, 0.0f, h);
    const float y1_r = std::clamp(rc.y1_rel, 0.0f, h);
    if (u1 <= u0 + 1e-3f || y1_r <= y0_r + 0.005f) return;

    const Vec2& a = b.poly_xz[rc.edge_index];
    const Vec2& c = b.poly_xz[(rc.edge_index + 1u) % n];
    const float ex = c.x - a.x;
    const float ez = c.y - a.y;
    const float elen = std::hypot(ex, ez);
    if (elen < 1e-3f) return;
    const Vec2 u_hat{ex / elen, ez / elen};
    const Vec2 in_n{ez / elen, -ex / elen};
    const Vec2 p0{a.x + ex * u0, a.y + ez * u0};
    const Vec2 p1{a.x + ex * u1, a.y + ez * u1};
    const float y0 = b.y_base + y0_r;
    const float y1 = b.y_base + y1_r;
    const int wmat = (rc.interior_mat >= 0) ? rc.interior_mat : b.wall_mat;
    const int smat = (rc.soffit_mat >= 0) ? rc.soffit_mat : b.wall_mat;
    const bool open_back = (rc.flags & 1u) != 0u;
    const bool guardrail = (rc.flags & 2u) != 0u;

    if (rc.kind == RecessKind::BalconyGrid) {
        const float bay_h = 0.031f;
        const int bays = std::max(1, static_cast<int>(std::floor((y1 - y0) / bay_h + 0.1f)));
        const float step_h = (y1 - y0) / static_cast<float>(bays);
        const float span = std::hypot(p1.x - p0.x, p1.y - p0.y);
        const float su_slab = std::max(0.25f, span / uvs);
        for (int bi = 0; bi < bays; ++bi) {
            const float by0 = y0 + step_h * static_cast<float>(bi);
            const float by_top = by0 + step_h;
            const float by1 = by_top - 0.0028f;
            if (by1 <= by0 + 0.008f) continue;
            emit_recess_box(out, wmat, smat, p0, p1, in_n, rc.depth, by0, by1, uvs, b.uv_v, false, false);
            // Seal the 28 cm floor-slab edge between bays (matches full [y0,y1] edge_cuts cutout).
            emit_quad(out, smat,
                      {p0.x, by1, p0.y}, {p1.x, by1, p1.y}, {p1.x, by_top, p1.y}, {p0.x, by_top, p0.y},
                      {0.0f, 0.005f}, {su_slab, 0.005f}, {su_slab, 0.035f}, {0.0f, 0.035f});
            // Front low balustrade (~1.05 m) along outer edge
            const float rail_y1 = std::min(by1 - 0.004f, by0 + 0.0105f);
            emit_quad(out, smat,
                      {p0.x, by0, p0.y}, {p1.x, by0, p1.y}, {p1.x, rail_y1, p1.y}, {p0.x, rail_y1, p0.y},
                      {0.0f, 0.005f}, {su_slab, 0.005f}, {su_slab, 0.035f}, {0.0f, 0.035f});
        }
        return;
    }

    const bool ramp_floor = (rc.kind == RecessKind::ParkingPortal);
    emit_recess_box(out, wmat, smat, p0, p1, in_n, rc.depth, y0, y1, uvs, b.uv_v, open_back, ramp_floor);

    if (rc.kind == RecessKind::Arcade1F || rc.kind == RecessKind::Colonnade2F) {
        const float span = std::hypot(p1.x - p0.x, p1.y - p0.y);
        const int col_n = std::max(2, static_cast<int>(std::round(span / 0.050f)) + 1);
        constexpr float kColHalf = 0.0028f;
        for (int ci = 0; ci < col_n; ++ci) {
            const float t = (col_n == 1) ? 0.5f : (static_cast<float>(ci) / static_cast<float>(col_n - 1));
            const Vec2 cc{p0.x + (p1.x - p0.x) * t + in_n.x * kColHalf,
                          p0.y + (p1.y - p0.y) * t + in_n.y * kColHalf};
            // Local oriented square pillar (0.56 x 0.56 m) flush inside outer arcade edge
            const Vec2 c0{cc.x - u_hat.x * kColHalf - in_n.x * kColHalf, cc.y - u_hat.y * kColHalf - in_n.y * kColHalf};
            const Vec2 c1{cc.x + u_hat.x * kColHalf - in_n.x * kColHalf, cc.y + u_hat.y * kColHalf - in_n.y * kColHalf};
            const Vec2 c2{cc.x + u_hat.x * kColHalf + in_n.x * kColHalf, cc.y + u_hat.y * kColHalf + in_n.y * kColHalf};
            const Vec2 c3{cc.x - u_hat.x * kColHalf + in_n.x * kColHalf, cc.y - u_hat.y * kColHalf + in_n.y * kColHalf};
            emit_quad(out, smat, {c0.x, y0, c0.y}, {c1.x, y0, c1.y}, {c1.x, y1, c1.y}, {c0.x, y1, c0.y}, {0, 0}, {0.2f, 0}, {0.2f, 1}, {0, 1});
            emit_quad(out, smat, {c1.x, y0, c1.y}, {c2.x, y0, c2.y}, {c2.x, y1, c2.y}, {c1.x, y1, c1.y}, {0, 0}, {0.2f, 0}, {0.2f, 1}, {0, 1});
            emit_quad(out, smat, {c2.x, y0, c2.y}, {c3.x, y0, c3.y}, {c3.x, y1, c3.y}, {c2.x, y1, c2.y}, {0, 0}, {0.2f, 0}, {0.2f, 1}, {0, 1});
            emit_quad(out, smat, {c3.x, y0, c3.y}, {c0.x, y0, c0.y}, {c0.x, y1, c0.y}, {c3.x, y1, c3.y}, {0, 0}, {0.2f, 0}, {0.2f, 1}, {0, 1});
        }
        if (guardrail) {
            const float gy1 = std::min(y1 - 0.005f, y0 + 0.0115f);
            emit_quad(out, smat, {p0.x, y0, p0.y}, {p1.x, y0, p1.y}, {p1.x, gy1, p1.y}, {p0.x, gy1, p0.y},
                      {0.0f, 0.005f}, {1.0f, 0.005f}, {1.0f, 0.035f}, {0.0f, 0.035f});
        }
    }
}

void emit_through_void(std::vector<GpuTriangle>& out,
                       const ProcBuildingDesc& b,
                       const BuildingThroughVoidDesc& vd,
                       float uvs,
                       float h) {
    const size_t n = b.poly_xz.size();
    if (vd.edge_a >= n || vd.edge_b >= n || vd.edge_a == vd.edge_b) return;
    const float y0_r = std::clamp(vd.y0_rel, 0.0f, h);
    const float y1_r = std::clamp(vd.y1_rel, 0.0f, h);
    if (y1_r <= y0_r + 0.005f) return;
    const float y0 = b.y_base + y0_r;
    const float y1 = b.y_base + y1_r;
    const int mat = (vd.interior_mat >= 0) ? vd.interior_mat : b.wall_mat;

    const Vec2& a0 = b.poly_xz[vd.edge_a];
    const Vec2& a1 = b.poly_xz[(vd.edge_a + 1u) % n];
    const Vec2& b0 = b.poly_xz[vd.edge_b];
    const Vec2& b1 = b.poly_xz[(vd.edge_b + 1u) % n];
    Vec2 pa0{a0.x + (a1.x - a0.x) * std::clamp(vd.u0_a, 0.0f, 1.0f),
             a0.y + (a1.y - a0.y) * std::clamp(vd.u0_a, 0.0f, 1.0f)};
    Vec2 pa1{a0.x + (a1.x - a0.x) * std::clamp(vd.u1_a, 0.0f, 1.0f),
             a0.y + (a1.y - a0.y) * std::clamp(vd.u1_a, 0.0f, 1.0f)};
    Vec2 pb0{b0.x + (b1.x - b0.x) * std::clamp(vd.u1_b, 0.0f, 1.0f),
             b0.y + (b1.y - b0.y) * std::clamp(vd.u1_b, 0.0f, 1.0f)};
    Vec2 pb1{b0.x + (b1.x - b0.x) * std::clamp(vd.u0_b, 0.0f, 1.0f),
             b0.y + (b1.y - b0.y) * std::clamp(vd.u0_b, 0.0f, 1.0f)};
    // Guard against twisted sleeve (crossing chords): swap pb0/pb1 if diagonal pairing is shorter.
    const float d_straight = std::hypot(pa0.x - pb0.x, pa0.y - pb0.y) + std::hypot(pa1.x - pb1.x, pa1.y - pb1.y);
    const float d_swap = std::hypot(pa0.x - pb1.x, pa0.y - pb1.y) + std::hypot(pa1.x - pb0.x, pa1.y - pb0.y);
    if (d_swap < d_straight) std::swap(pb0, pb1);

    const float su = std::max(0.25f, std::hypot(pa1.x - pa0.x, pa1.y - pa0.y) / uvs);
    const float sd = std::max(0.25f, std::hypot(pb0.x - pa0.x, pb0.y - pa0.y) / uvs);
    const float sv = std::max(0.35f, (y1 - y0) / std::max(0.05f, b.uv_v));
    // Floor (+Y), ceiling (-Y), left wall, right wall (open on both ends)
    emit_quad(out, mat, {pa0.x, y0, pa0.y}, {pa1.x, y0, pa1.y}, {pb1.x, y0, pb1.y}, {pb0.x, y0, pb0.y},
              {0.0f, 0.0f}, {su, 0.0f}, {su, sd}, {0.0f, sd});
    emit_quad(out, mat, {pa0.x, y1, pa0.y}, {pb0.x, y1, pb0.y}, {pb1.x, y1, pb1.y}, {pa1.x, y1, pa1.y},
              {0.0f, 0.0f}, {sd, 0.0f}, {sd, su}, {0.0f, su});
    emit_quad(out, mat, {pa0.x, y0, pa0.y}, {pb0.x, y0, pb0.y}, {pb0.x, y1, pb0.y}, {pa0.x, y1, pa0.y},
              {0.0f, 0.0f}, {sd, 0.0f}, {sd, sv}, {0.0f, sv});
    emit_quad(out, mat, {pb1.x, y0, pb1.y}, {pa1.x, y0, pa1.y}, {pa1.x, y1, pa1.y}, {pb1.x, y1, pb1.y},
              {0.0f, 0.0f}, {sd, 0.0f}, {sd, sv}, {0.0f, sv});
    if ((vd.flags & 1u) != 0u) {
        const float gy1 = std::min(y1 - 0.005f, y0 + 0.0115f);
        emit_quad(out, mat, {pa0.x, y0, pa0.y}, {pa1.x, y0, pa1.y}, {pa1.x, gy1, pa1.y}, {pa0.x, gy1, pa0.y},
                  {0.0f, 0.005f}, {1.0f, 0.005f}, {1.0f, 0.035f}, {0.0f, 0.035f});
        emit_quad(out, mat, {pb1.x, y0, pb1.y}, {pb0.x, y0, pb0.y}, {pb0.x, gy1, pb0.y}, {pb1.x, gy1, pb1.y},
                  {0.0f, 0.005f}, {1.0f, 0.005f}, {1.0f, 0.035f}, {0.0f, 0.035f});
    }
}

void compute_bbox_local(Scene::BlasMesh& bm) noexcept {
    bm.bmin = {1e30f, 1e30f, 1e30f};
    bm.bmax = {-1e30f, -1e30f, -1e30f};
    for (const GpuTriangle& tri : bm.triangles) {
        const Vec3 p0 = tri.v0_u0.xyz();
        const Vec3 p1 = p0 + tri.e1_v0.xyz();
        const Vec3 p2 = p0 + tri.e2_u1.xyz();
        for (const Vec3& p : {p0, p1, p2}) {
            bm.bmin.x = std::min(bm.bmin.x, p.x);
            bm.bmin.y = std::min(bm.bmin.y, p.y);
            bm.bmin.z = std::min(bm.bmin.z, p.z);
            bm.bmax.x = std::max(bm.bmax.x, p.x);
            bm.bmax.y = std::max(bm.bmax.y, p.y);
            bm.bmax.z = std::max(bm.bmax.z, p.z);
        }
    }
}

std::vector<Vec3> simplify_stride(const std::vector<Vec3>& pts, size_t stride) {
    if (stride <= 1u || pts.size() <= 2u) return pts;
    std::vector<Vec3> out;
    out.reserve((pts.size() / stride) + 2u);
    for (size_t i = 0u; i < pts.size(); i += stride) {
        out.push_back(pts[i]);
    }
    if (out.back().x != pts.back().x || out.back().z != pts.back().z) {
        out.push_back(pts.back());
    }
    return out;
}

void emit_obb_prism(std::vector<GpuTriangle>& out, const ProcBuildingDesc& b) {
    const float h = b.y_top - b.y_base;
    if (h <= 0.005f) return;
    const float sv = std::max(0.35f, h / std::max(0.05f, b.uv_v));
    const float uvs = std::max(0.05f, b.uv_u);
    for (int i = 0; i < 4; ++i) {
        const Vec2& a = b.obb_xz[i];
        const Vec2& c = b.obb_xz[(i + 1) & 3];
        const float elen = std::hypot(c.x - a.x, c.y - a.y);
        if (elen < 1e-4f) continue;
        const float su = std::max(0.25f, elen / uvs);
        emit_quad(out, b.wall_mat,
                  {a.x, b.y_base, a.y}, {c.x, b.y_base, c.y},
                  {c.x, b.y_top, c.y}, {a.x, b.y_top, a.y},
                  {0.0f, 0.0f}, {su, 0.0f}, {su, sv}, {0.0f, sv});
    }
    emit_quad(out, b.roof_mat,
              {b.obb_xz[0].x, b.y_top, b.obb_xz[0].y},
              {b.obb_xz[1].x, b.y_top, b.obb_xz[1].y},
              {b.obb_xz[2].x, b.y_top, b.obb_xz[2].y},
              {b.obb_xz[3].x, b.y_top, b.obb_xz[3].y},
              {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f});
    if ((b.flags & 2u) != 0u) {
        emit_quad(out, b.roof_mat,
                  {b.obb_xz[3].x, b.y_base, b.obb_xz[3].y},
                  {b.obb_xz[2].x, b.y_base, b.obb_xz[2].y},
                  {b.obb_xz[1].x, b.y_base, b.obb_xz[1].y},
                  {b.obb_xz[0].x, b.y_base, b.obb_xz[0].y},
                  {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f});
    }
}

[[nodiscard]] float warp_axis_monotonic(float t, float cam_t, float strength) noexcept {
    // Strictly increasing monotonic mapping in [0, 1] concentrating vertices near `cam_t`.
    const float c = clampf(cam_t, 0.0f, 1.0f);
    const float d = t - c;
    float warped = c;
    if (d >= 0.0f) {
        const float span = std::max(1e-5f, 1.0f - c);
        const float u = clampf(d / span, 0.0f, 1.0f);
        warped = c + span * std::pow(u, 1.65f);
    } else {
        const float span = std::max(1e-5f, c);
        const float u = clampf(-d / span, 0.0f, 1.0f);
        warped = c - span * std::pow(u, 1.65f);
    }
    return clampf(t + (warped - t) * strength, 0.0f, 1.0f);
}

[[nodiscard]] float dist_to_sweep_xz(const ProcSweepDesc& s, Vec2 cam_xz) noexcept {
    return std::max(0.0f, std::hypot(s.center_xz.x - cam_xz.x, s.center_xz.y - cam_xz.y) - s.bound_r);
}

[[nodiscard]] size_t est_sweep_tris(const ProcSweepDesc& s, int lod) noexcept {
    const size_t raw_segs = (s.pts.size() >= 2u) ? (s.pts.size() - 1u) : 0u;
    if (raw_segs == 0u) return 0u;
    const size_t segs = (lod <= 1 && s.pts.size() >= 3u)
                            ? (raw_segs + raw_segs / 3u)
                            : raw_segs;
    if (lod == 0) {
        switch (s.profile) {
            case ProcSweepDesc::Profile::BoxDeck:   return segs * (s.barrier_h > 0.001f ? 32u : 20u);
            case ProcSweepDesc::Profile::UGuideway: return segs * 40u;
            case ProcSweepDesc::Profile::Skybridge: return segs * (s.roof_h > 0.005f ? 36u : 26u);
            case ProcSweepDesc::Profile::Wall:      return segs * (s.wall_h >= 0.015f ? 12u : 6u) + 4u;
            case ProcSweepDesc::Profile::Sidewalk:  return segs * 6u;
        }
    }
    if (lod == 1) return segs * 8u;
    return ((raw_segs + 3u) / 4u) * 6u;
}

} // namespace

void compute_building_obb_and_center(ProcBuildingDesc& b) {
    b.poly_xz = clean_poly_xz(b.poly_xz);
    const size_t n = b.poly_xz.size();
    if (n < 3u) {
        b.center_xz = {0.0f, 0.0f};
        return;
    }
    float sx = 0.0f, sz = 0.0f;
    for (const Vec2& p : b.poly_xz) {
        sx += p.x;
        sz += p.y;
    }
    b.center_xz = {sx / static_cast<float>(n), sz / static_cast<float>(n)};

    float best_area = 1e30f;
    const size_t step = std::max<size_t>(1u, n / 12u);
    for (size_t i = 0u; i < n; i += step) {
        const Vec2& a = b.poly_xz[i];
        const Vec2& c = b.poly_xz[(i + 1u) % n];
        const float ex = c.x - a.x;
        const float ez = c.y - a.y;
        const float elen = std::hypot(ex, ez);
        if (elen < 1e-5f) continue;
        const float ux = ex / elen, uz = ez / elen;
        const float vx = -uz, vz = ux;
        float mn_u = 1e30f, mx_u = -1e30f, mn_v = 1e30f, mx_v = -1e30f;
        for (const Vec2& p : b.poly_xz) {
            const float du = p.x * ux + p.y * uz;
            const float dv = p.x * vx + p.y * vz;
            mn_u = std::min(mn_u, du); mx_u = std::max(mx_u, du);
            mn_v = std::min(mn_v, dv); mx_v = std::max(mx_v, dv);
        }
        const float area = (mx_u - mn_u) * (mx_v - mn_v);
        if (area < best_area) {
            best_area = area;
            b.obb_xz[0] = {mn_u * ux + mn_v * vx, mn_u * uz + mn_v * vz};
            b.obb_xz[1] = {mx_u * ux + mn_v * vx, mx_u * uz + mn_v * vz};
            b.obb_xz[2] = {mx_u * ux + mx_v * vx, mx_u * uz + mx_v * vz};
            b.obb_xz[3] = {mn_u * ux + mx_v * vx, mn_u * uz + mx_v * vz};
        }
    }
    if (best_area >= 1e29f) {
        float mnx = 1e30f, mxx = -1e30f, mnz = 1e30f, mxz = -1e30f;
        for (const Vec2& p : b.poly_xz) {
            mnx = std::min(mnx, p.x); mxx = std::max(mxx, p.x);
            mnz = std::min(mnz, p.y); mxz = std::max(mxz, p.y);
        }
        b.obb_xz[0] = {mnx, mnz};
        b.obb_xz[1] = {mxx, mnz};
        b.obb_xz[2] = {mxx, mxz};
        b.obb_xz[3] = {mnx, mxz};
    }
    float obb_area = 0.0f;
    for (int i = 0; i < 4; ++i) {
        const Vec2& a = b.obb_xz[i];
        const Vec2& c = b.obb_xz[(i + 1) & 3];
        obb_area += a.x * c.y - c.x * a.y;
    }
    if (obb_area > 0.0f) {
        std::swap(b.obb_xz[1], b.obb_xz[3]);
    }
}

void compute_sweep_bounds(ProcSweepDesc& s) {
    if (s.pts.empty()) {
        s.center_xz = {0.0f, 0.0f};
        s.bound_r = 0.0f;
        return;
    }
    float mnx = 1e30f, mxx = -1e30f, mnz = 1e30f, mxz = -1e30f;
    for (const Vec3& p : s.pts) {
        mnx = std::min(mnx, p.x); mxx = std::max(mxx, p.x);
        mnz = std::min(mnz, p.z); mxz = std::max(mxz, p.z);
    }
    s.center_xz = {0.5f * (mnx + mxx), 0.5f * (mnz + mxz)};
    s.bound_r = 0.5f * std::hypot(mxx - mnx, mxz - mnz) + s.width * 0.5f;
}

void generate_proc_building(std::vector<GpuTriangle>& out, const ProcBuildingDesc& b, int lod, uint32_t obj_id) {
    const float h = b.y_top - b.y_base;
    if (h <= 0.005f) return;
    const size_t start_idx = out.size();
    const float obj_id_f = static_cast<float>(obj_id);
    auto stamp_obj_id = [&]() noexcept {
        if (obj_id == 0u) return;
        for (size_t k = start_idx; k < out.size(); ++k) {
            out[k].mat_pad.y = obj_id_f;
        }
    };
    if (lod >= 2 || (lod == 1 && h < 0.24f) || b.poly_xz.size() < 3u) {
        emit_obb_prism(out, b);
        stamp_obj_id();
        return;
    }
    const auto& pts = b.poly_xz;
    const size_t n = pts.size();
    const float uvs = std::max(0.05f, b.uv_u);
    const bool use_concave = (lod == 0) && (!b.holes.empty() || !b.recesses.empty() || !b.through_voids.empty());
    if (!use_concave) {
        const float sv = std::max(0.35f, h / std::max(0.05f, b.uv_v));
        for (size_t i = 0u; i < n; ++i) {
            const Vec2& a = pts[i];
            const Vec2& c = pts[(i + 1u) % n];
            const float elen = std::hypot(c.x - a.x, c.y - a.y);
            if (elen < 1e-4f) continue;
            const float su = std::max(0.25f, elen / uvs);
            emit_quad(out, b.wall_mat,
                      {a.x, b.y_base, a.y}, {c.x, b.y_base, c.y},
                      {c.x, b.y_top, c.y}, {a.x, b.y_top, a.y},
                      {0.0f, 0.0f}, {su, 0.0f}, {su, sv}, {0.0f, sv});
        }
    } else {
        std::vector<std::vector<EdgeCutout2D>> edge_cuts(n);
        for (const auto& rc : b.recesses) {
            if (rc.edge_index >= n || rc.depth <= 0.002f) continue;
            const float u0 = std::clamp(rc.u0_frac, 0.0f, 1.0f);
            const float u1 = std::clamp(rc.u1_frac, 0.0f, 1.0f);
            const float y0 = b.y_base + std::clamp(rc.y0_rel, 0.0f, h);
            const float y1 = b.y_base + std::clamp(rc.y1_rel, 0.0f, h);
            if (u1 > u0 + 1e-3f && y1 > y0 + 0.005f) {
                edge_cuts[rc.edge_index].push_back(EdgeCutout2D{u0, u1, y0, y1});
            }
        }
        for (const auto& vd : b.through_voids) {
            if (vd.edge_a >= n || vd.edge_b >= n || vd.edge_a == vd.edge_b) continue;
            const float y0 = b.y_base + std::clamp(vd.y0_rel, 0.0f, h);
            const float y1 = b.y_base + std::clamp(vd.y1_rel, 0.0f, h);
            if (y1 <= y0 + 0.005f) continue;
            const float u0a = std::clamp(vd.u0_a, 0.0f, 1.0f), u1a = std::clamp(vd.u1_a, 0.0f, 1.0f);
            const float u0b = std::clamp(vd.u0_b, 0.0f, 1.0f), u1b = std::clamp(vd.u1_b, 0.0f, 1.0f);
            if (u1a > u0a + 1e-3f && u1b > u0b + 1e-3f) {
                edge_cuts[vd.edge_a].push_back(EdgeCutout2D{u0a, u1a, y0, y1});
                edge_cuts[vd.edge_b].push_back(EdgeCutout2D{u0b, u1b, y0, y1});
            }
        }
        for (size_t i = 0u; i < n; ++i) {
            emit_carved_wall_edge(out, b.wall_mat, pts[i], pts[(i + 1u) % n], b.y_base, b.y_top, uvs, b.uv_v, edge_cuts[i]);
        }
        for (const auto& rc : b.recesses) emit_building_recess(out, b, rc, uvs, h);
        for (const auto& vd : b.through_voids) emit_through_void(out, b, vd, uvs, h);
        if (!b.holes.empty()) emit_building_holes(out, b, uvs, h);
    }

    if (lod == 0 && b.roof_shape != 0u && n >= 3u && b.holes.empty()) {
        const float peak_h = (b.roof_shape == 3u) ? std::min(h * 0.35f, 0.22f) : std::min(h * 0.25f, 0.14f);
        const Vec3 apex{b.center_xz.x, b.y_top + peak_h, b.center_xz.y};
        for (size_t i = 0u; i < n; ++i) {
            const Vec2& a = pts[i];
            const Vec2& c = pts[(i + 1u) % n];
            emit_tri(out, b.roof_mat, {a.x, b.y_top, a.y}, {c.x, b.y_top, c.y}, apex, {0, 0}, {1, 0}, {0.5f, 1.0f});
        }
    } else {
        std::vector<Vec2> roof_verts;
        std::vector<int> tris;
        if (lod == 0 && !b.holes.empty()) {
            triangulate_ccw_with_holes_xz(pts, b.holes, roof_verts, tris);
        } else {
            roof_verts = pts;
            triangulate_ccw_xz(pts, tris);
        }
        for (size_t i = 0u; i + 2u < tris.size(); i += 3u) {
            const Vec2& a = roof_verts[static_cast<size_t>(tris[i])];
            const Vec2& c = roof_verts[static_cast<size_t>(tris[i + 1u])];
            const Vec2& d = roof_verts[static_cast<size_t>(tris[i + 2u])];
            emit_tri(out, b.roof_mat,
                     {a.x, b.y_top, a.y}, {c.x, b.y_top, c.y}, {d.x, b.y_top, d.y},
                     {a.x * 0.25f, a.y * 0.25f}, {c.x * 0.25f, c.y * 0.25f}, {d.x * 0.25f, d.y * 0.25f});
        }
        if ((b.flags & 2u) != 0u) {
            for (size_t i = 0u; i + 2u < tris.size(); i += 3u) {
                const Vec2& a = roof_verts[static_cast<size_t>(tris[i])];
                const Vec2& c = roof_verts[static_cast<size_t>(tris[i + 1u])];
                const Vec2& d = roof_verts[static_cast<size_t>(tris[i + 2u])];
                emit_tri(out, b.roof_mat,
                         {a.x, b.y_base, a.y}, {d.x, b.y_base, d.y}, {c.x, b.y_base, c.y},
                         {a.x * 0.25f, a.y * 0.25f}, {d.x * 0.25f, d.y * 0.25f}, {c.x * 0.25f, c.y * 0.25f});
            }
        }
    }

    // Building Technical Code Art. 38: height-tiered rooftop parapet (1.15 m <10F, 1.35 m >=10F) + 26 cm concrete coping cap
    if (lod == 0 && b.roof_shape == 0u && h >= 0.08f && n >= 3u) {
        const float par_h = (h >= 0.30f) ? 0.0135f : 0.0115f;
        const float y_par = b.y_top + par_h;
        constexpr float kCapW = 0.0026f;
        for (size_t i = 0u; i < n; ++i) {
            const Vec2& a = pts[i];
            const Vec2& c = pts[(i + 1u) % n];
            const float ex = c.x - a.x;
            const float ez = c.y - a.y;
            const float elen = std::hypot(ex, ez);
            if (elen < 1e-4f) continue;
            const float pu = std::max(0.25f, elen / uvs);
            // Inward normal for CCW floor-edge winding in +Y-up XZ
            const float in_x = ez / elen;
            const float in_z = -ex / elen;
            const Vec3 p_out0{a.x, y_par, a.y};
            const Vec3 p_out1{c.x, y_par, c.y};
            const Vec3 p_in1{c.x + in_x * kCapW, y_par, c.y + in_z * kCapW};
            const Vec3 p_in0{a.x + in_x * kCapW, y_par, a.y + in_z * kCapW};
            emit_quad(out, b.wall_mat,
                      {a.x, b.y_top, a.y}, {c.x, b.y_top, c.y}, p_out1, p_out0,
                      {0.0f, 0.005f}, {pu, 0.005f}, {pu, 0.035f}, {0.0f, 0.035f});
            emit_quad(out, b.wall_mat, p_out0, p_out1, p_in1, p_in0,
                      {0.0f, 0.005f}, {pu, 0.005f}, {pu, 0.035f}, {0.0f, 0.035f});
        }
    }

    // Taipei Building Mgmt Autonomy Ordinance Art. 7: 4.05 m ground-floor / arcade (騎樓) belt cornice (clears 3.85 m arcade)
    if (lod == 0 && h >= 0.075f && n >= 3u && b.recesses.empty() && b.through_voids.empty()) {
        const float cy0 = b.y_base + 0.0405f;
        const float cy1 = cy0 + 0.0026f;
        constexpr float kProj = 0.0010f;
        for (size_t i = 0u; i < n; ++i) {
            const Vec2& a = pts[i];
            const Vec2& c = pts[(i + 1u) % n];
            const float ex = c.x - a.x;
            const float ez = c.y - a.y;
            const float elen = std::hypot(ex, ez);
            if (elen < 1e-4f) continue;
            // Outward XZ normal matching CCW floor-edge winding
            const float nx = -ez / elen;
            const float nz = ex / elen;
            const Vec3 p0{a.x + nx * kProj, cy0, a.y + nz * kProj};
            const Vec3 p1{c.x + nx * kProj, cy0, c.y + nz * kProj};
            const Vec3 p2{c.x + nx * kProj, cy1, c.y + nz * kProj};
            const Vec3 p3{a.x + nx * kProj, cy1, a.y + nz * kProj};
            const float pu = std::max(0.25f, elen / uvs);
            emit_quad(out, b.wall_mat, p0, p1, p2, p3,
                      {0.0f, 0.005f}, {pu, 0.005f}, {pu, 0.035f}, {0.0f, 0.035f});
        }
    }

    // Building Technical Code Art. 243: high-rise (>= 16F / 48 m) mid-tower refuge / mechanical floor spandrel band
    if (lod == 0 && h >= 0.48f && n >= 3u && b.recesses.empty() && b.through_voids.empty()) {
        const float my0 = b.y_base + h * 0.55f;
        const float my1 = my0 + 0.0075f;
        constexpr float kMProj = 0.0009f;
        for (size_t i = 0u; i < n; ++i) {
            const Vec2& a = pts[i];
            const Vec2& c = pts[(i + 1u) % n];
            const float ex = c.x - a.x;
            const float ez = c.y - a.y;
            const float elen = std::hypot(ex, ez);
            if (elen < 1e-4f) continue;
            const float nx = -ez / elen;
            const float nz = ex / elen;
            const float pu = std::max(0.25f, elen / uvs);
            emit_quad(out, b.wall_mat,
                      {a.x + nx * kMProj, my0, a.y + nz * kMProj},
                      {c.x + nx * kMProj, my0, c.y + nz * kMProj},
                      {c.x + nx * kMProj, my1, c.y + nz * kMProj},
                      {a.x + nx * kMProj, my1, a.y + nz * kMProj},
                      {0.0f, 0.005f}, {pu, 0.005f}, {pu, 0.035f}, {0.0f, 0.035f});
        }
    }

    if (lod == 0 && (b.flags & 1u) != 0u && h >= 0.26f && n >= 4u) {
        const Vec2 e0 = b.obb_xz[1] - b.obb_xz[0];
        const Vec2 e1 = b.obb_xz[3] - b.obb_xz[0];
        const float len0 = std::hypot(e0.x, e0.y);
        const float len1 = std::hypot(e1.x, e1.y);
        float poly_area2 = 0.0f;
        for (size_t i = 0u; i < n; ++i) {
            const Vec2& p0 = pts[i];
            const Vec2& p1 = pts[(i + 1u) % n];
            poly_area2 += p0.x * p1.y - p1.x * p0.y;
        }
        const float poly_area = 0.5f * std::fabs(poly_area2);
        const float obb_area = len0 * len1;
        if (len0 >= 0.18f && len1 >= 0.18f && obb_area > 1e-5f && poly_area >= 0.72f * obb_area) {
            const Vec2 u0 = e0 * (1.0f / len0);
            Vec2 u1 = e1 * (1.0f / len1);
            // Ensure (u0, u1) yields CCW winding in XZ (u0.x*u1.y - u0.y*u1.x < 0 -> +Y top normal)
            if (u0.x * u1.y - u0.y * u1.x > 0.0f) {
                u1 = u1 * -1.0f;
            }
            const Vec2 oc = (b.obb_xz[0] + b.obb_xz[2]) * 0.5f;
            const float h0 = std::min(0.22f, len0 * 0.22f);
            const float h1 = std::min(0.22f, len1 * 0.22f);
            const float ch = std::min(0.045f, h * 0.08f);
            const Vec2 c0 = oc - u0 * h0 - u1 * h1;
            const Vec2 c1 = oc + u0 * h0 - u1 * h1;
            const Vec2 c2 = oc + u0 * h0 + u1 * h1;
            const Vec2 c3 = oc - u0 * h0 + u1 * h1;
            const float yt = b.y_top + ch;
            const float su = std::max(0.25f, h0 * 2.0f * 18.0f);
            const float sw = std::max(0.25f, h1 * 2.0f * 18.0f);
            const float csv = std::max(0.25f, ch * 18.0f);
            emit_quad(out, b.roof_mat, {c0.x, b.y_top, c0.y}, {c1.x, b.y_top, c1.y}, {c1.x, yt, c1.y}, {c0.x, yt, c0.y}, {0, 0}, {su, 0}, {su, csv}, {0, csv});
            emit_quad(out, b.roof_mat, {c1.x, b.y_top, c1.y}, {c2.x, b.y_top, c2.y}, {c2.x, yt, c2.y}, {c1.x, yt, c1.y}, {0, 0}, {sw, 0}, {sw, csv}, {0, csv});
            emit_quad(out, b.roof_mat, {c2.x, b.y_top, c2.y}, {c3.x, b.y_top, c3.y}, {c3.x, yt, c3.y}, {c2.x, yt, c2.y}, {0, 0}, {su, 0}, {su, csv}, {0, csv});
            emit_quad(out, b.roof_mat, {c3.x, b.y_top, c3.y}, {c0.x, b.y_top, c0.y}, {c0.x, yt, c0.y}, {c3.x, yt, c3.y}, {0, 0}, {sw, 0}, {sw, csv}, {0, csv});
            emit_quad(out, b.roof_mat, {c0.x, yt, c0.y}, {c1.x, yt, c1.y}, {c2.x, yt, c2.y}, {c3.x, yt, c3.y}, {0, 0}, {su, 0}, {su, sw}, {0, sw});
        }
    }
    stamp_obj_id();
}

void generate_proc_sweep_lod(Scene& scene, const ProcSweepDesc& desc, int lod) {
    if (lod <= 0) {
        generate_proc_sweep(scene, desc);
        return;
    }
    const std::vector<Vec3> pts = (lod == 1)
                                      ? subdivide_smooth_polyline(desc.pts, 6.5f, 4)
                                      : simplify_stride(desc.pts, 4u);
    if (pts.size() < 2u || desc.width <= 1e-4f) return;
    std::vector<Vec2> miter;
    std::vector<float> s_cum;
    compute_miter_and_s(pts, miter, s_cum);
    if (s_cum.back() < 0.005f) return;

    const size_t n = pts.size();
    const float hw = desc.width * 0.5f;
    const float d = std::max(0.006f, desc.depth);
    std::vector<Vec3> lt(n), rt(n), lb(n), rb(n);
    const float top_off = (desc.profile == ProcSweepDesc::Profile::Wall) ? desc.wall_h : 0.0f;
    const float bot_off = (desc.profile == ProcSweepDesc::Profile::Wall) ? -d : -d;
    const int side_mat = (desc.profile == ProcSweepDesc::Profile::Sidewalk) ? desc.mat_parapet : desc.mat_side;
    for (size_t i = 0u; i < n; ++i) {
        lt[i] = {pts[i].x - miter[i].x * hw, pts[i].y + top_off, pts[i].z - miter[i].y * hw};
        rt[i] = {pts[i].x + miter[i].x * hw, pts[i].y + top_off, pts[i].z + miter[i].y * hw};
        lb[i] = {pts[i].x - miter[i].x * hw, pts[i].y + bot_off, pts[i].z - miter[i].y * hw};
        rb[i] = {pts[i].x + miter[i].x * hw, pts[i].y + bot_off, pts[i].z + miter[i].y * hw};
    }
    auto& tris = scene.triangles;
    emit_ribbon(tris, desc.mat_top, lt, rt, s_cum, kUvMin, kUvMax, desc.uv_v, false);
    emit_ribbon(tris, side_mat, lb, lt, s_cum, 0.0f, 1.0f, 4.0f, false);
    emit_ribbon(tris, side_mat, rt, rb, s_cum, 0.0f, 1.0f, 4.0f, false);
    if (lod == 1 && desc.profile != ProcSweepDesc::Profile::Wall) {
        emit_ribbon(tris, side_mat, lb, rb, s_cum, 0.0f, 1.0f, 3.0f, true);
    }
    scene.dirty = true;
}

void generate_proc_pillar_lod(Scene& scene, const ProcPillarDesc& desc, ProcBlasCache& cache, int lod) {
    if (lod <= 0) {
        generate_proc_pillar(scene, desc, cache);
        return;
    }
    // Degraded far pier: compact 4-sided box shaft + cap beam (~3.5x fewer BLAS triangles).
    const float h_q = std::clamp(std::round(desc.height / 0.020f) * 0.020f, 0.020f, 0.28f);
    const float w_q = std::clamp(std::round(desc.cap_w / 0.030f) * 0.030f, 0.020f, 0.26f);
    char key_buf[96];
    std::snprintf(key_buf, sizeof(key_buf), "L1|%d|%d|%d|%d|%d",
                  static_cast<int>(desc.style),
                  static_cast<int>(std::round(h_q * 1000.0f)),
                  static_cast<int>(std::round(w_q * 1000.0f)),
                  desc.mat_main, desc.mat_trim);
    const std::string key(key_buf);
    int blas_idx = -1;
    if (const auto it = cache.pillar_blas.find(key); it != cache.pillar_blas.end()) {
        blas_idx = it->second;
    } else {
        Scene::BlasMesh bm{};
        const float hw = w_q * 0.5f;
        const float sw = std::clamp(w_q * 0.14f, 0.004f, 0.013f);
        emit_box_local(bm.triangles, desc.mat_main, -hw, hw, -0.010f, 0.0f, -0.010f, 0.010f);
        if (desc.style == ProcPillarDesc::Style::Portal) {
            for (float s : {-1.0f, 1.0f}) {
                const float cx = s * w_q * 0.38f;
                emit_box_local(bm.triangles, desc.mat_main, cx - sw, cx + sw, -h_q, -0.010f, -sw, sw);
            }
        } else {
            emit_box_local(bm.triangles, desc.mat_main, -sw, sw, -h_q, -0.010f, -sw, sw);
        }
        compute_bbox_local(bm);
        blas_idx = static_cast<int>(scene.blas_meshes.size());
        scene.blas_meshes.push_back(std::move(bm));
        cache.pillar_blas[key] = blas_idx;
    }
    scene.pending_instances.push_back(Scene::PendingInstance{
        .blas_index = blas_idx,
        .pos = desc.top_pos,
        .scale = 1.0f,
        .rot_y_deg = desc.rot_y_deg,
        .mat_override = -1,
    });
    scene.dirty = true;
}

void generate_proc_station_lod(Scene& scene, const ProcStationDesc& desc, ProcBlasCache& cache, int lod) {
    if (lod <= 0) {
        generate_proc_station(scene, desc, cache);
        return;
    }
    // Degraded far station: clean glass box + canopy roof + accent fascia + 2 box piers.
    const float len_q = std::clamp(std::round(desc.length / 0.20f) * 0.20f, 0.60f, 1.20f);
    const float wid_q = std::clamp(std::round(desc.width / 0.04f) * 0.04f, 0.18f, 0.28f);
    const float dh_q = std::clamp(std::round(desc.deck_h / 0.02f) * 0.02f, 0.08f, 0.16f);
    char key_buf[128];
    std::snprintf(key_buf, sizeof(key_buf), "L1|%d|%d|%d|%d|%d|%d|%d",
                  static_cast<int>(std::round(len_q * 100.0f)),
                  static_cast<int>(std::round(wid_q * 100.0f)),
                  static_cast<int>(std::round(dh_q * 100.0f)),
                  desc.mat_side, desc.mat_glass, desc.mat_roof, desc.mat_accent);
    const std::string key(key_buf);
    int blas_idx = -1;
    if (const auto it = cache.station_blas.find(key); it != cache.station_blas.end()) {
        blas_idx = it->second;
    } else {
        Scene::BlasMesh bm{};
        const float hl = len_q * 0.5f;
        const float hw = wid_q * 0.5f;
        const float conc_y = std::max(0.051f, dh_q - 0.042f);
        const float roof_y = dh_q + 0.056f;
        for (float zf : {-0.32f, 0.32f}) {
            emit_box_local(bm.triangles, desc.mat_side, -hw * 0.45f, hw * 0.45f, -0.025f, conc_y, len_q * zf - 0.015f, len_q * zf + 0.015f);
        }
        emit_box_local(bm.triangles, desc.mat_glass, -hw * 0.94f, hw * 0.94f, conc_y, roof_y, -hl * 0.96f, hl * 0.96f);
        emit_box_local(bm.triangles, desc.mat_roof, -hw - 0.016f, hw + 0.016f, roof_y, roof_y + 0.006f, -hl - 0.012f, hl + 0.012f);
        emit_box_local(bm.triangles, desc.mat_accent, -hw - 0.018f, hw + 0.018f, roof_y - 0.002f, roof_y + 0.005f, -hl - 0.013f, hl + 0.013f);
        compute_bbox_local(bm);
        blas_idx = static_cast<int>(scene.blas_meshes.size());
        scene.blas_meshes.push_back(std::move(bm));
        cache.station_blas[key] = blas_idx;
    }
    scene.pending_instances.push_back(Scene::PendingInstance{
        .blas_index = blas_idx,
        .pos = desc.ground_pos,
        .scale = 1.0f,
        .rot_y_deg = desc.rot_y_deg,
        .mat_override = -1,
    });
    scene.dirty = true;
}

void generate_proc_terrain_dem(Scene& scene, const ProcTerrainDemDesc& desc, Vec2 cam_xz) {
    if (!desc.enabled || scene.ground_rtg_bytes.size() < sizeof(RtgHeader)) return;
    RtgHeader hdr{};
    std::memcpy(&hdr, scene.ground_rtg_bytes.data(), sizeof(RtgHeader));
    if (std::memcmp(hdr.magic, "RTG1", 4) != 0 || hdr.dem_nx < 2u || hdr.dem_nz < 2u ||
        hdr.x1 <= hdr.x0 || hdr.z1 <= hdr.z0) {
        return;
    }
    const size_t dem_bytes_need = static_cast<size_t>(hdr.dem_nx) * static_cast<size_t>(hdr.dem_nz) * 2u;
    const std::span<const uint8_t> comp_span(scene.ground_rtg_bytes.data() + sizeof(RtgHeader),
                                             scene.ground_rtg_bytes.size() - sizeof(RtgHeader));
    std::vector<uint8_t> raw_buf;
    std::span<const uint8_t> payload;
    if ((hdr.flags & 1u) != 0u) {
        if (!inflate_zlib(comp_span, raw_buf, static_cast<size_t>(hdr.payload_raw_size))) return;
        payload = raw_buf;
    } else {
        payload = comp_span;
    }
    if (payload.size() < dem_bytes_need) return;

    auto sample_dem = [&](float x, float z) noexcept -> float {
        const float fx = clampf((x - hdr.x0) / (hdr.x1 - hdr.x0), 0.0f, 1.0f) * static_cast<float>(hdr.dem_nx - 1u);
        const float fz = clampf((z - hdr.z0) / (hdr.z1 - hdr.z0), 0.0f, 1.0f) * static_cast<float>(hdr.dem_nz - 1u);
        const uint32_t i0 = std::min(static_cast<uint32_t>(fx), hdr.dem_nx - 2u);
        const uint32_t j0 = std::min(static_cast<uint32_t>(fz), hdr.dem_nz - 2u);
        const float tx = fx - static_cast<float>(i0);
        const float tz = fz - static_cast<float>(j0);
        auto load_dm = [&](uint32_t ix, uint32_t iz) noexcept -> float {
            const size_t off = (static_cast<size_t>(iz) * static_cast<size_t>(hdr.dem_nx) + static_cast<size_t>(ix)) * 2u;
            uint16_t dm = 0u;
            std::memcpy(&dm, payload.data() + off, 2u);
            return static_cast<float>(dm) * 0.001f;
        };
        const float h00 = load_dm(i0, j0);
        const float h10 = load_dm(i0 + 1u, j0);
        const float h01 = load_dm(i0, j0 + 1u);
        const float h11 = load_dm(i0 + 1u, j0 + 1u);
        return (h00 * (1.0f - tx) + h10 * tx) * (1.0f - tz) + (h01 * (1.0f - tx) + h11 * tx) * tz;
    };

    const int nx = std::clamp(desc.nx, 16, 256);
    const int nz = std::clamp(desc.nz, 16, 256);
    const int mat_idx = (desc.ground_mat >= 0) ? desc.ground_mat : std::max(0, scene.ground_mat_index);
    const float cam_tx = (cam_xz.x - hdr.x0) / (hdr.x1 - hdr.x0);
    const float cam_tz = (cam_xz.y - hdr.z0) / (hdr.z1 - hdr.z0);
    const float warp_str = 0.55f;

    std::vector<float> xs(static_cast<size_t>(nx + 1)), zs(static_cast<size_t>(nz + 1));
    std::vector<float> fxs(static_cast<size_t>(nx + 1)), fzs(static_cast<size_t>(nz + 1));
    for (int ix = 0; ix <= nx; ++ix) {
        const float t = static_cast<float>(ix) / static_cast<float>(nx);
        fxs[static_cast<size_t>(ix)] = warp_axis_monotonic(t, cam_tx, warp_str);
        xs[static_cast<size_t>(ix)] = hdr.x0 + (hdr.x1 - hdr.x0) * fxs[static_cast<size_t>(ix)];
    }
    for (int iz = 0; iz <= nz; ++iz) {
        const float t = static_cast<float>(iz) / static_cast<float>(nz);
        fzs[static_cast<size_t>(iz)] = warp_axis_monotonic(t, cam_tz, warp_str);
        zs[static_cast<size_t>(iz)] = hdr.z0 + (hdr.z1 - hdr.z0) * fzs[static_cast<size_t>(iz)];
    }

    const size_t stride_x = static_cast<size_t>(nx + 1);
    std::vector<float> hs(static_cast<size_t>(nz + 1) * stride_x);
    for (int iz = 0; iz <= nz; ++iz) {
        for (int ix = 0; ix <= nx; ++ix) {
            hs[static_cast<size_t>(iz) * stride_x + static_cast<size_t>(ix)] =
                sample_dem(xs[static_cast<size_t>(ix)], zs[static_cast<size_t>(iz)]);
        }
    }

    auto& tris = scene.triangles;
    tris.reserve(tris.size() + static_cast<size_t>(nx) * static_cast<size_t>(nz) * 2u);
    for (int iz = 0; iz < nz; ++iz) {
        const float z0 = zs[static_cast<size_t>(iz)];
        const float z1 = zs[static_cast<size_t>(iz + 1)];
        const float v0 = 0.999f - 0.998f * fzs[static_cast<size_t>(iz)];
        const float v1 = 0.999f - 0.998f * fzs[static_cast<size_t>(iz + 1)];
        for (int ix = 0; ix < nx; ++ix) {
            const float x0 = xs[static_cast<size_t>(ix)];
            const float x1 = xs[static_cast<size_t>(ix + 1)];
            const float u0 = 0.001f + 0.998f * fxs[static_cast<size_t>(ix)];
            const float u1 = 0.001f + 0.998f * fxs[static_cast<size_t>(ix + 1)];
            const float h00 = hs[static_cast<size_t>(iz) * stride_x + static_cast<size_t>(ix)];
            const float h10 = hs[static_cast<size_t>(iz) * stride_x + static_cast<size_t>(ix + 1)];
            const float h01 = hs[static_cast<size_t>(iz + 1) * stride_x + static_cast<size_t>(ix)];
            const float h11 = hs[static_cast<size_t>(iz + 1) * stride_x + static_cast<size_t>(ix + 1)];
            emit_quad(tris, mat_idx,
                      {x0, h01, z1}, {x1, h11, z1}, {x1, h10, z0}, {x0, h00, z0},
                      {u0, v1}, {u1, v1}, {u1, v0}, {u0, v0});
        }
    }
}

void rebuild_scene_from_blueprint(Scene& scene, int tri_budget) {
    if (!scene.blueprint) return;
    scene.detect_sign_blases();
    const SceneBlueprint& bp = *scene.blueprint;
    const Vec3 cam_pos = scene.camera.position();
    const Vec2 cam_xz{cam_pos.x, cam_pos.z};
    const Vec3 cam_fwd = scene.camera.forward();
    const float fwd_len = std::hypot(cam_fwd.x, cam_fwd.z);
    const bool has_fwd = (fwd_len > 0.08f);
    const Vec2 cam_fwd_xz = has_fwd ? Vec2{cam_fwd.x / fwd_len, cam_fwd.z / fwd_len} : Vec2{0.0f, -1.0f};
    const int budget = std::max(2000, tri_budget);

    // Precompute building distances & view-cone flags once (zero std::hypot inside binary search!)
    struct BldEval {
        float d;
        float h;
        bool behind_far;
    };
    const size_t nb = bp.buildings.size();
    std::vector<BldEval> bld_evals(nb);
    if (nb > 0u) {
        auto eval_chunk = [&](size_t b0, size_t b1) {
            for (size_t i = b0; i < b1; ++i) {
                const auto& b = bp.buildings[i];
                const float dx = b.center_xz.x - cam_xz.x;
                const float dz = b.center_xz.y - cam_xz.y;
                const float d = std::hypot(dx, dz);
                const float dot_fwd = has_fwd
                    ? ((dx * cam_fwd_xz.x + dz * cam_fwd_xz.y) / std::max(d, 1e-4f))
                    : 1.0f;
                bld_evals[i] = BldEval{d, b.y_top - b.y_base, has_fwd && dot_fwd < -0.22f};
            }
        };
#ifndef __wasm__
        if (nb >= 4096u) {
            unsigned int nth = std::thread::hardware_concurrency();
            if (nth == 0u) nth = 4u;
            const size_t workers = std::min<size_t>(nth, std::max<size_t>(1u, nb / 2048u));
            const size_t chunk = (nb + workers - 1u) / workers;
            std::vector<std::thread> ths;
            ths.reserve(workers - 1u);
            for (size_t wi = 1u; wi < workers; ++wi) {
                const size_t b0 = wi * chunk;
                const size_t b1 = std::min(nb, b0 + chunk);
                ths.emplace_back([&, b0, b1]() { eval_chunk(b0, b1); });
            }
            eval_chunk(0u, std::min(nb, chunk));
            for (auto& th : ths) th.join();
        } else {
            eval_chunk(0u, nb);
        }
#else
        eval_chunk(0u, nb);
#endif
    }

    auto bld_lod_for = [&](size_t idx, float q) noexcept -> int {
        const BldEval& e = bld_evals[idx];
        if (e.d <= 4.5f * q) return 0;
        if (e.behind_far) return (e.d <= 14.0f) ? 2 : -1;
        if (e.d <= 5.5f * q) return 0;
        if (e.d <= 20.0f * q) return 1;
        if (e.d <= 125.0f * q) return 2;
        return (e.h / std::max(e.d, 0.01f) >= 0.0008f / q) ? 2 : -1;
    };

    auto est_bld_tris = [&](const ProcBuildingDesc& b, int lod) noexcept -> size_t {
        if (lod < 0) return 0u;
        if (lod >= 2 || (lod == 1 && (b.y_top - b.y_base) < 0.24f)) {
            return ((b.flags & 2u) != 0u) ? 12u : 10u;
        }
        const size_t n = std::max<size_t>(3u, b.poly_xz.size());
        size_t t = n * 2u + (n - 2u);
        if (lod == 0 && b.roof_shape == 0u && (b.y_top - b.y_base) >= 0.08f) t += n * 4u;
        if (lod == 0 && (b.y_top - b.y_base) >= 0.075f) t += n * 2u;
        if (lod == 0 && (b.y_top - b.y_base) >= 0.48f) t += n * 2u;
        if (lod == 0 && (b.flags & 1u) != 0u && (b.y_top - b.y_base) >= 0.26f) t += 10u;
        if (lod == 0) {
            const float bh = std::max(0.0f, b.y_top - b.y_base);
            for (const auto& hd : b.holes) {
                const size_t hm = hd.poly_xz.size();
                if (hm < 3u) continue;
                t += hm * 3u; // inward walls + bridge-cut roof delta
                if ((hd.flags & 2u) != 0u) t += hm * 4u;
                if (hd.y_floor_rel > 0.001f || (hd.flags & 1u) != 0u) t += hm - 2u;
            }
            for (const auto& rc : b.recesses) {
                if (rc.edge_index >= n) continue;
                const float dy = std::max(0.0f, std::min(bh, rc.y1_rel) - std::max(0.0f, rc.y0_rel));
                if (rc.kind == RecessKind::BalconyGrid) {
                    const size_t bays = static_cast<size_t>(std::max(1, static_cast<int>(std::floor(dy / 0.031f + 0.1f))));
                    t += bays * 14u + 6u;
                } else if (rc.kind == RecessKind::Arcade1F || rc.kind == RecessKind::Colonnade2F) {
                    const Vec2& a = b.poly_xz[rc.edge_index];
                    const Vec2& c = b.poly_xz[(rc.edge_index + 1u) % n];
                    const float span = std::hypot(c.x - a.x, c.y - a.y) * std::max(0.0f, rc.u1_frac - rc.u0_frac);
                    const size_t col_n = static_cast<size_t>(std::max(2, static_cast<int>(std::round(span / 0.050f)) + 1));
                    t += 18u + col_n * 8u + ((rc.flags & 2u) != 0u ? 2u : 0u);
                } else {
                    t += 16u;
                }
            }
            t += b.through_voids.size() * 16u;
        }
        if ((b.flags & 2u) != 0u) t += (n - 2u);
        return t;
    };

    auto sweep_lod_for = [&](const ProcSweepDesc& s, float q) noexcept -> int {
        const float d = dist_to_sweep_xz(s, cam_xz);
        // Z-fighting rule: thin flush/low elements (sidewalks, low medians) use 3D ONLY near camera!
        if (s.profile == ProcSweepDesc::Profile::Sidewalk ||
            (s.profile == ProcSweepDesc::Profile::Wall && s.wall_h <= 0.006f)) {
            return (d <= 3.4f) ? 0 : -1;
        }
        if (s.profile == ProcSweepDesc::Profile::Skybridge && s.width < 0.045f && d > 20.0f * q) {
            return -1;
        }
        if (d <= 6.5f * q) return 0;
        if (d <= 26.0f * q) return 1;
        return 2;
    };

    const size_t base_overhead = bp.base_triangles.size() +
                                 (bp.terrain_dem.enabled ? static_cast<size_t>(bp.terrain_dem.nx) * static_cast<size_t>(bp.terrain_dem.nz) * 2u : 0u);
    size_t blas_est = 0u;
    for (const auto& bm : bp.base_blas_meshes) blas_est += bm.triangles.size();

    auto estimate_total = [&](float q) noexcept -> size_t {
        size_t tot = base_overhead + blas_est + 6000u; // reserve headroom for procedural pillar/station BLASes
        for (size_t i = 0u; i < nb; ++i) {
            tot += est_bld_tris(bp.buildings[i], bld_lod_for(i, q));
        }
        for (const auto& s : bp.sweeps) {
            const int l = sweep_lod_for(s, q);
            if (l >= 0) tot += est_sweep_tris(s, l);
        }
        return tot;
    };

    // Binary search highest quality multiplier `q` in [0.15, 3.0] fitting inside `tri_budget`
    float lo = 0.15f, hi = 3.0f;
    for (int it = 0; it < 8; ++it) {
        const float mid = 0.5f * (lo + hi);
        if (estimate_total(mid) <= static_cast<size_t>(budget)) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    const float q = lo;

    // Reset live geometry while keeping immutable `scene.blueprint` intact
    scene.triangles = bp.base_triangles;
    scene.blas_meshes = bp.base_blas_meshes;
    scene.pending_instances.clear();
    scene.instances.clear();
    scene.tlas_root = -1;

    LodStats st{};
    st.quality_scale = q;
    st.tri_budget = budget;

    // 1. Adaptive warped DEM terrain
    if (bp.terrain_dem.enabled) {
        generate_proc_terrain_dem(scene, bp.terrain_dem, cam_xz);
    }

    // 2. Multi-threaded building extrusion across all 4 distance LODs
    std::vector<int> bld_lods(nb, -1);
    for (size_t i = 0u; i < nb; ++i) {
        const int l = bld_lod_for(i, q);
        bld_lods[i] = l;
        if (l == 0) ++st.bld_lod0;
        else if (l == 1) ++st.bld_lod1;
        else if (l == 2) ++st.bld_lod2;
        else if (l == 3) ++st.bld_lod3;
        else ++st.bld_culled;
    }
    if (nb > 0u) {
#ifndef __wasm__
        unsigned int nth = std::thread::hardware_concurrency();
        if (nth == 0u) nth = 4u;
        const size_t workers = std::min<size_t>(nth, std::max<size_t>(1u, nb / 512u));
#else
        const size_t workers = 1u;
#endif
        if (workers == 1u) {
            // Why: Emit directly into scene.triangles when single-threaded (e.g. Wasm) to avoid ~100 MB
            //      transient buckets[0] double-allocation during street LOD rebuilds.
            const size_t est = scene.triangles.size() + static_cast<size_t>(std::max(budget, 0)) + 131072u;
            if (scene.triangles.capacity() < est) {
                scene.triangles.reserve(est);
            }
            for (size_t i = 0u; i < nb; ++i) {
                if (bld_lods[i] >= 0) {
                    generate_proc_building(scene.triangles, bp.buildings[i], bld_lods[i], static_cast<uint32_t>(i + 1u));
                }
            }
        } else {
            std::vector<std::vector<GpuTriangle>> buckets(workers);
            const size_t chunk = (nb + workers - 1u) / workers;
            auto run_chunk = [&](size_t wi) {
                const size_t b0 = wi * chunk;
                const size_t b1 = std::min(nb, b0 + chunk);
                auto& out = buckets[wi];
                out.reserve((b1 - b0) * 12u);
                for (size_t i = b0; i < b1; ++i) {
                    if (bld_lods[i] >= 0) {
                        generate_proc_building(out, bp.buildings[i], bld_lods[i], static_cast<uint32_t>(i + 1u));
                    }
                }
            };
#ifndef __wasm__
            std::vector<std::thread> ths;
            ths.reserve(workers - 1u);
            for (size_t wi = 1u; wi < workers; ++wi) ths.emplace_back(run_chunk, wi);
            run_chunk(0u);
            for (auto& th : ths) th.join();
#else
            run_chunk(0u);
#endif
            size_t add_tris = 0u;
            for (const auto& bk : buckets) add_tris += bk.size();
            scene.triangles.reserve(scene.triangles.size() + add_tris);
            for (const auto& bk : buckets) {
                scene.triangles.insert(scene.triangles.end(), bk.begin(), bk.end());
            }
        }
    }

    // 3. Sweeps with z-fighting texture fallback & LOD 0/1/2
    for (const auto& s : bp.sweeps) {
        const int l = sweep_lod_for(s, q);
        if (l < 0) {
            ++st.sweep_tex_only;
            continue;
        }
        if (l == 0) ++st.sweep_lod0;
        else if (l == 1) ++st.sweep_lod1;
        else ++st.sweep_lod2;
        generate_proc_sweep_lod(scene, s, l);
    }

    // 4. Variable-height piers & elevated station halls (degraded box BLASes at distance)
    ProcBlasCache proc_cache;
    for (const auto& p : bp.pillars) {
        const float dx = p.top_pos.x - cam_xz.x;
        const float dz = p.top_pos.z - cam_xz.y;
        const float d = std::hypot(dx, dz);
        if (has_fwd && d > 10.0f && (dx * cam_fwd_xz.x + dz * cam_fwd_xz.y) / d < -0.25f) {
            ++st.inst_culled;
            continue;
        }
        if (p.style == ProcPillarDesc::Style::Column && d > 14.0f * q) {
            ++st.inst_culled;
            continue;
        }
        if (d > 48.0f * q) {
            ++st.inst_culled;
            continue;
        }
        const int plod = (d <= 6.5f * q) ? 0 : 1;
        generate_proc_pillar_lod(scene, p, proc_cache, plod);
        ++st.inst_active;
    }
    for (const auto& station : bp.stations) {
        const float d = std::hypot(station.ground_pos.x - cam_xz.x, station.ground_pos.z - cam_xz.y);
        const int slod = (d <= 12.0f * q) ? 0 : 1;
        generate_proc_station_lod(scene, station, proc_cache, slod);
        ++st.inst_active;
    }

    // 5. Parallel angular-size + view-cone culling on reusable OBJ prop instances
    std::vector<float> blas_diag(bp.base_blas_meshes.size(), 0.05f);
    for (size_t bi = 0u; bi < bp.base_blas_meshes.size(); ++bi) {
        const auto& bm = bp.base_blas_meshes[bi];
        blas_diag[bi] = std::max(0.01f, length(bm.bmax - bm.bmin));
    }
    const float q_inst = std::clamp(q, 0.35f, 1.10f);
    const float ang_thresh = 0.0072f / q_inst;
    const size_t npi = bp.prop_instances.size();
    auto cull_props_range = [&](size_t b0, size_t b1,
                                std::vector<Scene::PendingInstance>& out_keep,
                                size_t& out_act, size_t& out_cull) {
        out_keep.reserve((b1 - b0) / 8u + 16u);
        size_t act = 0u, culled = 0u;
        for (size_t i = b0; i < b1; ++i) {
            const auto& pi = bp.prop_instances[i];
            if (pi.blas_index < 0 || static_cast<size_t>(pi.blas_index) >= blas_diag.size()) continue;
            const float d = std::max(0.01f, length(pi.pos - cam_pos));
            if (has_fwd && d > 1.8f) {
                const float dx = pi.pos.x - cam_xz.x;
                const float dz = pi.pos.z - cam_xz.y;
                const float dxz = std::hypot(dx, dz);
                if (dxz > 1e-4f) {
                    const float dot_fwd = (dx * cam_fwd_xz.x + dz * cam_fwd_xz.y) / dxz;
                    if (dot_fwd < -0.15f || (d > 3.8f && dot_fwd < 0.25f)) {
                        ++culled;
                        continue;
                    }
                }
            }
            const bool is_cant_sign = (scene.sign_cantilever_blas_idx >= 0 &&
                                       pi.blas_index == scene.sign_cantilever_blas_idx);
            const bool is_pole_sign = (scene.sign_pole_blas_idx >= 0 &&
                                       pi.blas_index == scene.sign_pole_blas_idx);
            float diag = blas_diag[static_cast<size_t>(pi.blas_index)] * pi.scale;
            if (is_cant_sign) {
                diag = std::max(diag, 0.045f);
                if (d > 3.5f) { ++culled; continue; }
            } else if (is_pole_sign) {
                diag = std::max(diag, 0.025f);
                if (d > 2.4f) { ++culled; continue; }
            } else if ((diag < 0.040f && d > 2.2f) || (d > 9.5f && diag < 0.12f)) {
                ++culled;
                continue;
            }
            const float ang = diag / d;
            if (ang < ang_thresh) {
                ++culled;
                continue;
            }
            out_keep.push_back(pi);
            ++act;
        }
        out_act = act;
        out_cull = culled;
    };
#ifndef __wasm__
    if (npi >= 4096u) {
        unsigned int nth = std::thread::hardware_concurrency();
        if (nth == 0u) nth = 4u;
        const size_t workers = std::min<size_t>(nth, std::max<size_t>(1u, npi / 4096u));
        std::vector<std::vector<Scene::PendingInstance>> p_buckets(workers);
        std::vector<size_t> p_act(workers, 0u), p_cull(workers, 0u);
        const size_t chunk = (npi + workers - 1u) / workers;
        std::vector<std::thread> ths;
        ths.reserve(workers - 1u);
        for (size_t wi = 1u; wi < workers; ++wi) {
            const size_t b0 = wi * chunk;
            const size_t b1 = std::min(npi, b0 + chunk);
            ths.emplace_back([&, wi, b0, b1]() { cull_props_range(b0, b1, p_buckets[wi], p_act[wi], p_cull[wi]); });
        }
        cull_props_range(0u, std::min(npi, chunk), p_buckets[0], p_act[0], p_cull[0]);
        for (auto& th : ths) th.join();
        size_t total_keep = 0u;
        for (size_t wi = 0u; wi < workers; ++wi) {
            total_keep += p_buckets[wi].size();
            st.inst_active += p_act[wi];
            st.inst_culled += p_cull[wi];
        }
        scene.pending_instances.reserve(scene.pending_instances.size() + total_keep);
        for (size_t wi = 0u; wi < workers; ++wi) {
            scene.pending_instances.insert(scene.pending_instances.end(), p_buckets[wi].begin(), p_buckets[wi].end());
        }
    } else {
        size_t act = 0u, culled = 0u;
        cull_props_range(0u, npi, scene.pending_instances, act, culled);
        st.inst_active += act;
        st.inst_culled += culled;
    }
#else
    {
        size_t act = 0u, culled = 0u;
        cull_props_range(0u, npi, scene.pending_instances, act, culled);
        st.inst_active += act;
        st.inst_culled += culled;
    }
#endif

    // Consume staging vectors only; `scene.blueprint` keeps master copies intact!
    scene.rebuild_acceleration(true);
    st.total_tris = scene.triangles.size();
    scene.lod_stats = st;
}

} // namespace rt
