#pragma once

#include "scene/scene.h"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rt {

struct UiContext;
struct RtgDecoded;

struct GeoLatLon {
    double lat = 0.0;
    double lon = 0.0;
};

struct CameraHeading {
    float heading_deg = 0.0f; // 0=N, 90=E, 180=S, 270=W (+X=East, -Z=North)
    float pitch_deg = 0.0f;
    int cardinal_idx = 0;     // 0=N, 1=NE, 2=E, 3=SE, 4=S, 5=SW, 6=W, 7=NW
    const char* cardinal = "N";
};

struct NavDemGrid {
    std::vector<float> heights_m;
    int nx = 0;
    int nz = 0;
    float x0 = 0.0f;
    float x1 = 0.0f;
    float z0 = 0.0f;
    float z1 = 0.0f;

    [[nodiscard]] float sample_y(float x, float z) const noexcept;
};

struct NavGroundSampler {
    const RtgDecoded* rtg = nullptr;
    const NavDemGrid* grid = nullptr;

    [[nodiscard]] float sample_y(float x, float z) const noexcept;
};

struct RoadName {
    std::string primary;
    std::string secondary;
};

struct NearestRoadResult {
    std::string_view primary;
    std::string_view primary_en;
    uint32_t primary_name_idx = 0u;
    float primary_dist_m = 0.0f;
    std::string_view cross;
    uint32_t cross_name_idx = 0u;
    float cross_dist_m = 0.0f;
    bool has_cross = false;
    bool found = false;
};

struct ProjectedRoadLabel {
    uint32_t name_idx = 0u;
    uint8_t hw_class = 0u;
    float sx = 0.0f;
    float sy = 0.0f;
    float angle_rad = 0.0f;
    float score = 0.0f;
};

struct NavViewport {
    float left = 0.0f;
    float top = 0.0f;
    float width = 1280.0f;
    float height = 720.0f;
    float min_x = 0.0f;
    float avoid_right_x = 1e9f;
    float avoid_top_y = -1e9f;
    float min_sep_x = 118.0f;
    float min_sep_y = 28.0f;
    size_t max_labels = 12u;
};

struct ScreenSegment {
    float x0 = 0.0f;
    float y0 = 0.0f;
    float x1 = 0.0f;
    float y1 = 0.0f;
};

struct TileRoadLabel {
    uint32_t name_idx = 0u;
    uint8_t hw_class = 0u;
    float px = 0.0f;
    float py = 0.0f;
    float angle_rad = 0.0f;
    float font_px = 16.0f;
};

[[nodiscard]] GeoLatLon world_xz_to_wgs84(float x, float z) noexcept;
[[nodiscard]] int compute_cardinal_index(float heading_deg) noexcept;
[[nodiscard]] CameraHeading compute_camera_heading(const OrbitCamera& cam) noexcept;
[[nodiscard]] std::string normalize_ascii_punctuation(std::string_view s);
[[nodiscard]] std::string abbreviate_taipei_road_en(std::string_view en);
[[nodiscard]] std::string pick_ascii_road_label(const RoadName& rn);

class RoadLabelIndex {
public:
    bool load_from_json(std::string_view json, bool ascii_only = true);
    void load_fallback_taipei(bool ascii_only = true);

#ifndef __wasm__
    bool load_from_file(const std::string& path, bool ascii_only = true);
    bool load_default_taipei(bool ascii_only = true);
#endif

    [[nodiscard]] bool loaded() const noexcept { return !anchors_.empty(); }
    [[nodiscard]] size_t name_count() const noexcept { return names_.size(); }
    [[nodiscard]] size_t anchor_count() const noexcept { return anchors_.size(); }
    [[nodiscard]] size_t line_count() const noexcept { return line_count_; }
    [[nodiscard]] NearestRoadResult find_nearest(float ex, float ez) const;

    struct Anchor {
        uint32_t name_idx = 0u;
        uint8_t hw_class = 0u;
        float x = 0.0f;
        float z = 0.0f;
        float tx = 1.0f;
        float tz = 0.0f;
    };

    struct Polyline {
        std::vector<float> xz; // interleaved x0, z0, x1, z1, ... in world units
    };

