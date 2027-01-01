#pragma once

#include "scene/scene.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace rt {

struct GfxContext;

struct GfxContextDeleter {
    void operator()(GfxContext* ctx) const noexcept;
};

using GfxPtr = std::unique_ptr<GfxContext, GfxContextDeleter>;

namespace detail {
void destroy_buffer_raw(uint32_t id) noexcept;
void destroy_texture_raw(uint32_t id) noexcept;
void destroy_program_raw(uint32_t id) noexcept;
} // namespace detail

// Move-only RAII wrapper for OpenGL / GPU object handles (Rule of Five).
template <void (*DestroyFn)(uint32_t) noexcept>
class GpuHandle {
public:
    constexpr GpuHandle() noexcept = default;
    constexpr explicit GpuHandle(uint32_t id) noexcept : id_(id) {}
    ~GpuHandle() noexcept { reset(); }

    GpuHandle(const GpuHandle&) = delete;
    GpuHandle& operator=(const GpuHandle&) = delete;

    constexpr GpuHandle(GpuHandle&& other) noexcept
        : id_(std::exchange(other.id_, 0u)) {}

    GpuHandle& operator=(GpuHandle&& other) noexcept {
        if (this != &other) {
            reset();
            id_ = std::exchange(other.id_, 0u);
        }
        return *this;
    }

    void reset(uint32_t new_id = 0u) noexcept {
        if (id_ != 0u) {
            DestroyFn(id_);
        }
        id_ = new_id;
    }

    [[nodiscard]] constexpr uint32_t id() const noexcept { return id_; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return id_ != 0u; }

private:
    uint32_t id_ = 0u;
};

using GpuBuffer = GpuHandle<&detail::destroy_buffer_raw>;
using GpuTexture = GpuHandle<&detail::destroy_texture_raw>;
using GpuProgram = GpuHandle<&detail::destroy_program_raw>;

struct UiVertex {
    float x, y;
    float u, v;
    float r, g, b, a;
};

[[nodiscard]] GfxPtr gfx_init();
void gfx_shutdown(GfxContext* ctx) noexcept;

[[nodiscard]] GpuBuffer gfx_create_ssbo(std::span<const std::byte> bytes);
void gfx_update_ssbo(const GpuBuffer& buf, std::span<const std::byte> bytes);

template <typename T>
[[nodiscard]] inline GpuBuffer gfx_create_ssbo(std::span<const T> items) {
    return gfx_create_ssbo(std::as_bytes(items));
}

template <typename T>
inline void gfx_update_ssbo(const GpuBuffer& buf, std::span<const T> items) {
    gfx_update_ssbo(buf, std::as_bytes(items));
}

// Split GPU-only triangle buffers so BVH/TLAS intersection reads only 48 B/tri (hot)
// and fetches the 64 B normal/material payload (cold) once per winning hit.
struct alignas(16) GpuTriGeom {
    Vec4 v0_u0;
    Vec4 e1_v0;
    Vec4 e2_u1;
};
static_assert(std::is_trivially_copyable_v<GpuTriGeom>);
static_assert(sizeof(GpuTriGeom) == 48, "GpuTriGeom must be 48 bytes");

struct alignas(16) GpuTriShade {
    Vec4 n0_v1;
    Vec4 n1_u2;
    Vec4 n2_v2;
    Vec4 mat_pad;
};
static_assert(std::is_trivially_copyable_v<GpuTriShade>);
static_assert(sizeof(GpuTriShade) == 64, "GpuTriShade must be 64 bytes");

[[nodiscard]] GpuTexture gfx_create_texture_rgba32f(int width, int height);
[[nodiscard]] GpuTexture gfx_create_texture_rgba16f(int width, int height);
void gfx_upload_texture_rgba32f(const GpuTexture& tex, int width, int height, std::span<const float> rgba);
[[nodiscard]] GpuTexture gfx_create_texture_rgba8(int width, int height, std::span<const uint8_t> rgba);
void gfx_upload_texture_rgba8(const GpuTexture& tex, int width, int height, std::span<const uint8_t> rgba);

[[nodiscard]] GpuProgram gfx_create_compute_program(std::string_view glsl_src,
                                                    std::string_view label = "compute",
                                                    std::string* out_err = nullptr);
[[nodiscard]] bool gfx_check_gl_errors(std::string_view stage, std::string* out_err = nullptr);
void gfx_finish() noexcept;

void gfx_dispatch_compute(const GpuProgram& prog,
                          const GpuTexture& accum_tex,
                          const GpuBuffer& sphere_ssbo,
                          int sphere_count,
                          const GpuBuffer& tri_ssbo,
                          const GpuBuffer& tri_shade_ssbo,
                          const GpuBuffer& bvh_ssbo,
                          int bvh_node_count,
                          const GpuBuffer& mat_ssbo,
                          int material_count,
                          const GpuBuffer& inst_ssbo,
                          int tlas_root,
                          const GpuTexture& tex_atlas,
                          const GpuTexture& detail_tex,
                          const Vec4& detail_uv_rect,
                          int detail_mat_index,
                          const GpuCamera& cam,
                          int width,
                          int height,
                          int frame_index,
                          int max_bounces,
                          float sky_intensity,
                          const Vec4& sun_dir_haze,
                          float sun_direct);

void gfx_dispatch_sparse_clear(const GpuProgram& prog,
                               const GpuBuffer& sparse_ssbo,
                               int pixel_count);

void gfx_dispatch_sparse_scatter(const GpuProgram& prog,
                                 const GpuBuffer& sparse_ssbo,
                                 const GpuBuffer& sphere_ssbo,
                                 int sphere_count,
                                 const GpuBuffer& tri_ssbo,
                                 const GpuBuffer& tri_shade_ssbo,
                                 const GpuBuffer& bvh_ssbo,
                                 int bvh_node_count,
                                 const GpuBuffer& mat_ssbo,
                                 int material_count,
                                 const GpuBuffer& inst_ssbo,
                                 int tlas_root,
                                 const GpuTexture& tex_atlas,
                                 const GpuTexture& detail_tex,
                                 const Vec4& detail_uv_rect,
                                 int detail_mat_index,
                                 const GpuCamera& cam,
                                 int width,
                                 int height,
                                 int grid_w,
                                 int grid_h,
                                 int frame_seed,
                                 int max_bounces,
                                 float sky_intensity,
                                 const Vec4& sun_dir_haze,
                                 float sun_direct);

void gfx_dispatch_sparse_resolve(const GpuProgram& prog,
                                 const GpuBuffer& sparse_ssbo,
                                 const GpuTexture& dst_tex,
                                 int width,
                                 int height);

void gfx_dispatch_pull(const GpuProgram& prog,
                       const GpuTexture& src_tex,
                       const GpuTexture& dst_tex,
                       int src_w,
                       int src_h,
                       int dst_w,
                       int dst_h);

void gfx_dispatch_push(const GpuProgram& prog,
                       const GpuTexture& coarse_tex,
                       const GpuTexture& base_known_tex,
                       const GpuTexture& dst_tex,
                       int dst_w,
                       int dst_h,
                       bool is_base);

void gfx_blit_tonemapped(GfxContext& ctx,
                         const GpuTexture& accum_tex,
                         int fb_width,
                         int fb_height,
                         float exposure);

void gfx_init_ui_font(GfxContext& ctx, std::span<const uint8_t> alpha_pixels, int w, int h);
void gfx_draw_ui(GfxContext& ctx, std::span<const UiVertex> verts, int fb_width, int fb_height);

} // namespace rt
