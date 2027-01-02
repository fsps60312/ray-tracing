#include "scene/bvh.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <type_traits>
#include <vector>
#ifndef __wasm__
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#endif

namespace rt {
namespace {

constexpr size_t kLeafSize = 4u;
constexpr int kMaxDepth = 48;
constexpr size_t kSahBinsMax = 8u;
constexpr float kBoxPad = 1e-4f;
// Exact integer limit for float32 GpuBvhNode::bmin_left.w child indices (2^24 - 2).
constexpr size_t kMaxFloat32Nodes = (1u << 24) - 2u;

// Compact 28-byte trivially-default-constructible primitive record for cache-friendly BVH builds.
// Why: Scanning 112 B GpuTriangle structs 5x/level saturates DRAM, and zero-initializing large
//      vectors on 1 thread adds ~200 ms. Trivially default-constructible 28 B records allow
//      make_unique_for_overwrite (0 ms init), ~10x less bandwidth, and <= 28 B/tri Wasm scratch.
// Depends on: Vec3 (src/math/math.h).
// Used by: build_bvh() and build_tlas_bvh() in src/scene/bvh.cpp.
struct TriPrim {
    float bmin_x, bmin_y, bmin_z;
    float bmax_x, bmax_y, bmax_z;
    uint32_t idx;
};
static_assert(sizeof(TriPrim) == 28, "TriPrim must stay compact (28 B) for cache & Wasm RAM budgets");
static_assert(std::is_trivially_default_constructible_v<TriPrim>, "TriPrim must support uninitialized overwrite");
static_assert(std::is_trivially_copyable_v<TriPrim>, "TriPrim must be trivially copyable");

struct RawBvhNode {
    float f[8];
};
static_assert(sizeof(RawBvhNode) == sizeof(GpuBvhNode), "RawBvhNode must match GpuBvhNode (32 B)");
static_assert(std::is_trivially_default_constructible_v<RawBvhNode>, "RawBvhNode must support uninitialized overwrite");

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

    // Empty Aabb (+FLT_MAX, -FLT_MAX) is the exact identity for min/max, so branchless grow is exact.
    void grow(const Aabb& o) noexcept {
        bmin.x = std::min(bmin.x, o.bmin.x);
        bmin.y = std::min(bmin.y, o.bmin.y);
        bmin.z = std::min(bmin.z, o.bmin.z);
        bmax.x = std::max(bmax.x, o.bmax.x);
        bmax.y = std::max(bmax.y, o.bmax.y);
        bmax.z = std::max(bmax.z, o.bmax.z);
    }

