#include "io/proc_building_concave.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace rt::detail {
namespace {

[[nodiscard]] bool point_in_poly_xz(const Vec2& p, const std::vector<Vec2>& poly) noexcept {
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
            emit_quad_geom(out, wmat,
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
                    emit_tri_geom(out, fmat, {a.x, y0, a.y}, {c.x, y0, c.y}, {d.x, y0, d.y},
                                  {a.x * 0.25f, a.y * 0.25f}, {c.x * 0.25f, c.y * 0.25f}, {d.x * 0.25f, d.y * 0.25f});
                }
            }
            if ((hole.flags & 1u) != 0u) {
                for (size_t i = 0u; i + 2u < htris.size(); i += 3u) {
                    const Vec2& a = ccw[static_cast<size_t>(htris[i])];
                    const Vec2& c = ccw[static_cast<size_t>(htris[i + 1u])];
                    const Vec2& d = ccw[static_cast<size_t>(htris[i + 2u])];
                    emit_tri_geom(out, fmat, {a.x, y1, a.y}, {c.x, y1, c.y}, {d.x, y1, d.y},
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
                emit_quad_geom(out, wmat,
                               {a.x, y1, a.y}, {c.x, y1, c.y}, {c.x, y1 + par_h, c.y}, {a.x, y1 + par_h, a.y},
                               {0.0f, 0.005f}, {pu, 0.005f}, {pu, 0.035f}, {0.0f, 0.035f});
            }
        }
    }
}

