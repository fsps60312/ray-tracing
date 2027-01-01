#include "io/proc_mesh.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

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
    emit_ribbon(out, mat_panel, b, t, s_cum, 0.0f, 1.0f, v_scale, false);
    emit_ribbon(out, mat_panel, t, b, s_cum, 0.0f, 1.0f, v_scale, false);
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

void generate_proc_sweep(Scene& scene, const ProcSweepDesc& desc) {
    if (desc.pts.size() < 2u || desc.width <= 1e-4f) return;

    // Clean near-duplicate consecutive vertices
    std::vector<Vec3> pts;
    pts.reserve(desc.pts.size());
    for (const Vec3& p : desc.pts) {
        if (pts.empty()) {
            pts.push_back(p);
        } else {
            const Vec3 d = p - pts.back();
            if (d.x * d.x + d.y * d.y + d.z * d.z >= 1e-6f) {
                pts.push_back(p);
            }
        }
    }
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
        const float ph = std::max(0.006f, desc.wall_h);
        emit_dual_wall_panels(tris, desc.mat_parapet, pts, miter, s_cum, hw + pw * 0.25f, pw, -0.002f, ph);

        if (desc.barrier_h > 0.001f) {
            emit_double_panel(tris, desc.mat_glass, pts, miter, s_cum, -(hw + pw * 0.25f), ph, ph + desc.barrier_h, 6.0f);
            emit_double_panel(tris, desc.mat_glass, pts, miter, s_cum, hw + pw * 0.25f, ph, ph + desc.barrier_h, 6.0f);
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

        // Acoustic concrete U-trough sidewalls
        const float ww = std::min(0.0046f, desc.width * 0.10f);
        const float wh = std::max(0.010f, desc.wall_h);
        emit_dual_wall_panels(tris, desc.mat_parapet, pts, miter, s_cum, hw, ww, -0.003f, wh);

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
            // Central cable/walkway divider parapet
            emit_curb_strip(tris, desc.mat_parapet, pts, miter, s_cum, -0.0024f, 0.0024f, 0.0f, wh * 0.45f, 4.0f, false);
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

        if (desc.roof_h > 0.005f) {
            // Covered glass skywalk (e.g., Xinyi Skyway System)
            emit_double_panel(tris, desc.mat_glass, pts, miter, s_cum, -hw, 0.0f, desc.roof_h, 8.0f);
            emit_double_panel(tris, desc.mat_glass, pts, miter, s_cum, hw, 0.0f, desc.roof_h, 8.0f);
            // Overhanging roof canopy slab
            const float rhw = hw + 0.004f;
            std::vector<Vec3> rlt(n), rrt(n), rlb(n), rrb(n);
            for (size_t i = 0u; i < n; ++i) {
                rlt[i] = {pts[i].x - miter[i].x * rhw, pts[i].y + desc.roof_h + 0.0025f, pts[i].z - miter[i].y * rhw};
                rrt[i] = {pts[i].x + miter[i].x * rhw, pts[i].y + desc.roof_h + 0.0025f, pts[i].z + miter[i].y * rhw};
                rlb[i] = {pts[i].x - miter[i].x * rhw, pts[i].y + desc.roof_h, pts[i].z - miter[i].y * rhw};
                rrb[i] = {pts[i].x + miter[i].x * rhw, pts[i].y + desc.roof_h, pts[i].z + miter[i].y * rhw};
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
            emit_portal_ribs(tris, desc.mat_rail, pts, miter, s_cum, hw, desc.roof_h, 0.065f);
        } else {
            // Open pedestrian overpass: glass/metal balustrades + handrail top caps
            const float rh = std::max(0.010f, desc.wall_h);
            emit_double_panel(tris, desc.mat_glass, pts, miter, s_cum, -hw, 0.0f, rh, 8.0f);
            emit_double_panel(tris, desc.mat_glass, pts, miter, s_cum, hw, 0.0f, rh, 8.0f);
            emit_flat_strip(tris, desc.mat_rail, pts, miter, s_cum, -hw - 0.0012f, -hw + 0.0012f, rh + 0.0005f, 6.0f);
            emit_flat_strip(tris, desc.mat_rail, pts, miter, s_cum, hw - 0.0012f, hw + 0.0012f, rh + 0.0005f, 6.0f);
        }
    } else if (desc.profile == ProcSweepDesc::Profile::Wall) {
        const float tw = (desc.top_width > 1e-4f) ? desc.top_width : (desc.width * 0.45f);
        const float hwb = desc.width * 0.5f;
        const float hwt = tw * 0.5f;
        std::vector<Vec3> lb(n), rb(n), lt(n), rt(n);
        for (size_t i = 0u; i < n; ++i) {
            lb[i] = {pts[i].x - miter[i].x * hwb, pts[i].y - desc.depth, pts[i].z - miter[i].y * hwb};
            rb[i] = {pts[i].x + miter[i].x * hwb, pts[i].y - desc.depth, pts[i].z + miter[i].y * hwb};
            lt[i] = {pts[i].x - miter[i].x * hwt, pts[i].y + desc.wall_h, pts[i].z - miter[i].y * hwt};
            rt[i] = {pts[i].x + miter[i].x * hwt, pts[i].y + desc.wall_h, pts[i].z + miter[i].y * hwt};
        }
        emit_ribbon(tris, desc.mat_side, lb, lt, s_cum, 0.0f, 1.0f, 4.0f, false);
        emit_ribbon(tris, desc.mat_side, rt, rb, s_cum, 0.0f, 1.0f, 4.0f, false);
        emit_ribbon(tris, desc.mat_top, lt, rt, s_cum, 0.0f, 1.0f, 4.0f, false);
        emit_quad(tris, desc.mat_side, rb[0], lb[0], lt[0], rt[0], {0, 0}, {1, 0}, {1, 1}, {0, 1});
        const size_t e = n - 1u;
        emit_quad(tris, desc.mat_side, lb[e], rb[e], rt[e], lt[e], {0, 0}, {1, 0}, {1, 1}, {0, 1});
    } else if (desc.profile == ProcSweepDesc::Profile::Sidewalk) {
        // Raised 15 cm sidewalk slab: left edge (-hw) faces the road with a granite curb riser,
        // right edge (+hw) sits against buildings with a below-terrain embed skirt.
        // Smooth barrier-free tapered end ramps (15 cm -> 0 cm) at both ends for crosswalks.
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
            const float yb = pts[i].y - embed;
            lt[i] = {pts[i].x - miter[i].x * hw, yt, pts[i].z - miter[i].y * hw};
            rt[i] = {pts[i].x + miter[i].x * hw, yt, pts[i].z + miter[i].y * hw};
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
            emit_prism_local(out, desc.mat_main, 0.0f, 0.0f, -0.016f, -0.009f, r_shaft * 1.12f, std::min(half_w * 0.85f, r_shaft * 2.0f), 8, false, false);
            emit_prism_local(out, desc.mat_trim, 0.0f, 0.0f, -0.020f, -0.016f, r_shaft * 1.05f, r_shaft * 1.12f, 8, false, false);
            const float shaft_bot = -h_q;
            if (shaft_bot < -0.020f) {
                emit_prism_local(out, desc.mat_main, 0.0f, 0.0f, shaft_bot, -0.020f, r_shaft, r_shaft, 8, false, true);
            }
            const float plinth_y1 = std::min(-0.020f, shaft_bot + 0.008f);
            if (plinth_y1 > shaft_bot + 0.001f) {
                emit_box_local(out, desc.mat_trim, -r_shaft * 1.25f, r_shaft * 1.25f, shaft_bot, plinth_y1, -r_shaft * 1.25f, r_shaft * 1.25f);
            }
        } else if (desc.style == ProcPillarDesc::Style::Portal) {
            const float beam_hw = w_q * 0.52f;
            const float col_x = w_q * 0.40f;
            const float r_col = std::clamp(w_q * 0.068f, 0.0075f, 0.0125f);
            emit_box_local(out, desc.mat_main, -beam_hw, beam_hw, -0.011f, 0.0f, -0.0095f, 0.0095f);
            for (float side : {-1.0f, 1.0f}) {
                const float cx = side * col_x;
                emit_prism_local(out, desc.mat_trim, cx, 0.0f, -0.015f, -0.011f, r_col * 1.08f, r_col * 1.18f, 8, false, false);
                if (-h_q < -0.015f) {
                    emit_prism_local(out, desc.mat_main, cx, 0.0f, -h_q, -0.015f, r_col, r_col, 8, false, true);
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
        const float conc_y = std::max(0.040f, dh_q - 0.042f);
        const float plat_y = dh_q;
        const float roof_y = plat_y + 0.056f;
        const float conc_hw = hw * 0.86f;

        // Heavy portal support piers descending cleanly -2.5 m into terrain
        for (float zf : {-0.34f, 0.0f, 0.34f}) {
            const float pz = len_q * zf;
            emit_box_local(out, desc.mat_side, -hw * 0.72f, hw * 0.72f, conc_y - 0.012f, conc_y, pz - 0.010f, pz + 0.010f);
            for (float sx : {-1.0f, 1.0f}) {
                const float cx = sx * hw * 0.44f;
                emit_prism_local(out, desc.mat_side, cx, pz, -0.025f, conc_y - 0.012f, 0.011f, 0.011f, 8, false, true);
                emit_prism_local(out, desc.mat_trim, cx, pz, -0.025f, -0.012f, 0.013f, 0.013f, 8, true, false);
            }
        }

        // Concourse deck slab & upper platform hall deck slab
        emit_box_local(out, desc.mat_side, -conc_hw, conc_hw, conc_y, conc_y + 0.009f, -hl * 0.90f, hl * 0.90f);
        emit_box_local(out, desc.mat_side, -hw, hw, plat_y - 0.009f, plat_y + 0.004f, -hl, hl);

        // Translucent blue-tinted glass curtain walls flanking concourse + platform hall
        for (float sx : {-1.0f, 1.0f}) {
            const float gx_c = sx * (conc_hw - 0.002f);
            const float gx_p = sx * (hw - 0.002f);
            emit_box_local(out, desc.mat_glass, gx_c - 0.0018f, gx_c + 0.0018f, conc_y + 0.009f, plat_y - 0.009f, -hl * 0.88f, hl * 0.88f);
            emit_box_local(out, desc.mat_glass, gx_p - 0.0018f, gx_p + 0.0018f, plat_y + 0.004f, roof_y - 0.004f, -hl * 0.96f, hl * 0.96f);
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

        // Twin glass-enclosed escalator/stairway shafts reaching ground level on opposite sides
        for (float sx : {-1.0f, 1.0f}) {
            const float ex = sx * (hw + 0.016f);
            const float ez = sx * (hl * 0.42f);
            emit_box_local(out, desc.mat_glass, ex - 0.014f, ex + 0.014f, 0.0f, conc_y + 0.018f, ez - 0.032f, ez + 0.032f);
            emit_box_local(out, desc.mat_rail, ex - 0.016f, ex + 0.016f, conc_y + 0.018f, conc_y + 0.023f, ez - 0.034f, ez + 0.034f);
            emit_box_local(out, desc.mat_accent, ex - 0.017f, ex + 0.017f, 0.026f, 0.030f, ez - 0.035f, ez + 0.035f);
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

} // namespace rt