    void grow_prim(const TriPrim& p) noexcept {
        bmin.x = std::min(bmin.x, p.bmin_x);
        bmin.y = std::min(bmin.y, p.bmin_y);
        bmin.z = std::min(bmin.z, p.bmin_z);
        bmax.x = std::max(bmax.x, p.bmax_x);
        bmax.y = std::max(bmax.y, p.bmax_y);
        bmax.z = std::max(bmax.z, p.bmax_z);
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
    uint32_t count = 0u;
};

[[nodiscard]] inline float axis_val(const Vec3& v, int axis) noexcept {
    if (axis == 0) return v.x;
    if (axis == 1) return v.y;
    return v.z;
}

[[nodiscard]] inline TriPrim make_tri_prim(const GpuTriangle& tri, uint32_t idx) noexcept {
    const Vec3 v0 = tri.v0_u0.xyz();
    const Vec3 v1 = v0 + tri.e1_v0.xyz();
    const Vec3 v2 = v0 + tri.e2_u1.xyz();
    return TriPrim{
        std::min(v0.x, std::min(v1.x, v2.x)),
        std::min(v0.y, std::min(v1.y, v2.y)),
        std::min(v0.z, std::min(v1.z, v2.z)),
        std::max(v0.x, std::max(v1.x, v2.x)),
        std::max(v0.y, std::max(v1.y, v2.y)),
        std::max(v0.z, std::max(v1.z, v2.z)),
        idx,
    };
}

// 2x AABB center (avoids multiplying by 0.5f while preserving exact ordering & SAH bin ratios).
[[nodiscard]] inline Vec3 prim_c2(const TriPrim& p) noexcept {
    return Vec3{p.bmin_x + p.bmax_x, p.bmin_y + p.bmax_y, p.bmin_z + p.bmax_z};
}

[[nodiscard]] inline float prim_c2_axis(const TriPrim& p, int axis) noexcept {
    if (axis == 0) return p.bmin_x + p.bmax_x;
    if (axis == 1) return p.bmin_y + p.bmax_y;
    return p.bmin_z + p.bmax_z;
}

struct SahSplitChoice {
    int axis = -1;
    float split_pos = 0.0f;
};

[[nodiscard]] SahSplitChoice evaluate_sah_bins(const std::array<std::array<SahBin, kSahBinsMax>, 3>& bins,
                                               const Aabb& cbox,
                                               size_t nbins) noexcept {
    SahSplitChoice best{};
    float best_cost = std::numeric_limits<float>::infinity();
    const float inv_nbins = 1.0f / static_cast<float>(nbins);

    for (int axis = 0; axis < 3; ++axis) {
        const float cmin = axis_val(cbox.bmin, axis);
        const float span = axis_val(cbox.bmax, axis) - cmin;
        if (span < 1e-6f) continue;

        const auto& ab = bins[static_cast<size_t>(axis)];
        std::array<float, kSahBinsMax - 1u> left_area{};
        std::array<uint32_t, kSahBinsMax - 1u> left_count{};
        Aabb lbox{};
        uint32_t lsum = 0u;
        for (size_t i = 0u; i + 1u < nbins; ++i) {
            lbox.grow(ab[i].bounds);
            lsum += ab[i].count;
            left_area[i] = lbox.half_area();
            left_count[i] = lsum;
        }

        Aabb rbox{};
        uint32_t rsum = 0u;
        for (size_t i = nbins - 1u; i > 0u; --i) {
            rbox.grow(ab[i].bounds);
            rsum += ab[i].count;
            const size_t split_idx = i - 1u;
            const uint32_t lc = left_count[split_idx];
            if (lc == 0u || rsum == 0u) continue;
            const float cost = static_cast<float>(lc) * left_area[split_idx] +
                               static_cast<float>(rsum) * rbox.half_area();
            if (cost < best_cost) {
                best_cost = cost;
                best.axis = axis;
                best.split_pos = cmin + (static_cast<float>(i) * inv_nbins) * span;
            }
        }
    }
    return best;
}

void bin_range_3axis(const TriPrim* prims,
                     size_t begin,
                     size_t end,
                     const Aabb& cbox,
                     size_t nbins,
                     std::array<std::array<SahBin, kSahBinsMax>, 3>& bins) noexcept {
    const int max_bin = static_cast<int>(nbins) - 1;
    const float nb_f = static_cast<float>(nbins);
    const float cmin_x = cbox.bmin.x, span_x = cbox.bmax.x - cmin_x;
    const float cmin_y = cbox.bmin.y, span_y = cbox.bmax.y - cmin_y;
    const float cmin_z = cbox.bmin.z, span_z = cbox.bmax.z - cmin_z;
    const float sx = (span_x >= 1e-6f) ? (nb_f / span_x) : 0.0f;
    const float sy = (span_y >= 1e-6f) ? (nb_f / span_y) : 0.0f;
    const float sz = (span_z >= 1e-6f) ? (nb_f / span_z) : 0.0f;

    for (size_t i = begin; i < end; ++i) {
        const TriPrim& p = prims[i];
        const Vec3 c = prim_c2(p);
        if (sx > 0.0f) {
            const int b = clampi(static_cast<int>((c.x - cmin_x) * sx), 0, max_bin);
            bins[0][static_cast<size_t>(b)].bounds.grow_prim(p);
            ++bins[0][static_cast<size_t>(b)].count;
        }
        if (sy > 0.0f) {
            const int b = clampi(static_cast<int>((c.y - cmin_y) * sy), 0, max_bin);
            bins[1][static_cast<size_t>(b)].bounds.grow_prim(p);
            ++bins[1][static_cast<size_t>(b)].count;
        }
        if (sz > 0.0f) {
            const int b = clampi(static_cast<int>((c.z - cmin_z) * sz), 0, max_bin);
            bins[2][static_cast<size_t>(b)].bounds.grow_prim(p);
            ++bins[2][static_cast<size_t>(b)].count;
        }
    }
}

void write_leaf(GpuBvhNode& node, const Aabb& box, size_t begin, size_t count) noexcept {
    node.bmin_left = Vec4(box.bmin - Vec3{kBoxPad, kBoxPad, kBoxPad}, static_cast<float>(begin));
    node.bmax_count = Vec4(box.bmax + Vec3{kBoxPad, kBoxPad, kBoxPad}, static_cast<float>(count));
}

void write_internal(GpuBvhNode& node, const Aabb& box, size_t left_idx) noexcept {
    node.bmin_left = Vec4(box.bmin - Vec3{kBoxPad, kBoxPad, kBoxPad}, static_cast<float>(left_idx));
    node.bmax_count = Vec4(box.bmax + Vec3{kBoxPad, kBoxPad, kBoxPad}, 0.0f);
}

#ifndef __wasm__
void write_raw_leaf(RawBvhNode& node, const Aabb& box, size_t begin, size_t count) noexcept {
    node.f[0] = box.bmin.x - kBoxPad;
    node.f[1] = box.bmin.y - kBoxPad;
    node.f[2] = box.bmin.z - kBoxPad;
    node.f[3] = static_cast<float>(begin);
    node.f[4] = box.bmax.x + kBoxPad;
    node.f[5] = box.bmax.y + kBoxPad;
    node.f[6] = box.bmax.z + kBoxPad;
    node.f[7] = static_cast<float>(count);
}

void write_raw_internal(RawBvhNode& node, const Aabb& box, size_t left_idx) noexcept {
    node.f[0] = box.bmin.x - kBoxPad;
    node.f[1] = box.bmin.y - kBoxPad;
    node.f[2] = box.bmin.z - kBoxPad;
    node.f[3] = static_cast<float>(left_idx);
    node.f[4] = box.bmax.x + kBoxPad;
    node.f[5] = box.bmax.y + kBoxPad;
    node.f[6] = box.bmax.z + kBoxPad;
    node.f[7] = 0.0f;
}
#endif

// Fused 2-pointer partition + child (box, cbox) propagation (eliminates Pass-1 bounds scans).
size_t partition_fused(TriPrim* prims,
                       size_t begin,
                       size_t end,
                       const Aabb& cbox,
                       const SahSplitChoice& sp,
                       Aabb& lbox,
                       Aabb& lcbox,
                       Aabb& rbox,
                       Aabb& rcbox) noexcept {
    size_t mid = begin;
    if (sp.axis >= 0) {
        size_t i = begin;
        size_t j = end;
        lbox = {}; lcbox = {};
        rbox = {}; rcbox = {};
        while (i < j) {
            const Vec3 c = prim_c2(prims[i]);
            if (axis_val(c, sp.axis) < sp.split_pos) {
                lbox.grow_prim(prims[i]);
                lcbox.grow(c);
                ++i;
            } else {
                --j;
                std::swap(prims[i], prims[j]);
                const Vec3 rc = prim_c2(prims[j]);
                rbox.grow_prim(prims[j]);
                rcbox.grow(rc);
            }
        }
        mid = i;
    }

    if (mid == begin || mid == end) {
        const Vec3 cext = cbox.extent();
        int fallback_axis = 0;
        if (cext.y > cext.x && cext.y >= cext.z) fallback_axis = 1;
        else if (cext.z > cext.x && cext.z > cext.y) fallback_axis = 2;

        mid = begin + (end - begin) / 2u;
        std::nth_element(prims + begin, prims + mid, prims + end,
                         [fallback_axis](const TriPrim& a, const TriPrim& b) noexcept {
                             return prim_c2_axis(a, fallback_axis) < prim_c2_axis(b, fallback_axis);
                         });
        lbox = {}; lcbox = {};
        for (size_t k = begin; k < mid; ++k) {
            lbox.grow_prim(prims[k]);
            lcbox.grow(prim_c2(prims[k]));
        }
        rbox = {}; rcbox = {};
        for (size_t k = mid; k < end; ++k) {
            rbox.grow_prim(prims[k]);
            rcbox.grow(prim_c2(prims[k]));
        }
    }
    return mid;
}

void build_serial_vec(TriPrim* prims,
                      std::vector<GpuBvhNode>& nodes,
                      size_t node_idx,
                      size_t begin,
                      size_t end,
                      int depth,
                      const Aabb& box,
                      const Aabb& cbox) {
    const size_t count = end - begin;
    if (count <= kLeafSize || depth >= kMaxDepth || nodes.size() + 2u > kMaxFloat32Nodes) {
        write_leaf(nodes[node_idx], box, begin, count);
        return;
    }

    const size_t nbins = (count <= 64u) ? 4u : kSahBinsMax;
    std::array<std::array<SahBin, kSahBinsMax>, 3> bins{};
    bin_range_3axis(prims, begin, end, cbox, nbins, bins);
    const SahSplitChoice sp = evaluate_sah_bins(bins, cbox, nbins);

    Aabb lbox{}, lcbox{}, rbox{}, rcbox{};
    const size_t mid = partition_fused(prims, begin, end, cbox, sp, lbox, lcbox, rbox, rcbox);

    const size_t left_idx = nodes.size();
    nodes.emplace_back();
    nodes.emplace_back();
    write_internal(nodes[node_idx], box, left_idx);

    build_serial_vec(prims, nodes, left_idx, begin, mid, depth + 1, lbox, lcbox);
    build_serial_vec(prims, nodes, left_idx + 1u, mid, end, depth + 1, rbox, rcbox);
}

#ifndef __wasm__
constexpr size_t kSlabSize = 256u;
static_assert((kSlabSize & 1u) == 0u, "kSlabSize must be even so child pairs never straddle slabs");

struct SlabAlloc {
    std::atomic<size_t>* cursor = nullptr;
    size_t cap = 0u;
    size_t cur = 0u;
    size_t end = 0u;

