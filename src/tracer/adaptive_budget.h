#pragma once

#include "math/math.h"

#include <algorithm>
#include <cmath>

namespace rt {

// Closed-loop frame-rate controller choosing how many randomized FOV rays to cast per frame.
struct AdaptiveRayBudget {
    float target_fps = 60.0f;
    float headroom = 0.88f; // leave ~12% frame-time margin for UI/swap/OS jitter
    int min_rays = 2048;
    int max_rays = 921600;
    int current_rays = 32768;
    float smoothed_ms = 16.67f;
    bool initialized = false;

    static constexpr int align256(int n) noexcept {
        return ((n + 128) / 256) * 256;
    }

    void reset(int width, int height, int initial_rays = 0) noexcept {
        const int total_px = std::max(min_rays, width * height);
        max_rays = std::max(min_rays, (total_px / 256) * 256);
        const int seed = (initial_rays > 0) ? initial_rays : (max_rays / 16);
        current_rays = std::clamp(align256(seed), min_rays, max_rays);
        smoothed_ms = 1000.0f / clampf(target_fps, 15.0f, 240.0f);
        initialized = false;
    }

    int update(float measured_frame_ms) noexcept {
        const float clamped_ms = clampf(measured_frame_ms, 1.0f, 500.0f);
        if (!initialized) {
            smoothed_ms = clamped_ms;
            initialized = true;
        } else {
            smoothed_ms = 0.70f * smoothed_ms + 0.30f * clamped_ms;
        }

        const float target_ms = (1000.0f / clampf(target_fps, 15.0f, 240.0f)) * headroom;
        const float ratio = clampf(target_ms / std::max(smoothed_ms, 0.5f), 0.50f, 1.45f);
        if (ratio >= 0.93f && ratio <= 1.07f) {
            return current_rays;
        }

        const float next_f = lerpf(static_cast<float>(current_rays),
                                   static_cast<float>(current_rays) * ratio,
                                   0.30f);
        const int next_aligned = align256(static_cast<int>(std::lround(next_f)));
        current_rays = std::clamp(next_aligned, min_rays, max_rays);
        return current_rays;
    }
};

// Computes an aspect-matched 2D stratified cell grid (gw * gh <= ray_count) covering [0,1)^2
// so adjacent threads in each 8x8 GPU workgroup trace coherent FOV sub-regions with zero sort cost.
inline void compute_stratified_grid(int ray_count, int width, int height, int& out_gw, int& out_gh) noexcept {
    const int safe_r = std::max(1, ray_count);
    const double aspect = static_cast<double>(std::max(1, width)) / static_cast<double>(std::max(1, height));
    int gw = std::max(1, static_cast<int>(std::floor(std::sqrt(static_cast<double>(safe_r) * aspect))));
    int gh = std::max(1, safe_r / gw);
    while (gw * gh > safe_r && gh > 1) --gh;
    while (gw * gh > safe_r && gw > 1) --gw;
    out_gw = gw;
    out_gh = gh;
}

} // namespace rt
