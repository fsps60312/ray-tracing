#include "tracer/adaptive_budget.h"
#include "tracer/tracer.h"
#include "tracer/shader_sources.h"
#include "gfx/gfx.h"
#include "platform/log.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <span>
#include <string>
#include <vector>

namespace rt {

struct PyrLevel {
    GpuTexture tex;
    int w = 0;
    int h = 0;
};

struct GpuTracer::Impl {
    GpuProgram compute_prog;
    GpuProgram sparse_clear_prog;
    GpuProgram sparse_scatter_prog;
    GpuProgram sparse_resolve_prog;
    GpuProgram pull_prog;
    GpuProgram push_prog;

    struct SceneBuffers {
        GpuBuffer sphere_ssbo;
        GpuBuffer tri_ssbo;
        GpuBuffer tri_shade_ssbo;
        GpuBuffer bvh_ssbo;
        GpuBuffer mat_ssbo;
        GpuBuffer inst_ssbo;
    };
    SceneBuffers scene_bufs[2];
    int active_buf = 0;
    GpuBuffer sparse_ssbo;

    GpuTexture tex_atlas;
    GpuTexture detail_tex[2];
    int detail_tex_w[2]{0, 0};
    int detail_tex_h[2]{0, 0};
    int active_detail = 0;
    GpuTexture accum_tex;
    GpuTexture nav_tex;
    GpuTexture known_tex;
    std::vector<PyrLevel> pyr;

    int width = 0;
    int height = 0;
    int nav_w = 0;
    int nav_h = 0;
    int frame_index = 0;
    int sparse_seed = 1;
    int last_rays = 0;
    uint64_t total_rays = 0u;
    bool sparse_needs_clear = true;
    bool last_was_nav = false;
    bool last_was_sparse = false;

    void allocate_targets(int w, int h) {
        width = std::max(1, w);
        height = std::max(1, h);
        nav_w = std::max(1, width / 2);
        nav_h = std::max(1, height / 2);
        accum_tex = gfx_create_texture_rgba32f(width, height);
        nav_tex = gfx_create_texture_rgba32f(nav_w, nav_h);
        known_tex = gfx_create_texture_rgba16f(width, height);

        const size_t px_count = static_cast<size_t>(width) * static_cast<size_t>(height);
        std::vector<std::byte> zeros(px_count * 16u, std::byte{0});
        sparse_ssbo = gfx_create_ssbo(std::span<const std::byte>{zeros});

        pyr.clear();
        int lw = width;
        int lh = height;
        while (true) {
            pyr.push_back(PyrLevel{gfx_create_texture_rgba16f(lw, lh), lw, lh});
            if (lw <= 8 && lh <= 8) break;
            lw = std::max(1, (lw + 1) / 2);
            lh = std::max(1, (lh + 1) / 2);
        }

        frame_index = 0;
        total_rays = 0u;
        last_rays = 0;
        sparse_needs_clear = true;
    }

