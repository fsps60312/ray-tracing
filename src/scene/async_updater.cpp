#include "scene/async_updater.h"
#include "io/proc_mesh.h"

#include <algorithm>
#include <cmath>
#include <thread>
#include <utility>
#include <vector>

namespace rt {

AsyncSceneUpdater::AsyncSceneUpdater() {
    gd_worker_ = std::thread([this]() { gd_worker_loop(); });
    try {
        lod_worker_ = std::thread([this]() { lod_worker_loop(); });
    } catch (...) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stop_ = true;
        }
        gd_cv_.notify_all();
        if (gd_worker_.joinable()) gd_worker_.join();
        throw;
    }
}

AsyncSceneUpdater::~AsyncSceneUpdater() noexcept {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
        pending_gd_.reset();
        pending_hero_.reset();
        pending_lod_.reset();
    }
    gd_cv_.notify_all();
    lod_cv_.notify_all();
    if (gd_worker_.joinable()) gd_worker_.join();
    if (lod_worker_.joinable()) lod_worker_.join();
}

void AsyncSceneUpdater::invalidate() noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    ++generation_;
    pending_gd_.reset();
    done_gd_.clear();
    pending_hero_.reset();
    done_hero_.reset();
    pending_lod_.reset();
    done_lod_.reset();
    // Clear busy flags if worker is not currently mid-job (prevents livelock when queued job is cancelled before wake).
    if (!gd_running_) gd_busy_.store(false, std::memory_order_release);
    if (!hero_running_) hero_busy_.store(false, std::memory_order_release);
    if (!lod_running_) lod_busy_.store(false, std::memory_order_release);
}

void AsyncSceneUpdater::submit_ground_detail(std::shared_ptr<const RtgDecoded> decoded,
                                             const GroundDetailRequest& req) {
    if (!decoded || req.tier >= Scene::kDetailRingCount || req.resolution <= 0) return;
    submit_ground_detail_batch(std::move(decoded), std::vector<GroundDetailRequest>{req});
}

void AsyncSceneUpdater::submit_ground_detail_batch(std::shared_ptr<const RtgDecoded> decoded,
                                                   std::vector<GroundDetailRequest> reqs) {
    if (!decoded || reqs.empty()) return;
    std::vector<GroundDetailRequest> valid;
    valid.reserve(reqs.size());
    for (const auto& r : reqs) {
        if (r.tier >= 0 && r.tier < Scene::kDetailRingCount && r.resolution > 0) {
            valid.push_back(r);
        }
    }
    if (valid.empty()) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        pending_gd_ = PendingGd{std::move(decoded), std::move(valid), generation_};
        gd_busy_.store(true, std::memory_order_release);
    }
    gd_cv_.notify_one();
}

std::optional<GroundDetailResult> AsyncSceneUpdater::poll_ground_detail() {
    std::lock_guard<std::mutex> lock(mutex_);
    while (!done_gd_.empty()) {
        auto res = std::move(done_gd_.front());
        done_gd_.pop_front();
        if (res.generation == generation_) {
            return res;
        }
    }
    return std::nullopt;
}

void AsyncSceneUpdater::submit_adaptive_lod(AdaptiveLodRequest req) {
    if (!req.blueprint) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        pending_lod_ = PendingLod{std::move(req), generation_};
        lod_busy_.store(true, std::memory_order_release);
    }
    lod_cv_.notify_one();
}

std::optional<AdaptiveLodResult> AsyncSceneUpdater::poll_adaptive_lod() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!done_lod_) return std::nullopt;
    if (done_lod_->generation != generation_) {
        done_lod_.reset();
        return std::nullopt;
    }
    auto res = std::move(*done_lod_);
    done_lod_.reset();
    return res;
}

void AsyncSceneUpdater::submit_hero_load(uint32_t hero_id,
                                         std::filesystem::path rth_path,
                                         std::shared_ptr<HeroStreamCache> cache) {
    if (hero_id == 0u || rth_path.empty() || !cache) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        pending_hero_ = PendingHero{hero_id, std::move(rth_path), std::move(cache), generation_};
        hero_busy_.store(true, std::memory_order_release);
    }
    gd_cv_.notify_one();
}

