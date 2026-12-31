#include "scene/scene.h"
#include "io/scene_loader.h"
#include "scene/bvh.h"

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
    distance = clampf(distance * std::exp(-delta * 0.12f), 1.2f, 40.0f);
}

void OrbitCamera::move_target(float forward_amt, float right_amt, float up_amt) noexcept {
    const Vec3 f = forward();
    const Vec3 flat_f = normalize({f.x, 0.0f, f.z});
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
        for (size_t m = 0; m < materials.size() && m < material_tex_index.size(); ++m) {
            const int ti = material_tex_index[m];
            if (ti >= 0 && static_cast<size_t>(ti) < placements.size()) {
                const auto& pl = placements[static_cast<size_t>(ti)];
                const float u0 = (static_cast<float>(pl.x) + 0.5f) * inv_w;
                const float v0 = (static_cast<float>(pl.y) + 0.5f) * inv_h;
                const float uw = (static_cast<float>(std::max(pl.w - 1, 1))) * inv_w;
                const float vh = (static_cast<float>(std::max(pl.h - 1, 1))) * inv_h;
                materials[m].tex_rect = Vec4(u0, v0, uw, vh);
                materials[m].params.w = 1.0f;
            } else {
                materials[m].params.w = 0.0f;
            }
        }
    }

    // 2. Build BVH over triangles
    build_bvh(triangles, bvh_nodes);
    dirty = true;
}

static constexpr GpuSphere make_sphere(const Vec3& center, float radius, const Vec3& albedo,
                                       MaterialType type, float roughness = 0.0f,
                                       float ior = 1.5f, float emission = 0.0f) noexcept {
    return GpuSphere{
        .center_radius = Vec4(center, radius),
        .albedo_type = Vec4(albedo, static_cast<float>(std::to_underlying(type))),
        .params = Vec4(roughness, ior, emission, 0.0f),
    };
}

Scene create_default_scene() {
    Scene scene;
    scene.camera.reset();
    scene.sky_intensity = 1.0f;
    scene.metal_roughness = 0.08f;
    scene.dirty = true;

    scene.spheres.reserve(9);
    scene.spheres.push_back(make_sphere({0.0f, -100.0f, 0.0f}, 100.0f, {0.42f, 0.44f, 0.48f}, MaterialType::Diffuse));
    scene.spheres.push_back(make_sphere({0.0f, 1.0f, 0.0f}, 1.0f, {0.88f, 0.78f, 0.58f}, MaterialType::Metal, scene.metal_roughness));
    scene.spheres.push_back(make_sphere({-2.05f, 0.85f, 0.55f}, 0.85f, {0.97f, 0.99f, 1.0f}, MaterialType::Dielectric, 0.0f, 1.5f));
    scene.spheres.push_back(make_sphere({2.1f, 0.8f, 0.3f}, 0.8f, {0.78f, 0.27f, 0.22f}, MaterialType::Diffuse));
    scene.spheres.push_back(make_sphere({-1.6f, 4.4f, 1.8f}, 1.1f, {1.0f, 0.88f, 0.72f}, MaterialType::Emissive, 0.0f, 1.0f, 6.5f));
    scene.spheres.push_back(make_sphere({1.85f, 0.42f, 1.75f}, 0.42f, {0.45f, 0.82f, 1.0f}, MaterialType::Emissive, 0.0f, 1.0f, 5.5f));
    scene.spheres.push_back(make_sphere({-1.0f, 0.55f, -2.3f}, 0.55f, {0.20f, 0.58f, 0.56f}, MaterialType::Diffuse));
    scene.spheres.push_back(make_sphere({1.65f, 0.65f, -2.1f}, 0.65f, {0.85f, 0.88f, 0.92f}, MaterialType::Metal, scene.metal_roughness));
    scene.spheres.push_back(make_sphere({-0.35f, 0.32f, 1.95f}, 0.32f, {0.86f, 0.84f, 0.79f}, MaterialType::Diffuse));
    scene.finalize();
    return scene;
}

Scene create_cornell_orbs_scene() {
    Scene scene;
    scene.camera.target = {0.0f, 1.75f, -0.35f};
    scene.camera.yaw = 0.0f;
    scene.camera.pitch = 0.03f;
    scene.camera.distance = 6.1f;
    scene.camera.fov_deg = 46.0f;
    scene.sky_intensity = 0.14f;
    scene.metal_roughness = 0.04f;
    scene.dirty = true;

    constexpr float kWallR = 60.0f;
    scene.spheres.reserve(10);
    scene.spheres.push_back(make_sphere({0.0f, -kWallR, 0.0f}, kWallR, {0.72f, 0.70f, 0.67f}, MaterialType::Diffuse));
    scene.spheres.push_back(make_sphere({0.0f, 4.6f + kWallR, 0.0f}, kWallR, {0.74f, 0.73f, 0.70f}, MaterialType::Diffuse));
    scene.spheres.push_back(make_sphere({-3.35f - kWallR, 2.3f, 0.0f}, kWallR, {0.76f, 0.16f, 0.14f}, MaterialType::Diffuse));
    scene.spheres.push_back(make_sphere({3.35f + kWallR, 2.3f, 0.0f}, kWallR, {0.14f, 0.62f, 0.28f}, MaterialType::Diffuse));
    scene.spheres.push_back(make_sphere({0.0f, 2.3f, -3.2f - kWallR}, kWallR, {0.74f, 0.73f, 0.70f}, MaterialType::Diffuse));
    scene.spheres.push_back(make_sphere({0.0f, 4.55f, -0.35f}, 1.05f, {1.0f, 0.90f, 0.74f}, MaterialType::Emissive, 0.0f, 1.0f, 9.0f));
    scene.spheres.push_back(make_sphere({0.0f, 1.65f, 0.25f}, 0.92f, {0.98f, 0.99f, 1.0f}, MaterialType::Dielectric, 0.0f, 1.52f));
    scene.spheres.push_back(make_sphere({-1.65f, 0.98f, -1.15f}, 0.98f, {0.90f, 0.92f, 0.95f}, MaterialType::Metal, scene.metal_roughness));
    scene.spheres.push_back(make_sphere({1.62f, 0.80f, -0.95f}, 0.80f, {0.94f, 0.74f, 0.34f}, MaterialType::Metal, 0.10f));
    scene.spheres.push_back(make_sphere({-1.15f, 0.40f, 1.15f}, 0.40f, {0.88f, 0.86f, 0.82f}, MaterialType::Diffuse));
    scene.finalize();
    return scene;
}

Scene create_crystal_shrine_scene() {
    std::string err;
    if (auto s = load_scene_from_file("assets/scenes/crystal_shrine.scene", &err)) {
        return std::move(*s);
    }
    std::fprintf(stderr, "[scene] WARN: crystal_shrine fallback (%s)\n", err.c_str());
    return create_default_scene();
}

static constexpr std::array<ScenePreset, 3> kScenePresets = {{
    {"showcase", "Studio Spheres",
     "Open sky hero study with brushed gold metal, dielectric glass, terracotta diffuse, and dual emissive accents.",
     &create_default_scene},
    {"cornell_orbs", "Prism Atrium",
     "Crimson and emerald enclosed atrium demonstrating diffuse color bleed, central glass refraction, and chrome/gold reflections.",
     &create_cornell_orbs_scene},
    {"crystal_shrine", "Crystal Shrine",
     "Portable OBJ/MTL/PNG scene: veined marble floor, walnut plinth, smooth-shaded gold torus, faceted crystal gem, and arch light.",
     &create_crystal_shrine_scene},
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
