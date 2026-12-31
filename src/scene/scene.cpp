#include "scene/scene.h"
#include "io/scene_loader.h"
#include "scene/bvh.h"
#include "scene/preset_scenes.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <utility>

namespace rt {

void OrbitCamera::reset() noexcept {
    target = {0.0f, 0.85f, 0.0f};
    yaw = 0.35f;
    pitch = 0.22f;
    distance = 6.2f;
    fov_deg = 45.0f;
}

void OrbitCamera::look(float dx, float dy) noexcept {
    constexpr float kSensitivity = 0.0065f;
    const Vec3 eye = position();
    yaw -= dx * kSensitivity;
    pitch = clampf(pitch + dy * kSensitivity, -1.45f, 1.45f);
    const float cp = std::cos(pitch);
    const Vec3 offset(
        std::sin(yaw) * cp * distance,
        std::sin(pitch) * distance,
        std::cos(yaw) * cp * distance
    );
    target = eye - offset;
}

void OrbitCamera::orbit(float dx, float dy) noexcept {
    constexpr float kSensitivity = 0.0065f;
    yaw -= dx * kSensitivity;
    pitch = clampf(pitch + dy * kSensitivity, -1.45f, 1.45f);
}

Vec3 OrbitCamera::forward() const noexcept {
    return normalize(target - position());
}

Vec3 OrbitCamera::right() const noexcept {
    const Vec3 f = forward();
    constexpr Vec3 world_up(0.0f, 1.0f, 0.0f);
    return normalize(cross(f, world_up));
}

Vec3 OrbitCamera::up() const noexcept {
    return normalize(cross(right(), forward()));
}

Vec3 OrbitCamera::position() const noexcept {
    const float cp = std::cos(pitch);
    const Vec3 offset(
        std::sin(yaw) * cp * distance,
        std::sin(pitch) * distance,
        std::cos(yaw) * cp * distance
    );
    return target + offset;
}

void OrbitCamera::pan(float dx, float dy) noexcept {
    const float scale = distance * 0.0018f;
    target += right() * (-dx * scale);
    target += up() * (dy * scale);
}

void OrbitCamera::zoom(float delta) noexcept {
    distance = clampf(distance * std::exp(-delta * 0.12f), 0.2f, 500.0f);
}

void OrbitCamera::move_target(float forward_amt, float right_amt, float up_amt) noexcept {
    const Vec3 f = forward();
    const Vec3 flat_raw{f.x, 0.0f, f.z};
    const Vec3 flat_f = (length_sq(flat_raw) > 1e-6f)
                            ? normalize(flat_raw)
                            : Vec3{-std::sin(yaw), 0.0f, -std::cos(yaw)};
    const Vec3 r = right();
    target += flat_f * forward_amt + r * right_amt + Vec3(0.0f, up_amt, 0.0f);
}

GpuCamera OrbitCamera::compute_gpu_camera(float aspect) const noexcept {
    return GpuCamera{
        .origin_fov = Vec4(position(), fov_deg),
        .forward_aspect = Vec4(forward(), aspect),
        .right_pad = Vec4(right(), 0.0f),
        .up_pad = Vec4(up(), 0.0f),
    };
}

void Scene::sync_material_params() noexcept {
    for (auto& s : spheres) {
        const auto mat_id = static_cast<uint32_t>(s.albedo_type.w + 0.5f);
        if (mat_id == std::to_underlying(MaterialType::Metal)) {
            s.params.x = metal_roughness;
        }
    }
    for (auto& m : materials) {
        const auto mat_id = static_cast<uint32_t>(m.albedo_type.w + 0.5f);
        if (mat_id == std::to_underlying(MaterialType::Metal)) {
            m.params.x = metal_roughness;
        }
    }
    dirty = true;
}

void Scene::finalize() {
    // 1. Shelf-pack textures into a single RGBA8 atlas with 0.5-texel UV insets
    if (textures.empty()) {
        atlas_width = 1;
        atlas_height = 1;
        atlas_rgba = {255u, 255u, 255u, 255u};
    } else {
        struct Placement { int x, y, w, h; };
        constexpr int kPad = 2;
        int max_w = 0;
        int total_area = 0;
        for (const auto& img : textures) {
            max_w = std::max(max_w, img.width + kPad);
            total_area += (img.width + kPad) * (img.height + kPad);
        }
        int atlas_w = std::max(max_w, 64);
        int target_w = 1;
        while (target_w < std::max(atlas_w, static_cast<int>(std::sqrt(static_cast<double>(total_area))) + 1)) {
            target_w *= 2;
        }
        atlas_w = std::min(target_w, 4096);

        std::vector<Placement> placements(textures.size());
        int cur_x = kPad / 2;
        int cur_y = kPad / 2;
        int shelf_h = 0;
        for (size_t i = 0; i < textures.size(); ++i) {
            const auto& img = textures[i];
            if (cur_x + img.width + kPad > atlas_w && cur_x > kPad / 2) {
                cur_x = kPad / 2;
                cur_y += shelf_h + kPad;
                shelf_h = 0;
            }
            placements[i] = Placement{cur_x, cur_y, img.width, img.height};
            cur_x += img.width + kPad;
            shelf_h = std::max(shelf_h, img.height);
        }
        const int atlas_h = std::max(1, cur_y + shelf_h + kPad);

        atlas_width = atlas_w;
        atlas_height = atlas_h;
        atlas_rgba.assign(static_cast<size_t>(atlas_w) * static_cast<size_t>(atlas_h) * 4u, 255u);

        for (size_t i = 0; i < textures.size(); ++i) {
            const auto& img = textures[i];
            const auto& pl = placements[i];
            for (int y = 0; y < img.height; ++y) {
                const size_t src_row = static_cast<size_t>(y) * static_cast<size_t>(img.width) * 4u;
                const size_t dst_row = (static_cast<size_t>(pl.y + y) * static_cast<size_t>(atlas_w) +
                                        static_cast<size_t>(pl.x)) * 4u;
                std::copy_n(img.pixels.data() + src_row,
                            static_cast<size_t>(img.width) * 4u,
                            atlas_rgba.data() + dst_row);
            }
        }

        const float inv_w = 1.0f / static_cast<float>(atlas_w);
        const float inv_h = 1.0f / static_cast<float>(atlas_h);
        for (size_t m = 0; m < materials.size(); ++m) {
            int flags = 0;
            if (m < material_tex_index.size()) {
                const int ti = material_tex_index[m];
                if (ti >= 0 && static_cast<size_t>(ti) < placements.size()) {
                    const auto& pl = placements[static_cast<size_t>(ti)];
                    const float u0 = (static_cast<float>(pl.x) + 0.5f) * inv_w;
                    const float v0 = (static_cast<float>(pl.y) + 0.5f) * inv_h;
                    const float uw = (static_cast<float>(std::max(pl.w - 1, 1))) * inv_w;
                    const float vh = (static_cast<float>(std::max(pl.h - 1, 1))) * inv_h;
                    materials[m].tex_rect = Vec4(u0, v0, uw, vh);
                    flags |= 1;
                }
            }
            if (m < material_emissive_tex_index.size()) {
                const int ei = material_emissive_tex_index[m];
                if (ei >= 0 && static_cast<size_t>(ei) < placements.size()) {
                    const auto& pl = placements[static_cast<size_t>(ei)];
                    const float u0 = (static_cast<float>(pl.x) + 0.5f) * inv_w;
                    const float v0 = (static_cast<float>(pl.y) + 0.5f) * inv_h;
                    const float uw = (static_cast<float>(std::max(pl.w - 1, 1))) * inv_w;
                    const float vh = (static_cast<float>(std::max(pl.h - 1, 1))) * inv_h;
                    materials[m].emissive_rect = Vec4(u0, v0, uw, vh);
                    flags |= 2;
                }
            }
            materials[m].params.w = static_cast<float>(flags);
        }
    }

    // 2. Build BVH over triangles
    build_bvh(triangles, bvh_nodes);
    dirty = true;
}

Scene create_default_scene() {
    auto s = load_scene_from_text(presets::kShowcaseSceneText);
    return s ? std::move(*s) : Scene{};
}

Scene create_cornell_orbs_scene() {
    auto s = load_scene_from_text(presets::kCornellOrbsSceneText);
    return s ? std::move(*s) : Scene{};
}

Scene create_crystal_shrine_scene() {
    std::string err;
    if (auto s = load_scene_from_file("assets/scenes/crystal_shrine.scene", &err)) {
        return std::move(*s);
    }
    std::fprintf(stderr, "[scene] WARN: crystal_shrine fallback (%s)\n", err.c_str());
    return create_default_scene();
}

Scene create_taipei_city_scene() {
    std::string err;
    if (auto s = load_scene_from_file("assets/scenes/taipei_city.scene", &err)) {
        return std::move(*s);
    }
    std::fprintf(stderr, "[scene] WARN: taipei_city fallback (%s)\n", err.c_str());
    return create_default_scene();
}

static constexpr std::array<ScenePreset, 4> kScenePresets = {{
    {"showcase", "Studio Spheres",
     "Open sky hero study with brushed gold metal, dielectric glass, terracotta diffuse, and dual emissive accents.",
     &create_default_scene},
    {"cornell_orbs", "Prism Atrium",
     "Crimson and emerald enclosed atrium demonstrating diffuse color bleed, central glass refraction, and chrome/gold reflections.",
     &create_cornell_orbs_scene},
    {"crystal_shrine", "Crystal Shrine",
     "Portable OBJ/MTL/PNG scene: veined marble floor, walnut plinth, smooth-shaded gold torus, faceted crystal gem, and arch light.",
     &create_crystal_shrine_scene},
    {"taipei_city", "Taipei City",
     "Open-data 3D model of all 12 Taipei City districts, basin & mountain terrain, Tamsui/Keelung/Xindian rivers, and skyline landmarks.",
     &create_taipei_city_scene},
}};

std::span<const ScenePreset> get_scene_presets() noexcept {
    return kScenePresets;
}

std::optional<Scene> create_scene_by_id(std::string_view id) {
    for (const auto& preset : kScenePresets) {
        if (preset.id == id) {
            return preset.build();
        }
    }
    return std::nullopt;
}

} // namespace rt
