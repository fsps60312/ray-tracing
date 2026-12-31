#pragma once

#include "math/math.h"
#include "scene/scene.h"

#include <cstdint>
#include <vector>

namespace rt {

enum class TracerMode {
    GPU = 0,
    CPU = 1
};

struct TraceSettings {
    TracerMode mode = TracerMode::GPU;
    int max_bounces = 6;
    float exposure = 1.0f;
    bool vsync = true;
};

struct PixelInspectResult {
    bool valid = false;
    int px = 0;
    int py = 0;
    bool hit = false;
    int sphere_idx = -1;
    float dist = 0.0f;
    Vec3 hit_pos = {};
    Vec3 normal = {};
    Vec3 color = {};
};

class GpuTracer {
public:
    bool init(int width, int height);
    void shutdown();
    void resize(int width, int height);
    void reset_accumulation();
    void render_frame(Scene& scene, int max_bounces);

    uint32_t texture() const { return accum_tex_; }
    int frame_index() const { return frame_index_; }
    int width() const { return width_; }
    int height() const { return height_; }

private:
    uint32_t compute_prog_ = 0;
    uint32_t sphere_ssbo_ = 0;
    uint32_t accum_tex_ = 0;
    int width_ = 0;
    int height_ = 0;
    int frame_index_ = 0;
};

// Pure C++ debug tracer — shares exact memory layout and math with the GLSL compute shader.
// Has zero OpenGL dependencies so it can be unit-tested standalone.
class CpuTracer {
public:
    void resize(int width, int height);
    void reset_accumulation();

    // Traces up to `rows_per_step` scanlines per call so the UI remains responsive.
    // Returns true when a full sample pass completes (incrementing frame_index_).
    bool trace_step(const Scene& scene, int max_bounces, int rows_per_step = 32);

    // Traces a complete frame synchronously (useful for tests or offline snapshots).
    void trace_full_frame(const Scene& scene, int max_bounces);

    // Traces a single pixel (GL-style origin: py=0 is bottom of image) and prints debug info.
    PixelInspectResult inspect_pixel(const Scene& scene, int px, int py, int max_bounces, bool log_to_stderr = true) const;

    const float* pixels() const { return buffer_.data(); }
    int width() const { return width_; }
    int height() const { return height_; }
    int frame_index() const { return frame_index_; }

private:
    std::vector<float> buffer_; // RGBA32F
    int width_ = 0;
    int height_ = 0;
    int frame_index_ = 0;
    int next_row_ = 0;
};

} // namespace rt
