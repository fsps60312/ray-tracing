#include "scene/async_updater.h"
#include "io/proc_mesh.h"

#include <utility>

namespace rt {

AsyncSceneUpdater::AsyncSceneUpdater()
    : worker_([this]() { worker_loop(); }) {}

AsyncSceneUpdater::~AsyncSceneUpdater() noexcept {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
        pending_gd_.reset();
        pending_lod_.reset();
    }
    cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

void AsyncSceneUpdater::invalidate() noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    ++generation_;
    pending_gd_.reset();
    done_gd_.reset();
    pending_lod_.reset();
    done_lod_.reset();
}

void AsyncSceneUpdater::submit_ground_detail(std::shared_ptr<const RtgDecoded> decoded,
                                             const GroundDetailRequest& req) {
    if (!decoded || req.tier >= Scene::kDetailRingCount || req.resolution <= 0) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        pending_gd_ = PendingGd{std::move(decoded), req, generation_};
        gd_busy_.store(true, std::memory_order_release);
    }
    cv_.notify_one();
}

std::optional<GroundDetailResult> AsyncSceneUpdater::poll_ground_detail() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!done_gd_) return std::nullopt;
    if (done_gd_->generation != generation_) {
        done_gd_.reset();
        return std::nullopt;
    }
    auto res = std::move(*done_gd_);
    done_gd_.reset();
    return res;
}

void AsyncSceneUpdater::submit_adaptive_lod(std::shared_ptr<SceneBlueprint> blueprint,
                                            const OrbitCamera& camera,
                                            int tri_budget,
                                            int ground_mat_index,
                                            std::shared_ptr<const RtgDecoded> rtg_decoded,
                                            std::vector<uint8_t> rtg_bytes_copy) {
    if (!blueprint) return;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        pending_lod_ = PendingLod{
            std::move(blueprint),
            camera,
            tri_budget,
            ground_mat_index,
            std::move(rtg_decoded),
            std::move(rtg_bytes_copy),
            generation_,
        };
        lod_busy_.store(true, std::memory_order_release);
    }
    cv_.notify_one();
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

void AsyncSceneUpdater::worker_loop() {
    while (true) {
        std::optional<PendingGd> job_gd;
        std::optional<PendingLod> job_lod;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this]() { return stop_ || pending_gd_.has_value() || pending_lod_.has_value(); });
            if (stop_) break;
            // Prioritize fast ground-detail preview updates ahead of heavier LOD/BVH rebuilds
            if (pending_gd_) {
                job_gd = std::move(*pending_gd_);
                pending_gd_.reset();
            } else if (pending_lod_) {
                job_lod = std::move(*pending_lod_);
                pending_lod_.reset();
            }
        }

        if (job_gd) {
            if (job_gd->decoded) {
                const auto& req = job_gd->req;
                auto img = rasterize_rtg_decoded(*job_gd->decoded,
                                                 req.resolution,
                                                 req.focus_x - req.half_win,
                                                 req.focus_x + req.half_win,
                                                 req.focus_z - req.half_win,
                                                 req.focus_z + req.half_win);
                if (img) {
                    std::lock_guard<std::mutex> lock(mutex_);
                    if (job_gd->generation == generation_) {
                        done_gd_ = GroundDetailResult{req, std::move(*img), job_gd->generation};
                    }
                }
            }
            std::lock_guard<std::mutex> lock(mutex_);
            if (!pending_gd_) gd_busy_.store(false, std::memory_order_release);
        }

        if (job_lod) {
            if (job_lod->blueprint) {
                Scene scratch{};
                scratch.blueprint = std::move(job_lod->blueprint);
                scratch.camera = job_lod->camera;
                scratch.tri_budget = job_lod->tri_budget;
                scratch.ground_mat_index = job_lod->ground_mat_index;
                scratch.ground_rtg_decoded = std::move(job_lod->rtg_decoded);
                scratch.ground_rtg_bytes = std::move(job_lod->rtg_bytes);

                rebuild_scene_from_blueprint(scratch, scratch.tri_budget);
                const size_t nt = scratch.triangles.size();
                std::vector<GpuTriGeom> tri_geom(nt);
                std::vector<GpuTriShade> tri_shade(nt);
                for (size_t i = 0u; i < nt; ++i) {
                    const auto& t = scratch.triangles[i];
                    tri_geom[i] = GpuTriGeom{t.v0_u0, t.e1_v0, t.e2_u1};
                    tri_shade[i] = GpuTriShade{t.n0_v1, t.n1_u2, t.n2_v2, t.mat_pad};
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
            if (!pending_lod_) lod_busy_.store(false, std::memory_order_release);
        }
    }
}

} // namespace rt