    [[nodiscard]] const std::vector<RoadName>& names() const noexcept { return names_; }
    [[nodiscard]] const std::vector<Anchor>& anchors() const noexcept { return anchors_; }
    [[nodiscard]] const std::vector<uint32_t>& major_indices() const noexcept { return major_indices_; }
    [[nodiscard]] const std::unordered_map<int64_t, std::vector<uint32_t>>& grid() const noexcept { return grid_; }
    [[nodiscard]] const std::vector<Polyline>& lines_for_name(uint32_t name_idx) const noexcept {
        static const std::vector<Polyline> kEmpty;
        return name_idx < lines_by_name_.size() ? lines_by_name_[name_idx] : kEmpty;
    }

    void project_road_labels(const OrbitCamera& cam,
                             float alt_m,
                             const NavViewport& vp,
                             const NavGroundSampler& ground,
                             std::vector<ProjectedRoadLabel>& out) const;

    void project_road_highlight(uint32_t name_idx,
                                const OrbitCamera& cam,
                                const NavViewport& vp,
                                const NavGroundSampler& ground,
                                std::vector<ScreenSegment>& out) const;

    [[nodiscard]] uint32_t pick_road_at_world_xz(float wx, float wz, float hit_t) const;

    [[nodiscard]] uint32_t pick_road_at_screen_pos(float sx, float sy,
                                                   const OrbitCamera& cam,
                                                   const NavViewport& vp,
                                                   const NavGroundSampler& ground,
                                                   const Scene* scene = nullptr) const;

    [[nodiscard]] uint32_t find_road_for_sign(float wx, float wz,
                                              float dir_x, float dir_z,
                                              bool want_parallel) const;

    void query_tile_road_labels(float wx0, float wz0, float wx1, float wz1,
                                int tex_res, float cam_rx, float cam_rz,
                                size_t max_labels,
                                std::vector<TileRoadLabel>& out) const;

    void query_tile_road_highlight(uint32_t name_idx,
                                   float wx0, float wz0, float wx1, float wz1,
                                   int tex_res,
                                   std::vector<ScreenSegment>& out,
                                   float& out_half_width_px) const;

    static constexpr float kCellSize = 2.0f; // 200 m spatial hash buckets
    [[nodiscard]] static int64_t cell_key(int cx, int cz) noexcept {
        return (static_cast<int64_t>(cx) << 32) ^ static_cast<uint32_t>(cz);
    }

private:
    void clear();
    void add_anchor_internal(uint32_t name_idx, uint8_t hw_class, float x, float z, float tx, float tz);

    std::vector<RoadName> names_;
    std::vector<Anchor> anchors_;
    std::vector<uint32_t> major_indices_;
    std::unordered_map<int64_t, std::vector<uint32_t>> grid_;
    std::vector<std::vector<Polyline>> lines_by_name_;
    size_t line_count_ = 0u;
};

// Dynamic 3D Taipei street-name sign atlas & slot resolver (shared SSOT between C++ & Wasm).
inline constexpr int kSignSlotW = 256;
inline constexpr int kSignSlotH = 64;
inline constexpr int kSignSlotCount = 64;

struct SignSlotJob {
    int slot = 0;
    uint32_t name_idx = UINT32_MAX;
    bool is_cantilever = true;
};

struct StreetSignCache {
    struct Slot {
        uint32_t name_idx = UINT32_MAX;
        bool is_cantilever = true;
        uint64_t last_used = 0u;
        bool valid = false;
    };
    std::array<Slot, kSignSlotCount> slots{};
    uint64_t tick = 0u;

    void reset() noexcept {
        slots.fill(Slot{});
        tick = 0u;
    }
};

bool ensure_street_sign_atlas(Scene& scene);
size_t assign_street_sign_instances(std::span<GpuInstance> instances,
                                    int cantilever_root,
                                    int pole_root,
                                    int sign_mat_base,
                                    const RoadLabelIndex& roads,
                                    StreetSignCache& cache,
                                    std::vector<SignSlotJob>& out_dirty_slots);

#ifndef __wasm__
void rasterize_street_sign_slots(Scene& scene,
                                 const RoadLabelIndex& roads,
                                 const std::vector<SignSlotJob>& jobs);
bool update_scene_street_signs(Scene& scene,
                               const RoadLabelIndex& roads,
                               StreetSignCache& cache);
