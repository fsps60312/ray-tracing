#include "tracer/tracer.h"
#include "gfx/gfx.h"

#include <cstdio>

namespace rt {

static const char* kRayTraceComputeSrc = R"(#version 430 core
layout(local_size_x = 8, local_size_y = 8) in;

struct GpuSphere {
    vec4 center_radius; // xyz = center, w = radius
    vec4 albedo_type;   // xyz = albedo, w = material type
    vec4 params;        // x = roughness, y = ior, z = emission_strength, w = unused
};

layout(rgba32f, binding = 0) uniform image2D u_accum;
layout(std430, binding = 1) readonly buffer SphereBuffer {
    GpuSphere u_spheres[];
};

uniform int u_sphere_count;
uniform int u_frame_index;
uniform int u_max_bounces;
uniform float u_sky_intensity;

uniform vec4 u_cam_origin_fov;
uniform vec4 u_cam_forward_aspect;
uniform vec4 u_cam_right;
uniform vec4 u_cam_up;

const float PI = 3.14159265359;
const float TWO_PI = 6.28318530718;
const int MAT_DIFFUSE = 0;
const int MAT_METAL = 1;
const int MAT_EMISSIVE = 2;
const int MAT_DIELECTRIC = 3;

uint pcg_next(inout uint state) {
    state = state * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float rand01(inout uint state) {
    return float(pcg_next(state)) * (1.0 / 4294967296.0);
}

vec3 random_unit_vector(inout uint state) {
    float z = rand01(state) * 2.0 - 1.0;
    float a = rand01(state) * TWO_PI;
    float r = sqrt(max(0.0, 1.0 - z * z));
    return vec3(r * cos(a), r * sin(a), z);
}

struct HitInfo {
    bool hit;
    float t;
    vec3 pos;
    vec3 normal;
    bool front_face;
    int idx;
};

HitInfo intersect_scene(vec3 ro, vec3 rd) {
    HitInfo rec;
    rec.hit = false;
    rec.t = 1e30;
    rec.idx = -1;

    for (int i = 0; i < u_sphere_count; ++i) {
        vec3 center = u_spheres[i].center_radius.xyz;
        float radius = u_spheres[i].center_radius.w;
        vec3 oc = ro - center;
        float b = dot(oc, rd);
        float c = dot(oc, oc) - radius * radius;
        float disc = b * b - c;
        if (disc > 0.0) {
            float sqrt_d = sqrt(disc);
            float t = -b - sqrt_d;
            if (t < 0.001) {
                t = -b + sqrt_d;
            }
            if (t >= 0.001 && t < rec.t) {
                rec.hit = true;
                rec.t = t;
                rec.idx = i;
                rec.pos = ro + rd * t;
                vec3 outward_n = (rec.pos - center) / radius;
                rec.front_face = dot(rd, outward_n) < 0.0;
                rec.normal = rec.front_face ? outward_n : -outward_n;
            }
        }
    }
    return rec;
}

float schlick(float cosine, float ref_idx) {
    float r0 = (1.0 - ref_idx) / (1.0 + ref_idx);
    r0 = r0 * r0;
    return r0 + (1.0 - r0) * pow(1.0 - cosine, 5.0);
}

vec3 sample_sky(vec3 rd) {
    float t = 0.5 * (rd.y + 1.0);
    vec3 horizon = vec3(0.82, 0.88, 0.96);
    vec3 zenith = vec3(0.22, 0.42, 0.78);
    vec3 sky = mix(horizon, zenith, clamp(t, 0.0, 1.0)) * u_sky_intensity;
    // Soft sun disk for crisp reflections
    vec3 sun_dir = normalize(vec3(-0.45, 0.65, 0.55));
    float sun = pow(max(dot(rd, sun_dir), 0.0), 128.0) * 6.0 * u_sky_intensity;
    return sky + vec3(1.0, 0.93, 0.82) * sun;
}

vec3 trace_ray(vec3 ro, vec3 rd, inout uint rng) {
    vec3 throughput = vec3(1.0);
    vec3 radiance = vec3(0.0);

    for (int bounce = 0; bounce < u_max_bounces; ++bounce) {
        HitInfo rec = intersect_scene(ro, rd);
        if (!rec.hit) {
            radiance += throughput * sample_sky(rd);
            break;
        }

        GpuSphere s = u_spheres[rec.idx];
        vec3 albedo = s.albedo_type.xyz;
        int mat_type = int(s.albedo_type.w + 0.5);
        float roughness = s.params.x;
        float ior = s.params.y;
        float emission = s.params.z;

        if (mat_type == MAT_EMISSIVE) {
            radiance += throughput * albedo * emission;
            break;
        } else if (mat_type == MAT_DIFFUSE) {
            vec3 scatter = rec.normal + random_unit_vector(rng);
            if (dot(scatter, scatter) < 1e-6) {
                scatter = rec.normal;
            }
            ro = rec.pos + rec.normal * 0.0015;
            rd = normalize(scatter);
            throughput *= albedo;
        } else if (mat_type == MAT_METAL) {
            vec3 reflected = reflect(rd, rec.normal) + random_unit_vector(rng) * roughness;
            if (dot(reflected, rec.normal) <= 0.0) {
                break;
            }
            ro = rec.pos + rec.normal * 0.0015;
            rd = normalize(reflected);
            throughput *= albedo;
        } else if (mat_type == MAT_DIELECTRIC) {
            float refraction_ratio = rec.front_face ? (1.0 / ior) : ior;
            float cos_theta = min(dot(-rd, rec.normal), 1.0);
            float sin_theta = sqrt(max(0.0, 1.0 - cos_theta * cos_theta));
            bool cannot_refract = refraction_ratio * sin_theta > 1.0;

            vec3 dir;
            if (cannot_refract || schlick(cos_theta, refraction_ratio) > rand01(rng)) {
                dir = reflect(rd, rec.normal);
                ro = rec.pos + rec.normal * 0.0015;
            } else {
                dir = refract(rd, rec.normal, refraction_ratio);
                ro = rec.pos - rec.normal * 0.0015;
            }
            rd = normalize(dir);
            throughput *= albedo;
        } else {
            break;
        }
    }

    return radiance;
}

void main() {
    ivec2 px = ivec2(gl_GlobalInvocationID.xy);
    ivec2 size = imageSize(u_accum);
    if (px.x >= size.x || px.y >= size.y) {
        return;
    }

    uint rng = uint(px.x) * 1973u + uint(px.y) * 9277u + uint(u_frame_index + 1) * 26699u;
    pcg_next(rng);

    float jx = rand01(rng);
    float jy = rand01(rng);
    vec2 uv = (vec2(px) + vec2(jx, jy)) / vec2(size);
    vec2 ndc = uv * 2.0 - 1.0;

    float fov_rad = radians(u_cam_origin_fov.w);
    float half_h = tan(fov_rad * 0.5);
    float half_w = half_h * u_cam_forward_aspect.w;

    vec3 ro = u_cam_origin_fov.xyz;
    vec3 rd = normalize(
        u_cam_forward_aspect.xyz +
        u_cam_right.xyz * (ndc.x * half_w) +
        u_cam_up.xyz * (ndc.y * half_h)
    );

    vec3 sample_color = trace_ray(ro, rd, rng);

    // Clamp extreme fireflies and guard NaN/Inf
    if (any(isnan(sample_color)) || any(isinf(sample_color))) {
        sample_color = vec3(0.0);
    }
    sample_color = min(sample_color, vec3(20.0));

    vec3 accum = sample_color;
    if (u_frame_index > 0) {
        vec3 prev = imageLoad(u_accum, px).rgb;
        float w = 1.0 / float(u_frame_index + 1);
        accum = mix(prev, sample_color, w);
    }
    imageStore(u_accum, px, vec4(accum, 1.0));
}
)";

bool GpuTracer::init(int width, int height) {
    compute_prog_ = gfx_create_compute_program(kRayTraceComputeSrc);
    if (!compute_prog_) {
        std::fprintf(stderr, "[GpuTracer] Failed to compile compute shader.\n");
        return false;
    }
    width_ = width > 0 ? width : 1;
    height_ = height > 0 ? height : 1;
    accum_tex_ = gfx_create_texture_rgba32f(width_, height_);
    frame_index_ = 0;
    return true;
}

void GpuTracer::shutdown() {
    if (accum_tex_) {
        gfx_destroy_texture(accum_tex_);
        accum_tex_ = 0;
    }
    if (sphere_ssbo_) {
        gfx_destroy_buffer(sphere_ssbo_);
        sphere_ssbo_ = 0;
    }
    if (compute_prog_) {
        gfx_destroy_program(compute_prog_);
        compute_prog_ = 0;
    }
}

void GpuTracer::resize(int width, int height) {
    if (width <= 0 || height <= 0) return;
    if (width == width_ && height == height_) return;
    width_ = width;
    height_ = height;
    if (accum_tex_) {
        gfx_destroy_texture(accum_tex_);
    }
    accum_tex_ = gfx_create_texture_rgba32f(width_, height_);
    frame_index_ = 0;
}

void GpuTracer::reset_accumulation() {
    frame_index_ = 0;
}

void GpuTracer::render_frame(Scene& scene, int max_bounces) {
    if (!compute_prog_ || !accum_tex_ || width_ <= 0 || height_ <= 0) return;

    if (!sphere_ssbo_) {
        sphere_ssbo_ = gfx_create_ssbo(scene.spheres.data(),
                                       scene.spheres.size() * sizeof(GpuSphere));
        scene.dirty = false;
    } else if (scene.dirty) {
        gfx_update_ssbo(sphere_ssbo_, scene.spheres.data(),
                        scene.spheres.size() * sizeof(GpuSphere));
        scene.dirty = false;
        frame_index_ = 0;
    }

    float aspect = static_cast<float>(width_) / static_cast<float>(height_);
    GpuCamera cam = scene.camera.compute_gpu_camera(aspect);

    gfx_dispatch_compute(
        compute_prog_,
        accum_tex_,
        sphere_ssbo_,
        static_cast<int>(scene.spheres.size()),
        cam,
        width_,
        height_,
        frame_index_,
        max_bounces,
        scene.sky_intensity);

    ++frame_index_;
}

} // namespace rt