std::optional<HeroLoadResult> AsyncSceneUpdater::poll_hero_loaded() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!done_hero_) return std::nullopt;
    if (done_hero_->generation != generation_) {
        done_hero_.reset();
        return std::nullopt;
    }
    auto res = *done_hero_;
    done_hero_.reset();
    return res;
}

void AsyncSceneUpdater::gd_worker_loop() {
    while (true) {
        std::optional<PendingGd> job_gd;
        std::optional<PendingHero> job_hero;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            gd_cv_.wait(lock, [this]() {
                return stop_ || pending_gd_.has_value() || pending_hero_.has_value();
            });
            if (stop_) break;
            if (pending_gd_) {
                job_gd = std::move(*pending_gd_);
                pending_gd_.reset();
                gd_running_ = true;
            } else if (pending_hero_) {
                job_hero = std::move(*pending_hero_);
                pending_hero_.reset();
                hero_running_ = true;
            }
        }
        if (job_gd && job_gd->decoded && !job_gd->reqs.empty()) {
            const unsigned int ncores = std::max(1u, std::thread::hardware_concurrency());
            const bool can_parallel_rings = (job_gd->reqs.size() >= 2u) &&
                                            (ncores >= 4u) &&
                                            !lod_busy_.load(std::memory_order_acquire);
            auto run_one = [&](const GroundDetailRequest& req, unsigned int per_ring_threads) {
                auto img = rasterize_rtg_decoded(*job_gd->decoded,
                                                 req.resolution,
                                                 req.focus_x - req.half_win,
                                                 req.focus_x + req.half_win,
                                                 req.focus_z - req.half_win,
                                                 req.focus_z + req.half_win,
                                                 nullptr,
                                                 per_ring_threads);
                if (img) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (job_gd->generation == generation_) {
                        done_gd_.push_back(GroundDetailResult{req, std::move(*img), job_gd->generation});
                    }
                }
            };
            if (can_parallel_rings) {
                const size_t nrings = job_gd->reqs.size();
                const unsigned int share = std::max(1u, ncores / static_cast<unsigned int>(nrings));
                std::vector<std::thread> ring_threads;
                ring_threads.reserve(nrings - 1u);
                struct JoinGuard {
                    std::vector<std::thread>& ts;
                    ~JoinGuard() noexcept {
                        for (auto& t : ts) {
                            if (t.joinable()) t.join();
                        }
                    }
                } guard{ring_threads};
                for (size_t i = 1u; i < nrings; ++i) {
                    ring_threads.emplace_back([&, i]() { run_one(job_gd->reqs[i], share); });
                }
                // Largest ring (index 0) runs on this worker thread immediately with any remainder cores
                const unsigned int primary_share = std::max(share, ncores - share * static_cast<unsigned int>(nrings - 1u));
                run_one(job_gd->reqs[0], primary_share);
            } else {
                // Constrained/busy CPU: prioritize ONLY the largest stale ring first (index 0)
                run_one(job_gd->reqs[0], 0u);
            }
            std::lock_guard<std::mutex> lock(mutex_);
            gd_running_ = false;
            if (!pending_gd_) gd_busy_.store(false, std::memory_order_release);
        } else if (job_hero && job_hero->cache) {
            auto asset = load_rth_file(job_hero->path,
                                       job_hero->hero_id,
                                       kHeroObjIdBase + job_hero->hero_id);
            const bool loaded = asset.has_value();
            bool still_current = false;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                still_current = (job_hero->generation == generation_);
            }
            if (loaded && still_current) {
                job_hero->cache->insert(job_hero->hero_id, std::move(*asset));
            }
            std::lock_guard<std::mutex> lock(mutex_);
            if (job_hero->generation == generation_) {
                done_hero_ = HeroLoadResult{job_hero->hero_id, loaded, job_hero->generation};
            }
            hero_running_ = false;
            if (!pending_hero_) hero_busy_.store(false, std::memory_order_release);
        }
    }
}

