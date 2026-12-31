#include "tracer/tracer.h"
#include "tracer/shader_sources.h"
#include "gfx/gfx.h"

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
    int width = 0;
    int height = 0;
    int frame_index = 0;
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
    impl->accum_tex = gfx_create_texture_rgba32f(impl->width, impl->height);
    impl->frame_index = 0;
    impl_ = std::move(impl);
    return true;
}

void GpuTracer::resize(int width, int height) {
    if (!impl_ || width <= 0 || height <= 0) return;
    if (width == impl_->width && height == impl_->height) return;
    impl_->width = width;
    impl_->height = height;
    impl_->accum_tex = gfx_create_texture_rgba32f(width, height);
    impl_->frame_index = 0;
}

void GpuTracer::reset_accumulation() noexcept {
    if (impl_) {
        impl_->frame_index = 0;
    }
}

void GpuTracer::render_frame(Scene& scene, int max_bounces) {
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

    if (!impl_->sphere_ssbo || scene.dirty) {
        static const GpuSphere kDummySphere{};
        static const GpuTriangle kDummyTri{};
        static const GpuBvhNode kDummyNode{};
        static const GpuMaterial kDummyMat{};
        static const GpuInstance kDummyInst{};

        upload_or_create(impl_->sphere_ssbo, std::span<const GpuSphere>{scene.spheres}, kDummySphere);
        upload_or_create(impl_->tri_ssbo, std::span<const GpuTriangle>{scene.triangles}, kDummyTri);
        upload_or_create(impl_->bvh_ssbo, std::span<const GpuBvhNode>{scene.bvh_nodes}, kDummyNode);
        upload_or_create(impl_->mat_ssbo, std::span<const GpuMaterial>{scene.materials}, kDummyMat);
        upload_or_create(impl_->inst_ssbo, std::span<const GpuInstance>{scene.instances}, kDummyInst);
        impl_->tex_atlas = gfx_create_texture_rgba8(scene.atlas_width, scene.atlas_height, scene.atlas_rgba);
        scene.dirty = false;
        impl_->frame_index = 0;
    }

    if (!impl_->detail_tex || scene.detail_dirty || impl_->frame_index == 0) {
        scene.update_ground_detail(2048);
        if (!impl_->detail_tex || scene.detail_dirty) {
            impl_->detail_tex = gfx_create_texture_rgba8(scene.detail_width, scene.detail_height, scene.detail_rgba);
            scene.detail_dirty = false;
        }
    }

    const float aspect = static_cast<float>(impl_->width) / static_cast<float>(impl_->height);
    const GpuCamera cam = scene.camera.compute_gpu_camera(aspect);

    gfx_dispatch_compute(
        impl_->compute_prog,
        impl_->accum_tex,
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
        impl_->width,
        impl_->height,
        impl_->frame_index,
        max_bounces,
        scene.sky_intensity,
        Vec4(scene.sun_dir, scene.haze_density),
        scene.sun_direct);

    ++impl_->frame_index;
}

const GpuTexture& GpuTracer::texture() const noexcept {
    static const GpuTexture kEmpty{};
    return impl_ ? impl_->accum_tex : kEmpty;
}

int GpuTracer::frame_index() const noexcept { return impl_ ? impl_->frame_index : 0; }
int GpuTracer::width() const noexcept { return impl_ ? impl_->width : 0; }
int GpuTracer::height() const noexcept { return impl_ ? impl_->height : 0; }

} // namespace rt
