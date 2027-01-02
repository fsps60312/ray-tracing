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
    GpuProgram sparse_reproject_prog;
    GpuProgram sparse_scatter_prog;
    GpuProgram pull_ssbo_prog;
    GpuProgram pull_prog;
    GpuProgram pyr_bottom_prog;
    GpuProgram push_prog;
    GpuProgram sparse_present_prog;

    struct SceneBuffers {
        GpuBuffer sphere_ssbo;
        GpuBuffer tri_ssbo;
        GpuBuffer tri_shade_ssbo;
        GpuBuffer bvh_ssbo;
        GpuBuffer mat_ssbo;
        GpuBuffer inst_ssbo;
        int dyn_tri_base = 0;
        int dyn_bvh_base = 0;
        int dyn_mat_base = 0;
        int total_bvh_cap = 0;
        int total_mat_cap = 0;
        bool has_dyn = false;
    };
    SceneBuffers scene_bufs[2];
    int active_buf = 0;
    std::vector<GpuTriShade> dyn_shade_tmp;
    std::vector<GpuBvhNode> dyn_bvh_tmp;

    GpuBuffer sparse_ssbo[2];
    GpuTexture depth_tex[2];
    GpuTexture obj_id_tex[2];
    int active_sparse = 0;
    GpuCamera prev_cam{};
    bool has_prev_cam = false;

    GpuTexture tex_atlas;
    int tex_atlas_w = 0;
    int tex_atlas_h = 0;
    GpuTexture detail_tex[Scene::kDetailRingCount][2];
    int detail_tex_w[Scene::kDetailRingCount][2]{{0, 0}, {0, 0}, {0, 0}};
    int detail_tex_h[Scene::kDetailRingCount][2]{{0, 0}, {0, 0}, {0, 0}};
    int active_detail[Scene::kDetailRingCount]{0, 0, 0};
    GpuTexture decal_tex[Scene::kDetailRingCount];
    int decal_tex_w[Scene::kDetailRingCount]{0, 0, 0};
    int decal_tex_h[Scene::kDetailRingCount]{0, 0, 0};
    Vec4 decal_rect[Scene::kDetailRingCount]{};
    bool decals_enabled = false;
    Vec4 hover_bld_box{0.0f, 0.0f, 0.0f, 0.0f};
    Vec4 hover_bld_rot{1.0f, 0.0f, 0.010f, 0.0f};
    Vec4 hover_bld_y{0.0f, 0.0f, 0.0f, 0.0f};
    bool hover_bld_enabled = false;
    uint32_t hover_bld_obj_id = 0u;
    GpuTexture accum_tex;
    GpuTexture nav_tex;
    std::vector<PyrLevel> pyr;

    int width = 0;
    int height = 0;
    int nav_w = 0;
    int nav_h = 0;
    int frame_index = 0;
    int sparse_seed = 1;
    int last_rays = 0;
    uint64_t total_rays = 0u;
    uint64_t stationary_rays = 0u;
    bool hard_clear_needed = true;
    bool last_bypassed = false;
    bool last_was_nav = false;
    bool last_was_sparse = false;

    void allocate_targets(int w, int h) {
        width = std::max(1, w);
        height = std::max(1, h);
        nav_w = std::max(1, width / 2);
        nav_h = std::max(1, height / 2);
        accum_tex = gfx_create_texture_rgba32f(width, height);
        nav_tex = gfx_create_texture_rgba32f(nav_w, nav_h);

        const size_t px_count = static_cast<size_t>(width) * static_cast<size_t>(height);
        std::vector<std::byte> zeros(px_count * 16u, std::byte{0});
        sparse_ssbo[0] = gfx_create_ssbo(std::span<const std::byte>{zeros});
        sparse_ssbo[1] = gfx_create_ssbo(std::span<const std::byte>{zeros});
        depth_tex[0] = gfx_create_texture_r32ui(width, height);
        depth_tex[1] = gfx_create_texture_r32ui(width, height);
        obj_id_tex[0] = gfx_create_texture_r32ui(width, height);
        obj_id_tex[1] = gfx_create_texture_r32ui(width, height);
        active_sparse = 0;
        has_prev_cam = false;

        // Level 0 is half-res (pull_ssbo writes directly from SparseAccumBuf);
        // bottom level <= 32x32 is pulled & pushed inside one shared-memory workgroup.
        pyr.clear();
        int lw = std::max(1, (width + 1) / 2);
        int lh = std::max(1, (height + 1) / 2);
        while (true) {
            pyr.push_back(PyrLevel{gfx_create_texture_rgba16f(lw, lh), lw, lh});
            if (lw <= 32 && lh <= 32) break;
            lw = std::max(1, (lw + 1) / 2);
            lh = std::max(1, (lh + 1) / 2);
        }

        frame_index = 0;
        total_rays = 0u;
        stationary_rays = 0u;
        last_rays = 0;
        hard_clear_needed = true;
        last_bypassed = false;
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
        static const GpuBvhNode kDummyNode{
            {1e30f, 1e30f, 1e30f, 0.0f},
            {-1e30f, -1e30f, -1e30f, 0.0f},
        };
        static const GpuMaterial kDummyMat{};
        static const GpuInstance kDummyInst{};

        if (!scene_bufs[active_buf].sphere_ssbo || scene.dirty) {
            // Upload into the back SSBO slot so the GPU's in-flight frame keeps reading the front slot.
            const int next = scene_bufs[active_buf].sphere_ssbo ? (active_buf ^ 1) : active_buf;
            auto& dst = scene_bufs[next];
            upload_or_create(dst.sphere_ssbo, std::span<const GpuSphere>{scene.spheres}, kDummySphere);
            const size_t nt = scene.triangles.size();
            const size_t tri_base = std::max<size_t>(1u, nt);
            const size_t bvh_base = std::max<size_t>(1u, scene.bvh_nodes.size());
            const size_t mat_base = std::max<size_t>(1u, scene.materials.size());
            dst.dyn_tri_base = static_cast<int>(tri_base);
            dst.dyn_bvh_base = static_cast<int>(bvh_base);
            dst.dyn_mat_base = static_cast<int>(mat_base);
            dst.total_bvh_cap = static_cast<int>(bvh_base + Scene::kMaxDynBvh);
            dst.total_mat_cap = static_cast<int>(mat_base + Scene::kMaxDynMats);
            dst.has_dyn = false;

            const size_t tri_geom_bytes = (tri_base + Scene::kMaxDynTris) * sizeof(GpuTriGeom);
            const size_t tri_shade_bytes = (tri_base + Scene::kMaxDynTris) * sizeof(GpuTriShade);
            const size_t bvh_bytes = (bvh_base + Scene::kMaxDynBvh) * sizeof(GpuBvhNode);
            const size_t mat_bytes = (mat_base + Scene::kMaxDynMats) * sizeof(GpuMaterial);

            if (scene.tri_geom_cache.size() == nt && scene.tri_shade_cache.size() == nt && nt > 0u) {
                dst.tri_ssbo = gfx_create_ssbo_sized(tri_geom_bytes, std::as_bytes(std::span<const GpuTriGeom>{scene.tri_geom_cache}));
                dst.tri_shade_ssbo = gfx_create_ssbo_sized(tri_shade_bytes, std::as_bytes(std::span<const GpuTriShade>{scene.tri_shade_cache}));
            } else if (nt > 0u) {
                std::vector<GpuTriGeom> t_geom(nt);
                std::vector<GpuTriShade> t_shade(nt);
                for (size_t i = 0u; i < nt; ++i) {
                    const auto& t = scene.triangles[i];
                    t_geom[i] = GpuTriGeom{t.v0_u0, t.e1_v0, t.e2_u1};
                    t_shade[i] = GpuTriShade{t.n0_v1, t.n1_u2, t.n2_v2, t.mat_pad};
                }
                dst.tri_ssbo = gfx_create_ssbo_sized(tri_geom_bytes, std::as_bytes(std::span<const GpuTriGeom>{t_geom}));
                dst.tri_shade_ssbo = gfx_create_ssbo_sized(tri_shade_bytes, std::as_bytes(std::span<const GpuTriShade>{t_shade}));
            } else {
                dst.tri_ssbo = gfx_create_ssbo_sized(tri_geom_bytes, std::as_bytes(std::span<const GpuTriGeom>{&kDummyTriGeom, 1u}));
                dst.tri_shade_ssbo = gfx_create_ssbo_sized(tri_shade_bytes, std::as_bytes(std::span<const GpuTriShade>{&kDummyTriShade, 1u}));
            }
            if (!scene.bvh_nodes.empty()) {
                dst.bvh_ssbo = gfx_create_ssbo_sized(bvh_bytes, std::as_bytes(std::span<const GpuBvhNode>{scene.bvh_nodes}));
            } else {
                dst.bvh_ssbo = gfx_create_ssbo_sized(bvh_bytes, std::as_bytes(std::span<const GpuBvhNode>{&kDummyNode, 1u}));
            }
            if (!scene.materials.empty()) {
                dst.mat_ssbo = gfx_create_ssbo_sized(mat_bytes, std::as_bytes(std::span<const GpuMaterial>{scene.materials}));
            } else {
                dst.mat_ssbo = gfx_create_ssbo_sized(mat_bytes, std::as_bytes(std::span<const GpuMaterial>{&kDummyMat, 1u}));
            }
            upload_or_create(dst.inst_ssbo, std::span<const GpuInstance>{scene.instances}, kDummyInst);
            active_buf = next;
            scene.dirty = false;
            scene.materials_dirty = false;
            scene.dyn_dirty = !scene.dyn_bvh_nodes.empty();
            frame_index = 0;
            hard_clear_needed = true;
            has_prev_cam = false;
        } else if (scene.materials_dirty) {
            auto& dst = scene_bufs[active_buf];
            if (!scene.materials.empty()) {
                gfx_update_ssbo_subdata(dst.mat_ssbo, 0u, std::as_bytes(std::span<const GpuMaterial>{scene.materials}));
            }
            scene.materials_dirty = false;
            frame_index = 0;
            hard_clear_needed = true;
            has_prev_cam = false;
        }

        // Fast partial tail-slice upload for dynamic 3D vehicle mini-BVH (~55 KB, < 0.05 ms, NO city re-upload).
        if (scene.dyn_dirty && scene_bufs[active_buf].tri_ssbo) {
            auto& dst = scene_bufs[active_buf];
            const size_t dn = std::min(scene.dyn_tri_geom.size(), Scene::kMaxDynTris);
            const size_t db = std::min(scene.dyn_bvh_nodes.size(), Scene::kMaxDynBvh);
            const size_t dm = std::min(scene.dyn_materials.size(), Scene::kMaxDynMats);
            if (dn > 0u && db > 0u && scene.dyn_tri_shade.size() >= dn) {
                gfx_update_ssbo_subdata(
                    dst.tri_ssbo,
                    static_cast<size_t>(dst.dyn_tri_base) * sizeof(GpuTriGeom),
                    std::as_bytes(std::span<const GpuTriGeom>{scene.dyn_tri_geom.data(), dn}));
                dyn_shade_tmp.resize(dn);
                const float mat_off = static_cast<float>(dst.dyn_mat_base);
                for (size_t i = 0u; i < dn; ++i) {
                    dyn_shade_tmp[i] = scene.dyn_tri_shade[i];
                    dyn_shade_tmp[i].mat_pad.x += mat_off;
                }
                gfx_update_ssbo_subdata(
                    dst.tri_shade_ssbo,
                    static_cast<size_t>(dst.dyn_tri_base) * sizeof(GpuTriShade),
                    std::as_bytes(std::span<const GpuTriShade>{dyn_shade_tmp.data(), dn}));
                dyn_bvh_tmp.resize(db);
                const float bvh_off = static_cast<float>(dst.dyn_bvh_base);
                const float tri_off = static_cast<float>(dst.dyn_tri_base);
                for (size_t i = 0u; i < db; ++i) {
                    dyn_bvh_tmp[i] = scene.dyn_bvh_nodes[i];
                    const bool is_leaf = dyn_bvh_tmp[i].bmax_count.w > 0.5f;
                    dyn_bvh_tmp[i].bmin_left.w += is_leaf ? tri_off : bvh_off;
                }
                gfx_update_ssbo_subdata(
                    dst.bvh_ssbo,
                    static_cast<size_t>(dst.dyn_bvh_base) * sizeof(GpuBvhNode),
                    std::as_bytes(std::span<const GpuBvhNode>{dyn_bvh_tmp.data(), db}));
                if (dm > 0u) {
                    gfx_update_ssbo_subdata(
                        dst.mat_ssbo,
                        static_cast<size_t>(dst.dyn_mat_base) * sizeof(GpuMaterial),
                        std::as_bytes(std::span<const GpuMaterial>{scene.dyn_materials.data(), dm}));
                }
                dst.has_dyn = true;
            } else {
                dst.has_dyn = false;
            }
            scene.dyn_dirty = false;
        }

        if (!tex_atlas || scene.atlas_dirty) {
            if (tex_atlas && scene.atlas_width == tex_atlas_w && scene.atlas_height == tex_atlas_h) {
                gfx_upload_texture_rgba8(tex_atlas, scene.atlas_width, scene.atlas_height, scene.atlas_rgba);
            } else {
                tex_atlas = gfx_create_texture_rgba8(scene.atlas_width, scene.atlas_height, scene.atlas_rgba);
                tex_atlas_w = scene.atlas_width;
                tex_atlas_h = scene.atlas_height;
            }
            scene.atlas_dirty = false;
        }

        bool any_detail_uninit = false;
        bool any_detail_dirty = false;
        for (int r = 0; r < Scene::kDetailRingCount; ++r) {
            if (!detail_tex[r][active_detail[r]]) any_detail_uninit = true;
            if (scene.detail_rings[static_cast<size_t>(r)].dirty) any_detail_dirty = true;
        }
        if (auto_update_detail && (any_detail_uninit || any_detail_dirty || frame_index == 0)) {
            scene.update_ground_detail(2048);
        }
        for (int r = 0; r < Scene::kDetailRingCount; ++r) {
            auto& ring = scene.detail_rings[static_cast<size_t>(r)];
            if (!detail_tex[r][active_detail[r]] || ring.dirty) {
                const int next_d = detail_tex[r][active_detail[r]] ? (active_detail[r] ^ 1) : active_detail[r];
                if (detail_tex[r][next_d] && ring.width == detail_tex_w[r][next_d] &&
                    ring.height == detail_tex_h[r][next_d]) {
                    gfx_upload_texture_rgba8(detail_tex[r][next_d], ring.width, ring.height, ring.rgba);
                } else {
                    detail_tex[r][next_d] = gfx_create_texture_rgba8(ring.width, ring.height, ring.rgba);
                    detail_tex_w[r][next_d] = ring.width;
                    detail_tex_h[r][next_d] = ring.height;
                }
                active_detail[r] = next_d;
                ring.dirty = false;
            }
        }
        // Sync deferred world-space surface decals WITHOUT resetting accumulation!
        decals_enabled = scene.decals_enabled;
        hover_bld_box = scene.hover_bld_box;
        hover_bld_rot = scene.hover_bld_rot;
        hover_bld_y = scene.hover_bld_y;
        hover_bld_enabled = scene.hover_bld_enabled;
        hover_bld_obj_id = scene.hover_bld_obj_id;
        for (int r = 0; r < Scene::kDetailRingCount; ++r) {
            auto& dr = scene.decal_rings[static_cast<size_t>(r)];
            if (dr.world_rect.z > dr.world_rect.x && dr.world_rect.w > dr.world_rect.y) {
                decal_rect[r] = {
                    dr.world_rect.x,
                    dr.world_rect.y,
                    1.0f / (dr.world_rect.z - dr.world_rect.x),
                    1.0f / (dr.world_rect.w - dr.world_rect.y),
                };
            } else {
                decal_rect[r] = {0.0f, 0.0f, 0.0f, 0.0f};
            }
            if ((!decal_tex[r] || dr.dirty) && !dr.rgba.empty()) {
                if (decal_tex[r] && dr.width == decal_tex_w[r] && dr.height == decal_tex_h[r]) {
                    gfx_upload_texture_rgba8(decal_tex[r], dr.width, dr.height, dr.rgba);
                } else {
                    decal_tex[r] = gfx_create_texture_rgba8(dr.width, dr.height, dr.rgba);
                    decal_tex_w[r] = dr.width;
                    decal_tex_h[r] = dr.height;
                }
                dr.dirty = false;
            }
        }
    }

    void run_pyramid() {
        gfx_dispatch_pull_ssbo(pull_ssbo_prog, sparse_ssbo[active_sparse], pyr[0].tex,
                               width, height, pyr[0].w, pyr[0].h);
        for (size_t i = 1u; i < pyr.size(); ++i) {
            gfx_dispatch_pull(pull_prog, pyr[i - 1u].tex, pyr[i].tex,
                              pyr[i - 1u].w, pyr[i - 1u].h, pyr[i].w, pyr[i].h);
        }
        gfx_dispatch_pyr_bottom(pyr_bottom_prog, pyr.back().tex, pyr.back().w, pyr.back().h);
        for (size_t i = pyr.size() - 1u; i >= 1u; --i) {
            gfx_dispatch_push(push_prog, pyr[i].tex, pyr[i - 1u].tex, pyr[i - 1u].w, pyr[i - 1u].h);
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
        !compile_stage(impl->sparse_reproject_prog, shaders::build_compute_sparse_reproject_shader(), "sparse_reproject") ||
        !compile_stage(impl->sparse_scatter_prog, shaders::build_compute_sparse_scatter_shader(), "sparse_scatter") ||
        !compile_stage(impl->pull_ssbo_prog, shaders::build_compute_pull_ssbo_shader(), "sparse_pull_ssbo") ||
        !compile_stage(impl->pull_prog, shaders::build_compute_pull_shader(), "sparse_pull") ||
        !compile_stage(impl->pyr_bottom_prog, shaders::build_compute_pyr_bottom_shader(), "sparse_pyr_bottom") ||
        !compile_stage(impl->push_prog, shaders::build_compute_push_shader(), "sparse_push")) {
        return false;
    }

    {
        std::string err;
        impl->sparse_present_prog = gfx_create_fullscreen_program(
            shaders::build_sparse_present_frag_shader(), "sparse_present", &err);
        if (!impl->sparse_present_prog) {
            const std::string msg = err.empty()
                ? std::string("Failed to compile fullscreen shader 'sparse_present'.")
                : err;
            rt::log_error("GpuTracer", msg);
            if (out_error) *out_error = msg;
            return false;
        }
    }

    impl->allocate_targets(width, height);
    if (!gfx_check_gl_errors("GpuTracer::allocate_targets", out_error)) {
        return false;
    }
    rt::log_fmt(rt::LogLevel::Info, "GpuTracer",
                "Initialized GPU compute tracer (%dx%d, %zu half-res Pull-Push levels, bottom=%dx%d).",
                impl->width, impl->height, impl->pyr.size(),
                impl->pyr.empty() ? 0 : impl->pyr.back().w,
                impl->pyr.empty() ? 0 : impl->pyr.back().h);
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
        impl_->stationary_rays = 0u;
        impl_->hard_clear_needed = true;
        impl_->has_prev_cam = false;
        impl_->last_bypassed = false;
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
    const GpuTexture* dtex[3]{
        &impl_->detail_tex[0][impl_->active_detail[0]],
        &impl_->detail_tex[1][impl_->active_detail[1]],
        &impl_->detail_tex[2][impl_->active_detail[2]],
    };
    const Vec4 drect[3]{
        scene.detail_rings[0].uv_rect,
        scene.detail_rings[1].uv_rect,
        scene.detail_rings[2].uv_rect,
    };
    gfx_dispatch_compute(
        impl_->compute_prog,
        target_tex,
        sb.sphere_ssbo,
        static_cast<int>(scene.spheres.size()),
        sb.tri_ssbo,
        sb.tri_shade_ssbo,
        sb.bvh_ssbo,
        sb.has_dyn ? sb.total_bvh_cap : static_cast<int>(scene.bvh_nodes.size()),
        sb.mat_ssbo,
        sb.has_dyn ? sb.total_mat_cap : static_cast<int>(scene.materials.size()),
        sb.inst_ssbo,
        scene.tlas_root,
        impl_->tex_atlas,
        dtex,
        drect,
        scene.detail_mat_index,
        cam,
        dispatch_w,
        dispatch_h,
        dispatch_frame,
        dispatch_bounces,
        scene.sky_intensity,
        Vec4(scene.sun_dir, scene.haze_density),
        scene.sun_direct,
        sb.has_dyn ? sb.dyn_bvh_base : 0);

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
                                    bool allow_reproject,
                                    bool auto_update_detail) {
    if (!impl_ || !impl_->sparse_scatter_prog || impl_->pyr.empty() ||
        impl_->width <= 0 || impl_->height <= 0) {
        return;
    }
    impl_->sync_scene(scene, auto_update_detail);

    const float aspect = static_cast<float>(impl_->width) / static_cast<float>(impl_->height);
    const GpuCamera cam = scene.camera.compute_gpu_camera(aspect);

    const int px_count = impl_->width * impl_->height;
    const int safe_rays = std::max(1, ray_count);
    const bool did_clear = clear_accum || impl_->hard_clear_needed;
    if (did_clear) {
        const bool can_reproject = allow_reproject && impl_->has_prev_cam && !impl_->hard_clear_needed;
        if (can_reproject) {
            const int prev_slot = impl_->active_sparse;
            const int cur_slot = prev_slot ^ 1;
            gfx_dispatch_sparse_clear(impl_->sparse_clear_prog, impl_->sparse_ssbo[cur_slot],
                                      impl_->depth_tex[cur_slot], impl_->obj_id_tex[cur_slot],
                                      impl_->width, impl_->height);
            gfx_dispatch_sparse_reproject(impl_->sparse_reproject_prog,
                                          impl_->sparse_ssbo[prev_slot], impl_->sparse_ssbo[cur_slot],
                                          impl_->depth_tex[prev_slot], impl_->depth_tex[cur_slot],
                                          impl_->obj_id_tex[prev_slot], impl_->obj_id_tex[cur_slot],
                                          impl_->prev_cam, cam,
                                          impl_->width, impl_->height, impl_->sparse_seed);
            impl_->active_sparse = cur_slot;
        } else {
            gfx_dispatch_sparse_clear(impl_->sparse_clear_prog, impl_->sparse_ssbo[impl_->active_sparse],
                                      impl_->depth_tex[impl_->active_sparse],
                                      impl_->obj_id_tex[impl_->active_sparse],
                                      impl_->width, impl_->height);
        }
        impl_->total_rays = 0u;
        impl_->stationary_rays = 0u;
        impl_->frame_index = 0;
        impl_->hard_clear_needed = false;
    }

    int gw = 1, gh = 1;
    compute_stratified_grid(safe_rays, impl_->width, impl_->height, gw, gh);
    const int dispatched_rays = gw * gh;

    const auto& sb = impl_->scene_bufs[impl_->active_buf];
    const GpuTexture* dtex[3]{
        &impl_->detail_tex[0][impl_->active_detail[0]],
        &impl_->detail_tex[1][impl_->active_detail[1]],
        &impl_->detail_tex[2][impl_->active_detail[2]],
    };
    const Vec4 drect[3]{
        scene.detail_rings[0].uv_rect,
        scene.detail_rings[1].uv_rect,
        scene.detail_rings[2].uv_rect,
    };
    gfx_dispatch_sparse_scatter(
        impl_->sparse_scatter_prog,
        impl_->sparse_ssbo[impl_->active_sparse],
        impl_->depth_tex[impl_->active_sparse],
        impl_->obj_id_tex[impl_->active_sparse],
        sb.sphere_ssbo,
        static_cast<int>(scene.spheres.size()),
        sb.tri_ssbo,
        sb.tri_shade_ssbo,
        sb.bvh_ssbo,
        sb.has_dyn ? sb.total_bvh_cap : static_cast<int>(scene.bvh_nodes.size()),
        sb.mat_ssbo,
        sb.has_dyn ? sb.total_mat_cap : static_cast<int>(scene.materials.size()),
        sb.inst_ssbo,
        scene.tlas_root,
        impl_->tex_atlas,
        dtex,
        drect,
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
        scene.sun_direct,
        sb.has_dyn ? sb.dyn_bvh_base : 0);

    // #1: Skip Pull-Push pyramid entirely once >= 4x pixel density has accumulated stationary.
    const bool bypass = !did_clear && (impl_->stationary_rays >= static_cast<uint64_t>(px_count) * 4u);
    impl_->last_bypassed = bypass;
    if (!bypass) {
        impl_->run_pyramid();
    }

    impl_->prev_cam = cam;
    impl_->has_prev_cam = true;
    impl_->last_rays = dispatched_rays;
    impl_->total_rays += static_cast<uint64_t>(dispatched_rays);
    impl_->stationary_rays += static_cast<uint64_t>(dispatched_rays);
    ++impl_->frame_index;
    impl_->last_was_sparse = true;
    impl_->last_was_nav = false;
}

