#include "tracer/tracer.h"

#include <algorithm>
#include <cstdio>

namespace rt {

struct CpuHitInfo {
    bool hit = false;
    float t = 1e30f;
    Vec3 pos = {};
    Vec3 normal = {};
    bool front_face = true;
    int idx = -1;
};

static CpuHitInfo intersect_scene_cpu(const std::vector<GpuSphere>& spheres, const Vec3& ro, const Vec3& rd) {
    CpuHitInfo rec;
    for (int i = 0; i < static_cast<int>(spheres.size()); ++i) {
        Vec3 center = spheres[i].center_radius.xyz();
        float radius = spheres[i].center_radius.w;
        Vec3 oc = ro - center;
        float b = dot(oc, rd);
        float c = dot(oc, oc) - radius * radius;
        float disc = b * b - c;
        if (disc > 0.0f) {
            float sqrt_d = std::sqrt(disc);
            float t = -b - sqrt_d;
            if (t < 0.001f) {
                t = -b + sqrt_d;
            }
            if (t >= 0.001f && t < rec.t) {
                rec.hit = true;
                rec.t = t;
                rec.idx = i;
                rec.pos = ro + rd * t;
                Vec3 outward_n = (rec.pos - center) / radius;
                rec.front_face = dot(rd, outward_n) < 0.0f;
                rec.normal = rec.front_face ? outward_n : -outward_n;
            }
        }
    }
    return rec;
}

static float schlick_cpu(float cosine, float ref_idx) {
    float r0 = (1.0f - ref_idx) / (1.0f + ref_idx);
    r0 = r0 * r0;
    return r0 + (1.0f - r0) * std::pow(1.0f - cosine, 5.0f);
}

static Vec3 sample_sky_cpu(const Vec3& rd, float sky_intensity) {
    float t = clampf(0.5f * (rd.y + 1.0f), 0.0f, 1.0f);
    Vec3 horizon(0.82f, 0.88f, 0.96f);
    Vec3 zenith(0.22f, 0.42f, 0.78f);
    Vec3 sky = lerp(horizon, zenith, t) * sky_intensity;
    Vec3 sun_dir = normalize({-0.45f, 0.65f, 0.55f});
    float sun = std::pow(std::max(dot(rd, sun_dir), 0.0f), 128.0f) * 6.0f * sky_intensity;
    return sky + Vec3(1.0f, 0.93f, 0.82f) * sun;
}

static Vec3 trace_ray_cpu(const Scene& scene, Vec3 ro, Vec3 rd, int max_bounces, Rng& rng,
                          CpuHitInfo* out_first_hit = nullptr) {
    Vec3 throughput(1.0f, 1.0f, 1.0f);
    Vec3 radiance(0.0f, 0.0f, 0.0f);

    for (int bounce = 0; bounce < max_bounces; ++bounce) {
        CpuHitInfo rec = intersect_scene_cpu(scene.spheres, ro, rd);
        if (bounce == 0 && out_first_hit) {
            *out_first_hit = rec;
        }
        if (!rec.hit) {
            radiance += throughput * sample_sky_cpu(rd, scene.sky_intensity);
            break;
        }

        const GpuSphere& s = scene.spheres[rec.idx];
        Vec3 albedo = s.albedo_type.xyz();
        int mat_type = static_cast<int>(s.albedo_type.w + 0.5f);
        float roughness = s.params.x;
        float ior = s.params.y;
        float emission = s.params.z;

        if (mat_type == MAT_EMISSIVE) {
            radiance += throughput * albedo * emission;
            break;
        } else if (mat_type == MAT_DIFFUSE) {
            Vec3 scatter = rec.normal + rng.random_unit_vector();
            if (length_sq(scatter) < 1e-6f) {
                scatter = rec.normal;
            }
            ro = rec.pos + rec.normal * 0.0015f;
            rd = normalize(scatter);
            throughput *= albedo;
        } else if (mat_type == MAT_METAL) {
            Vec3 reflected = reflect(rd, rec.normal) + rng.random_unit_vector() * roughness;
            if (dot(reflected, rec.normal) <= 0.0f) {
                break;
            }
            ro = rec.pos + rec.normal * 0.0015f;
            rd = normalize(reflected);
            throughput *= albedo;
        } else if (mat_type == MAT_DIELECTRIC) {
            float refraction_ratio = rec.front_face ? (1.0f / ior) : ior;
            float cos_theta = std::min(dot(-rd, rec.normal), 1.0f);
            float sin_theta = std::sqrt(std::max(0.0f, 1.0f - cos_theta * cos_theta));
            bool cannot_refract = refraction_ratio * sin_theta > 1.0f;

            Vec3 dir;
            if (cannot_refract || schlick_cpu(cos_theta, refraction_ratio) > rng.next_float()) {
                dir = reflect(rd, rec.normal);
                ro = rec.pos + rec.normal * 0.0015f;
            } else {
                dir = refract(rd, rec.normal, refraction_ratio);
                ro = rec.pos - rec.normal * 0.0015f;
            }
            rd = normalize(dir);
            throughput *= albedo;
        } else {
            break;
        }
    }

    if (!is_finite_vec3(radiance)) {
        radiance = Vec3(0.0f, 0.0f, 0.0f);
    }
    radiance.x = std::min(radiance.x, 20.0f);
    radiance.y = std::min(radiance.y, 20.0f);
    radiance.z = std::min(radiance.z, 20.0f);
    return radiance;
}

static void generate_primary_ray(const GpuCamera& cam, int px, int py, int w, int h,
                                 float jx, float jy, Vec3& out_ro, Vec3& out_rd) {
    float u = (static_cast<float>(px) + jx) / static_cast<float>(w);
    float v = (static_cast<float>(py) + jy) / static_cast<float>(h);
    float ndc_x = u * 2.0f - 1.0f;
    float ndc_y = v * 2.0f - 1.0f;

    float fov_rad = deg_to_rad(cam.origin_fov.w);
    float half_h = std::tan(fov_rad * 0.5f);
    float half_w = half_h * cam.forward_aspect.w;

    out_ro = cam.origin_fov.xyz();
    out_rd = normalize(
        cam.forward_aspect.xyz() +
        cam.right_pad.xyz() * (ndc_x * half_w) +
        cam.up_pad.xyz() * (ndc_y * half_h)
    );
}

void CpuTracer::resize(int width, int height) {
    if (width <= 0 || height <= 0) return;
    if (width == width_ && height == height_) return;
    width_ = width;
    height_ = height;
    buffer_.assign(static_cast<size_t>(width_) * static_cast<size_t>(height_) * 4u, 0.0f);
    frame_index_ = 0;
    next_row_ = 0;
}

void CpuTracer::reset_accumulation() {
    frame_index_ = 0;
    next_row_ = 0;
    std::fill(buffer_.begin(), buffer_.end(), 0.0f);
}

bool CpuTracer::trace_step(const Scene& scene, int max_bounces, int rows_per_step) {
    if (width_ <= 0 || height_ <= 0 || buffer_.empty()) return false;

    float aspect = static_cast<float>(width_) / static_cast<float>(height_);
    GpuCamera cam = scene.camera.compute_gpu_camera(aspect);

    int end_row = std::min(next_row_ + std::max(rows_per_step, 1), height_);
    float w_accum = 1.0f / static_cast<float>(frame_index_ + 1);

    for (int py = next_row_; py < end_row; ++py) {
        for (int px = 0; px < width_; ++px) {
            uint32_t seed = static_cast<uint32_t>(px) * 1973u +
                            static_cast<uint32_t>(py) * 9277u +
                            static_cast<uint32_t>(frame_index_ + 1) * 26699u;
            Rng rng(seed);
            rng.next_u32();

            float jx = rng.next_float();
            float jy = rng.next_float();
            Vec3 ro, rd;
            generate_primary_ray(cam, px, py, width_, height_, jx, jy, ro, rd);

            Vec3 sample_color = trace_ray_cpu(scene, ro, rd, max_bounces, rng);
            size_t idx = (static_cast<size_t>(py) * static_cast<size_t>(width_) + static_cast<size_t>(px)) * 4u;

            if (frame_index_ == 0) {
                buffer_[idx + 0] = sample_color.x;
                buffer_[idx + 1] = sample_color.y;
                buffer_[idx + 2] = sample_color.z;
                buffer_[idx + 3] = 1.0f;
            } else {
                buffer_[idx + 0] = lerpf(buffer_[idx + 0], sample_color.x, w_accum);
                buffer_[idx + 1] = lerpf(buffer_[idx + 1], sample_color.y, w_accum);
                buffer_[idx + 2] = lerpf(buffer_[idx + 2], sample_color.z, w_accum);
                buffer_[idx + 3] = 1.0f;
            }
        }
    }

    next_row_ = end_row;
    if (next_row_ >= height_) {
        next_row_ = 0;
        ++frame_index_;
        return true;
    }
    return false;
}

void CpuTracer::trace_full_frame(const Scene& scene, int max_bounces) {
    next_row_ = 0;
    trace_step(scene, max_bounces, height_);
}

PixelInspectResult CpuTracer::inspect_pixel(const Scene& scene, int px, int py,
                                            int max_bounces, bool log_to_stderr) const {
    PixelInspectResult res;
    if (width_ <= 0 || height_ <= 0) return res;

    px = clampi(px, 0, width_ - 1);
    py = clampi(py, 0, height_ - 1);

    float aspect = static_cast<float>(width_) / static_cast<float>(height_);
    GpuCamera cam = scene.camera.compute_gpu_camera(aspect);

    Vec3 ro, rd;
    generate_primary_ray(cam, px, py, width_, height_, 0.5f, 0.5f, ro, rd);

    uint32_t seed = static_cast<uint32_t>(px) * 1973u + static_cast<uint32_t>(py) * 9277u + 26699u;
    Rng rng(seed);
    rng.next_u32();

    CpuHitInfo first_hit;
    Vec3 color = trace_ray_cpu(scene, ro, rd, max_bounces, rng, &first_hit);

    res.valid = true;
    res.px = px;
    res.py = py;
    res.hit = first_hit.hit;
    res.sphere_idx = first_hit.idx;
    res.dist = first_hit.hit ? first_hit.t : 0.0f;
    res.hit_pos = first_hit.pos;
    res.normal = first_hit.normal;
    res.color = color;

    if (log_to_stderr) {
        if (res.hit) {
            std::fprintf(stderr,
                         "[Inspect] px=(%d,%d) HIT sphere=%d dist=%.3f pos=(%.2f,%.2f,%.2f) "
                         "n=(%.2f,%.2f,%.2f) rgb=(%.2f,%.2f,%.2f)\n",
                         px, py, res.sphere_idx, res.dist,
                         res.hit_pos.x, res.hit_pos.y, res.hit_pos.z,
                         res.normal.x, res.normal.y, res.normal.z,
                         res.color.x, res.color.y, res.color.z);
        } else {
            std::fprintf(stderr, "[Inspect] px=(%d,%d) SKY rgb=(%.2f,%.2f,%.2f)\n",
                         px, py, res.color.x, res.color.y, res.color.z);
        }
    }
    return res;
}

} // namespace rt
