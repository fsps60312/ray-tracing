#pragma once

#include "math/math.h"
#include "scene/scene.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rt {

enum class CameraKeyMode : uint8_t {
    LookAt = 0,
    Orbit = 1
};

enum class EaseMode : uint8_t {
    Linear = 0,
    Smoothstep = 1,
    Smootherstep = 2,
    EaseIn = 3,
    EaseOut = 4,
    Cut = 5
};

enum class SplineMode : uint8_t {
    CatmullRom = 0,
    Linear = 1
};

struct CameraKeyframe {
    float t_arrive = 0.0f;
    float t_depart = 0.0f;
    CameraKeyMode mode = CameraKeyMode::Orbit;

    // Dual representation computed on load so look_at and orbit modes mix seamlessly.
    Vec3 eye{0.0f, 1.5f, 6.0f};
    Vec3 target{0.0f, 0.85f, 0.0f};
    float yaw = 0.0f;
    float pitch = 0.0f;
    float distance = 6.0f;
    float fov = 45.0f;

    // Controls transition INTO this keyframe from the previous keyframe.
    EaseMode ease = EaseMode::Smootherstep;

    // Optional animated lighting state.
    bool has_lighting = false;
    Vec3 sun{-0.460179f, 0.664703f, 0.562441f};
    float sky = 1.0f;
    float sun_direct = 0.0f;
    float haze = 0.0f;
    float exposure = 1.0f;
};

struct CameraSample {
    OrbitCamera camera{};
    bool has_lighting = false;
    Vec3 sun{-0.460179f, 0.664703f, 0.562441f};
    float sky = 1.0f;
    float sun_direct = 0.0f;
    float haze = 0.0f;
    float exposure = 1.0f;
    bool is_cut = false;
};

struct CameraScript {
    std::string name;
    std::string scene_file;
    std::string fallback_scene_file;
    std::string preset;

    float fps = 24.0f;
    int width = 800;
    int height = 450;
    int spp = 32;
    int bounces = 6;
    int ground_res = 2048;
    int tri_budget = 1850000;
    bool loop = true;
    SplineMode interpolation = SplineMode::CatmullRom;

    std::vector<CameraKeyframe> keyframes;

    [[nodiscard]] float duration() const noexcept;
    [[nodiscard]] CameraSample evaluate(float time_sec) const noexcept;
    void apply_to(Scene& scene, float& exposure, float time_sec) const noexcept;
};

[[nodiscard]] std::optional<CameraScript> parse_camera_script_json(std::string_view json_text,
                                                                   std::string* out_error = nullptr);
[[nodiscard]] std::optional<CameraScript> load_camera_script_file(const std::string& path,
                                                                  std::string* out_error = nullptr);

} // namespace rt