void GpuTracer::render_frame_sparse_profiled(Scene& scene,
                                             int max_bounces,
                                             int ray_count,
                                             bool clear_accum,
                                             bool allow_reproject,
                                             GpuSparseTimings& out_t,
                                             bool auto_update_detail,
                                             GfxContext* present_gfx,
                                             int fb_w,
                                             int fb_h,
                                             float exposure) {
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

    const float aspect = static_cast<float>(impl_->width) / static_cast<float>(impl_->height);
    const GpuCamera cam = scene.camera.compute_gpu_camera(aspect);

    const int px_count = impl_->width * impl_->height;
    const int safe_rays = std::max(1, ray_count);
    const bool did_clear = clear_accum || impl_->hard_clear_needed;
    if (did_clear) {
        t0 = Clock::now();
        const bool can_reproject = allow_reproject && impl_->has_prev_cam && !impl_->hard_clear_needed;
        if (can_reproject) {
            const int prev_slot = impl_->active_sparse;
            const int cur_slot = prev_slot ^ 1;
            gfx_dispatch_sparse_clear(impl_->sparse_clear_prog, impl_->sparse_ssbo[cur_slot],
                                      impl_->depth_tex[cur_slot], impl_->obj_id_tex[cur_slot],
                                      impl_->width, impl_->height);
            gfx_dispatch_sparse_reproject(impl_->sparse_reproject_prog,
                                          impl_->sparse_ssbo[prev_slot], impl_->sparse_ssbo[cur_slot],
                                          impl_->depth_tex[prev_slot], impl_->depth_tex[cur_slot],
                                          impl_->obj_id_tex[prev_slot], impl_->obj_id_tex[cur_slot],
                                          impl_->prev_cam, cam,
                                          impl_->width, impl_->height, impl_->sparse_seed);
            impl_->active_sparse = cur_slot;
        } else {
            gfx_dispatch_sparse_clear(impl_->sparse_clear_prog, impl_->sparse_ssbo[impl_->active_sparse],
                                      impl_->depth_tex[impl_->active_sparse],
                                      impl_->obj_id_tex[impl_->active_sparse],
                                      impl_->width, impl_->height);
        }
        gfx_finish();
        out_t.clear_reproj_ms = ms_since(t0);
        impl_->total_rays = 0u;
        impl_->stationary_rays = 0u;
        impl_->frame_index = 0;
        impl_->hard_clear_needed = false;
    }

    int gw = 1, gh = 1;
    compute_stratified_grid(safe_rays, impl_->width, impl_->height, gw, gh);
    const int dispatched_rays = gw * gh;

    t0 = Clock::now();
    const auto& sb = impl_->scene_bufs[impl_->active_buf];
    const GpuTexture* dtex[3]{
        &impl_->detail_tex[0][impl_->active_detail[0]],
        &impl_->detail_tex[1][impl_->active_detail[1]],
        &impl_->detail_tex[2][impl_->active_detail[2]],
    };
    const Vec4 drect[3]{
        scene.detail_rings[0].uv_rect,
        scene.detail_rings[1].uv_rect,
        scene.detail_rings[2].uv_rect,
    };
    gfx_dispatch_sparse_scatter(
        impl_->sparse_scatter_prog,
        impl_->sparse_ssbo[impl_->active_sparse],
        impl_->depth_tex[impl_->active_sparse],
        impl_->obj_id_tex[impl_->active_sparse],
        sb.sphere_ssbo,
        static_cast<int>(scene.spheres.size()),
        sb.tri_ssbo,
        sb.tri_shade_ssbo,
        sb.bvh_ssbo,
        sb.has_dyn ? sb.total_bvh_cap : static_cast<int>(scene.bvh_nodes.size()),
        sb.mat_ssbo,
        sb.has_dyn ? sb.total_mat_cap : static_cast<int>(scene.materials.size()),
        sb.inst_ssbo,
        scene.tlas_root,
        impl_->tex_atlas,
        dtex,
        drect,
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
        scene.sun_direct,
        sb.has_dyn ? sb.dyn_bvh_base : 0);
    gfx_finish();
    out_t.scatter_ms = ms_since(t0);

    const bool bypass = !did_clear && (impl_->stationary_rays >= static_cast<uint64_t>(px_count) * 4u);
    impl_->last_bypassed = bypass;
    out_t.bypassed_pyramid = bypass;

    if (!bypass) {
        t0 = Clock::now();
        gfx_dispatch_pull_ssbo(impl_->pull_ssbo_prog, impl_->sparse_ssbo[impl_->active_sparse],
                               impl_->pyr[0].tex, impl_->width, impl_->height,
                               impl_->pyr[0].w, impl_->pyr[0].h);
        for (size_t i = 1u; i < impl_->pyr.size(); ++i) {
            gfx_dispatch_pull(impl_->pull_prog, impl_->pyr[i - 1u].tex, impl_->pyr[i].tex,
                              impl_->pyr[i - 1u].w, impl_->pyr[i - 1u].h,
                              impl_->pyr[i].w, impl_->pyr[i].h);
        }
        gfx_finish();
        out_t.pull_ms = ms_since(t0);

        t0 = Clock::now();
        gfx_dispatch_pyr_bottom(impl_->pyr_bottom_prog, impl_->pyr.back().tex,
                                impl_->pyr.back().w, impl_->pyr.back().h);
        gfx_finish();
        out_t.pyr_bot_ms = ms_since(t0);

        t0 = Clock::now();
        for (size_t i = impl_->pyr.size() - 1u; i >= 1u; --i) {
            gfx_dispatch_push(impl_->push_prog, impl_->pyr[i].tex, impl_->pyr[i - 1u].tex,
                              impl_->pyr[i - 1u].w, impl_->pyr[i - 1u].h);
        }
        gfx_finish();
        out_t.push_mid_ms = ms_since(t0);
    }

    impl_->prev_cam = cam;
    impl_->has_prev_cam = true;
    impl_->last_rays = dispatched_rays;
    impl_->total_rays += static_cast<uint64_t>(dispatched_rays);
    impl_->stationary_rays += static_cast<uint64_t>(dispatched_rays);
    ++impl_->frame_index;
    impl_->last_was_sparse = true;
    impl_->last_was_nav = false;

    if (present_gfx && fb_w > 0 && fb_h > 0) {
        t0 = Clock::now();
        present_sparse(*present_gfx, fb_w, fb_h, exposure);
        gfx_finish();
        out_t.present_ms = ms_since(t0);
    }
}