void emit_carved_wall_edge(std::vector<GpuTriangle>& out,
                           int mat_idx,
                           const Vec2& a,
                           const Vec2& c,
                           float y_base,
                           float y_top,
                           float uvs,
                           float uv_v,
                           const std::vector<EdgeCutout2D>& cuts,
                           ConcaveScratch& scratch) {
    const float ex = c.x - a.x;
    const float ez = c.y - a.y;
    const float elen = std::hypot(ex, ez);
    if (elen < 1e-4f || y_top <= y_base + 1e-4f) return;
    const float h = y_top - y_base;
    const float sv = std::max(0.35f, h / std::max(0.05f, uv_v));
    const float su = std::max(0.25f, elen / uvs);
    if (cuts.empty()) {
        emit_quad_geom(out, mat_idx,
                       {a.x, y_base, a.y}, {c.x, y_base, c.y}, {c.x, y_top, c.y}, {a.x, y_top, a.y},
                       {0.0f, 0.0f}, {su, 0.0f}, {su, sv}, {0.0f, sv});
        return;
    }
    auto& us = scratch.us;
    auto& ys = scratch.ys;
    us.clear();
    ys.clear();
    us.push_back(0.0f);
    us.push_back(1.0f);
    ys.push_back(y_base);
    ys.push_back(y_top);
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
            emit_quad_geom(out, mat_idx,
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
                     bool ramp_floor,
                     bool spandrel_soffit_uv) {
    const Vec2 q0{p0.x + in_n.x * depth, p0.y + in_n.y * depth};
    const Vec2 q1{p1.x + in_n.x * depth, p1.y + in_n.y * depth};
    const float w_len = std::hypot(p1.x - p0.x, p1.y - p0.y);
    const float su = std::max(0.25f, w_len / uvs);
    const float sd = std::max(0.25f, depth / uvs);
    const float sv = std::max(0.35f, (y1 - y0) / std::max(0.05f, uv_v));
    const float y0_back = ramp_floor ? (y0 - std::min(depth * 0.25f, 0.022f)) : y0;
    // Floor (+Y normal) & soffit (-Y normal): sample solid concrete spandrel band when reusing facade wall_mat
    // so horizontal ceilings/floors never paint lit facade window panes.
    const float sv0 = spandrel_soffit_uv ? 0.005f : 0.0f;
    const float sv1 = spandrel_soffit_uv ? 0.035f : sd;
    const float sv1_s = spandrel_soffit_uv ? 0.035f : su;
    emit_quad_geom(out, soffit_mat,
                   {p0.x, y0, p0.y}, {p1.x, y0, p1.y}, {q1.x, y0_back, q1.y}, {q0.x, y0_back, q0.y},
                   {0.0f, sv0}, {su, sv0}, {su, sv1}, {0.0f, sv1});
    emit_quad_geom(out, soffit_mat,
                   {p0.x, y1, p0.y}, {q0.x, y1, q0.y}, {q1.x, y1, q1.y}, {p1.x, y1, p1.y},
                   {0.0f, sv0}, {sd, sv0}, {sd, sv1_s}, {0.0f, sv1_s});
    // Left cheek (+u_hat) & right cheek (-u_hat)
    emit_quad_geom(out, wall_mat,
                   {p0.x, y0, p0.y}, {q0.x, y0_back, q0.y}, {q0.x, y1, q0.y}, {p0.x, y1, p0.y},
                   {0.0f, 0.0f}, {sd, 0.0f}, {sd, sv}, {0.0f, sv});
    emit_quad_geom(out, wall_mat,
                   {q1.x, y0_back, q1.y}, {p1.x, y0, p1.y}, {p1.x, y1, p1.y}, {q1.x, y1, q1.y},
                   {0.0f, 0.0f}, {sd, 0.0f}, {sd, sv}, {0.0f, sv});
    // Optional back wall (+out_n)
    if (!open_back) {
        emit_quad_geom(out, wall_mat,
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

    const bool spandrel_soffit = (rc.soffit_mat < 0);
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
            emit_recess_box(out, wmat, smat, p0, p1, in_n, rc.depth, by0, by1, uvs, b.uv_v, false, false, spandrel_soffit);
            // Seal the 28 cm floor-slab edge between bays (matches full [y0,y1] edge_cuts cutout).
            emit_quad_geom(out, smat,
                           {p0.x, by1, p0.y}, {p1.x, by1, p1.y}, {p1.x, by_top, p1.y}, {p0.x, by_top, p0.y},
                           {0.0f, 0.005f}, {su_slab, 0.005f}, {su_slab, 0.035f}, {0.0f, 0.035f});
            // Front low balustrade (~1.05 m) along outer edge
            const float rail_y1 = std::min(by1 - 0.004f, by0 + 0.0105f);
            emit_quad_geom(out, smat,
                           {p0.x, by0, p0.y}, {p1.x, by0, p1.y}, {p1.x, rail_y1, p1.y}, {p0.x, rail_y1, p0.y},
                           {0.0f, 0.005f}, {su_slab, 0.005f}, {su_slab, 0.035f}, {0.0f, 0.035f});
        }
        return;
    }

    const bool ramp_floor = (rc.kind == RecessKind::ParkingPortal);
    emit_recess_box(out, wmat, smat, p0, p1, in_n, rc.depth, y0, y1, uvs, b.uv_v, open_back, ramp_floor, spandrel_soffit);

    if (rc.kind == RecessKind::Arcade1F || rc.kind == RecessKind::Colonnade2F) {
        const float span = std::hypot(p1.x - p0.x, p1.y - p0.y);
        const int col_n = std::max(2, static_cast<int>(std::round(span / 0.050f)) + 1);
        constexpr float kColHalf = 0.0028f;
        const float cv0 = spandrel_soffit ? 0.005f : 0.0f;
        const float cv1 = spandrel_soffit ? 0.035f : 1.0f;
        for (int ci = 0; ci < col_n; ++ci) {
            const float t = (col_n == 1) ? 0.5f : (static_cast<float>(ci) / static_cast<float>(col_n - 1));
            const Vec2 cc{p0.x + (p1.x - p0.x) * t + in_n.x * kColHalf,
                          p0.y + (p1.y - p0.y) * t + in_n.y * kColHalf};
            // Local oriented square pillar (0.56 x 0.56 m) flush inside outer arcade edge (solid spandrel UV).
            const Vec2 c0{cc.x - u_hat.x * kColHalf - in_n.x * kColHalf, cc.y - u_hat.y * kColHalf - in_n.y * kColHalf};
            const Vec2 c1{cc.x + u_hat.x * kColHalf - in_n.x * kColHalf, cc.y + u_hat.y * kColHalf - in_n.y * kColHalf};
            const Vec2 c2{cc.x + u_hat.x * kColHalf + in_n.x * kColHalf, cc.y + u_hat.y * kColHalf + in_n.y * kColHalf};
            const Vec2 c3{cc.x - u_hat.x * kColHalf + in_n.x * kColHalf, cc.y - u_hat.y * kColHalf + in_n.y * kColHalf};
            emit_quad_geom(out, smat, {c0.x, y0, c0.y}, {c1.x, y0, c1.y}, {c1.x, y1, c1.y}, {c0.x, y1, c0.y}, {0.0f, cv0}, {0.2f, cv0}, {0.2f, cv1}, {0.0f, cv1});
            emit_quad_geom(out, smat, {c1.x, y0, c1.y}, {c2.x, y0, c2.y}, {c2.x, y1, c2.y}, {c1.x, y1, c1.y}, {0.0f, cv0}, {0.2f, cv0}, {0.2f, cv1}, {0.0f, cv1});
            emit_quad_geom(out, smat, {c2.x, y0, c2.y}, {c3.x, y0, c3.y}, {c3.x, y1, c3.y}, {c2.x, y1, c2.y}, {0.0f, cv0}, {0.2f, cv0}, {0.2f, cv1}, {0.0f, cv1});
            emit_quad_geom(out, smat, {c3.x, y0, c3.y}, {c0.x, y0, c0.y}, {c0.x, y1, c0.y}, {c3.x, y1, c3.y}, {0.0f, cv0}, {0.2f, cv0}, {0.2f, cv1}, {0.0f, cv1});
        }
        if (guardrail) {
            const float gy1 = std::min(y1 - 0.005f, y0 + 0.0115f);
            emit_quad_geom(out, smat, {p0.x, y0, p0.y}, {p1.x, y0, p1.y}, {p1.x, gy1, p1.y}, {p0.x, gy1, p0.y},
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
    emit_quad_geom(out, mat, {pa0.x, y0, pa0.y}, {pa1.x, y0, pa1.y}, {pb1.x, y0, pb1.y}, {pb0.x, y0, pb0.y},
                   {0.0f, 0.0f}, {su, 0.0f}, {su, sd}, {0.0f, sd});
    emit_quad_geom(out, mat, {pa0.x, y1, pa0.y}, {pb0.x, y1, pb0.y}, {pb1.x, y1, pb1.y}, {pa1.x, y1, pa1.y},
                   {0.0f, 0.0f}, {sd, 0.0f}, {sd, su}, {0.0f, su});
    emit_quad_geom(out, mat, {pa0.x, y0, pa0.y}, {pb0.x, y0, pb0.y}, {pb0.x, y1, pb0.y}, {pa0.x, y1, pa0.y},
                   {0.0f, 0.0f}, {sd, 0.0f}, {sd, sv}, {0.0f, sv});
    emit_quad_geom(out, mat, {pb1.x, y0, pb1.y}, {pa1.x, y0, pa1.y}, {pa1.x, y1, pa1.y}, {pb1.x, y1, pb1.y},
                   {0.0f, 0.0f}, {sd, 0.0f}, {sd, sv}, {0.0f, sv});
    if ((vd.flags & 1u) != 0u) {
        const float gy1 = std::min(y1 - 0.005f, y0 + 0.0115f);
        emit_quad_geom(out, mat, {pa0.x, y0, pa0.y}, {pa1.x, y0, pa1.y}, {pa1.x, gy1, pa1.y}, {pa0.x, gy1, pa0.y},
                       {0.0f, 0.005f}, {1.0f, 0.005f}, {1.0f, 0.035f}, {0.0f, 0.035f});
        emit_quad_geom(out, mat, {pb1.x, y0, pb1.y}, {pb0.x, y0, pb0.y}, {pb0.x, gy1, pb0.y}, {pb1.x, gy1, pb1.y},
                       {0.0f, 0.005f}, {1.0f, 0.005f}, {1.0f, 0.035f}, {0.0f, 0.035f});
    }
}

[[nodiscard]] bool is_recess_allowed(RecessKind kind, ConcaveLodMask mask) noexcept {
    return (kind == RecessKind::BalconyGrid) ? mask.allow_balcony : mask.allow_general;
}

} // namespace

float signed_area_xz(const std::vector<Vec2>& pts) noexcept {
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

bool pt_in_tri_xz(const Vec2& p, const Vec2& a, const Vec2& b, const Vec2& c) noexcept {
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

bool has_active_concave(const ProcBuildingDesc& b, ConcaveLodMask mask) noexcept {
    if (!mask.allow_general && !mask.allow_balcony) return false;
    if (mask.allow_general && (!b.holes.empty() || !b.through_voids.empty())) return true;
    for (const auto& rc : b.recesses) {
        if (is_recess_allowed(rc.kind, mask)) return true;
    }
    return false;
}

void emit_concave_building_geometry(std::vector<GpuTriangle>& out,
                                    const ProcBuildingDesc& b,
                                    float uvs,
                                    float h,
                                    ConcaveLodMask mask,
                                    ConcaveScratch& scratch) {
    const auto& pts = b.poly_xz;
    const size_t n = pts.size();
    if (scratch.edge_cuts.size() < n) {
        scratch.edge_cuts.resize(n);
    }
    for (size_t i = 0u; i < n; ++i) {
        scratch.edge_cuts[i].clear();
    }
    for (const auto& rc : b.recesses) {
        if (!is_recess_allowed(rc.kind, mask)) continue;
        if (rc.edge_index >= n || rc.depth <= 0.002f) continue;
        const float u0 = std::clamp(rc.u0_frac, 0.0f, 1.0f);
        const float u1 = std::clamp(rc.u1_frac, 0.0f, 1.0f);
        const float y0 = b.y_base + std::clamp(rc.y0_rel, 0.0f, h);
        const float y1 = b.y_base + std::clamp(rc.y1_rel, 0.0f, h);
        if (u1 > u0 + 1e-3f && y1 > y0 + 0.005f) {
            scratch.edge_cuts[rc.edge_index].push_back(EdgeCutout2D{u0, u1, y0, y1});
        }
    }
    if (mask.allow_general) {
        for (const auto& vd : b.through_voids) {
            if (vd.edge_a >= n || vd.edge_b >= n || vd.edge_a == vd.edge_b) continue;
            const float y0 = b.y_base + std::clamp(vd.y0_rel, 0.0f, h);
            const float y1 = b.y_base + std::clamp(vd.y1_rel, 0.0f, h);
            if (y1 <= y0 + 0.005f) continue;
            const float u0a = std::clamp(vd.u0_a, 0.0f, 1.0f), u1a = std::clamp(vd.u1_a, 0.0f, 1.0f);
            const float u0b = std::clamp(vd.u0_b, 0.0f, 1.0f), u1b = std::clamp(vd.u1_b, 0.0f, 1.0f);
            if (u1a > u0a + 1e-3f && u1b > u0b + 1e-3f) {
                scratch.edge_cuts[vd.edge_a].push_back(EdgeCutout2D{u0a, u1a, y0, y1});
                scratch.edge_cuts[vd.edge_b].push_back(EdgeCutout2D{u0b, u1b, y0, y1});
            }
        }
    }
    for (size_t i = 0u; i < n; ++i) {
        emit_carved_wall_edge(out, b.wall_mat, pts[i], pts[(i + 1u) % n], b.y_base, b.y_top, uvs, b.uv_v, scratch.edge_cuts[i], scratch);
    }
    for (const auto& rc : b.recesses) {
        if (!is_recess_allowed(rc.kind, mask)) continue;
        emit_building_recess(out, b, rc, uvs, h);
    }
    if (mask.allow_general) {
        for (const auto& vd : b.through_voids) emit_through_void(out, b, vd, uvs, h);
        if (!b.holes.empty()) emit_building_holes(out, b, uvs, h);
    }
}

size_t estimate_concave_building_tris(const ProcBuildingDesc& b, ConcaveLodMask mask) noexcept {
    if (!mask.allow_general && !mask.allow_balcony) return 0u;
    const size_t n = b.poly_xz.size();
    if (n < 3u) return 0u;
    const float bh = std::max(0.0f, b.y_top - b.y_base);
    size_t t = 0u;
    if (mask.allow_general) {
        for (const auto& hd : b.holes) {
            const size_t hm = hd.poly_xz.size();
            if (hm < 3u) continue;
            t += hm * 3u; // inward walls + bridge-cut roof delta
            if ((hd.flags & 2u) != 0u && bh >= 0.08f) t += hm * 4u;
            if (hd.y_floor_rel > 0.001f) t += hm - 2u;
            if ((hd.flags & 1u) != 0u) t += hm - 2u;
        }
    }
    for (const auto& rc : b.recesses) {
        if (!is_recess_allowed(rc.kind, mask) || rc.edge_index >= n || rc.depth <= 0.002f) continue;
        const float u0 = std::clamp(rc.u0_frac, 0.0f, 1.0f);
        const float u1 = std::clamp(rc.u1_frac, 0.0f, 1.0f);
        const float dy = std::max(0.0f, std::min(bh, rc.y1_rel) - std::max(0.0f, rc.y0_rel));
        if (u1 <= u0 + 1e-3f || dy <= 0.005f) continue;
        t += 4u; // carved-wall grid subdivision overhead per active cutout
        if (rc.kind == RecessKind::BalconyGrid) {
            const size_t bays = static_cast<size_t>(std::max(1, static_cast<int>(std::floor(dy / 0.031f + 0.1f))));
            t += bays * 14u + 6u;
        } else if (rc.kind == RecessKind::Arcade1F || rc.kind == RecessKind::Colonnade2F) {
            const Vec2& a = b.poly_xz[rc.edge_index];
            const Vec2& c = b.poly_xz[(rc.edge_index + 1u) % n];
            const float span = std::hypot(c.x - a.x, c.y - a.y) * (u1 - u0);
            const size_t col_n = static_cast<size_t>(std::max(2, static_cast<int>(std::round(span / 0.050f)) + 1));
            t += 18u + col_n * 8u + ((rc.flags & 2u) != 0u ? 2u : 0u);
        } else {
            t += 20u; // 10u recess box + up to 10u additional carved-wall delta for mid-edge cutout
        }
    }
    if (mask.allow_general) {
        for (const auto& vd : b.through_voids) {
            if (vd.edge_a >= n || vd.edge_b >= n || vd.edge_a == vd.edge_b) continue;
            const float dy = std::max(0.0f, std::min(bh, vd.y1_rel) - std::max(0.0f, vd.y0_rel));
            if (dy <= 0.005f) continue;
            t += 8u;  // 4-sided open tunnel sleeve
            t += 8u;  // carved-wall grid subdivision on edge_a + edge_b (+4u each)
            if ((vd.flags & 1u) != 0u) t += 4u; // wind-hole guardrails
        }
    }
    return t;
}

} // namespace rt::detail
