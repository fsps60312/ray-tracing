#pragma once

#include "io/proc_mesh.h"

#include <cstddef>
#include <vector>

namespace rt::detail {

// Pure shared triangle/quad emission helpers used by both proc_mesh.cpp and proc_building_concave.cpp.
// Why: Single source of truth for outward geometric normal computation with zero duplication.
// Depends on: Vec2, Vec3, Vec4, GpuTriangle (src/math/math.h, src/scene/scene.h).
// Used by: src/io/proc_mesh.cpp, src/io/proc_building_concave.cpp.
inline void emit_tri_geom(std::vector<GpuTriangle>& out,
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

inline void emit_quad_geom(std::vector<GpuTriangle>& out,
                           int mat_idx,
                           const Vec3& p0,
                           const Vec3& p1,
                           const Vec3& p2,
                           const Vec3& p3,
                           const Vec2& uv0,
                           const Vec2& uv1,
                           const Vec2& uv2,
                           const Vec2& uv3) {
    emit_tri_geom(out, mat_idx, p0, p1, p2, uv0, uv1, uv2);
    emit_tri_geom(out, mat_idx, p0, p2, p3, uv0, uv2, uv3);
}

struct EdgeCutout2D {
    float u0 = 0.0f; // [0..1]
    float u1 = 1.0f;
    float y0 = 0.0f; // absolute world Y
    float y1 = 0.0f;
};

// Distance-tier mask controlling which concave primitives expand at LOD0.
// Why: Caps concave triangle cost (<= 65k tris on Web) by collapsing distant BalconyGrid before courtyards/colonnades.
// Depends on: none.
// Used by: src/io/proc_building_concave.cpp, src/io/proc_mesh.cpp.
struct ConcaveLodMask {
    bool allow_general = true; // holes, through_voids, Arcade1F, Colonnade2F, ParkingPortal, SkybridgeDoor, PassagePortal
    bool allow_balcony = true; // RecessKind::BalconyGrid (tighter radius)
};

// Per-worker reusable scratch buffers preventing per-building heap churn during Wasm/CPU rebuilds.
// Depends on: EdgeCutout2D, Vec2.
// Used by: src/io/proc_building_concave.cpp, src/io/proc_mesh.cpp.
struct ConcaveScratch {
    std::vector<std::vector<EdgeCutout2D>> edge_cuts;
    std::vector<float> us;
    std::vector<float> ys;
    std::vector<Vec2> roof_verts;
    std::vector<int> tris;
};

[[nodiscard]] float signed_area_xz(const std::vector<Vec2>& pts) noexcept;
[[nodiscard]] bool pt_in_tri_xz(const Vec2& p, const Vec2& a, const Vec2& b, const Vec2& c) noexcept;
void triangulate_ccw_xz(const std::vector<Vec2>& pts, std::vector<int>& out_tris);
[[nodiscard]] bool triangulate_ccw_with_holes_xz(const std::vector<Vec2>& outer,
                                                 const std::vector<BuildingHoleDesc>& holes,
                                                 std::vector<Vec2>& out_verts,
                                                 std::vector<int>& out_tris);

// Returns true iff at least one concave modifier on `b` is active under `mask`.
[[nodiscard]] bool has_active_concave(const ProcBuildingDesc& b, ConcaveLodMask mask) noexcept;

// Emits carved outer walls, active recesses, active through-voids, and active courtyard holes into `out`.
// Reuses `scratch` capacities across calls. Callers must check `has_active_concave(b, mask)` first.
void emit_concave_building_geometry(std::vector<GpuTriangle>& out,
                                    const ProcBuildingDesc& b,
                                    float uvs,
                                    float h,
                                    ConcaveLodMask mask,
                                    ConcaveScratch& scratch);

// Estimates extra triangles emitted by concave modifiers under `mask` (matches emit_concave_building_geometry 1:1).
[[nodiscard]] size_t estimate_concave_building_tris(const ProcBuildingDesc& b, ConcaveLodMask mask) noexcept;

} // namespace rt::detail