#endif

struct PlaceEntry {
    float x0 = 0.0f;
    float z0 = 0.0f;
    float x1 = 0.0f;
    float z1 = 0.0f;
    uint32_t addr_off = 0u;
    uint32_t store_off = 0u;
    uint32_t ascii_off = 0u;
};

class PlaceIndex {
public:
    bool load_from_rtpl(std::span<const uint8_t> bytes);

#ifndef __wasm__
    bool load_from_file(const std::string& path);
    bool load_default_taipei();
#endif

    [[nodiscard]] bool loaded() const noexcept { return !entries_.empty(); }
    [[nodiscard]] size_t count() const noexcept { return entries_.size(); }
    [[nodiscard]] const PlaceEntry* entry(uint32_t id) const noexcept {
        return (id < entries_.size()) ? &entries_[id] : nullptr;
    }
    [[nodiscard]] std::string_view addr_of(uint32_t id) const noexcept;
    [[nodiscard]] std::string_view store_of(uint32_t id) const noexcept;
    [[nodiscard]] std::string_view ascii_of(uint32_t id) const noexcept;
    [[nodiscard]] bool center_of(uint32_t id, float& out_x, float& out_z, float& out_radius) const noexcept;

    [[nodiscard]] uint32_t pick_at_world_xz(float wx, float wz, float max_dist_w = 0.14f) const;
    size_t search(std::string_view query, std::vector<uint32_t>& out_ids, size_t max_results = 8u) const;

    static constexpr float kCellSize = 0.50f; // 50 m spatial hash buckets
    [[nodiscard]] static int64_t cell_key(int cx, int cz) noexcept {
        return (static_cast<int64_t>(cx) << 32) ^ static_cast<uint32_t>(cz);
    }

private:
    void clear();
    [[nodiscard]] std::string_view pool_str(uint32_t off) const noexcept;

    std::vector<PlaceEntry> entries_;
    std::vector<uint8_t> pool_;
    std::unordered_map<int64_t, std::vector<uint32_t>> grid_;
};

// Shared C++23 & Wasm SSOT: resolves the 3D oriented bounding box
// (cx, cz, hx, hz, cos_a, sin_a, y_base, y_top) of a hovered building/place
// for flicker-free, zero-reset 3D silhouette highlighting.
bool get_blueprint_building_obb(const Scene* scene,
                                uint32_t obj_id,
                                float out8[8]) noexcept;

bool find_blueprint_building_obb(const Scene* scene,
                                 float hit_x,
                                 float hit_z,
                                 float out8[8]) noexcept;

bool resolve_hover_building_obb(const Scene* scene,
                                const PlaceIndex& places,
                                uint32_t place_id,
                                float hit_x,
                                float hit_z,
                                float out8[8]) noexcept;

// Single-source-of-truth hover picking shared by C++ desktop and Web/Wasm.
struct HoverPickResult {
    uint32_t road_nid = UINT32_MAX;
    uint32_t place_id = UINT32_MAX;
    uint32_t bld_obj_id = 0u;
    bool bld_enabled = false;
    float obb[8]{};
    float pad = 0.015f;
};

HoverPickResult resolve_hover_pick(bool hit,
                                   bool is_ground,
                                   bool is_inst,
                                   uint32_t obj_id,
                                   float hit_x,
                                   float hit_z,
                                   float hit_t,
                                   const float* opt_obb8,
                                   const RoadLabelIndex* roads,
                                   const PlaceIndex* places) noexcept;

#if !defined(RT_NAV_NO_UI) && !defined(__wasm__)
bool update_road_texture_overlay(Scene& scene,
                                 const RoadLabelIndex& roads,
                                 bool enabled,
                                 uint32_t hovered_nid);

void draw_nav_overlay(UiContext& ui,
                      const Scene& scene,
                      std::string_view scene_name,
                      bool is_taipei,
                      const RoadLabelIndex* roads,
                      int fb_width,
                      int fb_height,
                      float left_panel_right_x = 344.0f,
                      uint32_t hovered_nid = UINT32_MAX,
                      const PlaceIndex* places = nullptr,
                      uint32_t hovered_place_id = UINT32_MAX);
#endif

} // namespace rt