    [[nodiscard]] size_t alloc_pair() noexcept {
        if (cur + 2u > end) {
            const size_t base = cursor->fetch_add(kSlabSize, std::memory_order_relaxed);
            cur = base;
            end = std::min(base + kSlabSize, cap);
            if (cur + 2u > end) return cap;
        }
        const size_t out = cur;
        cur += 2u;
        return out;
    }
};

struct SubTask {
    size_t node_idx = 0u;
    size_t begin = 0u;
    size_t end = 0u;
    int depth = 0;
    Aabb box{};
    Aabb cbox{};
};

// Lightweight scoped barrier thread-pool reused across all 4 parallel build_bvh() phases.
// Why: Eliminates repeated OS thread spawn/join overhead across ~30 top-tree splits and avoids
//      global thread-pool teardown hazards at process exit.
// Depends on: <thread>, <mutex>, <condition_variable> (desktop-only #ifndef __wasm__).
// Used by: build_bvh() in src/scene/bvh.cpp.
class ScopedPool {
public:
    explicit ScopedPool(size_t worker_count) : nw_(std::max<size_t>(1u, worker_count)) {
        if (nw_ > 1u) {
            threads_.reserve(nw_ - 1u);
            for (size_t tid = 1u; tid < nw_; ++tid) {
                threads_.emplace_back([this, tid]() { loop(tid); });
            }
        }
    }