void AsyncSceneUpdater::lod_worker_loop() {
    while (true) {
        std::optional<PendingLod> job_lod;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            lod_cv_.wait(lock, [this]() { return stop_ || pending_lod_.has_value(); });
            if (stop_) break;
            job_lod = std::move(*pending_lod_);
            pending_lod_.reset();
            lod_running_ = true;
        }
        if (job_lod && job_lod->req.blueprint) {
            Scene scratch{};
            scratch.blueprint = std::move(job_lod->req.blueprint);
            scratch.hero_cache = std::move(job_lod->req.hero_cache);
            scratch.camera = job_lod->req.camera;
            scratch.tri_budget = job_lod->req.tri_budget;
            scratch.ground_mat_index = job_lod->req.ground_mat_index;
            scratch.ground_rtg_decoded = std::move(job_lod->req.rtg_decoded);
            scratch.ground_rtg_bytes = std::move(job_lod->req.rtg_bytes);

            rebuild_scene_from_blueprint(scratch, scratch.tri_budget);

            // Parallel hot/cold GpuTriangle split (cuts 1.89M split from ~30 ms to ~5 ms on 8 cores).
            const size_t nt = scratch.triangles.size();
            std::vector<GpuTriGeom> tri_geom(nt);
            std::vector<GpuTriShade> tri_shade(nt);
            const auto split_range = [&](size_t b0, size_t b1) {
                const GpuTriangle* __restrict src = scratch.triangles.data();
                GpuTriGeom* __restrict dg = tri_geom.data();
                GpuTriShade* __restrict ds = tri_shade.data();
                for (size_t i = b0; i < b1; ++i) {
                    dg[i] = GpuTriGeom{src[i].v0_u0, src[i].e1_v0, src[i].e2_u1};
                    ds[i] = GpuTriShade{src[i].n0_v1, src[i].n1_u2, src[i].n2_v2, src[i].mat_pad};
                }
            };
            unsigned int nth = std::thread::hardware_concurrency();
            if (nth == 0u) nth = 1u;
            if (nt >= 65536u && nth > 1u) {
                const size_t nw = std::min<size_t>(nth, std::max<size_t>(2u, nt / 65536u));
                const size_t chunk = (nt + nw - 1u) / nw;
                std::vector<std::thread> ths;
                ths.reserve(nw - 1u);
                for (size_t wi = 1u; wi < nw; ++wi) {
                    const size_t b0 = std::min(nt, wi * chunk);
                    const size_t b1 = std::min(nt, b0 + chunk);
                    ths.emplace_back(split_range, b0, b1);
                }
                split_range(0u, std::min(nt, chunk));
                for (auto& th : ths) th.join();
            } else {
                split_range(0u, nt);
            }

            const Vec3 eye = scratch.camera.position();
            const Vec3 fwd = scratch.camera.forward();
            const float fl = std::hypot(fwd.x, fwd.z);
            const Vec2 fwd_xz = (fl > 1e-4f) ? Vec2{fwd.x / fl, fwd.z / fl} : Vec2{0.0f, -1.0f};

            std::lock_guard<std::mutex> lock(mutex_);
            if (job_lod->generation == generation_) {
                done_lod_ = AdaptiveLodResult{
                    std::move(scratch.triangles),
                    std::move(tri_geom),
                    std::move(tri_shade),
                    std::move(scratch.bvh_nodes),
                    std::move(scratch.instances),
                    scratch.tlas_root,
                    scratch.sign_cantilever_blas_root,
                    scratch.sign_pole_blas_root,
                    scratch.lod_stats,
                    Vec2{eye.x, eye.z},
                    eye,
                    fwd_xz,
                    job_lod->generation,
                };
            }
        }
        std::lock_guard<std::mutex> lock(mutex_);
        lod_running_ = false;
        if (!pending_lod_) lod_busy_.store(false, std::memory_order_release);
    }
}

} // namespace rt
