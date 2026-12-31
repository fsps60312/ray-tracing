#pragma once

#include "math/math.h"
#include <vector>

namespace rt {

enum MaterialType : int {
    MAT_DIFFUSE = 0,
    MAT_METAL = 1,
    MAT_EMISSIVE = 2,
    MAT_DIELECTRIC = 3
};

// Shared 1:1 between C++ CPU tracer and GLSL std430 SSBO (and future WGSL storage buffer).
struct alignas(16) GpuSphere {
    Vec4 center_radius; // xyz = center, w = radius
    Vec4 albedo_type;   // xyz = albedo color, w = float(MaterialType)
    Vec4 params;        // x = roughness, y = ior, z = emission_strength, w = unused
};
static_assert(sizeof(GpuSphere) == 48, "GpuSphere must be 48 bytes (std430 aligned)");

struct alignas(16) GpuCamera {
    Vec4 origin_fov;     // xyz = origin, w = vertical fov in degrees
    Vec4 forward_aspect; // xyz = forward (unit), w = aspect ratio (width/height)
    Vec4 right_pad;      // xyz = right (unit), w = 0
    Vec4 up_pad;         // xyz = up (unit), w = 0
};
static_assert(sizeof(GpuCamera) == 64, "GpuCamera must be 64 bytes (std430 aligned)");

struct OrbitCamera {
    Vec3 target = {0.0f, 0.85f, 0.0f};
    float yaw = 0.35f;      // radians
    float pitch = 0.22f;    // radians
    float distance = 6.2f;
    float fov_deg = 45.0f;

    void reset();
    void orbit(float dx, float dy);
    void pan(float dx, float dy);
    void zoom(float delta);
    void move_target(float forward_amt, float right_amt, float up_amt);
    Vec3 forward() const;
    Vec3 right() const;
    Vec3 up() const;
    Vec3 position() const;
    GpuCamera compute_gpu_camera(float aspect) const;
};

struct Scene {
    std::vector<GpuSphere> spheres;
    OrbitCamera camera;
    float sky_intensity = 1.0f;
    float metal_roughness = 0.08f;
    bool dirty = true;

    void sync_material_params();
};

Scene create_default_scene();

} // namespace rt