void GpuTracer::present_sparse(GfxContext& gfx, int fb_width, int fb_height, float exposure) const {
    if (!impl_ || !impl_->sparse_present_prog || impl_->width <= 0 || impl_->height <= 0) return;
    static const GpuTexture kEmpty{};
    const GpuTexture& coarse = (!impl_->last_bypassed && !impl_->pyr.empty()) ? impl_->pyr[0].tex : kEmpty;
    const GpuTexture* dtex[3]{
        &impl_->decal_tex[0],
        &impl_->decal_tex[1],
        &impl_->decal_tex[2],
    };
    gfx_blit_sparse_tonemapped(gfx, impl_->sparse_present_prog,
                               impl_->sparse_ssbo[impl_->active_sparse],
                               coarse,
                               impl_->width, impl_->height,
                               fb_width, fb_height,
                               exposure, !impl_->last_bypassed,
                               &impl_->depth_tex[impl_->active_sparse],
                               dtex,
                               impl_->decal_rect,
                               impl_->has_prev_cam ? &impl_->prev_cam : nullptr,
                               impl_->decals_enabled,
                               &impl_->hover_bld_box,
                               &impl_->hover_bld_rot,
                               &impl_->hover_bld_y,
                               impl_->hover_bld_enabled,
                               &impl_->obj_id_tex[impl_->active_sparse],
                               impl_->hover_bld_obj_id);
}

const GpuTexture& GpuTracer::texture() const noexcept {
    static const GpuTexture kEmpty{};
    if (!impl_) return kEmpty;
    if (impl_->last_was_sparse && !impl_->pyr.empty()) return impl_->pyr[0].tex;
    return impl_->last_was_nav ? impl_->nav_tex : impl_->accum_tex;
}

bool GpuTracer::last_bypassed_pyramid() const noexcept { return impl_ ? impl_->last_bypassed : false; }
int GpuTracer::frame_index() const noexcept { return impl_ ? impl_->frame_index : 0; }
int GpuTracer::width() const noexcept { return impl_ ? impl_->width : 0; }
int GpuTracer::height() const noexcept { return impl_ ? impl_->height : 0; }
int GpuTracer::last_rays_dispatched() const noexcept { return impl_ ? impl_->last_rays : 0; }
uint64_t GpuTracer::total_rays_accumulated() const noexcept { return impl_ ? impl_->total_rays : 0u; }

} // namespace rt
