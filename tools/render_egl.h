#pragma once

#include "math/math.h"
#include "scene/scene.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace rt::cli {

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
    friend std::optional<std::vector<Vec3>> render_scene_gpu(
        HeadlessEglContext& egl,
        const Scene& scene,
        int width,
        int height,
        int spp,
        int max_bounces,
        std::string& out_mode_label);
};

[[nodiscard]] constexpr bool egl_compiled_in() noexcept {
#ifdef RT_USE_EGL
    return true;
#else
    return false;
#endif
}

[[nodiscard]] std::optional<std::vector<Vec3>> render_scene_gpu(
    HeadlessEglContext& egl,
    const Scene& scene,
    int width,
    int height,
    int spp,
    int max_bounces,
    std::string& out_mode_label);

} // namespace rt::cli
