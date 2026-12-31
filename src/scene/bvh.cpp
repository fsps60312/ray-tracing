#include "scene/bvh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace rt {
namespace {

constexpr size_t kLeafSize = 4u;
constexpr int kMaxDepth = 48;
constexpr size_t kSahBins = 8u;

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

    void grow(const Aabb& o) noexcept {
        if (o.bmin.x > o.bmax.x) return;
        bmin.x = std::min(bmin.x, o.bmin.x);
        bmin.y = std::min(bmin.y, o.bmin.y);
        bmin.z = std::min(bmin.z, o.bmin.z);
        bmax.x = std::max(bmax.x, o.bmax.x);
        bmax.y = std::max(bmax.y, o.bmax.y);
        bmax.z = std::max(bmax.z, o.bmax.z);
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

    [[nodiscard]] float half_area() const noexcept {
        if (bmin.x > bmax.x) return 0.0f;
        const Vec3 e = bmax - bmin;
        return e.x * e.y + e.y * e.z + e.z * e.x;
    }
};

struct SahBin {
    Aabb bounds{};
    size_t count = 0u;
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

    // 8-bin Surface Area Heuristic (SAH) across all 3 axes
    int best_axis = -1;
    float best_split_pos = 0.0f;
    float best_cost = std::numeric_limits<float>::infinity();

    for (int axis = 0; axis < 3; ++axis) {
        const float cmin = axis_val(cbox.bmin, axis);
        const float cmax = axis_val(cbox.bmax, axis);
        const float span = cmax - cmin;
        if (span < 1e-6f) continue;

        std::array<SahBin, kSahBins> bins{};
        const float scale = static_cast<float>(kSahBins) / span;
        for (size_t i = begin; i < end; ++i) {
            const float c = axis_val(tri_centroid(tris[i]), axis);
            const size_t b = static_cast<size_t>(clampi(static_cast<int>((c - cmin) * scale),
                                                        0, static_cast<int>(kSahBins) - 1));
            bins[b].bounds.grow_triangle(tris[i]);
            ++bins[b].count;
        }

        std::array<float, kSahBins - 1u> left_area{};
        std::array<size_t, kSahBins - 1u> left_count{};
        Aabb lbox{};
        size_t lsum = 0u;
        for (size_t i = 0; i < kSahBins - 1u; ++i) {
            lbox.grow(bins[i].bounds);
            lsum += bins[i].count;
            left_area[i] = lbox.half_area();
            left_count[i] = lsum;
        }

        Aabb rbox{};
        size_t rsum = 0u;
        for (size_t i = kSahBins - 1u; i > 0u; --i) {
            rbox.grow(bins[i].bounds);
            rsum += bins[i].count;
            const size_t split_idx = i - 1u;
            const size_t lc = left_count[split_idx];
            if (lc == 0u || rsum == 0u) continue;
            const float cost = static_cast<float>(lc) * left_area[split_idx] +
                               static_cast<float>(rsum) * rbox.half_area();
            if (cost < best_cost) {
                best_cost = cost;
                best_axis = axis;
                best_split_pos = cmin + (static_cast<float>(i) / static_cast<float>(kSahBins)) * span;
            }
        }
    }

    size_t mid = begin;
    if (best_axis >= 0) {
        auto mid_it = std::partition(tris.begin() + static_cast<ptrdiff_t>(begin),
                                     tris.begin() + static_cast<ptrdiff_t>(end),
                                     [best_axis, best_split_pos](const GpuTriangle& t) noexcept {
                                         return axis_val(tri_centroid(t), best_axis) < best_split_pos;
                                     });
        mid = static_cast<size_t>(mid_it - tris.begin());
    }

