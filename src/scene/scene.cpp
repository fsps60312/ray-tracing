#include "scene/scene.h"

namespace rt {

void OrbitCamera::reset() {
    target = {0.0f, 0.85f, 0.0f};
    yaw = 0.35f;
    pitch = 0.22f;
    distance = 6.2f;
    fov_deg = 45.0f;
}

void OrbitCamera::orbit(float dx, float dy) {
    constexpr float kSensitivity = 0.0065f;
    yaw -= dx * kSensitivity;
    pitch = clampf(pitch + dy * kSensitivity, -1.45f, 1.45f);
}

Vec3 OrbitCamera::forward() const {
    return normalize(target - position());
}

Vec3 OrbitCamera::right() const {
    Vec3 f = forward();
    Vec3 world_up(0.0f, 1.0f, 0.0f);
    return normalize(cross(f, world_up));
}

Vec3 OrbitCamera::up() const {
    return normalize(cross(right(), forward()));
}

Vec3 OrbitCamera::position() const {
    float cp = std::cos(pitch);
    Vec3 offset(
        std::sin(yaw) * cp * distance,
        std::sin(pitch) * distance,
        std::cos(yaw) * cp * distance
    );
    return target + offset;
}

void OrbitCamera::pan(float dx, float dy) {
    float scale = distance * 0.0018f;
    target += right() * (-dx * scale);
    target += up() * (dy * scale);
}

void OrbitCamera::zoom(float delta) {
    distance = clampf(distance * std::exp(-delta * 0.12f), 1.2f, 40.0f);
}

void OrbitCamera::move_target(float forward_amt, float right_amt, float up_amt) {
    Vec3 f = forward();
    Vec3 flat_f = normalize({f.x, 0.0f, f.z});
    Vec3 r = right();
    target += flat_f * forward_amt + r * right_amt + Vec3(0.0f, up_amt, 0.0f);
}

GpuCamera OrbitCamera::compute_gpu_camera(float aspect) const {
    GpuCamera cam;
    Vec3 pos = position();
    Vec3 f = forward();
    Vec3 r = right();
    Vec3 u = up();
    cam.origin_fov = Vec4(pos, fov_deg);
    cam.forward_aspect = Vec4(f, aspect);
    cam.right_pad = Vec4(r, 0.0f);
    cam.up_pad = Vec4(u, 0.0f);
    return cam;
}

void Scene::sync_material_params() {
    for (auto& s : spheres) {
        if (static_cast<int>(s.albedo_type.w + 0.5f) == MAT_METAL) {
            s.params.x = metal_roughness;
        }
    }
    dirty = true;
}

static GpuSphere make_sphere(const Vec3& center, float radius, const Vec3& albedo,
                             MaterialType type, float roughness = 0.0f,
                             float ior = 1.5f, float emission = 0.0f) {
    GpuSphere s;
    s.center_radius = Vec4(center, radius);
    s.albedo_type = Vec4(albedo, static_cast<float>(type));
    s.params = Vec4(roughness, ior, emission, 0.0f);
    return s;
}

Scene create_default_scene() {
    Scene scene;
    scene.camera.reset();
    scene.sky_intensity = 1.0f;
    scene.metal_roughness = 0.08f;
    scene.dirty = true;

    // Ground plane (large sphere)
    scene.spheres.push_back(make_sphere({0.0f, -100.0f, 0.0f}, 100.0f, {0.42f, 0.44f, 0.48f}, MAT_DIFFUSE));

    // Hero metallic sphere (center)
    scene.spheres.push_back(make_sphere({0.0f, 1.0f, 0.0f}, 1.0f, {0.88f, 0.78f, 0.58f}, MAT_METAL, scene.metal_roughness));

    // Glass / dielectric sphere (left-front)
    scene.spheres.push_back(make_sphere({-2.05f, 0.85f, 0.55f}, 0.85f, {0.97f, 0.99f, 1.0f}, MAT_DIELECTRIC, 0.0f, 1.5f));

    // Diffuse terracotta sphere (right-front)
    scene.spheres.push_back(make_sphere({2.1f, 0.8f, 0.3f}, 0.8f, {0.78f, 0.27f, 0.22f}, MAT_DIFFUSE));

    // Overhead emissive warm key light
    scene.spheres.push_back(make_sphere({-1.6f, 4.4f, 1.8f}, 1.1f, {1.0f, 0.88f, 0.72f}, MAT_EMISSIVE, 0.0f, 1.0f, 6.5f));

    // Small cool emissive accent orb
    scene.spheres.push_back(make_sphere({1.85f, 0.42f, 1.75f}, 0.42f, {0.45f, 0.82f, 1.0f}, MAT_EMISSIVE, 0.0f, 1.0f, 5.5f));

    // Background diffuse teal sphere
    scene.spheres.push_back(make_sphere({-1.0f, 0.55f, -2.3f}, 0.55f, {0.20f, 0.58f, 0.56f}, MAT_DIFFUSE));

    // Background mirror-like silver metal sphere
    scene.spheres.push_back(make_sphere({1.65f, 0.65f, -2.1f}, 0.65f, {0.85f, 0.88f, 0.92f}, MAT_METAL, scene.metal_roughness));

    // Small foreground matte ivory sphere
    scene.spheres.push_back(make_sphere({-0.35f, 0.32f, 1.95f}, 0.32f, {0.86f, 0.84f, 0.79f}, MAT_DIFFUSE));

    return scene;
}

} // namespace rt
