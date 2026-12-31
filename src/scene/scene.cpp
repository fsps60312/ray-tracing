#include "scene/scene.h"

#include <array>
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
    // Ground plane (large sphere)
    scene.spheres.push_back(make_sphere({0.0f, -100.0f, 0.0f}, 100.0f, {0.42f, 0.44f, 0.48f}, MaterialType::Diffuse));

    // Hero metallic sphere (center)
    scene.spheres.push_back(make_sphere({0.0f, 1.0f, 0.0f}, 1.0f, {0.88f, 0.78f, 0.58f}, MaterialType::Metal, scene.metal_roughness));

    // Glass / dielectric sphere (left-front)
    scene.spheres.push_back(make_sphere({-2.05f, 0.85f, 0.55f}, 0.85f, {0.97f, 0.99f, 1.0f}, MaterialType::Dielectric, 0.0f, 1.5f));

    // Diffuse terracotta sphere (right-front)
    scene.spheres.push_back(make_sphere({2.1f, 0.8f, 0.3f}, 0.8f, {0.78f, 0.27f, 0.22f}, MaterialType::Diffuse));

    // Overhead emissive warm key light
    scene.spheres.push_back(make_sphere({-1.6f, 4.4f, 1.8f}, 1.1f, {1.0f, 0.88f, 0.72f}, MaterialType::Emissive, 0.0f, 1.0f, 6.5f));

    // Small cool emissive accent orb
    scene.spheres.push_back(make_sphere({1.85f, 0.42f, 1.75f}, 0.42f, {0.45f, 0.82f, 1.0f}, MaterialType::Emissive, 0.0f, 1.0f, 5.5f));

    // Background diffuse teal sphere
    scene.spheres.push_back(make_sphere({-1.0f, 0.55f, -2.3f}, 0.55f, {0.20f, 0.58f, 0.56f}, MaterialType::Diffuse));

    // Background mirror-like silver metal sphere
    scene.spheres.push_back(make_sphere({1.65f, 0.65f, -2.1f}, 0.65f, {0.85f, 0.88f, 0.92f}, MaterialType::Metal, scene.metal_roughness));

    // Small foreground matte ivory sphere
    scene.spheres.push_back(make_sphere({-0.35f, 0.32f, 1.95f}, 0.32f, {0.86f, 0.84f, 0.79f}, MaterialType::Diffuse));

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

    // Floor, ceiling, and bounding walls (radius 60 avoids float32 precision acne)
    scene.spheres.push_back(make_sphere({0.0f, -kWallR, 0.0f}, kWallR, {0.72f, 0.70f, 0.67f}, MaterialType::Diffuse));
    scene.spheres.push_back(make_sphere({0.0f, 4.6f + kWallR, 0.0f}, kWallR, {0.74f, 0.73f, 0.70f}, MaterialType::Diffuse));
    scene.spheres.push_back(make_sphere({-3.35f - kWallR, 2.3f, 0.0f}, kWallR, {0.76f, 0.16f, 0.14f}, MaterialType::Diffuse)); // Crimson left
    scene.spheres.push_back(make_sphere({3.35f + kWallR, 2.3f, 0.0f}, kWallR, {0.14f, 0.62f, 0.28f}, MaterialType::Diffuse));  // Emerald right
    scene.spheres.push_back(make_sphere({0.0f, 2.3f, -3.2f - kWallR}, kWallR, {0.74f, 0.73f, 0.70f}, MaterialType::Diffuse));  // Back wall

    // Warm overhead ceiling light sphere protruding slightly into the room
    scene.spheres.push_back(make_sphere({0.0f, 4.55f, -0.35f}, 1.05f, {1.0f, 0.90f, 0.74f}, MaterialType::Emissive, 0.0f, 1.0f, 9.0f));

    // Hero floating crystal glass sphere (center)
    scene.spheres.push_back(make_sphere({0.0f, 1.65f, 0.25f}, 0.92f, {0.98f, 0.99f, 1.0f}, MaterialType::Dielectric, 0.0f, 1.52f));

    // Polished chrome sphere (back-left)
    scene.spheres.push_back(make_sphere({-1.65f, 0.98f, -1.15f}, 0.98f, {0.90f, 0.92f, 0.95f}, MaterialType::Metal, scene.metal_roughness));

    // Brushed gold sphere (back-right)
    scene.spheres.push_back(make_sphere({1.62f, 0.80f, -0.95f}, 0.80f, {0.94f, 0.74f, 0.34f}, MaterialType::Metal, 0.10f));

    // Matte ivory accent sphere (front-left)
    scene.spheres.push_back(make_sphere({-1.15f, 0.40f, 1.15f}, 0.40f, {0.88f, 0.86f, 0.82f}, MaterialType::Diffuse));

    return scene;
}

static constexpr std::array<ScenePreset, 2> kScenePresets = {{
    {"showcase", "Studio Spheres",
     "Open sky hero study with brushed gold metal, dielectric glass, terracotta diffuse, and dual emissive accents.",
     &create_default_scene},
    {"cornell_orbs", "Prism Atrium",
     "Crimson and emerald enclosed atrium demonstrating diffuse color bleed, central glass refraction, and chrome/gold reflections.",
     &create_cornell_orbs_scene},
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
