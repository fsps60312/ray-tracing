#pragma once

#include "scene/scene.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rt {

struct UiContext;

struct GeoLatLon {
    double lat = 0.0;
    double lon = 0.0;
};

struct CameraHeading {
    float heading_deg = 0.0f; // 0=N, 90=E, 180=S, 270=W (+X=East, -Z=North)
    float pitch_deg = 0.0f;
    const char* cardinal = "N";
};

struct NearestRoadResult {
    std::string_view primary;
    float primary_dist_m = 0.0f;
    std::string_view cross;
    float cross_dist_m = 0.0f;
    bool found = false;
};

[[nodiscard]] GeoLatLon world_xz_to_wgs84(float x, float z) noexcept;
[[nodiscard]] CameraHeading compute_camera_heading(const OrbitCamera& cam) noexcept;

class RoadLabelIndex {
public:
    bool load_from_file(const std::string& path);
    bool load_default_taipei();

    [[nodiscard]] bool loaded() const noexcept { return !anchors_.empty(); }
    [[nodiscard]] size_t name_count() const noexcept { return names_.size(); }
    [[nodiscard]] size_t anchor_count() const noexcept { return anchors_.size(); }
    [[nodiscard]] NearestRoadResult find_nearest(float ex, float ez) const;

    struct Anchor {
        uint32_t name_idx = 0u;
        uint8_t hw_class = 0u;
        float x = 0.0f;
        float z = 0.0f;
    };

    [[nodiscard]] const std::vector<std::string>& names() const noexcept { return names_; }
    [[nodiscard]] const std::vector<Anchor>& anchors() const noexcept { return anchors_; }
    [[nodiscard]] const std::vector<uint32_t>& major_indices() const noexcept { return major_indices_; }
    [[nodiscard]] const std::unordered_map<int64_t, std::vector<uint32_t>>& grid() const noexcept { return grid_; }

    static constexpr float kCellSize = 2.0f; // 200 m spatial hash buckets
    [[nodiscard]] static int64_t cell_key(int cx, int cz) noexcept {
        return (static_cast<int64_t>(cx) << 32) ^ static_cast<uint32_t>(cz);
    }

private:
    std::vector<std::string> names_;
    std::vector<Anchor> anchors_;
    std::vector<uint32_t> major_indices_;
    std::unordered_map<int64_t, std::vector<uint32_t>> grid_;
};

void draw_nav_overlay(UiContext& ui,
                      const Scene& scene,
                      std::string_view scene_name,
                      bool is_taipei,
                      const RoadLabelIndex* roads,
                      int fb_width,
                      int fb_height,
                      float left_panel_right_x = 344.0f);

} // namespace rt
