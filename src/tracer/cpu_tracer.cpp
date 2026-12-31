#include "tracer/tracer.h"

#include <algorithm>
#include <cstdio>
#include <span>

namespace rt {

struct CpuHitInfo {
    float t = 1e30f;
    Vec3 pos = {};
    Vec3 normal = {};
    bool front_face = true;
    int idx = -1;
};

[[nodiscard]] static std::optional<CpuHitInfo> intersect_scene_cpu(
    std::span<const GpuSphere> spheres, const Vec3& ro, const Vec3& rd) noexcept {
    std::optional<CpuHitInfo> closest;
    float best_t = 1e30f;

    for (size_t i = 0; i < spheres.size(); ++i) {
        const Vec3 center = spheres[i].center_radius.xyz();
        const float radius = spheres[i].center_radius.w;
        const Vec3 oc = ro - center;
        const float b = dot(oc, rd);
        const float c = dot(oc, oc) - radius * radius;
        const float disc = b * b - c;
        if (disc > 0.0f) {
            const float sqrt_d = std::sqrt(disc);
            float t = -b - sqrt_d;
            if (t < 0.001f) {
                t = -b + sqrt_d;
            }
            if (t >= 0.001f && t < best_t) {
                best_t = t;
                const Vec3 pos = ro + rd * t;
                const Vec3 outward_n = (pos - center) / radius;
                const bool front = dot(rd, outward_n) < 0.0f;
                closest = CpuHitInfo{
                    .t = t,
                    .pos = pos,
                    .normal = front ? outward_n : -outward_n,
                    .front_face = front,
                    .idx = static_cast<int>(i),
                };
            }
        }
    }
    return closest;
}

[[nodiscard]] static float schlick_cpu(float cosine, float ref_idx) noexcept {
    float r0 = (1.0f - ref_idx) / (1.0f + ref_idx);
    r0 = r0 * r0;
    return r0 + (1.0f - r0) * std::pow(1.0f - cosine, 5.0f);
}

[[nodiscard]] static Vec3 sample_sky_cpu(const Vec3& rd, float sky_intensity) noexcept {
    const float t = clampf(0.5f * (rd.y + 1.0f), 0.0f, 1.0f);
    constexpr Vec3 horizon(0.82f, 0.88f, 0.96f);
    constexpr Vec3 zenith(0.22f, 0.42f, 0.78f);
    const Vec3 sky = lerp(horizon, zenith, t) * sky_intensity;
    const Vec3 sun_dir = normalize({-0.45f, 0.65f, 0.55f});
    const float sun = std::pow(std::max(dot(rd, sun_dir), 0.0f), 128.0f) * 6.0f * sky_intensity;
    return sky + Vec3(1.0f, 0.93f, 0.82f) * sun;
}

[[nodiscard]] static Vec3 trace_ray_cpu(const Scene& scene, Vec3 ro, Vec3 rd, int max_bounces, Rng& rng,
                                        std::optional<CpuHitInfo>* out_first_hit = nullptr) noexcept {
    Vec3 throughput(1.0f, 1.0f, 1.0f);
    Vec3 radiance(0.0f, 0.0f, 0.0f);

    for (int bounce = 0; bounce < max_bounces; ++bounce) {
        const auto hit = intersect_scene_cpu(scene.spheres, ro, rd);
        if (bounce == 0 && out_first_hit) {
            *out_first_hit = hit;
        }
        if (!hit) {
            radiance += throughput * sample_sky_cpu(rd, scene.sky_intensity);
            break;
        }

        const GpuSphere& s = scene.spheres[static_cast<size_t>(hit->idx)];
        const Vec3 albedo = s.albedo_type.xyz();
        const auto mat_type = static_cast<MaterialType>(static_cast<uint32_t>(s.albedo_type.w + 0.5f));
        const float roughness = s.params.x;
        const float ior = s.params.y;
        const float emission = s.params.z;

        switch (mat_type) {
            case MaterialType::Emissive:
                radiance += throughput * albedo * emission;
                bounce = max_bounces; // terminate ray
                break;

            case MaterialType::Diffuse: {
                Vec3 scatter = hit->normal + rng.random_unit_vector();
                if (length_sq(scatter) < 1e-6f) {
                    scatter = hit->normal;
                }
                ro = hit->pos + hit->normal * 0.0015f;
                rd = normalize(scatter);
                throughput *= albedo;
                break;
            }

            case MaterialType::Metal: {
                const Vec3 reflected = reflect(rd, hit->normal) + rng.random_unit_vector() * roughness;
                if (dot(reflected, hit->normal) <= 0.0f) {
                    bounce = max_bounces;
                    break;
                }
                ro = hit->pos + hit->normal * 0.0015f;
                rd = normalize(reflected);
                throughput *= albedo;
                break;
            }

            case MaterialType::Dielectric: {
                const float refraction_ratio = hit->front_face ? (1.0f / ior) : ior;
                const float cos_theta = std::min(dot(-rd, hit->normal), 1.0f);
                const float sin_theta = std::sqrt(std::max(0.0f, 1.0f - cos_theta * cos_theta));
                const bool cannot_refract = refraction_ratio * sin_theta > 1.0f;

                Vec3 dir;
                if (cannot_refract || schlick_cpu(cos_theta, refraction_ratio) > rng.next_float()) {
                    dir = reflect(rd, hit->normal);
                    ro = hit->pos + hit->normal * 0.0015f;
                } else {
                    dir = refract(rd, hit->normal, refraction_ratio);
                    ro = hit->pos - hit->normal * 0.0015f;
                }
                rd = normalize(dir);
                throughput *= albedo;
                break;
            }

            default:
                bounce = max_bounces;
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
                                 float jx, float jy, Vec3& out_ro, Vec3& out_rd) noexcept {
    const float u = (static_cast<float>(px) + jx) / static_cast<float>(w);
    const float v = (static_cast<float>(py) + jy) / static_cast<float>(h);
    const float ndc_x = u * 2.0f - 1.0f;
    const float ndc_y = v * 2.0f - 1.0f;

    const float fov_rad = deg_to_rad(cam.origin_fov.w);
    const float half_h = std::tan(fov_rad * 0.5f);
    const float half_w = half_h * cam.forward_aspect.w;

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

void CpuTracer::reset_accumulation() noexcept {
    frame_index_ = 0;
    next_row_ = 0;
    std::ranges::fill(buffer_, 0.0f);
}

Vec3 cpu_trace_sample(const Scene& scene,
                      const GpuCamera& cam,
                      int px,
                      int py,
                      int width,
                      int height,
                      int sample_index,
                      int max_bounces) noexcept {
    const uint32_t seed = static_cast<uint32_t>(px) * 1973u +
                          static_cast<uint32_t>(py) * 9277u +
                          static_cast<uint32_t>(sample_index + 1) * 26699u;
    Rng rng(seed);
    (void)rng.next_u32();

    const float jx = rng.next_float();
    const float jy = rng.next_float();
    Vec3 ro, rd;
    generate_primary_ray(cam, px, py, width, height, jx, jy, ro, rd);
    return trace_ray_cpu(scene, ro, rd, max_bounces, rng);
}

bool CpuTracer::trace_step(const Scene& scene, int max_bounces, int rows_per_step) {
    if (width_ <= 0 || height_ <= 0 || buffer_.empty()) return false;

    const float aspect = static_cast<float>(width_) / static_cast<float>(height_);
    const GpuCamera cam = scene.camera.compute_gpu_camera(aspect);

    const int end_row = std::min(next_row_ + std::max(rows_per_step, 1), height_);
    const float w_accum = 1.0f / static_cast<float>(frame_index_ + 1);

    for (int py = next_row_; py < end_row; ++py) {
        for (int px = 0; px < width_; ++px) {
            const Vec3 sample_color = cpu_trace_sample(
                scene, cam, px, py, width_, height_, frame_index_, max_bounces);
            const size_t idx = (static_cast<size_t>(py) * static_cast<size_t>(width_) + static_cast<size_t>(px)) * 4u;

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

std::optional<PixelInspectResult> CpuTracer::inspect_pixel(
    const Scene& scene, int px, int py, int max_bounces, bool log_to_stderr) const {
    if (width_ <= 0 || height_ <= 0) return std::nullopt;

    px = clampi(px, 0, width_ - 1);
    py = clampi(py, 0, height_ - 1);

    const float aspect = static_cast<float>(width_) / static_cast<float>(height_);
    const GpuCamera cam = scene.camera.compute_gpu_camera(aspect);

    Vec3 ro, rd;
    generate_primary_ray(cam, px, py, width_, height_, 0.5f, 0.5f, ro, rd);

    const uint32_t seed = static_cast<uint32_t>(px) * 1973u + static_cast<uint32_t>(py) * 9277u + 26699u;
    Rng rng(seed);
    (void)rng.next_u32();

    std::optional<CpuHitInfo> first_hit;
    const Vec3 color = trace_ray_cpu(scene, ro, rd, max_bounces, rng, &first_hit);

    PixelInspectResult res{
        .px = px,
        .py = py,
        .hit = first_hit.has_value(),
        .sphere_idx = first_hit ? first_hit->idx : -1,
        .dist = first_hit ? first_hit->t : 0.0f,
        .hit_pos = first_hit ? first_hit->pos : Vec3{},
        .normal = first_hit ? first_hit->normal : Vec3{},
        .color = color,
    };

    if (log_to_stderr) {
        if (res.hit) {
            std::fprintf(stderr,
                         "[Inspect] px=(%d,%d) HIT sphere=%d dist=%.3f pos=(%.2f,%.2f,%.2f) "
                         "n=(%.2f,%.2f,%.2f) rgb=(%.2f,%.2f,%.2f)\n",
                         px, py, res.sphere_idx, static_cast<double>(res.dist),
                         static_cast<double>(res.hit_pos.x),
                         static_cast<double>(res.hit_pos.y),
                         static_cast<double>(res.hit_pos.z),
                         static_cast<double>(res.normal.x),
                         static_cast<double>(res.normal.y),
                         static_cast<double>(res.normal.z),
                         static_cast<double>(res.color.x),
                         static_cast<double>(res.color.y),
                         static_cast<double>(res.color.z));
        } else {
            std::fprintf(stderr, "[Inspect] px=(%d,%d) SKY rgb=(%.2f,%.2f,%.2f)\n",
                         px, py,
                         static_cast<double>(res.color.x),
                         static_cast<double>(res.color.y),
                         static_cast<double>(res.color.z));
        }
    }
    return res;
}

} // namespace rt