    void sync_scene(Scene& scene, bool auto_update_detail) {
        auto upload_or_create = [](GpuBuffer& buf, auto span_data, const auto& dummy) {
            if (span_data.empty()) {
                const std::span<const std::remove_cvref_t<decltype(dummy)>> one{&dummy, 1u};
                if (!buf) buf = gfx_create_ssbo(one);
                else gfx_update_ssbo(buf, one);
            } else {
                if (!buf) buf = gfx_create_ssbo(span_data);
                else gfx_update_ssbo(buf, span_data);
            }
        };

        static const GpuSphere kDummySphere{};
        static const GpuTriGeom kDummyTriGeom{};
        static const GpuTriShade kDummyTriShade{};
        static const GpuBvhNode kDummyNode{};
        static const GpuMaterial kDummyMat{};
        static const GpuInstance kDummyInst{};

        if (!scene_bufs[active_buf].sphere_ssbo || scene.dirty) {
            // Upload into the back SSBO slot so the GPU's in-flight frame keeps reading the front slot.
            const int next = scene_bufs[active_buf].sphere_ssbo ? (active_buf ^ 1) : active_buf;
            auto& dst = scene_bufs[next];
            upload_or_create(dst.sphere_ssbo, std::span<const GpuSphere>{scene.spheres}, kDummySphere);
            const size_t nt = scene.triangles.size();
            if (scene.tri_geom_cache.size() == nt && scene.tri_shade_cache.size() == nt && nt > 0u) {
                upload_or_create(dst.tri_ssbo, std::span<const GpuTriGeom>{scene.tri_geom_cache}, kDummyTriGeom);
                upload_or_create(dst.tri_shade_ssbo, std::span<const GpuTriShade>{scene.tri_shade_cache}, kDummyTriShade);
            } else {
                std::vector<GpuTriGeom> t_geom(nt);
                std::vector<GpuTriShade> t_shade(nt);
                for (size_t i = 0u; i < nt; ++i) {
                    const auto& t = scene.triangles[i];
                    t_geom[i] = GpuTriGeom{t.v0_u0, t.e1_v0, t.e2_u1};
                    t_shade[i] = GpuTriShade{t.n0_v1, t.n1_u2, t.n2_v2, t.mat_pad};
                }
                upload_or_create(dst.tri_ssbo, std::span<const GpuTriGeom>{t_geom}, kDummyTriGeom);
                upload_or_create(dst.tri_shade_ssbo, std::span<const GpuTriShade>{t_shade}, kDummyTriShade);
            }
            upload_or_create(dst.bvh_ssbo, std::span<const GpuBvhNode>{scene.bvh_nodes}, kDummyNode);
            upload_or_create(dst.mat_ssbo, std::span<const GpuMaterial>{scene.materials}, kDummyMat);
            upload_or_create(dst.inst_ssbo, std::span<const GpuInstance>{scene.instances}, kDummyInst);
            active_buf = next;
            scene.dirty = false;
            scene.materials_dirty = false;
            frame_index = 0;
            sparse_needs_clear = true;
        } else if (scene.materials_dirty) {
            upload_or_create(scene_bufs[active_buf].mat_ssbo, std::span<const GpuMaterial>{scene.materials}, kDummyMat);
            scene.materials_dirty = false;
            frame_index = 0;
            sparse_needs_clear = true;
        }

        if (!tex_atlas || scene.atlas_dirty) {
            tex_atlas = gfx_create_texture_rgba8(scene.atlas_width, scene.atlas_height, scene.atlas_rgba);
            scene.atlas_dirty = false;
        }

        if (auto_update_detail && (!detail_tex[active_detail] || scene.detail_dirty || frame_index == 0)) {
            scene.update_ground_detail(2048);
        }
        if (!detail_tex[active_detail] || scene.detail_dirty) {
            const int next_d = detail_tex[active_detail] ? (active_detail ^ 1) : active_detail;
            if (detail_tex[next_d] && scene.detail_width == detail_tex_w[next_d] &&
                scene.detail_height == detail_tex_h[next_d]) {
                gfx_upload_texture_rgba8(detail_tex[next_d], scene.detail_width, scene.detail_height, scene.detail_rgba);
            } else {
                detail_tex[next_d] = gfx_create_texture_rgba8(scene.detail_width, scene.detail_height, scene.detail_rgba);
                detail_tex_w[next_d] = scene.detail_width;
                detail_tex_h[next_d] = scene.detail_height;
            }
            active_detail = next_d;
            scene.detail_dirty = false;
        }
    }
};

GpuTracer::GpuTracer() noexcept = default;
GpuTracer::~GpuTracer() noexcept = default;
GpuTracer::GpuTracer(GpuTracer&&) noexcept = default;
GpuTracer& GpuTracer::operator=(GpuTracer&&) noexcept = default;

bool GpuTracer::init(int width, int height, std::string* out_error) {
    auto impl = std::make_unique<Impl>();
    auto compile_stage = [&](GpuProgram& dst, std::string src, const char* label) -> bool {
        std::string err;
        dst = gfx_create_compute_program(src, label, &err);
        if (!dst) {
            const std::string msg = err.empty()
                ? (std::string("Failed to compile compute shader '") + label + "'.")
                : err;
            rt::log_error("GpuTracer", msg);
            if (out_error) {
                *out_error = msg;
            }
            return false;
        }
        return true;
    };

    if (!compile_stage(impl->compute_prog, shaders::build_compute_interactive_shader(), "compute_interactive") ||
        !compile_stage(impl->sparse_clear_prog, shaders::build_compute_sparse_clear_shader(), "sparse_clear") ||
        !compile_stage(impl->sparse_scatter_prog, shaders::build_compute_sparse_scatter_shader(), "sparse_scatter") ||
        !compile_stage(impl->sparse_resolve_prog, shaders::build_compute_sparse_resolve_shader(), "sparse_resolve") ||
        !compile_stage(impl->pull_prog, shaders::build_compute_pull_shader(), "sparse_pull") ||
        !compile_stage(impl->push_prog, shaders::build_compute_push_shader(), "sparse_push")) {
        return false;
    }
    impl->allocate_targets(width, height);
    if (!gfx_check_gl_errors("GpuTracer::allocate_targets", out_error)) {
        return false;
    }
    rt::log_fmt(rt::LogLevel::Info, "GpuTracer",
                "Initialized GPU compute tracer (%dx%d, %zu Pull-Push levels).",
                impl->width, impl->height, impl->pyr.size());
    impl_ = std::move(impl);
    return true;
}

void GpuTracer::resize(int width, int height) {
    if (!impl_ || width <= 0 || height <= 0) return;
    if (width == impl_->width && height == impl_->height) return;
    impl_->allocate_targets(width, height);
}

void GpuTracer::reset_accumulation() noexcept {
    if (impl_) {
        impl_->frame_index = 0;
        impl_->total_rays = 0u;
        impl_->sparse_needs_clear = true;
    }
}

void GpuTracer::render_frame(Scene& scene, int max_bounces, bool interactive_nav, bool auto_update_detail) {
    if (!impl_ || !impl_->compute_prog || !impl_->accum_tex ||
        impl_->width <= 0 || impl_->height <= 0) {
        return;
    }
    impl_->sync_scene(scene, auto_update_detail);

    const int dispatch_w = interactive_nav ? impl_->nav_w : impl_->width;
    const int dispatch_h = interactive_nav ? impl_->nav_h : impl_->height;
    const int dispatch_frame = interactive_nav ? 0 : impl_->frame_index;
    const int dispatch_bounces = interactive_nav ? std::min(max_bounces, 2) : max_bounces;
    const GpuTexture& target_tex = interactive_nav ? impl_->nav_tex : impl_->accum_tex;

    const float aspect = static_cast<float>(dispatch_w) / static_cast<float>(dispatch_h);
    const GpuCamera cam = scene.camera.compute_gpu_camera(aspect);

    const auto& sb = impl_->scene_bufs[impl_->active_buf];
    const auto& dtex = impl_->detail_tex[impl_->active_detail];
    gfx_dispatch_compute(
        impl_->compute_prog,
        target_tex,
        sb.sphere_ssbo,
        static_cast<int>(scene.spheres.size()),
        sb.tri_ssbo,
        sb.tri_shade_ssbo,
        sb.bvh_ssbo,
        static_cast<int>(scene.bvh_nodes.size()),
        sb.mat_ssbo,
        static_cast<int>(scene.materials.size()),
        sb.inst_ssbo,
        scene.tlas_root,
        impl_->tex_atlas,
        dtex,
        scene.detail_uv_rect,
        scene.detail_mat_index,
        cam,
        dispatch_w,
        dispatch_h,
        dispatch_frame,
        dispatch_bounces,
        scene.sky_intensity,
        Vec4(scene.sun_dir, scene.haze_density),
        scene.sun_direct);

    impl_->last_was_nav = interactive_nav;
    impl_->last_was_sparse = false;
    if (!interactive_nav) {
        ++impl_->frame_index;
    }
}

void GpuTracer::render_frame_sparse(Scene& scene,
                                    int max_bounces,
                                    int ray_count,
                                    bool clear_accum,
                                    bool auto_update_detail) {
    if (!impl_ || !impl_->sparse_scatter_prog || impl_->pyr.empty() ||
        impl_->width <= 0 || impl_->height <= 0) {
        return;
    }
    impl_->sync_scene(scene, auto_update_detail);

    const int px_count = impl_->width * impl_->height;
    const int safe_rays = std::max(1, ray_count);
    if (clear_accum || impl_->sparse_needs_clear) {
        gfx_dispatch_sparse_clear(impl_->sparse_clear_prog, impl_->sparse_ssbo, px_count);
        impl_->total_rays = 0u;
        impl_->frame_index = 0;
        impl_->sparse_needs_clear = false;
    }

    int gw = 1, gh = 1;
    compute_stratified_grid(safe_rays, impl_->width, impl_->height, gw, gh);
    const int dispatched_rays = gw * gh;

    const float aspect = static_cast<float>(impl_->width) / static_cast<float>(impl_->height);
    const GpuCamera cam = scene.camera.compute_gpu_camera(aspect);
    const auto& sb = impl_->scene_bufs[impl_->active_buf];
    const auto& dtex = impl_->detail_tex[impl_->active_detail];
    gfx_dispatch_sparse_scatter(
        impl_->sparse_scatter_prog,
        impl_->sparse_ssbo,
        sb.sphere_ssbo,
        static_cast<int>(scene.spheres.size()),
        sb.tri_ssbo,
        sb.tri_shade_ssbo,
        sb.bvh_ssbo,
        static_cast<int>(scene.bvh_nodes.size()),
        sb.mat_ssbo,
        static_cast<int>(scene.materials.size()),
        sb.inst_ssbo,
        scene.tlas_root,
        impl_->tex_atlas,
        dtex,
        scene.detail_uv_rect,
        scene.detail_mat_index,
        cam,
        impl_->width,
        impl_->height,
        gw,
        gh,
        impl_->sparse_seed++,
        max_bounces,
        scene.sky_intensity,
        Vec4(scene.sun_dir, scene.haze_density),
        scene.sun_direct);

    // Resolve known pixels ONCE into known_tex (pyr[0] receives final pushed output directly).
    gfx_dispatch_sparse_resolve(impl_->sparse_resolve_prog, impl_->sparse_ssbo, impl_->known_tex, impl_->width, impl_->height);

    // Pull pyramid down to coarsest <= 8x8 level (level 1 reads directly from known_tex).
    for (size_t i = 1u; i < impl_->pyr.size(); ++i) {
        const GpuTexture& src_tex = (i == 1u) ? impl_->known_tex : impl_->pyr[i - 1u].tex;
        const int src_w = (i == 1u) ? impl_->width : impl_->pyr[i - 1u].w;
        const int src_h = (i == 1u) ? impl_->height : impl_->pyr[i - 1u].h;
        const auto& dst = impl_->pyr[i];
        gfx_dispatch_pull(impl_->pull_prog, src_tex, dst.tex, src_w, src_h, dst.w, dst.h);
    }

    // Push pyramid back up, finishing at base level with 5x5 local Shepard IDW interpolation.
    for (size_t i = impl_->pyr.size() - 1u; i >= 1u; --i) {
        const auto& coarse = impl_->pyr[i];
        const auto& dst = impl_->pyr[i - 1u];
        const bool is_base = (i == 1u);
        gfx_dispatch_push(impl_->push_prog, coarse.tex, impl_->known_tex, dst.tex, dst.w, dst.h, is_base);
    }

    impl_->last_rays = dispatched_rays;
    impl_->total_rays += static_cast<uint64_t>(dispatched_rays);
    ++impl_->frame_index;
    impl_->last_was_sparse = true;
    impl_->last_was_nav = false;
}

void GpuTracer::render_frame_sparse_profiled(Scene& scene,
                                             int max_bounces,
                                             int ray_count,
                                             bool clear_accum,
                                             GpuSparseTimings& out_t,
                                             bool auto_update_detail) {
    out_t = GpuSparseTimings{};
    if (!impl_ || !impl_->sparse_scatter_prog || impl_->pyr.empty() ||
        impl_->width <= 0 || impl_->height <= 0) {
        return;
    }
    using Clock = std::chrono::steady_clock;
    auto ms_since = [](Clock::time_point t0) -> double {
        return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    };

    auto t0 = Clock::now();
    impl_->sync_scene(scene, auto_update_detail);
    gfx_finish();
    out_t.sync_ms = ms_since(t0);

    const int px_count = impl_->width * impl_->height;
    const int safe_rays = std::max(1, ray_count);
    if (clear_accum || impl_->sparse_needs_clear) {
        t0 = Clock::now();
        gfx_dispatch_sparse_clear(impl_->sparse_clear_prog, impl_->sparse_ssbo, px_count);
        gfx_finish();
        out_t.clear_ms = ms_since(t0);
        impl_->total_rays = 0u;
        impl_->frame_index = 0;
        impl_->sparse_needs_clear = false;
    }

    int gw = 1, gh = 1;
    compute_stratified_grid(safe_rays, impl_->width, impl_->height, gw, gh);
    const int dispatched_rays = gw * gh;

    const float aspect = static_cast<float>(impl_->width) / static_cast<float>(impl_->height);
    const GpuCamera cam = scene.camera.compute_gpu_camera(aspect);
    t0 = Clock::now();
    const auto& sb = impl_->scene_bufs[impl_->active_buf];
    const auto& dtex = impl_->detail_tex[impl_->active_detail];
    gfx_dispatch_sparse_scatter(
        impl_->sparse_scatter_prog,
        impl_->sparse_ssbo,
        sb.sphere_ssbo,
        static_cast<int>(scene.spheres.size()),
        sb.tri_ssbo,
        sb.tri_shade_ssbo,
        sb.bvh_ssbo,
        static_cast<int>(scene.bvh_nodes.size()),
        sb.mat_ssbo,
        static_cast<int>(scene.materials.size()),
        sb.inst_ssbo,
        scene.tlas_root,
        impl_->tex_atlas,
        dtex,
        scene.detail_uv_rect,
        scene.detail_mat_index,
        cam,
        impl_->width,
        impl_->height,
        gw,
        gh,
        impl_->sparse_seed++,
        max_bounces,
        scene.sky_intensity,
        Vec4(scene.sun_dir, scene.haze_density),
        scene.sun_direct);
    gfx_finish();
    out_t.scatter_ms = ms_since(t0);

    t0 = Clock::now();
    gfx_dispatch_sparse_resolve(impl_->sparse_resolve_prog, impl_->sparse_ssbo, impl_->known_tex, impl_->width, impl_->height);
    gfx_finish();
    out_t.resolve_ms = ms_since(t0);

    t0 = Clock::now();
    for (size_t i = 1u; i < impl_->pyr.size(); ++i) {
        const GpuTexture& src_tex = (i == 1u) ? impl_->known_tex : impl_->pyr[i - 1u].tex;
        const int src_w = (i == 1u) ? impl_->width : impl_->pyr[i - 1u].w;
        const int src_h = (i == 1u) ? impl_->height : impl_->pyr[i - 1u].h;
        const auto& dst = impl_->pyr[i];
        gfx_dispatch_pull(impl_->pull_prog, src_tex, dst.tex, src_w, src_h, dst.w, dst.h);
    }
    gfx_finish();
    out_t.pull_ms = ms_since(t0);

    t0 = Clock::now();
    for (size_t i = impl_->pyr.size() - 1u; i > 1u; --i) {
        const auto& coarse = impl_->pyr[i];
        const auto& dst = impl_->pyr[i - 1u];
        gfx_dispatch_push(impl_->push_prog, coarse.tex, impl_->known_tex, dst.tex, dst.w, dst.h, false);
    }
    gfx_finish();
    out_t.push_mid_ms = ms_since(t0);

    if (impl_->pyr.size() >= 2u) {
        t0 = Clock::now();
        gfx_dispatch_push(impl_->push_prog, impl_->pyr[1].tex, impl_->known_tex, impl_->pyr[0].tex,
                          impl_->pyr[0].w, impl_->pyr[0].h, true);
        gfx_finish();
        out_t.push_base_ms = ms_since(t0);
    }

    impl_->last_rays = dispatched_rays;
    impl_->total_rays += static_cast<uint64_t>(dispatched_rays);
    ++impl_->frame_index;
    impl_->last_was_sparse = true;
    impl_->last_was_nav = false;
}

const GpuTexture& GpuTracer::texture() const noexcept {
    static const GpuTexture kEmpty{};
    if (!impl_) return kEmpty;
    if (impl_->last_was_sparse && !impl_->pyr.empty()) return impl_->pyr[0].tex;
    return impl_->last_was_nav ? impl_->nav_tex : impl_->accum_tex;
}

int GpuTracer::frame_index() const noexcept { return impl_ ? impl_->frame_index : 0; }
int GpuTracer::width() const noexcept { return impl_ ? impl_->width : 0; }
int GpuTracer::height() const noexcept { return impl_ ? impl_->height : 0; }
int GpuTracer::last_rays_dispatched() const noexcept { return impl_ ? impl_->last_rays : 0; }
uint64_t GpuTracer::total_rays_accumulated() const noexcept { return impl_ ? impl_->total_rays : 0u; }

} // namespace rt
