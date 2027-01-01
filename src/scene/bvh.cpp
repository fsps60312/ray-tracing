#include "scene/bvh.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <limits>
#ifndef __wasm__
#include <thread>
#endif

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

struct BuildTask {
    size_t node_idx;
    size_t begin;
    size_t end;
    int depth;
};

void build_recursive(std::vector<GpuTriangle>& tris,
                     std::vector<GpuBvhNode>& nodes,
                     size_t node_idx,
                     size_t begin,
                     size_t end,
                     int depth,
                     std::vector<BuildTask>* frontier_tasks = nullptr,
                     size_t frontier_threshold = 0u,
                     int frontier_max_depth = 0) {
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

    if (frontier_tasks != nullptr && (depth >= frontier_max_depth || count <= frontier_threshold)) {
        frontier_tasks->push_back(BuildTask{node_idx, begin, end, depth});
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

    build_recursive(tris, nodes, left_idx, begin, mid, depth + 1, frontier_tasks, frontier_threshold, frontier_max_depth);
    build_recursive(tris, nodes, left_idx + 1u, mid, end, depth + 1, frontier_tasks, frontier_threshold, frontier_max_depth);
}

#ifndef __wasm__
void stitch_subtrees(std::vector<GpuBvhNode>& out_nodes,
                     const std::vector<BuildTask>& tasks,
                     const std::vector<std::vector<GpuBvhNode>>& sub_nodes) {
    for (size_t ti = 0u; ti < tasks.size(); ++ti) {
        const auto& sub = sub_nodes[ti];
        if (sub.empty()) continue;
        const size_t base = out_nodes.size();
        auto relocate = [base](GpuBvhNode n) noexcept -> GpuBvhNode {
            if (n.bmax_count.w == 0.0f) {
                const size_t child = static_cast<size_t>(n.bmin_left.w);
                n.bmin_left.w = static_cast<float>(base + child - 1u);
            }
            return n;
        };
        out_nodes[tasks[ti].node_idx] = relocate(sub[0]);
        for (size_t k = 1u; k < sub.size(); ++k) {
            out_nodes.push_back(relocate(sub[k]));
        }
    }
}
#endif

} // namespace

void build_bvh(std::vector<GpuTriangle>& triangles, std::vector<GpuBvhNode>& out_nodes) {
    out_nodes.clear();
    if (triangles.empty()) {
        return;
    }
    const size_t n = triangles.size();
    out_nodes.reserve(n * 2u);
    out_nodes.emplace_back();

#ifndef __wasm__
    unsigned int nthreads = std::thread::hardware_concurrency();
    if (nthreads == 0u) nthreads = 1u;
    if (n < 65536u || nthreads <= 1u) {
        build_recursive(triangles, out_nodes, 0u, 0u, n, 0);
        return;
    }

    std::vector<BuildTask> tasks;
    const size_t threshold = std::max<size_t>(16384u, n / (static_cast<size_t>(nthreads) * 4u));
    build_recursive(triangles, out_nodes, 0u, 0u, n, 0, &tasks, threshold, 4);
    if (tasks.empty()) {
        return;
    }

    std::vector<std::vector<GpuBvhNode>> sub_nodes(tasks.size());
    std::atomic<size_t> next_task{0u};
    const size_t worker_count = std::min<size_t>(nthreads, tasks.size());
    auto worker = [&]() {
        while (true) {
            const size_t ti = next_task.fetch_add(1u, std::memory_order_relaxed);
            if (ti >= tasks.size()) break;
            const BuildTask& t = tasks[ti];
            auto& sub = sub_nodes[ti];
            sub.reserve((t.end - t.begin) * 2u);
            sub.emplace_back();
            build_recursive(triangles, sub, 0u, t.begin, t.end, t.depth);
        }
    };

    std::vector<std::thread> threads;
    threads.reserve(worker_count - 1u);
    for (size_t i = 1u; i < worker_count; ++i) threads.emplace_back(worker);
    worker();
    for (auto& th : threads) th.join();

    stitch_subtrees(out_nodes, tasks, sub_nodes);
#else
    build_recursive(triangles, out_nodes, 0u, 0u, n, 0);
#endif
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
                          int depth,
                          std::vector<BuildTask>* frontier_tasks = nullptr,
                          size_t frontier_threshold = 0u,
                          int frontier_max_depth = 0) {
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

    if (frontier_tasks != nullptr && (depth >= frontier_max_depth || count <= frontier_threshold)) {
        frontier_tasks->push_back(BuildTask{node_idx, begin, end, depth});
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

    build_tlas_recursive(instances, bounds, order, nodes, left_idx, begin, mid, depth + 1, frontier_tasks, frontier_threshold, frontier_max_depth);
    build_tlas_recursive(instances, bounds, order, nodes, left_idx + 1u, mid, end, depth + 1, frontier_tasks, frontier_threshold, frontier_max_depth);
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

#ifndef __wasm__
    unsigned int nthreads = std::thread::hardware_concurrency();
    if (nthreads == 0u) nthreads = 1u;
    if (n < 16384u || nthreads <= 1u) {
        build_tlas_recursive(instances, bounds, order, out_nodes, 0u, 0u, n, 0);
    } else {
        std::vector<BuildTask> tasks;
        const size_t threshold = std::max<size_t>(4096u, n / (static_cast<size_t>(nthreads) * 4u));
        build_tlas_recursive(instances, bounds, order, out_nodes, 0u, 0u, n, 0, &tasks, threshold, 4);
        if (!tasks.empty()) {
            std::vector<std::vector<GpuBvhNode>> sub_nodes(tasks.size());
            std::atomic<size_t> next_task{0u};
            const size_t worker_count = std::min<size_t>(nthreads, tasks.size());
            auto worker = [&]() {
                while (true) {
                    const size_t ti = next_task.fetch_add(1u, std::memory_order_relaxed);
                    if (ti >= tasks.size()) break;
                    const BuildTask& t = tasks[ti];
                    auto& sub = sub_nodes[ti];
                    sub.reserve((t.end - t.begin) * 2u);
                    sub.emplace_back();
                    build_tlas_recursive(instances, bounds, order, sub, 0u, t.begin, t.end, t.depth);
                }
            };
            std::vector<std::thread> threads;
            threads.reserve(worker_count - 1u);
            for (size_t i = 1u; i < worker_count; ++i) threads.emplace_back(worker);
            worker();
            for (auto& th : threads) th.join();
            stitch_subtrees(out_nodes, tasks, sub_nodes);
        }
    }
#else
    build_tlas_recursive(instances, bounds, order, out_nodes, 0u, 0u, n, 0);
#endif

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
