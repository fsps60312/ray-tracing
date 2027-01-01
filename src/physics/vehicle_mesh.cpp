#include "physics/vehicle_mesh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

namespace rt {
namespace {

constexpr double kTwoPi = 6.28318530717958647692;

enum CarMat : int {
    kMatPaint = 0,
    kMatGlass = 1,
    kMatTrim = 2,
    kMatTire = 3,
    kMatAlloy = 4,
    kMatHeadlight = 5,
    kMatTaillight = 6,
    kMatReverse = 7,
    kMatCount = 8
};

struct LocalTri {
    Vec3d v0, v1, v2;
    Vec3d n0, n1, n2;
    int mat;
};

struct Xform {
    Vec3d pos;
    Quatd rot;
    double scale = 1.0;

    [[nodiscard]] Vec3 transform_pt(const Vec3d& p) const noexcept {
        const Vec3d w = (pos + rot.RotateVec(p)) * scale;
        return {static_cast<float>(w.x), static_cast<float>(w.y), static_cast<float>(w.z)};
    }
    [[nodiscard]] Vec3 transform_dir(const Vec3d& d) const noexcept {
        const Vec3d w = rot.RotateVec(d);
        return normalize(Vec3{static_cast<float>(w.x), static_cast<float>(w.y), static_cast<float>(w.z)});
    }
};

void emit_tri(std::vector<GpuTriGeom>& geom, std::vector<GpuTriShade>& shade,
              const Xform& xf, const Vec3d& p0, const Vec3d& p1, const Vec3d& p2,
              const Vec3d& n0, const Vec3d& n1, const Vec3d& n2, int mat) {
    const Vec3 w0 = xf.transform_pt(p0);
    const Vec3 w1 = xf.transform_pt(p1);
    const Vec3 w2 = xf.transform_pt(p2);
    const Vec3 e1 = w1 - w0;
    const Vec3 e2 = w2 - w0;
    const Vec3 wn0 = xf.transform_dir(n0);
    const Vec3 wn1 = xf.transform_dir(n1);
    const Vec3 wn2 = xf.transform_dir(n2);
    geom.push_back(GpuTriGeom{
        {w0.x, w0.y, w0.z, 0.0f},
        {e1.x, e1.y, e1.z, 0.0f},
        {e2.x, e2.y, e2.z, 0.0f},
    });
    shade.push_back(GpuTriShade{
        {wn0.x, wn0.y, wn0.z, 0.0f},
        {wn1.x, wn1.y, wn1.z, 0.0f},
        {wn2.x, wn2.y, wn2.z, 0.0f},
        {static_cast<float>(mat), 0.0f, 0.0f, 0.0f},
    });
}

void emit_quad(std::vector<GpuTriGeom>& geom, std::vector<GpuTriShade>& shade,
               const Xform& xf, const Vec3d& p0, const Vec3d& p1, const Vec3d& p2, const Vec3d& p3, int mat) {
    Vec3d n = safe_normalize(cross(p1 - p0, p2 - p0), {0.0, 1.0, 0.0});
    emit_tri(geom, shade, xf, p0, p1, p2, n, n, n, mat);
    emit_tri(geom, shade, xf, p0, p2, p3, n, n, n, mat);
}

// Emits an axis-aligned box with outward CCW winding (local -Z = forward, +X = right, +Y = up).
void emit_box(std::vector<GpuTriGeom>& geom, std::vector<GpuTriShade>& shade,
              const Xform& xf, const Vec3d& bmin, const Vec3d& bmax, int mat) {
    const double x0 = bmin.x, y0 = bmin.y, z0 = bmin.z;
    const double x1 = bmax.x, y1 = bmax.y, z1 = bmax.z;
    // +Y top
    emit_quad(geom, shade, xf, {x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0}, mat);
    // -Y bottom
    emit_quad(geom, shade, xf, {x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}, mat);
    // +X right
    emit_quad(geom, shade, xf, {x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, mat);
    // -X left
    emit_quad(geom, shade, xf, {x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}, mat);
    // +Z rear
    emit_quad(geom, shade, xf, {x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}, mat);
    // -Z front
    emit_quad(geom, shade, xf, {x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}, mat);
}

// Emits a tapered lofted prism between two Z cross-sections (z_front < z_rear).
void emit_loft_z(std::vector<GpuTriGeom>& geom, std::vector<GpuTriShade>& shade,
                 const Xform& xf,
                 double zf, double xbf, double xtf, double ybf, double ytf,
                 double zr, double xbr, double xtr, double ybr, double ytr,
                 int mat_top, int mat_side, int mat_front, int mat_rear) {
    const Vec3d fbl{-xbf, ybf, zf}, fbr{xbf, ybf, zf}, ftl{-xtf, ytf, zf}, ftr{xtf, ytf, zf};
    const Vec3d rbl{-xbr, ybr, zr}, rbr{xbr, ybr, zr}, rtl{-xtr, ytr, zr}, rtr{xtr, ytr, zr};
    // Top
    emit_quad(geom, shade, xf, rtl, rtr, ftr, ftl, mat_top);
    // Bottom
    emit_quad(geom, shade, xf, fbl, fbr, rbr, rbl, kMatTrim);
    // Right (+X)
    emit_quad(geom, shade, xf, rbr, fbr, ftr, rtr, mat_side);
    // Left (-X)
    emit_quad(geom, shade, xf, fbl, rbl, rtl, ftl, mat_side);
    // Front (-Z)
    if (mat_front >= 0) emit_quad(geom, shade, xf, fbr, fbl, ftl, ftr, mat_front);
    // Rear (+Z)
    if (mat_rear >= 0) emit_quad(geom, shade, xf, rbl, rbr, rtr, rtl, mat_rear);
}

// Emits a sculpted 12-segment 3D wheel centered at origin, rotating around local X axis.
void emit_wheel(std::vector<GpuTriGeom>& geom, std::vector<GpuTriShade>& shade,
                const Xform& xf, double radius, double half_w, bool is_left) {
    constexpr int kSegs = 12;
    const double rim_r = radius * 0.64;
    const double outer_x = is_left ? -half_w : half_w;
    const double inner_x = is_left ? half_w : -half_w;
    const Vec3d side_n = is_left ? Vec3d{-1.0, 0.0, 0.0} : Vec3d{1.0, 0.0, 0.0};

    for (int i = 0; i < kSegs; ++i) {
        const double a0 = kTwoPi * static_cast<double>(i) / static_cast<double>(kSegs);
        const double a1 = kTwoPi * static_cast<double>(i + 1) / static_cast<double>(kSegs);
        const double c0 = std::cos(a0), s0 = std::sin(a0);
        const double c1 = std::cos(a1), s1 = std::sin(a1);

        const Vec3d n0{0.0, c0, s0};
        const Vec3d n1{0.0, c1, s1};

        // Tire tread
        const Vec3d t0l{-half_w, radius * c0, radius * s0};
        const Vec3d t0r{ half_w, radius * c0, radius * s0};
        const Vec3d t1r{ half_w, radius * c1, radius * s1};
        const Vec3d t1l{-half_w, radius * c1, radius * s1};
        emit_tri(geom, shade, xf, t0l, t0r, t1r, n0, n0, n1, kMatTire);
        emit_tri(geom, shade, xf, t0l, t1r, t1l, n0, n1, n1, kMatTire);

        // Outer rubber sidewall ring
        const Vec3d o0{outer_x, radius * c0, radius * s0};
        const Vec3d o1{outer_x, radius * c1, radius * s1};
        const Vec3d m0{outer_x, rim_r * c0, rim_r * s0};
        const Vec3d m1{outer_x, rim_r * c1, rim_r * s1};
        if (is_left) {
            emit_tri(geom, shade, xf, m0, o0, o1, side_n, side_n, side_n, kMatTire);
            emit_tri(geom, shade, xf, m0, o1, m1, side_n, side_n, side_n, kMatTire);
        } else {
            emit_tri(geom, shade, xf, o0, m0, m1, side_n, side_n, side_n, kMatTire);
            emit_tri(geom, shade, xf, o0, m1, o1, side_n, side_n, side_n, kMatTire);
        }

        // Inner rubber disc (cap)
        const Vec3d ic{inner_x, 0.0, 0.0};
        const Vec3d io0{inner_x, radius * c0, radius * s0};
        const Vec3d io1{inner_x, radius * c1, radius * s1};
        const Vec3d in_n = -side_n;
        if (is_left) {
            emit_tri(geom, shade, xf, ic, io1, io0, in_n, in_n, in_n, kMatTire);
        } else {
            emit_tri(geom, shade, xf, ic, io0, io1, in_n, in_n, in_n, kMatTire);
        }

        // Brushed alloy hub disc (recessed slightly for 3D spoke contrast)
        const double hub_x = is_left ? (outer_x + 0.015) : (outer_x - 0.015);
        const Vec3d oc{hub_x, 0.0, 0.0};
        const Vec3d hm0{hub_x, rim_r * c0, rim_r * s0};
        const Vec3d hm1{hub_x, rim_r * c1, rim_r * s1};
        // Alternate bright alloy and dark charcoal pockets to make wheel spin unmistakably visible.
        const int spoke_mat = ((i % 2) == 0) ? kMatAlloy : kMatTrim;
        if (is_left) {
            emit_tri(geom, shade, xf, oc, hm0, hm1, side_n, side_n, side_n, spoke_mat);
        } else {
            emit_tri(geom, shade, xf, oc, hm1, hm0, side_n, side_n, side_n, spoke_mat);
        }
    }
}

struct TriBounds {
    Vec3 bmin;
    Vec3 bmax;
    Vec3 centroid;
};

void build_mini_bvh(std::vector<GpuTriGeom>& geom,
                    std::vector<GpuTriShade>& shade,
                    std::vector<GpuBvhNode>& nodes) {
    const size_t n = geom.size();
    nodes.clear();
    if (n == 0u) return;

    std::vector<TriBounds> bounds(n);
    std::vector<uint32_t> order(n);
    for (size_t i = 0u; i < n; ++i) {
        const Vec3 v0 = geom[i].v0_u0.xyz();
        const Vec3 v1 = v0 + geom[i].e1_v0.xyz();
        const Vec3 v2 = v0 + geom[i].e2_u1.xyz();
        const Vec3 mn{std::min({v0.x, v1.x, v2.x}), std::min({v0.y, v1.y, v2.y}), std::min({v0.z, v1.z, v2.z})};
        const Vec3 mx{std::max({v0.x, v1.x, v2.x}), std::max({v0.y, v1.y, v2.y}), std::max({v0.z, v1.z, v2.z})};
        bounds[i] = {mn, mx, (mn + mx) * 0.5f};
        order[i] = static_cast<uint32_t>(i);
    }

    nodes.reserve(std::min(Scene::kMaxDynBvh, n * 2u + 2u));
    nodes.emplace_back(); // root at index 0

    struct BuildTask { uint32_t node_idx; uint32_t start; uint32_t end; };
    std::array<BuildTask, 64> stack{};
    int sp = 0;
    stack[static_cast<size_t>(sp++)] = {0u, 0u, static_cast<uint32_t>(n)};

    while (sp > 0) {
        const BuildTask task = stack[static_cast<size_t>(--sp)];
        Vec3 bmin{1e30f, 1e30f, 1e30f};
        Vec3 bmax{-1e30f, -1e30f, -1e30f};
        Vec3 cmin{1e30f, 1e30f, 1e30f};
        Vec3 cmax{-1e30f, -1e30f, -1e30f};
        for (uint32_t i = task.start; i < task.end; ++i) {
            const TriBounds& b = bounds[order[i]];
            bmin = {std::min(bmin.x, b.bmin.x), std::min(bmin.y, b.bmin.y), std::min(bmin.z, b.bmin.z)};
            bmax = {std::max(bmax.x, b.bmax.x), std::max(bmax.y, b.bmax.y), std::max(bmax.z, b.bmax.z)};
            cmin = {std::min(cmin.x, b.centroid.x), std::min(cmin.y, b.centroid.y), std::min(cmin.z, b.centroid.z)};
            cmax = {std::max(cmax.x, b.centroid.x), std::max(cmax.y, b.centroid.y), std::max(cmax.z, b.centroid.z)};
        }

        const uint32_t count = task.end - task.start;
        if (count <= 4u || nodes.size() + 2u >= Scene::kMaxDynBvh || sp + 2 >= 64) {
            nodes[task.node_idx] = GpuBvhNode{
                {bmin.x, bmin.y, bmin.z, static_cast<float>(task.start)},
                {bmax.x, bmax.y, bmax.z, static_cast<float>(count)},
            };
            continue;
        }

        const Vec3 ext = cmax - cmin;
        int axis = 0;
        if (ext.y > ext.x && ext.y >= ext.z) axis = 1;
        else if (ext.z > ext.x && ext.z > ext.y) axis = 2;

        const float mid_v = (axis == 0) ? (0.5f * (cmin.x + cmax.x))
                          : (axis == 1) ? (0.5f * (cmin.y + cmax.y))
                                        : (0.5f * (cmin.z + cmax.z));

        auto it = std::partition(order.begin() + static_cast<std::ptrdiff_t>(task.start),
                                 order.begin() + static_cast<std::ptrdiff_t>(task.end),
                                 [&](uint32_t idx) {
                                     const Vec3& c = bounds[idx].centroid;
                                     const float v = (axis == 0) ? c.x : (axis == 1) ? c.y : c.z;
                                     return v < mid_v;
                                 });
        uint32_t split = static_cast<uint32_t>(it - order.begin());
        if (split == task.start || split == task.end) {
            split = task.start + (count / 2u);
        }

        const uint32_t left_idx = static_cast<uint32_t>(nodes.size());
        nodes.emplace_back();
        nodes.emplace_back();
        nodes[task.node_idx] = GpuBvhNode{
            {bmin.x, bmin.y, bmin.z, static_cast<float>(left_idx)},
            {bmax.x, bmax.y, bmax.z, 0.0f},
        };
        stack[static_cast<size_t>(sp++)] = {left_idx + 1u, split, task.end};
        stack[static_cast<size_t>(sp++)] = {left_idx, task.start, split};
    }

    // Reorder triangles to match leaf contiguity.
    std::vector<GpuTriGeom> sorted_g(n);
    std::vector<GpuTriShade> sorted_s(n);
    for (size_t i = 0u; i < n; ++i) {
        sorted_g[i] = geom[order[i]];
        sorted_s[i] = shade[order[i]];
    }
    geom.swap(sorted_g);
    shade.swap(sorted_s);
}

GpuMaterial make_mat(Vec3 albedo, MaterialType type, float rough, float ior = 1.5f, float emit = 0.0f) {
    GpuMaterial m{};
    m.albedo_type = {albedo.x, albedo.y, albedo.z, static_cast<float>(static_cast<uint32_t>(type))};
    m.params = {rough, ior, emit, 0.0f};
    return m;
}

} // namespace

void build_dynamic_vehicle_mesh(const Vehicle3D& vehicle,
                                double world_scale,
                                std::vector<GpuTriGeom>& out_geom,
                                std::vector<GpuTriShade>& out_shade,
                                std::vector<GpuBvhNode>& out_bvh,
                                std::vector<GpuMaterial>& out_mats) {
    out_geom.clear();
    out_shade.clear();
    out_bvh.clear();
    out_mats.clear();
    out_geom.reserve(400u);
    out_shade.reserve(400u);

    const bool braking = vehicle.brake_applied() > 0.08 || vehicle.handbrake_applied();
    const bool reversing = vehicle.gear() == -1;
    const float tail_emit = braking ? 8.0f : 1.6f;
    const float rev_emit = reversing ? 6.0f : 0.0f;

    out_mats.resize(kMatCount);
    out_mats[kMatPaint] = make_mat({0.80f, 0.11f, 0.13f}, MaterialType::Coat, 0.10f, 1.5f, 0.0f);       // Sunset Crimson
    out_mats[kMatGlass] = make_mat({0.14f, 0.18f, 0.24f}, MaterialType::Dielectric, 0.04f, 1.52f, 0.0f);
    out_mats[kMatTrim] = make_mat({0.09f, 0.10f, 0.12f}, MaterialType::Diffuse, 0.72f);
    out_mats[kMatTire] = make_mat({0.06f, 0.06f, 0.07f}, MaterialType::Diffuse, 0.88f);
    out_mats[kMatAlloy] = make_mat({0.78f, 0.80f, 0.84f}, MaterialType::Metal, 0.18f);
    out_mats[kMatHeadlight] = make_mat({1.0f, 0.96f, 0.84f}, MaterialType::Emissive, 0.1f, 1.0f, 5.5f);
    out_mats[kMatTaillight] = make_mat({1.0f, 0.10f, 0.08f}, MaterialType::Emissive, 0.1f, 1.0f, tail_emit);
    out_mats[kMatReverse] = make_mat({0.95f, 0.97f, 1.0f}, MaterialType::Emissive, 0.1f, 1.0f, rev_emit);

    const Xform car_xf{vehicle.body().position, vehicle.body().orientation, world_scale};

    // --- Chassis body (local SI meters relative to CoM; -Z forward, +X right, +Y up) ---
    // Lower skirt / underbody chassis sill
    emit_box(out_geom, out_shade, car_xf, {-0.88, -0.20, -2.18}, {0.88, -0.02, 2.16}, kMatTrim);
    // Main lower body beltline (nose to tail)
    emit_loft_z(out_geom, out_shade, car_xf,
                -2.24, 0.84, 0.82, -0.10, 0.30,
                 2.22, 0.86, 0.84, -0.08, 0.42,
                kMatPaint, kMatPaint, kMatPaint, kMatPaint);
    // Sculpted sloped hood
    emit_loft_z(out_geom, out_shade, car_xf,
                -2.16, 0.80, 0.76, 0.28, 0.34,
                -0.84, 0.84, 0.80, 0.34, 0.46,
                kMatPaint, kMatPaint, kMatPaint, -1);
    // Front splitter / grille recess
    emit_box(out_geom, out_shade, car_xf, {-0.62, -0.14, -2.27}, {0.62, 0.14, -2.20}, kMatTrim);
    // Rear diffuser + license recess
    emit_box(out_geom, out_shade, car_xf, {-0.68, -0.12, 2.19}, {0.68, 0.10, 2.25}, kMatTrim);
    // Subtle rear lip spoiler
    emit_box(out_geom, out_shade, car_xf, {-0.78, 0.42, 2.02}, {0.78, 0.48, 2.22}, kMatTrim);

    // Cabin greenhouse (tinted Dielectric glass sides/windshield/rear window + painted roof cap)
    emit_loft_z(out_geom, out_shade, car_xf,
                -0.88, 0.80, 0.64, 0.42, 0.90,
                 0.96, 0.80, 0.62, 0.44, 0.88,
                kMatPaint, kMatGlass, kMatGlass, kMatGlass);
    // Painted roof panel
    emit_box(out_geom, out_shade, car_xf, {-0.62, 0.87, -0.44}, {0.62, 0.93, 0.62}, kMatPaint);
    // Side mirrors
    emit_box(out_geom, out_shade, car_xf, {-1.00, 0.40, -0.78}, {-0.80, 0.50, -0.62}, kMatPaint);
    emit_box(out_geom, out_shade, car_xf, { 0.80, 0.40, -0.78}, { 1.00, 0.50, -0.62}, kMatPaint);

    // LED headlights (front -Z)
    emit_box(out_geom, out_shade, car_xf, {-0.78, 0.16, -2.26}, {-0.40, 0.27, -2.18}, kMatHeadlight);
    emit_box(out_geom, out_shade, car_xf, { 0.40, 0.16, -2.26}, { 0.78, 0.27, -2.18}, kMatHeadlight);
    // Dynamic brake/taillights (rear +Z)
    emit_box(out_geom, out_shade, car_xf, {-0.79, 0.22, 2.18}, {-0.38, 0.34, 2.26}, kMatTaillight);
    emit_box(out_geom, out_shade, car_xf, { 0.38, 0.22, 2.18}, { 0.79, 0.34, 2.26}, kMatTaillight);
    // Reverse lights (inner rear bar)
    if (reversing) {
        emit_box(out_geom, out_shade, car_xf, {-0.34, 0.23, 2.19}, {-0.14, 0.31, 2.25}, kMatReverse);
        emit_box(out_geom, out_shade, car_xf, { 0.14, 0.23, 2.19}, { 0.34, 0.31, 2.25}, kMatReverse);
    }

    // --- 4 Articulated 3D Wheels (suspension drop * steer yaw * rolling spin) ---
    const auto& wheels = vehicle.wheels();
    for (size_t i = 0u; i < 4u; ++i) {
        const auto& w = wheels[i];
        const Vec3d wheel_local = w.hardpoint_local + Vec3d{0.0, -w.suspension_len, 0.0};
        const Vec3d wheel_world = vehicle.body().position + vehicle.body().orientation.RotateVec(wheel_local);
        const Quatd q_steer = Quatd::FromAxisAngle({0.0, 1.0, 0.0}, w.steer_angle);
        const Quatd q_spin = Quatd::FromAxisAngle({1.0, 0.0, 0.0}, -w.spin_angle);
        const Quatd q_wheel = (vehicle.body().orientation * q_steer * q_spin).Normalized();
        const Xform w_xf{wheel_world, q_wheel, world_scale};
        emit_wheel(out_geom, out_shade, w_xf, w.radius, 0.1125, w.is_left);
    }

    build_mini_bvh(out_geom, out_shade, out_bvh);
}

} // namespace rt
