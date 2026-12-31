#include "scene/bvh.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace rt {
namespace {

constexpr size_t kLeafSize = 4u;
constexpr int kMaxDepth = 28;

struct Aabb {
    Vec3 bmin{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    Vec3 bmax{-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};

    void grow(const Vec3& p) noexcept {
        bmin.x = std::min(bmin.x, p.x);
        bmin.y = std::min(bmin.y, p.y);
        bmin.z = std::min(bmin.z, p.z);
        bmax.x = std::max(bmax.x, p.x);
        bmax.y = std::max(bmax.y, p.y);
        bmax.z = std::max(bmax.z, p.z);
    }

    void grow_triangle(const GpuTriangle& tri) noexcept {
        const Vec3 v0 = tri.v0_u0.xyz();
        const Vec3 v1 = v0 + tri.e1_v0.xyz();
        const Vec3 v2 = v0 + tri.e2_u1.xyz();
        grow(v0);
        grow(v1);
        grow(v2);
    }

    [[nodiscard]] Vec3 extent() const noexcept { return bmax - bmin; }
};

[[nodiscard]] Vec3 tri_centroid(const GpuTriangle& tri) noexcept {
    const Vec3 v0 = tri.v0_u0.xyz();
    const Vec3 v1 = v0 + tri.e1_v0.xyz();
    const Vec3 v2 = v0 + tri.e2_u1.xyz();
    return (v0 + v1 + v2) * (1.0f / 3.0f);
}

[[nodiscard]] float axis_val(const Vec3& v, int axis) noexcept {
    if (axis == 0) return v.x;
    if (axis == 1) return v.y;
    return v.z;
}

void build_recursive(std::vector<GpuTriangle>& tris,
                     std::vector<GpuBvhNode>& nodes,
                     size_t node_idx,
                     size_t begin,
                     size_t end,
                     int depth) {
    Aabb box{};
    Aabb cbox{};
    for (size_t i = begin; i < end; ++i) {
        box.grow_triangle(tris[i]);
        cbox.grow(tri_centroid(tris[i]));
    }
    // Slight padding guards axis-aligned flat triangles against zero-thickness slab misses
    constexpr float kPad = 1e-4f;
    box.bmin -= Vec3{kPad, kPad, kPad};
    box.bmax += Vec3{kPad, kPad, kPad};

    const size_t count = end - begin;
    if (count <= kLeafSize || depth >= kMaxDepth) {
        nodes[node_idx].bmin_left = Vec4(box.bmin, static_cast<float>(begin));
        nodes[node_idx].bmax_count = Vec4(box.bmax, static_cast<float>(count));
        return;
    }

    const Vec3 cext = cbox.extent();
    int axis = 0;
    if (cext.y > cext.x && cext.y >= cext.z) axis = 1;
    else if (cext.z > cext.x && cext.z > cext.y) axis = 2;

    const float split = 0.5f * (axis_val(cbox.bmin, axis) + axis_val(cbox.bmax, axis));
    auto mid_it = std::partition(tris.begin() + static_cast<ptrdiff_t>(begin),
                                 tris.begin() + static_cast<ptrdiff_t>(end),
                                 [axis, split](const GpuTriangle& t) noexcept {
                                     return axis_val(tri_centroid(t), axis) < split;
                                 });
    size_t mid = static_cast<size_t>(mid_it - tris.begin());

    // Degenerate spatial split fallback: median index split
    if (mid == begin || mid == end) {
        mid = begin + count / 2u;
        std::nth_element(tris.begin() + static_cast<ptrdiff_t>(begin),
                         tris.begin() + static_cast<ptrdiff_t>(mid),
                         tris.begin() + static_cast<ptrdiff_t>(end),
                         [axis](const GpuTriangle& a, const GpuTriangle& b) noexcept {
                             return axis_val(tri_centroid(a), axis) < axis_val(tri_centroid(b), axis);
                         });
    }

    const size_t left_idx = nodes.size();
    nodes.emplace_back();
    nodes.emplace_back();

    nodes[node_idx].bmin_left = Vec4(box.bmin, static_cast<float>(left_idx));
    nodes[node_idx].bmax_count = Vec4(box.bmax, 0.0f); // internal node

    build_recursive(tris, nodes, left_idx, begin, mid, depth + 1);
    build_recursive(tris, nodes, left_idx + 1u, mid, end, depth + 1);
}

} // namespace

void build_bvh(std::vector<GpuTriangle>& triangles, std::vector<GpuBvhNode>& out_nodes) {
    out_nodes.clear();
    if (triangles.empty()) {
        return;
    }
    out_nodes.reserve(triangles.size() * 2u);
    out_nodes.emplace_back();
    build_recursive(triangles, out_nodes, 0u, 0u, triangles.size(), 0);
}

} // namespace rt