    // Degenerate spatial split fallback: median index split on longest centroid axis
    if (mid == begin || mid == end) {
        const Vec3 cext = cbox.extent();
        int fallback_axis = 0;
        if (cext.y > cext.x && cext.y >= cext.z) fallback_axis = 1;
        else if (cext.z > cext.x && cext.z > cext.y) fallback_axis = 2;

        mid = begin + count / 2u;
        std::nth_element(tris.begin() + static_cast<ptrdiff_t>(begin),
                         tris.begin() + static_cast<ptrdiff_t>(mid),
                         tris.begin() + static_cast<ptrdiff_t>(end),
                         [fallback_axis](const GpuTriangle& a, const GpuTriangle& b) noexcept {
                             return axis_val(tri_centroid(a), fallback_axis) <
                                    axis_val(tri_centroid(b), fallback_axis);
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

namespace {

constexpr int kTlasMaxDepth = 36;

[[nodiscard]] Vec3 inst_centroid(const InstanceBounds& b) noexcept {
    return (b.bmin + b.bmax) * 0.5f;
}

void build_tlas_recursive(std::vector<GpuInstance>& instances,
                          std::vector<InstanceBounds>& bounds,
                          std::vector<size_t>& order,
                          std::vector<GpuBvhNode>& nodes,
                          size_t node_idx,
                          size_t begin,
                          size_t end,
                          int depth) {
    Aabb box{};
    Aabb cbox{};
    for (size_t i = begin; i < end; ++i) {
        const auto& ib = bounds[order[i]];
        box.grow(ib.bmin);
        box.grow(ib.bmax);
        cbox.grow(inst_centroid(ib));
    }
    constexpr float kPad = 1e-4f;
    box.bmin -= Vec3{kPad, kPad, kPad};
    box.bmax += Vec3{kPad, kPad, kPad};

    const size_t count = end - begin;
    if (count <= kLeafSize || depth >= kTlasMaxDepth) {
        nodes[node_idx].bmin_left = Vec4(box.bmin, static_cast<float>(begin));
        nodes[node_idx].bmax_count = Vec4(box.bmax, static_cast<float>(count));
        return;
    }

    int best_axis = -1;
    float best_split_pos = 0.0f;
    float best_cost = std::numeric_limits<float>::infinity();

    for (int axis = 0; axis < 3; ++axis) {
        const float cmin = axis_val(cbox.bmin, axis);
        const float cmax = axis_val(cbox.bmax, axis);
        const float span = cmax - cmin;
        if (span < 1e-6f) continue;

        std::array<SahBin, kSahBins> bins{};
        const float scale = static_cast<float>(kSahBins) / span;
        for (size_t i = begin; i < end; ++i) {
            const auto& ib = bounds[order[i]];
            const float c = axis_val(inst_centroid(ib), axis);
            const size_t b = static_cast<size_t>(clampi(static_cast<int>((c - cmin) * scale),
                                                        0, static_cast<int>(kSahBins) - 1));
            bins[b].bounds.grow(ib.bmin);
            bins[b].bounds.grow(ib.bmax);
            ++bins[b].count;
        }

        std::array<float, kSahBins - 1u> left_area{};
        std::array<size_t, kSahBins - 1u> left_count{};
        Aabb lbox{};
        size_t lsum = 0u;
        for (size_t i = 0; i < kSahBins - 1u; ++i) {
            lbox.grow(bins[i].bounds);
            lsum += bins[i].count;
            left_area[i] = lbox.half_area();
            left_count[i] = lsum;
        }

        Aabb rbox{};
        size_t rsum = 0u;
        for (size_t i = kSahBins - 1u; i > 0u; --i) {
            rbox.grow(bins[i].bounds);
            rsum += bins[i].count;
            const size_t split_idx = i - 1u;
            const size_t lc = left_count[split_idx];
            if (lc == 0u || rsum == 0u) continue;
            const float cost = static_cast<float>(lc) * left_area[split_idx] +
                               static_cast<float>(rsum) * rbox.half_area();
            if (cost < best_cost) {
                best_cost = cost;
                best_axis = axis;
                best_split_pos = cmin + (static_cast<float>(i) / static_cast<float>(kSahBins)) * span;
            }
        }
    }

    size_t mid = begin;
    if (best_axis >= 0) {
        auto mid_it = std::partition(order.begin() + static_cast<ptrdiff_t>(begin),
                                     order.begin() + static_cast<ptrdiff_t>(end),
                                     [&bounds, best_axis, best_split_pos](size_t oi) noexcept {
                                         return axis_val(inst_centroid(bounds[oi]), best_axis) < best_split_pos;
                                     });
        mid = static_cast<size_t>(mid_it - order.begin());
    }

    if (mid == begin || mid == end) {
        const Vec3 cext = cbox.extent();
        int fallback_axis = 0;
        if (cext.y > cext.x && cext.y >= cext.z) fallback_axis = 1;
        else if (cext.z > cext.x && cext.z > cext.y) fallback_axis = 2;

        mid = begin + count / 2u;
        std::nth_element(order.begin() + static_cast<ptrdiff_t>(begin),
                         order.begin() + static_cast<ptrdiff_t>(mid),
                         order.begin() + static_cast<ptrdiff_t>(end),
                         [&bounds, fallback_axis](size_t a, size_t b) noexcept {
                             return axis_val(inst_centroid(bounds[a]), fallback_axis) <
                                    axis_val(inst_centroid(bounds[b]), fallback_axis);
                         });
    }

    const size_t left_idx = nodes.size();
    nodes.emplace_back();
    nodes.emplace_back();

    nodes[node_idx].bmin_left = Vec4(box.bmin, static_cast<float>(left_idx));
    nodes[node_idx].bmax_count = Vec4(box.bmax, 0.0f);

    build_tlas_recursive(instances, bounds, order, nodes, left_idx, begin, mid, depth + 1);
    build_tlas_recursive(instances, bounds, order, nodes, left_idx + 1u, mid, end, depth + 1);
}

} // namespace

void build_tlas_bvh(std::vector<GpuInstance>& instances,
                    std::vector<InstanceBounds>& bounds,
                    std::vector<GpuBvhNode>& out_nodes) {
    out_nodes.clear();
    if (instances.empty() || instances.size() != bounds.size()) {
        return;
    }
    const size_t n = instances.size();
    std::vector<size_t> order(n);
    for (size_t i = 0; i < n; ++i) order[i] = i;

    out_nodes.reserve(n * 2u);
    out_nodes.emplace_back();
    build_tlas_recursive(instances, bounds, order, out_nodes, 0u, 0u, n, 0);

    // Reorder instances and bounds in lockstep to match contiguous TLAS leaf ranges.
    std::vector<GpuInstance> sorted_inst(n);
    std::vector<InstanceBounds> sorted_bounds(n);
    for (size_t i = 0; i < n; ++i) {
        sorted_inst[i] = instances[order[i]];
        sorted_bounds[i] = bounds[order[i]];
    }
    instances = std::move(sorted_inst);
    bounds = std::move(sorted_bounds);
}

} // namespace rt