    ~ScopedPool() noexcept {
        if (!threads_.empty()) {
            {
                std::lock_guard<std::mutex> lk(mtx_);
                stop_ = true;
                ++epoch_;
            }
            cv_start_.notify_all();
            for (auto& th : threads_) th.join();
        }
    }

    ScopedPool(const ScopedPool&) = delete;
    ScopedPool& operator=(const ScopedPool&) = delete;

    [[nodiscard]] size_t size() const noexcept { return nw_; }

    template <typename Fn>
    void parallel_for(Fn&& fn) {
        if (nw_ <= 1u) {
            fn(0u, 1u);
            return;
        }
        using FnType = std::remove_reference_t<Fn>;
        auto thunk = [](void* ctx, size_t tid, size_t nw) {
            (*static_cast<FnType*>(ctx))(tid, nw);
        };
        {
            std::lock_guard<std::mutex> lk(mtx_);
            fn_ = thunk;
            ctx_ = const_cast<void*>(static_cast<const void*>(&fn));
            remaining_ = nw_ - 1u;
            ++epoch_;
        }
        cv_start_.notify_all();
        // RAII barrier guard ensures worker threads finish before stack `ctx_` unwinds on exception.
        struct WaitGuard {
            ScopedPool& pool;
            ~WaitGuard() noexcept {
                std::unique_lock<std::mutex> lk(pool.mtx_);
                pool.cv_done_.wait(lk, [&]() { return pool.remaining_ == 0u; });
                pool.fn_ = nullptr;
                pool.ctx_ = nullptr;
            }
        } guard{*this};
        fn(0u, nw_);
    }

private:
    void loop(size_t tid) {
        uint64_t seen = 0u;
        while (true) {
            void (*fn)(void*, size_t, size_t) = nullptr;
            void* ctx = nullptr;
            {
                std::unique_lock<std::mutex> lk(mtx_);
                cv_start_.wait(lk, [this, seen]() { return epoch_ != seen; });
                seen = epoch_;
                if (stop_) return;
                fn = fn_;
                ctx = ctx_;
            }
            if (fn) fn(ctx, tid, nw_);
            {
                std::lock_guard<std::mutex> lk(mtx_);
                if (--remaining_ == 0u) cv_done_.notify_one();
            }
        }
    }

