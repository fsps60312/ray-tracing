#pragma once

#include "math/math.h"
#include "scene/scene.h"

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace rt::cli {

using PreviewCallback = std::function<void(int completed_spp, int total_spp, std::span<const Vec3> linear_rgb)>;

class HeadlessEglContext {
public:
    HeadlessEglContext();
    ~HeadlessEglContext() noexcept;
    HeadlessEglContext(const HeadlessEglContext&) = delete;
    HeadlessEglContext& operator=(const HeadlessEglContext&) = delete;

    [[nodiscard]] bool init(bool allow_software);
    [[nodiscard]] bool available() const noexcept;
    [[nodiscard]] bool has_compute() const noexcept;
    [[nodiscard]] const std::string& renderer() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    friend std::optional<std::vector<Vec3>> render_scene_gpu_session(
        HeadlessEglContext& egl,
        Scene& scene,
        int width,
        int height,
        int spp,
        int max_bounces,
        std::string& out_mode_label,
        bool quiet_progress,
        const PreviewCallback& on_preview,
        double preview_interval_s);
    friend std::optional<std::vector<Vec3>> render_scene_gpu(
        HeadlessEglContext& egl,
        const Scene& scene,
        int width,
        int height,
        int spp,
        int max_bounces,
        std::string& out_mode_label,
        const PreviewCallback& on_preview,
        double preview_interval_s);
};

[[nodiscard]] constexpr bool egl_compiled_in() noexcept {
#if defined(RT_USE_EGL) || defined(_WIN32)
    return true;
#else
    return false;
#endif
}

// Persistent multi-frame GPU renderer: caches compiled shaders, FBO, static atlas, and SSBOs across calls.
[[nodiscard]] std::optional<std::vector<Vec3>> render_scene_gpu_session(
    HeadlessEglContext& egl,
    Scene& scene,
    int width,
    int height,
    int spp,
    int max_bounces,
    std::string& out_mode_label,
    bool quiet_progress = false,
    const PreviewCallback& on_preview = {},
    double preview_interval_s = 1.5);

[[nodiscard]] std::optional<std::vector<Vec3>> render_scene_gpu(
    HeadlessEglContext& egl,
    const Scene& scene,
    int width,
    int height,
    int spp,
    int max_bounces,
    std::string& out_mode_label,
    const PreviewCallback& on_preview = {},
    double preview_interval_s = 1.5);

} // namespace rt::cli
