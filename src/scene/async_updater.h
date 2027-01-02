#pragma once

#ifdef __wasm__
#error "src/scene/async_updater.h is desktop multi-threaded-only and must not be included in WebAssembly builds."
#endif

#include "io/ground_gen.h"
#include "io/hero_loader.h"
#include "scene/scene.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace rt {

struct GroundDetailResult {
    GroundDetailRequest req{};
    ImageRgba8 img{};
    uint64_t generation = 0u;
};

struct HeroLoadResult {
    uint32_t hero_id = 0u;
    bool ok = false;
    uint64_t generation = 0u;
};

// Why: Typed request struct avoids duplicated PendingLod fields and prevents tri_budget/ground_mat swaps.
// Used by: AsyncSceneUpdater::submit_adaptive_lod (src/scene/async_updater.cpp), src/main.cpp.
struct AdaptiveLodRequest {
    std::shared_ptr<SceneBlueprint> blueprint;
    std::shared_ptr<HeroStreamCache> hero_cache;
    OrbitCamera camera{};
    int tri_budget = 1850000;
    int ground_mat_index = -1;
    std::shared_ptr<const RtgDecoded> rtg_decoded;
    std::vector<uint8_t> rtg_bytes;
};

struct AdaptiveLodResult {
    std::vector<GpuTriangle> triangles;
    std::vector<GpuTriGeom> tri_geom;
    std::vector<GpuTriShade> tri_shade;
    std::vector<GpuBvhNode> bvh_nodes;
    std::vector<GpuInstance> instances;
    int tlas_root = -1;
    int sign_cantilever_blas_root = -1;
    int sign_pole_blas_root = -1;
    LodStats lod_stats{};
    Vec2 lod_center_xz{};
    Vec3 lod_eye_pos{};
    Vec2 lod_fwd_xz{0.0f, -1.0f};
    uint64_t generation = 0u;
};

// Persistent race-free 2-thread background updater separating fast ground-detail rasterization
// (`gd_worker_`) from heavier adaptive blueprint LOD/BVH rebuilds (`lod_worker_`) so ground updates
// never suffer head-of-line blocking behind BVH builds. Uses latest-request-wins coalescing
// and a generation counter for instant non-blocking invalidation on scene switch.
// Depends on: SceneBlueprint / GroundDetailRequest (src/scene/scene.h), rasterize_rtg_decoded (src/io/ground_gen.h).
// Used by: src/main.cpp, tests/test_cpu_tracer.cpp.
class AsyncSceneUpdater {
public:
    AsyncSceneUpdater();
    ~AsyncSceneUpdater() noexcept;

    AsyncSceneUpdater(const AsyncSceneUpdater&) = delete;
    AsyncSceneUpdater& operator=(const AsyncSceneUpdater&) = delete;
    AsyncSceneUpdater(AsyncSceneUpdater&&) = delete;
    AsyncSceneUpdater& operator=(AsyncSceneUpdater&&) = delete;

    // Bumps generation counter and discards queued/completed stale results immediately.
    void invalidate() noexcept;

    void submit_ground_detail(std::shared_ptr<const RtgDecoded> decoded, const GroundDetailRequest& req);
    // Submits multiple stale ground rings (ordered largest-first). When multiple idle CPU cores are
    // available (hardware_concurrency >= 4 and !adaptive_lod_busy()), rasterizes them concurrently with
    // fair per-ring thread budgets and delivers each ring as soon as it finishes; otherwise rasterizes
    // only the largest ring first.
    void submit_ground_detail_batch(std::shared_ptr<const RtgDecoded> decoded,
                                    std::vector<GroundDetailRequest> reqs);
    [[nodiscard]] std::optional<GroundDetailResult> poll_ground_detail();
    [[nodiscard]] bool ground_detail_busy() const noexcept { return gd_busy_.load(std::memory_order_acquire); }

    void submit_adaptive_lod(AdaptiveLodRequest req);
    [[nodiscard]] std::optional<AdaptiveLodResult> poll_adaptive_lod();
    [[nodiscard]] bool adaptive_lod_busy() const noexcept { return lod_busy_.load(std::memory_order_acquire); }

    void submit_hero_load(uint32_t hero_id,
                          std::filesystem::path rth_path,
                          std::shared_ptr<HeroStreamCache> cache);
    [[nodiscard]] std::optional<HeroLoadResult> poll_hero_loaded();
    [[nodiscard]] bool hero_load_busy() const noexcept { return hero_busy_.load(std::memory_order_acquire); }

private:
    struct PendingGd {
        std::shared_ptr<const RtgDecoded> decoded;
        std::vector<GroundDetailRequest> reqs;
        uint64_t generation = 0u;
    };
    struct PendingHero {
        uint32_t hero_id = 0u;
        std::filesystem::path path;
        std::shared_ptr<HeroStreamCache> cache;
        uint64_t generation = 0u;
    };
    struct PendingLod {
        AdaptiveLodRequest req{};
        uint64_t generation = 0u;
    };

    void gd_worker_loop();
    void lod_worker_loop();

    mutable std::mutex mutex_;
    std::condition_variable gd_cv_;
    std::condition_variable lod_cv_;
    bool stop_ = false;
    uint64_t generation_ = 1u;

    std::optional<PendingGd> pending_gd_;
    std::deque<GroundDetailResult> done_gd_;
    bool gd_running_ = false;
    std::atomic<bool> gd_busy_{false};

    std::optional<PendingHero> pending_hero_;
    std::optional<HeroLoadResult> done_hero_;
    bool hero_running_ = false;
    std::atomic<bool> hero_busy_{false};

    std::optional<PendingLod> pending_lod_;
    std::optional<AdaptiveLodResult> done_lod_;
    bool lod_running_ = false;
    std::atomic<bool> lod_busy_{false};

    std::thread gd_worker_;
    std::thread lod_worker_;
};

} // namespace rt
