#pragma once

#ifdef __wasm__
#error "src/tracer/tracer.h is desktop tracer-only and must not be included in WebAssembly builds."
#endif

#include "math/math.h"
#include "scene/scene.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace rt {

struct GfxContext;

template <void (*DestroyFn)(uint32_t) noexcept>
class GpuHandle;

namespace detail {
void destroy_texture_raw(uint32_t id) noexcept;
} // namespace detail

using GpuTexture = GpuHandle<&detail::destroy_texture_raw>;

enum class TracerMode : uint8_t {
    GPU = 0,
    CPU = 1
};

struct TraceSettings {
    TracerMode mode = TracerMode::GPU;
    int max_bounces = 6;
    float exposure = 1.0f;
    bool vsync = true;
    bool fast_nav = true;
    bool adaptive_sparse = true;
    bool sparse_reproject = true;
    float target_fps = 60.0f;
};

struct PixelInspectResult {
    int px = 0;
    int py = 0;
    bool hit = false;
    bool is_triangle = false;
    int sphere_idx = -1; // primitive index (sphere or triangle)
    float dist = 0.0f;
    Vec3 hit_pos = {};
    Vec3 normal = {};
    Vec3 color = {};
};

struct GpuSparseTimings {
    double sync_ms = 0.0;
    double clear_reproj_ms = 0.0;
    double scatter_ms = 0.0;
    double pull_ms = 0.0;
    double pyr_bot_ms = 0.0;
    double push_mid_ms = 0.0;
    double present_ms = 0.0;
    bool bypassed_pyramid = false;
};

// Why: Typed option structs prevent adjacent-boolean argument swaps across GpuTracer callers.
// Used by: GpuTracer (src/tracer/gpu_tracer.cpp), src/main.cpp.
struct DenseRenderOptions {
    int max_bounces = 6;
    bool interactive_nav = false;
    bool auto_update_detail = true;
};

struct SparseRenderOptions {
    int max_bounces = 6;
    int ray_count = 32768;
    bool clear_accum = false;
    bool allow_reproject = true;
    bool auto_update_detail = false;
};

struct SparsePresentTarget {
    GfxContext* gfx = nullptr;
    int fb_w = 0;
    int fb_h = 0;
    float exposure = 1.0f;
};

// RAII GPU compute path tracer (Pimpl keeps GL/gfx headers out of pure-CPU tests).
class GpuTracer {
public:
    GpuTracer() noexcept;
    ~GpuTracer() noexcept;
    GpuTracer(GpuTracer&&) noexcept;
    GpuTracer& operator=(GpuTracer&&) noexcept;
    GpuTracer(const GpuTracer&) = delete;
    GpuTracer& operator=(const GpuTracer&) = delete;

    [[nodiscard]] bool init(int width, int height, std::string* out_error = nullptr);
    void resize(int width, int height);
    void reset_accumulation() noexcept;
    void render_frame(Scene& scene, const DenseRenderOptions& opts = {});
    void render_frame_sparse(Scene& scene, const SparseRenderOptions& opts);
    void render_frame_sparse_profiled(Scene& scene, const SparseRenderOptions& opts,
                                      GpuSparseTimings& out_t,
                                      const SparsePresentTarget& present = {});
    void present_sparse(GfxContext& gfx, int fb_width, int fb_height, float exposure) const;

    [[nodiscard]] const GpuTexture& texture() const noexcept;
    [[nodiscard]] bool last_bypassed_pyramid() const noexcept;
    [[nodiscard]] int frame_index() const noexcept;
    [[nodiscard]] int width() const noexcept;
    [[nodiscard]] int height() const noexcept;
    [[nodiscard]] int last_rays_dispatched() const noexcept;
    [[nodiscard]] uint64_t total_rays_accumulated() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Traces a single jittered sample for pixel (px, py) (GL origin: py=0 is bottom).
// Shared by CpuTracer and tools/render_cli.cpp so math never diverges.
[[nodiscard]] Vec3 cpu_trace_sample(const Scene& scene,
                                    const GpuCamera& cam,
                                    int px,
                                    int py,
                                    int width,
                                    int height,
                                    int sample_index,
                                    int max_bounces) noexcept;

// Pure C++ debug tracer — shares exact memory layout and math with the GLSL compute shader.
// Has zero OpenGL dependencies so it can be unit-tested standalone.
class CpuTracer {
public:
    CpuTracer() = default;
    CpuTracer(const CpuTracer&) = delete;
    CpuTracer& operator=(const CpuTracer&) = delete;
    CpuTracer(CpuTracer&&) noexcept = default;
    CpuTracer& operator=(CpuTracer&&) noexcept = default;

    void resize(int width, int height);
    void reset_accumulation() noexcept;

    // Traces up to `rows_per_step` scanlines per call so the UI remains responsive.
    // Returns true when a full sample pass completes (incrementing frame_index_).
    bool trace_step(const Scene& scene, int max_bounces, int rows_per_step = 32);

    // Traces a complete frame synchronously (useful for tests or offline snapshots).
    void trace_full_frame(const Scene& scene, int max_bounces);

    // Experimental: scatters `ray_count` randomized FOV rays and fills unknown pixels via
    // multi-scale Pull-Push + 5x5 Shepard IDW interpolation into `buffer_`.
    void trace_sparse_frame(const Scene& scene, int max_bounces, int ray_count, bool clear_accum);

    // Traces a single pixel (GL-style origin: py=0 is bottom of image) and prints debug info.
    [[nodiscard]] std::optional<PixelInspectResult> inspect_pixel(
        const Scene& scene, int px, int py, int max_bounces, bool log_to_stderr = true) const;

    [[nodiscard]] std::span<const float> pixels() const noexcept { return buffer_; }
    [[nodiscard]] int width() const noexcept { return width_; }
    [[nodiscard]] int height() const noexcept { return height_; }
    [[nodiscard]] int frame_index() const noexcept { return frame_index_; }
    [[nodiscard]] int known_pixel_count() const noexcept { return known_pixels_; }
    [[nodiscard]] uint64_t total_rays_accumulated() const noexcept { return total_rays_; }

private:
    std::vector<float> buffer_; // RGBA32F
    std::vector<Vec3> sparse_rgb_;
    std::vector<uint32_t> sparse_cnt_;
    int width_ = 0;
    int height_ = 0;
    int frame_index_ = 0;
    int next_row_ = 0;
    int known_pixels_ = 0;
    uint32_t sparse_seed_ = 1u;
    uint64_t total_rays_ = 0u;
};

} // namespace rt
