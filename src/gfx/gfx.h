#pragma once

#include "scene/scene.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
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
[[nodiscard]] GpuBuffer gfx_create_ssbo_sized(size_t total_bytes, std::span<const std::byte> init_bytes);
void gfx_update_ssbo(const GpuBuffer& buf, std::span<const std::byte> bytes);
void gfx_update_ssbo_subdata(const GpuBuffer& buf, size_t byte_offset, std::span<const std::byte> bytes);

template <typename T>
[[nodiscard]] inline GpuBuffer gfx_create_ssbo(std::span<const T> items) {
    return gfx_create_ssbo(std::as_bytes(items));
}

template <typename T>
inline void gfx_update_ssbo(const GpuBuffer& buf, std::span<const T> items) {
    gfx_update_ssbo(buf, std::as_bytes(items));
}

[[nodiscard]] GpuTexture gfx_create_texture_rgba32f(int width, int height);
[[nodiscard]] GpuTexture gfx_create_texture_rgba16f(int width, int height);
[[nodiscard]] GpuTexture gfx_create_texture_r32ui(int width, int height);
void gfx_upload_texture_rgba32f(const GpuTexture& tex, int width, int height, std::span<const float> rgba);
[[nodiscard]] GpuTexture gfx_create_texture_rgba8(int width, int height, std::span<const uint8_t> rgba);
void gfx_upload_texture_rgba8(const GpuTexture& tex, int width, int height, std::span<const uint8_t> rgba);

[[nodiscard]] GpuProgram gfx_create_compute_program(std::string_view glsl_src,
                                                    std::string_view label = "compute",
                                                    std::string* out_err = nullptr);
[[nodiscard]] GpuProgram gfx_create_fullscreen_program(std::string_view frag_src,
                                                       std::string_view label = "fullscreen",
                                                       std::string* out_err = nullptr);
[[nodiscard]] bool gfx_check_gl_errors(std::string_view stage, std::string* out_err = nullptr);
void gfx_finish() noexcept;

void gfx_gpu_timer_begin(GfxContext& ctx) noexcept;
void gfx_gpu_timer_end(GfxContext& ctx) noexcept;
[[nodiscard]] std::optional<float> gfx_gpu_timer_last_ms(const GfxContext& ctx) noexcept;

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
                          const GpuTexture* const detail_tex[3],
                          const Vec4 detail_uv_rect[3],
                          int detail_mat_index,
                          const GpuCamera& cam,
                          int width,
                          int height,
                          int frame_index,
                          int max_bounces,
                          float sky_intensity,
                          const Vec4& sun_dir_haze,
                          float sun_direct,
                          int dyn_bvh_root = 0);

void gfx_dispatch_sparse_clear(const GpuProgram& prog,
                               const GpuBuffer& sparse_ssbo,
                               const GpuTexture& depth_tex,
                               const GpuTexture& obj_id_tex,
                               int width,
                               int height);

void gfx_dispatch_sparse_reproject(const GpuProgram& prog,
                                   const GpuBuffer& prev_ssbo,
                                   const GpuBuffer& cur_ssbo,
                                   const GpuTexture& prev_depth_tex,
                                   const GpuTexture& cur_depth_tex,
                                   const GpuTexture& prev_obj_id_tex,
                                   const GpuTexture& cur_obj_id_tex,
                                   const GpuCamera& prev_cam,
                                   const GpuCamera& cur_cam,
                                   int width,
                                   int height,
                                   int frame_seed);

void gfx_dispatch_sparse_scatter(const GpuProgram& prog,
                                 const GpuBuffer& sparse_ssbo,
                                 const GpuTexture& depth_tex,
                                 const GpuTexture& obj_id_tex,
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
                                 const GpuTexture* const detail_tex[3],
                                 const Vec4 detail_uv_rect[3],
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
                                 float sun_direct,
                                 int dyn_bvh_root = 0);

void gfx_dispatch_pull_ssbo(const GpuProgram& prog,
                            const GpuBuffer& sparse_ssbo,
                            const GpuTexture& dst_tex,
                            int src_w,
                            int src_h,
                            int dst_w,
                            int dst_h);

void gfx_dispatch_pull(const GpuProgram& prog,
                       const GpuTexture& src_tex,
                       const GpuTexture& dst_tex,
                       int src_w,
                       int src_h,
                       int dst_w,
                       int dst_h);

void gfx_dispatch_pyr_bottom(const GpuProgram& prog,
                             const GpuTexture& io_tex,
                             int w,
                             int h);

void gfx_dispatch_push(const GpuProgram& prog,
                       const GpuTexture& coarse_tex,
                       const GpuTexture& dst_tex,
                       int dst_w,
                       int dst_h);

void gfx_blit_tonemapped(GfxContext& ctx,
                         const GpuTexture& accum_tex,
                         int fb_width,
                         int fb_height,
                         float exposure);

void gfx_blit_sparse_tonemapped(GfxContext& ctx,
                                const GpuProgram& present_prog,
                                const GpuBuffer& sparse_ssbo,
                                const GpuTexture& coarse_tex,
                                int src_w,
                                int src_h,
                                int fb_width,
                                int fb_height,
                                float exposure,
                                bool use_coarse,
                                const GpuTexture* depth_tex = nullptr,
                                const GpuTexture* const decal_tex[3] = nullptr,
                                const Vec4 decal_rect[3] = nullptr,
                                const GpuCamera* cam = nullptr,
                                bool decal_enabled = false,
                                const Vec4* hover_bld_box = nullptr,
                                const Vec4* hover_bld_rot = nullptr,
                                const Vec4* hover_bld_y = nullptr,
                                bool hover_bld_enabled = false,
                                const GpuTexture* obj_id_tex = nullptr,
                                uint32_t hover_bld_obj_id = 0u);

void gfx_init_ui_font(GfxContext& ctx, std::span<const uint8_t> alpha_pixels, int w, int h);
void gfx_update_ui_font_region(GfxContext& ctx, int x, int y, int w, int h, std::span<const uint8_t> alpha_pixels);
void gfx_draw_ui(GfxContext& ctx, std::span<const UiVertex> verts, int fb_width, int fb_height);

} // namespace rt
