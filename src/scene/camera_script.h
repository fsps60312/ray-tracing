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
    Linear = 1,
    CentripetalCatmullRom = 2
};

struct CameraCheckpoint {
    std::string label;
    Vec3 eye{0.0f, 1.5f, 6.0f};
    bool has_target = false;
    Vec3 target{};
    Vec3 look_offset{0.0f, -0.05f, 0.0f};
    float look_ahead = 2.5f;
    float fov = 45.0f;
    float speed_scale = 1.0f;
    float hold = 0.0f;
    bool cut = false;

    bool has_lighting = false;
    Vec3 sun{-0.460179f, 0.664703f, 0.562441f};
    float sky = 1.0f;
    float sun_direct = 0.0f;
    float haze = 0.0f;
    float exposure = 1.0f;
};

struct PathArcSample {
    float s = 0.0f;    // cumulative geometric arc-length along the run
    float w_s = 0.0f;  // cumulative speed-weighted length: sum(ds / speed_scale)
    size_t seg_idx = 0u;
    float u = 0.0f;
    Vec3 eye{};
};

struct ContinuousRun {
    size_t cp_start = 0u;
    size_t cp_end = 0u;
    float t_start = 0.0f;
    float t_end = 0.0f;
    float start_ease = 0.0f;
    float end_ease = 0.0f;
    float total_s = 0.0f;
    float total_w_s = 0.0f;
    std::vector<PathArcSample> samples;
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

    // Continuous multi-checkpoint arc-length path ("checkpoints" schema).
    bool is_checkpoint_path = false;
    float path_duration = 0.0f;
    float path_speed = 0.0f;
    float start_ease = 0.0f;
    float end_ease = 0.0f;
    float default_look_ahead = 2.5f;
    Vec3 default_look_offset{0.0f, -0.05f, 0.0f};
    std::vector<CameraCheckpoint> checkpoints;
    std::vector<ContinuousRun> runs;

    [[nodiscard]] float duration() const noexcept;
    [[nodiscard]] CameraSample evaluate(float time_sec) const noexcept;
    void apply_to(Scene& scene, float& exposure, float time_sec) const noexcept;
};

[[nodiscard]] std::optional<CameraScript> parse_camera_script_json(std::string_view json_text,
                                                                   std::string* out_error = nullptr);
[[nodiscard]] std::optional<CameraScript> load_camera_script_file(const std::string& path,
                                                                  std::string* out_error = nullptr);
[[nodiscard]] std::string serialize_camera_snapshot_json(const Scene& scene,
                                                         float exposure,
                                                         int max_bounces,
                                                         std::string_view name = "Camera Snapshot",
                                                         std::string_view preset = "",
                                                         std::string_view scene_file = "",
                                                         std::string_view fallback_scene_file = "");
[[nodiscard]] bool write_camera_snapshot_json(const std::string& path,
                                              const Scene& scene,
                                              float exposure,
                                              int max_bounces,
                                              std::string_view name = "Camera Snapshot",
                                              std::string_view preset = "",
                                              std::string_view scene_file = "",
                                              std::string_view fallback_scene_file = "",
                                              std::string* out_error = nullptr);

#ifndef __wasm__
// Official replayable camera angle entry parsed from assets/scenes/taipei_views.json (SSOT).
// Why: Shares the zero-dependency JSON parser and lighting/camera conversion with CameraScript.
// Depends on: OrbitCamera (src/scene/scene.h), Vec3 (src/math/math.h).
// Used by: src/main.cpp (Official Angles & Motions UI), src/scene/console_cmd.cpp, tests/test_cpu_tracer.cpp.
struct OfficialCameraView {
    std::string id;
    std::string title;
    std::string preset;
    OrbitCamera camera{};
    bool has_lighting = false;
    bool has_sun = false;
    Vec3 sun{-0.460179f, 0.664703f, 0.562441f};
    bool has_sky = false;
    float sky = 1.0f;
    bool has_sun_direct = false;
    float sun_direct = 0.0f;
    bool has_haze = false;
    float haze = 0.0f;
    bool has_exposure = false;
    float exposure = 1.0f;
    int bounces = 0;
};

// Official camera motion entry parsed from assets/scenes/official_motions.json (SSOT).
// Why: Shares the single manifest of replayable camera tours across Desktop UI, Web Preview, and tests.
// Depends on: std::string (pure data descriptor).
// Used by: src/main.cpp (Official Angles & Motions UI), src/scene/console_cmd.cpp, tests/test_cpu_tracer.cpp.
struct OfficialCameraMotion {
    std::string id;
    std::string title;
    std::string file;
    std::string preset;
};

[[nodiscard]] bool parse_camera_views_json(std::string_view json_text,
                                           std::string_view default_preset,
                                           std::vector<OfficialCameraView>& out_views,
                                           std::string* out_error = nullptr);
[[nodiscard]] bool load_camera_views_file(const std::string& path,
                                          std::string_view default_preset,
                                          std::vector<OfficialCameraView>& out_views,
                                          std::string* out_error = nullptr);
[[nodiscard]] bool parse_official_motions_json(std::string_view json_text,
                                               std::vector<OfficialCameraMotion>& out_motions,
                                               std::string* out_error = nullptr);
[[nodiscard]] bool load_official_motions_file(const std::string& path,
                                              std::vector<OfficialCameraMotion>& out_motions,
                                              std::string* out_error = nullptr);
#endif

} // namespace rt