    size_t nw_ = 1u;
    std::vector<std::thread> threads_;
    std::mutex mtx_;
    std::condition_variable cv_start_;
    std::condition_variable cv_done_;
    uint64_t epoch_ = 0u;
    size_t remaining_ = 0u;
    bool stop_ = false;
    void (*fn_)(void*, size_t, size_t) = nullptr;
    void* ctx_ = nullptr;
};
#endif // !__wasm__

} // namespace

void build_bvh(std::vector<GpuTriangle>& triangles, std::vector<GpuBvhNode>& out_nodes) {
    out_nodes.clear();
    if (triangles.empty()) {
        return;
    }
    const size_t n = triangles.size();

#ifdef __wasm__
    auto prims = std::make_unique_for_overwrite<TriPrim[]>(n);
    Aabb root_box{}, root_cbox{};
    for (size_t i = 0u; i < n; ++i) {
        prims[i] = make_tri_prim(triangles[i], static_cast<uint32_t>(i));
        root_box.grow_prim(prims[i]);
        root_cbox.grow(prim_c2(prims[i]));
    }
    // Reserve ~1.0625*N (> worst-case Taipei overview node ratio) to prevent a 2x vector realloc spike in Wasm RAM.
    out_nodes.reserve(n + (n >> 4) + 64u);
    out_nodes.emplace_back();
    build_serial_vec(prims.get(), out_nodes, 0u, 0u, n, 0, root_box, root_cbox);

    // Zero-extra-RAM in-place cycle permutation of triangles using prims[d].idx as visited marker.
    for (size_t k = 0u; k < n; ++k) {
        uint32_t d = static_cast<uint32_t>(k);
        uint32_t s = prims[d].idx;
        if (s == d) continue;
        const GpuTriangle saved = triangles[d];
        while (s != static_cast<uint32_t>(k)) {
            triangles[d] = triangles[s];
            prims[d].idx = d;
            d = s;
            s = prims[d].idx;
        }
        triangles[d] = saved;
        prims[d].idx = d;
    }
#else
    unsigned int hw = std::thread::hardware_concurrency();
    if (hw == 0u) hw = 1u;
    if (n < 32768u || hw <= 1u) {
        auto prims = std::make_unique_for_overwrite<TriPrim[]>(n);
        Aabb root_box{}, root_cbox{};
        for (size_t i = 0u; i < n; ++i) {
            prims[i] = make_tri_prim(triangles[i], static_cast<uint32_t>(i));
            root_box.grow_prim(prims[i]);
            root_cbox.grow(prim_c2(prims[i]));
        }
        // Reserve ~1.0625*N (> worst-case Taipei overview node ratio) to prevent a 2x vector realloc spike in Wasm RAM.
    out_nodes.reserve(n + (n >> 4) + 64u);
        out_nodes.emplace_back();
        build_serial_vec(prims.get(), out_nodes, 0u, 0u, n, 0, root_box, root_cbox);
        std::vector<GpuTriangle> sorted(n);
        for (size_t i = 0u; i < n; ++i) sorted[i] = triangles[prims[i].idx];
        triangles.swap(sorted);
        return;
    }

    const size_t nw = std::min<size_t>(hw, std::max<size_t>(2u, n / 16384u));
    ScopedPool pool(nw);

    // Phase 1: Parallel TriPrim extraction (0 ms uninit allocation) + root (box, cbox) reduction
    auto prims = std::make_unique_for_overwrite<TriPrim[]>(n);
    std::vector<Aabb> t_box(nw), t_cbox(nw);
    pool.parallel_for([&](size_t tid, size_t nworkers) {
        const size_t chunk = (n + nworkers - 1u) / nworkers;
        const size_t b0 = std::min(n, tid * chunk);
        const size_t b1 = std::min(n, b0 + chunk);
        Aabb lb{}, lc{};
        for (size_t i = b0; i < b1; ++i) {
            const TriPrim p = make_tri_prim(triangles[i], static_cast<uint32_t>(i));
            prims[i] = p;
            lb.grow_prim(p);
            lc.grow(prim_c2(p));
        }
        t_box[tid] = lb;
        t_cbox[tid] = lc;
    });
    Aabb root_box{}, root_cbox{};
    for (size_t tid = 0u; tid < nw; ++tid) {
        root_box.grow(t_box[tid]);
        root_cbox.grow(t_cbox[tid]);
    }

    // Uninitialized node staging avoids ~50 ms single-threaded memset and pins 0 excess heap on out_nodes.
    const size_t max_nodes = std::min<size_t>(kMaxFloat32Nodes, 2u * n + nw * kSlabSize + 32u);
    auto raw_nodes = std::make_unique_for_overwrite<RawBvhNode[]>(max_nodes);
    std::atomic<size_t> node_cursor{1u};

    // Phase 2: Parallel top-tree partitioning for large ranges (>= 65536 prims)
    constexpr size_t kParallelTopMin = 65536u;
    std::unique_ptr<TriPrim[]> prims_tmp;
    if (n >= kParallelTopMin) {
        prims_tmp = std::make_unique_for_overwrite<TriPrim[]>(n);
    }
    std::vector<std::array<std::array<SahBin, kSahBinsMax>, 3>> t_bins(nw);
    std::vector<size_t> t_left_cnt(nw), t_right_cnt(nw), t_left_off(nw), t_right_off(nw);
    std::vector<Aabb> t_lbox(nw), t_lcbox(nw), t_rbox(nw), t_rcbox(nw);

    std::deque<SubTask> work_q;
    std::vector<SubTask> top_stack;
    top_stack.push_back(SubTask{0u, 0u, n, 0, root_box, root_cbox});

    while (!top_stack.empty()) {
        const SubTask cur = top_stack.back();
        top_stack.pop_back();
        const size_t count = cur.end - cur.begin;
        if (count <= kLeafSize || cur.depth >= kMaxDepth) {
            write_raw_leaf(raw_nodes[cur.node_idx], cur.box, cur.begin, count);
            continue;
        }
        if (count < kParallelTopMin) {
            work_q.push_back(cur);
            continue;
        }

        // Parallel 3-axis binning across all workers
        pool.parallel_for([&](size_t tid, size_t nworkers) {
            const size_t chunk = (count + nworkers - 1u) / nworkers;
            const size_t b0 = cur.begin + std::min(count, tid * chunk);
            const size_t b1 = cur.begin + std::min(count, (tid + 1u) * chunk);
            auto& lbins = t_bins[tid];
            for (auto& ax : lbins) {
                for (auto& b : ax) b = SahBin{};
            }
            if (b0 < b1) bin_range_3axis(prims.get(), b0, b1, cur.cbox, kSahBinsMax, lbins);
        });
        std::array<std::array<SahBin, kSahBinsMax>, 3> merged_bins{};
        for (size_t tid = 0u; tid < nw; ++tid) {
            for (size_t ax = 0u; ax < 3u; ++ax) {
                for (size_t b = 0u; b < kSahBinsMax; ++b) {
                    merged_bins[ax][b].bounds.grow(t_bins[tid][ax][b].bounds);
                    merged_bins[ax][b].count += t_bins[tid][ax][b].count;
                }
            }
        }
        const SahSplitChoice sp = evaluate_sah_bins(merged_bins, cur.cbox, kSahBinsMax);

        size_t mid = cur.begin;
        Aabb lbox{}, lcbox{}, rbox{}, rcbox{};
        bool parallel_ok = false;
        if (sp.axis >= 0) {
            pool.parallel_for([&](size_t tid, size_t nworkers) {
                const size_t chunk = (count + nworkers - 1u) / nworkers;
                const size_t b0 = cur.begin + std::min(count, tid * chunk);
                const size_t b1 = cur.begin + std::min(count, (tid + 1u) * chunk);
                size_t lc = 0u;
                for (size_t i = b0; i < b1; ++i) {
                    if (prim_c2_axis(prims[i], sp.axis) < sp.split_pos) ++lc;
                }
                t_left_cnt[tid] = lc;
                t_right_cnt[tid] = (b1 - b0) - lc;
            });
            size_t total_left = 0u;
            for (size_t tid = 0u; tid < nw; ++tid) total_left += t_left_cnt[tid];
            if (total_left > 0u && total_left < count) {
                parallel_ok = true;
                mid = cur.begin + total_left;
                size_t lo = cur.begin;
                size_t ro = mid;
                for (size_t tid = 0u; tid < nw; ++tid) {
                    t_left_off[tid] = lo;
                    lo += t_left_cnt[tid];
                    t_right_off[tid] = ro;
                    ro += t_right_cnt[tid];
                }
                pool.parallel_for([&](size_t tid, size_t nworkers) {
                    const size_t chunk = (count + nworkers - 1u) / nworkers;
                    const size_t b0 = cur.begin + std::min(count, tid * chunk);
                    const size_t b1 = cur.begin + std::min(count, (tid + 1u) * chunk);
                    size_t lpos = t_left_off[tid];
                    size_t rpos = t_right_off[tid];
                    Aabb lb{}, lcb{}, rb{}, rcb{};
                    for (size_t i = b0; i < b1; ++i) {
                        const TriPrim& p = prims[i];
                        const Vec3 c = prim_c2(p);
                        if (axis_val(c, sp.axis) < sp.split_pos) {
                            prims_tmp[lpos++] = p;
                            lb.grow_prim(p);
                            lcb.grow(c);
                        } else {
                            prims_tmp[rpos++] = p;
                            rb.grow_prim(p);
                            rcb.grow(c);
                        }
                    }
                    t_lbox[tid] = lb; t_lcbox[tid] = lcb;
                    t_rbox[tid] = rb; t_rcbox[tid] = rcb;
                });
                pool.parallel_for([&](size_t tid, size_t nworkers) {
                    const size_t chunk = (count + nworkers - 1u) / nworkers;
                    const size_t b0 = cur.begin + std::min(count, tid * chunk);
                    const size_t b1 = cur.begin + std::min(count, (tid + 1u) * chunk);
                    if (b0 < b1) {
                        std::memcpy(prims.get() + b0, prims_tmp.get() + b0, (b1 - b0) * sizeof(TriPrim));
                    }
                });
                for (size_t tid = 0u; tid < nw; ++tid) {
                    lbox.grow(t_lbox[tid]); lcbox.grow(t_lcbox[tid]);
                    rbox.grow(t_rbox[tid]); rcbox.grow(t_rcbox[tid]);
                }
            }
        }
        if (!parallel_ok) {
            mid = partition_fused(prims.get(), cur.begin, cur.end, cur.cbox, SahSplitChoice{},
                                  lbox, lcbox, rbox, rcbox);
        }

        const size_t left_idx = node_cursor.fetch_add(2u, std::memory_order_relaxed);
        if (left_idx + 1u >= max_nodes) {
            write_raw_leaf(raw_nodes[cur.node_idx], cur.box, cur.begin, count);
            continue;
        }
        write_raw_internal(raw_nodes[cur.node_idx], cur.box, left_idx);
        top_stack.push_back(SubTask{left_idx + 1u, mid, cur.end, cur.depth + 1, rbox, rcbox});
        top_stack.push_back(SubTask{left_idx, cur.begin, mid, cur.depth + 1, lbox, lcbox});
    }

    // Release ping-pong scratch before subtree builds + final triangle gather.
    prims_tmp.reset();

    // Phase 3: Dynamic work-stealing subtree builds writing lock-free into 256-node slabs.
    if (!work_q.empty()) {
        std::mutex q_mtx;
        std::condition_variable q_cv;
        size_t active_tasks = work_q.size();

        auto build_subtree = [&](auto&& self,
                                 SlabAlloc& slab,
                                 size_t node_idx,
                                 size_t begin,
                                 size_t end,
                                 int depth,
                                 const Aabb& box,
                                 const Aabb& cbox) -> void {
            const size_t count = end - begin;
            if (count <= kLeafSize || depth >= kMaxDepth) {
                write_raw_leaf(raw_nodes[node_idx], box, begin, count);
                return;
            }
            const size_t nbins = (count <= 64u) ? 4u : kSahBinsMax;
            std::array<std::array<SahBin, kSahBinsMax>, 3> bins{};
            bin_range_3axis(prims.get(), begin, end, cbox, nbins, bins);
            const SahSplitChoice sp = evaluate_sah_bins(bins, cbox, nbins);

            Aabb lbox{}, lcbox{}, rbox{}, rcbox{};
            const size_t mid = partition_fused(prims.get(), begin, end, cbox, sp, lbox, lcbox, rbox, rcbox);

            const size_t left_idx = slab.alloc_pair();
            if (left_idx + 1u >= max_nodes) {
                write_raw_leaf(raw_nodes[node_idx], box, begin, count);
                return;
            }
            write_raw_internal(raw_nodes[node_idx], box, left_idx);

            const size_t lcnt = mid - begin;
            const size_t rcnt = end - mid;
            if (count >= 16384u && lcnt >= 4096u && rcnt >= 4096u) {
                {
                    std::lock_guard<std::mutex> lk(q_mtx);
                    work_q.push_back(SubTask{left_idx + 1u, mid, end, depth + 1, rbox, rcbox});
                    ++active_tasks;
                }
                q_cv.notify_one();
                self(self, slab, left_idx, begin, mid, depth + 1, lbox, lcbox);
            } else {
                self(self, slab, left_idx, begin, mid, depth + 1, lbox, lcbox);
                self(self, slab, left_idx + 1u, mid, end, depth + 1, rbox, rcbox);
            }
        };

        pool.parallel_for([&](size_t, size_t) {
            SlabAlloc slab{&node_cursor, max_nodes, 0u, 0u};
            while (true) {
                SubTask task{};
                {
                    std::unique_lock<std::mutex> lk(q_mtx);
                    q_cv.wait(lk, [&]() { return !work_q.empty() || active_tasks == 0u; });
                    if (work_q.empty()) break;
                    task = work_q.front();
                    work_q.pop_front();
                }
                build_subtree(build_subtree, slab, task.node_idx, task.begin, task.end,
                              task.depth, task.box, task.cbox);
                {
                    std::lock_guard<std::mutex> lk(q_mtx);
                    if (--active_tasks == 0u) q_cv.notify_all();
                }
            }
        });
    }

    // Copy only the exact used node range into out_nodes (no pinned 2*N excess capacity).
    static_assert(std::is_trivially_copyable_v<GpuBvhNode>, "GpuBvhNode must be trivially copyable");
    const size_t used_nodes = std::min(max_nodes, node_cursor.load(std::memory_order_relaxed));
    out_nodes.resize(used_nodes);
    pool.parallel_for([&](size_t tid, size_t nworkers) {
        const size_t chunk = (used_nodes + nworkers - 1u) / nworkers;
        const size_t b0 = std::min(used_nodes, tid * chunk);
        const size_t b1 = std::min(used_nodes, b0 + chunk);
        if (b0 < b1) {
            std::memcpy(static_cast<void*>(out_nodes.data() + b0),
                        static_cast<const void*>(raw_nodes.get() + b0),
                        (b1 - b0) * sizeof(GpuBvhNode));
        }
    });
    raw_nodes.reset();

    // Phase 4: Parallel linear gather via uninitialized byte buffer (avoids ~100 ms single-thread memset).
    static_assert(std::is_trivially_copyable_v<GpuTriangle>, "GpuTriangle must be trivially copyable");
    auto raw_sorted = std::make_unique_for_overwrite<uint8_t[]>(n * sizeof(GpuTriangle));
    pool.parallel_for([&](size_t tid, size_t nworkers) {
        const size_t chunk = (n + nworkers - 1u) / nworkers;
        const size_t b0 = std::min(n, tid * chunk);
        const size_t b1 = std::min(n, b0 + chunk);
        uint8_t* dst = raw_sorted.get();
        const GpuTriangle* src = triangles.data();
        for (size_t i = b0; i < b1; ++i) {
            std::memcpy(dst + i * sizeof(GpuTriangle),
                        static_cast<const void*>(&src[prims[i].idx]),
                        sizeof(GpuTriangle));
        }
    });
    pool.parallel_for([&](size_t tid, size_t nworkers) {
        const size_t chunk = (n + nworkers - 1u) / nworkers;
        const size_t b0 = std::min(n, tid * chunk);
        const size_t b1 = std::min(n, b0 + chunk);
        if (b0 < b1) {
            std::memcpy(static_cast<void*>(triangles.data() + b0),
                        static_cast<const void*>(raw_sorted.get() + b0 * sizeof(GpuTriangle)),
                        (b1 - b0) * sizeof(GpuTriangle));
        }
    });
#endif
}

namespace {

constexpr int kTlasMaxDepth = 36;

void build_tlas_recursive(TriPrim* prims,
                          std::vector<GpuBvhNode>& nodes,
                          size_t node_idx,
                          size_t begin,
                          size_t end,
                          int depth,
                          const Aabb& box,
                          const Aabb& cbox) {
    const size_t count = end - begin;
    if (count <= kLeafSize || depth >= kTlasMaxDepth) {
        write_leaf(nodes[node_idx], box, begin, count);
        return;
    }

    const size_t nbins = (count <= 64u) ? 4u : kSahBinsMax;
    std::array<std::array<SahBin, kSahBinsMax>, 3> bins{};
    bin_range_3axis(prims, begin, end, cbox, nbins, bins);
    const SahSplitChoice sp = evaluate_sah_bins(bins, cbox, nbins);

    Aabb lbox{}, lcbox{}, rbox{}, rcbox{};
    const size_t mid = partition_fused(prims, begin, end, cbox, sp, lbox, lcbox, rbox, rcbox);

    const size_t left_idx = nodes.size();
    nodes.emplace_back();
    nodes.emplace_back();
    write_internal(nodes[node_idx], box, left_idx);

    build_tlas_recursive(prims, nodes, left_idx, begin, mid, depth + 1, lbox, lcbox);
    build_tlas_recursive(prims, nodes, left_idx + 1u, mid, end, depth + 1, rbox, rcbox);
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
    auto prims = std::make_unique_for_overwrite<TriPrim[]>(n);
    Aabb root_box{}, root_cbox{};
    for (size_t i = 0u; i < n; ++i) {
        prims[i] = TriPrim{
            bounds[i].bmin.x, bounds[i].bmin.y, bounds[i].bmin.z,
            bounds[i].bmax.x, bounds[i].bmax.y, bounds[i].bmax.z,
            static_cast<uint32_t>(i),
        };
        root_box.grow_prim(prims[i]);
        root_cbox.grow(prim_c2(prims[i]));
    }

    out_nodes.reserve(n + (n >> 2) + 32u);
    out_nodes.emplace_back();
    build_tlas_recursive(prims.get(), out_nodes, 0u, 0u, n, 0, root_box, root_cbox);

    // Reorder instances and bounds in lockstep to match contiguous TLAS leaf ranges.
    std::vector<GpuInstance> sorted_inst(n);
    std::vector<InstanceBounds> sorted_bounds(n);
    for (size_t i = 0u; i < n; ++i) {
        const uint32_t src = prims[i].idx;
        sorted_inst[i] = instances[src];
        sorted_bounds[i] = bounds[src];
    }
    instances.swap(sorted_inst);
    bounds.swap(sorted_bounds);
}

} // namespace rt
