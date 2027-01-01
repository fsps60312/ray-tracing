#include "tracer/tracer.h"
#include "tracer/shader_sources.h"
#include "gfx/gfx.h"

#include <algorithm>
#include <cstdio>
#include <span>
#include <string>

namespace rt {

struct GpuTracer::Impl {
    GpuProgram compute_prog;
    GpuBuffer sphere_ssbo;
    GpuBuffer tri_ssbo;
    GpuBuffer bvh_ssbo;
    GpuBuffer mat_ssbo;
    GpuBuffer inst_ssbo;
    GpuTexture tex_atlas;
    GpuTexture detail_tex;
    GpuTexture accum_tex;
    GpuTexture nav_tex;
    int width = 0;
    int height = 0;
    int nav_w = 0;
    int nav_h = 0;
    int detail_tex_w = 0;
    int detail_tex_h = 0;
    int frame_index = 0;
    bool last_was_nav = false;
};

GpuTracer::GpuTracer() noexcept = default;
GpuTracer::~GpuTracer() noexcept = default;
GpuTracer::GpuTracer(GpuTracer&&) noexcept = default;
GpuTracer& GpuTracer::operator=(GpuTracer&&) noexcept = default;

bool GpuTracer::init(int width, int height) {
    auto impl = std::make_unique<Impl>();
    const std::string compute_src = shaders::build_compute_interactive_shader();
    impl->compute_prog = gfx_create_compute_program(compute_src);
    if (!impl->compute_prog) {
        std::fprintf(stderr, "[GpuTracer] Failed to compile compute shader.\n");
        return false;
    }
    impl->width = width > 0 ? width : 1;
    impl->height = height > 0 ? height : 1;
    impl->nav_w = std::max(1, impl->width / 2);
    impl->nav_h = std::max(1, impl->height / 2);
    impl->accum_tex = gfx_create_texture_rgba32f(impl->width, impl->height);
    impl->nav_tex = gfx_create_texture_rgba32f(impl->nav_w, impl->nav_h);
    impl->frame_index = 0;
    impl_ = std::move(impl);
    return true;
}

void GpuTracer::resize(int width, int height) {
    if (!impl_ || width <= 0 || height <= 0) return;
    if (width == impl_->width && height == impl_->height) return;
    impl_->width = width;
    impl_->height = height;
    impl_->nav_w = std::max(1, width / 2);
    impl_->nav_h = std::max(1, height / 2);
    impl_->accum_tex = gfx_create_texture_rgba32f(width, height);
    impl_->nav_tex = gfx_create_texture_rgba32f(impl_->nav_w, impl_->nav_h);
    impl_->frame_index = 0;
}

void GpuTracer::reset_accumulation() noexcept {
    if (impl_) {
        impl_->frame_index = 0;
    }
}

void GpuTracer::render_frame(Scene& scene, int max_bounces, bool interactive_nav, bool auto_update_detail) {
    if (!impl_ || !impl_->compute_prog || !impl_->accum_tex ||
        impl_->width <= 0 || impl_->height <= 0) {
        return;
    }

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
    static const GpuTriangle kDummyTri{};
    static const GpuBvhNode kDummyNode{};
    static const GpuMaterial kDummyMat{};
    static const GpuInstance kDummyInst{};

    if (!impl_->sphere_ssbo || scene.dirty) {
        upload_or_create(impl_->sphere_ssbo, std::span<const GpuSphere>{scene.spheres}, kDummySphere);
        upload_or_create(impl_->tri_ssbo, std::span<const GpuTriangle>{scene.triangles}, kDummyTri);
        upload_or_create(impl_->bvh_ssbo, std::span<const GpuBvhNode>{scene.bvh_nodes}, kDummyNode);
        upload_or_create(impl_->mat_ssbo, std::span<const GpuMaterial>{scene.materials}, kDummyMat);
        upload_or_create(impl_->inst_ssbo, std::span<const GpuInstance>{scene.instances}, kDummyInst);
        scene.dirty = false;
        scene.materials_dirty = false;
        impl_->frame_index = 0;
    } else if (scene.materials_dirty) {
        upload_or_create(impl_->mat_ssbo, std::span<const GpuMaterial>{scene.materials}, kDummyMat);
        scene.materials_dirty = false;
        impl_->frame_index = 0;
    }

    if (!impl_->tex_atlas || scene.atlas_dirty) {
        impl_->tex_atlas = gfx_create_texture_rgba8(scene.atlas_width, scene.atlas_height, scene.atlas_rgba);
        scene.atlas_dirty = false;
    }

    if (auto_update_detail && (!impl_->detail_tex || scene.detail_dirty || impl_->frame_index == 0)) {
        scene.update_ground_detail(2048);
    }
    if (!impl_->detail_tex || scene.detail_dirty) {
        if (impl_->detail_tex &&
            scene.detail_width == impl_->detail_tex_w &&
            scene.detail_height == impl_->detail_tex_h) {
            gfx_upload_texture_rgba8(impl_->detail_tex, scene.detail_width, scene.detail_height, scene.detail_rgba);
        } else {
            impl_->detail_tex = gfx_create_texture_rgba8(scene.detail_width, scene.detail_height, scene.detail_rgba);
            impl_->detail_tex_w = scene.detail_width;
            impl_->detail_tex_h = scene.detail_height;
        }
        scene.detail_dirty = false;
    }

    const int dispatch_w = interactive_nav ? impl_->nav_w : impl_->width;
    const int dispatch_h = interactive_nav ? impl_->nav_h : impl_->height;
    const int dispatch_frame = interactive_nav ? 0 : impl_->frame_index;
    const int dispatch_bounces = interactive_nav ? std::min(max_bounces, 2) : max_bounces;
    const GpuTexture& target_tex = interactive_nav ? impl_->nav_tex : impl_->accum_tex;

    const float aspect = static_cast<float>(dispatch_w) / static_cast<float>(dispatch_h);
    const GpuCamera cam = scene.camera.compute_gpu_camera(aspect);

    gfx_dispatch_compute(
        impl_->compute_prog,
        target_tex,
        impl_->sphere_ssbo,
        static_cast<int>(scene.spheres.size()),
        impl_->tri_ssbo,
        impl_->bvh_ssbo,
        static_cast<int>(scene.bvh_nodes.size()),
        impl_->mat_ssbo,
        static_cast<int>(scene.materials.size()),
        impl_->inst_ssbo,
        scene.tlas_root,
        impl_->tex_atlas,
        impl_->detail_tex,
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
    if (!interactive_nav) {
        ++impl_->frame_index;
    }
}

const GpuTexture& GpuTracer::texture() const noexcept {
    static const GpuTexture kEmpty{};
    if (!impl_) return kEmpty;
    return impl_->last_was_nav ? impl_->nav_tex : impl_->accum_tex;
}

int GpuTracer::frame_index() const noexcept { return impl_ ? impl_->frame_index : 0; }
int GpuTracer::width() const noexcept { return impl_ ? impl_->width : 0; }
int GpuTracer::height() const noexcept { return impl_ ? impl_->height : 0; }

} // namespace rt
