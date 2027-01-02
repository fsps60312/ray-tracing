#pragma once

#ifdef __wasm__
#error "src/gfx/gfx.h is desktop OpenGL-only and must not be included in WebAssembly builds."
#endif

#include "scene/scene.h"

#include <array>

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

// Why: Groups scene SSBO/texture bindings once to eliminate 20+ positional args and swapping bugs.
// Depends on: Scene::kDetailRingCount (src/scene/scene.h).
// Used by: ComputeDispatchDesc, SparseScatterDesc, src/gfx/gfx_gl.cpp, src/tracer/gpu_tracer.cpp.
struct GfxSceneBindings {
    const GpuBuffer* sphere_ssbo = nullptr;
    int sphere_count = 0;
    const GpuBuffer* tri_ssbo = nullptr;
    const GpuBuffer* tri_shade_ssbo = nullptr;
    const GpuBuffer* bvh_ssbo = nullptr;
    int bvh_node_count = 0;
    const GpuBuffer* mat_ssbo = nullptr;
    int material_count = 0;
    const GpuBuffer* inst_ssbo = nullptr;
    int tlas_root = -1;
    const GpuTexture* tex_atlas = nullptr;
    std::array<const GpuTexture*, Scene::kDetailRingCount> detail_tex{};
    std::array<Vec4, Scene::kDetailRingCount> detail_uv_rect{};
    int detail_mat_index = -1;
    int dyn_bvh_root = 0;
};

// Why: Typed descriptor for dense compute path-tracing dispatch (no positional arg swaps).
// Used by: gfx_dispatch_compute (src/gfx/gfx_gl.cpp), src/tracer/gpu_tracer.cpp.
struct ComputeDispatchDesc {
    const GpuProgram* prog = nullptr;
    const GpuTexture* accum_tex = nullptr;
    GfxSceneBindings scene{};
    GpuCamera cam{};
    int width = 0;
    int height = 0;
    int frame_index = 0;
    int max_bounces = 6;
    float sky_intensity = 1.0f;
    Vec4 sun_dir_haze{};
    float sun_direct = 0.0f;
};

// Why: Typed descriptor for adaptive sparse scatter compute dispatch.
// Used by: gfx_dispatch_sparse_scatter (src/gfx/gfx_gl.cpp), src/tracer/gpu_tracer.cpp.
struct SparseScatterDesc {
    const GpuProgram* prog = nullptr;
    const GpuBuffer* sparse_ssbo = nullptr;
    const GpuTexture* depth_tex = nullptr;
    const GpuTexture* obj_id_tex = nullptr;
    GfxSceneBindings scene{};
    GpuCamera cam{};
    int width = 0;
    int height = 0;
    int grid_w = 0;
    int grid_h = 0;
    int frame_seed = 0;
    int max_bounces = 6;
    float sky_intensity = 1.0f;
    Vec4 sun_dir_haze{};
    float sun_direct = 0.0f;
};

// Why: Typed descriptor for fused sparse tonemap + decal + hover highlight blit (no bool/pointer swaps).
// Used by: gfx_blit_sparse_tonemapped (src/gfx/gfx_gl.cpp), src/tracer/gpu_tracer.cpp.
struct SparseBlitDesc {
    const GpuProgram* present_prog = nullptr;
    const GpuBuffer* sparse_ssbo = nullptr;
    const GpuTexture* coarse_tex = nullptr;
    int src_w = 0;
    int src_h = 0;
    int fb_width = 0;
    int fb_height = 0;
    float exposure = 1.0f;
    bool use_coarse = false;
    const GpuTexture* depth_tex = nullptr;
    std::array<const GpuTexture*, Scene::kDetailRingCount> decal_tex{};
    std::array<Vec4, Scene::kDetailRingCount> decal_rect{};
    const GpuCamera* cam = nullptr;
    bool decal_enabled = false;
    Vec4 hover_bld_box{0.0f, 0.0f, 0.0f, 0.0f};
    Vec4 hover_bld_rot{1.0f, 0.0f, 0.015f, 0.0f};
    Vec4 hover_bld_y{0.0f, 0.0f, 0.0f, 0.0f};
    bool hover_bld_enabled = false;
    const GpuTexture* obj_id_tex = nullptr;
    uint32_t hover_bld_obj_id = 0u;
};

void gfx_dispatch_compute(const ComputeDispatchDesc& desc);

void gfx_dispatch_sparse_clear(const GpuProgram& prog,
                               const GpuBuffer& sparse_ssbo,
                               const GpuTexture& depth_tex,
                               const GpuTexture& obj_id_tex,
                               int width,
                               int height);

// Why: Typed descriptor for depth-tested temporal reprojection (prevents prev/cur buffer swaps).
// Used by: gfx_dispatch_sparse_reproject (src/gfx/gfx_gl.cpp), src/tracer/gpu_tracer.cpp.
struct SparseReprojectDesc {
    const GpuProgram* prog = nullptr;
    const GpuBuffer* prev_ssbo = nullptr;
    const GpuBuffer* cur_ssbo = nullptr;
    const GpuTexture* prev_depth_tex = nullptr;
    const GpuTexture* cur_depth_tex = nullptr;
    const GpuTexture* prev_obj_id_tex = nullptr;
    const GpuTexture* cur_obj_id_tex = nullptr;
    GpuCamera prev_cam{};
    GpuCamera cur_cam{};
    int width = 0;
    int height = 0;
    int frame_seed = 0;
};

void gfx_dispatch_sparse_reproject(const SparseReprojectDesc& desc);

void gfx_dispatch_sparse_scatter(const SparseScatterDesc& desc);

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

void gfx_blit_sparse_tonemapped(GfxContext& ctx, const SparseBlitDesc& desc);

void gfx_init_ui_font(GfxContext& ctx, std::span<const uint8_t> alpha_pixels, int w, int h);
void gfx_update_ui_font_region(GfxContext& ctx, int x, int y, int w, int h, std::span<const uint8_t> alpha_pixels);
void gfx_draw_ui(GfxContext& ctx, std::span<const UiVertex> verts, int fb_width, int fb_height);

} // namespace rt
