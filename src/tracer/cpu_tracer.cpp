#include "tracer/tracer.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <span>
#include <thread>
#include <vector>

namespace rt {
namespace {

struct CpuHitInfo {
    bool is_tri = false;
    float t = 1e30f;
    Vec3 pos = {};
    Vec3 normal = {};
    Vec2 uv = {};
    bool front_face = true;
    int idx = -1; // sphere idx or material idx
};

[[nodiscard]] float hit_aabb_cpu_t(const Vec3& bmin, const Vec3& bmax,
                                   const Vec3& ro, const Vec3& inv_rd,
                                   float max_t) noexcept {
    const float t0x = (bmin.x - ro.x) * inv_rd.x;
    const float t1x = (bmax.x - ro.x) * inv_rd.x;
    const float t0y = (bmin.y - ro.y) * inv_rd.y;
    const float t1y = (bmax.y - ro.y) * inv_rd.y;
    const float t0z = (bmin.z - ro.z) * inv_rd.z;
    const float t1z = (bmax.z - ro.z) * inv_rd.z;

    const float enter = std::max({std::min(t0x, t1x), std::min(t0y, t1y), std::min(t0z, t1z), 0.001f});
    const float exit_t = std::min({std::max(t0x, t1x), std::max(t0y, t1y), std::max(t0z, t1z), max_t});
    return exit_t >= enter ? enter : 1e30f;
}

[[nodiscard]] Vec3 sample_atlas_linear(const Scene& scene, const Vec4& tex_rect, const Vec2& uv) noexcept {
    if (scene.atlas_width <= 0 || scene.atlas_height <= 0 || scene.atlas_rgba.empty()) {
        return {1.0f, 1.0f, 1.0f};
    }
    float wu = uv.x - std::floor(uv.x);
    float wv = uv.y - std::floor(uv.y);
    wv = 1.0f - wv; // PNG rows are top-down

    const float au = clampf(tex_rect.x + wu * tex_rect.z, 0.0f, 1.0f);
    const float av = clampf(tex_rect.y + wv * tex_rect.w, 0.0f, 1.0f);

    const float fx = au * static_cast<float>(scene.atlas_width - 1);
    const float fy = av * static_cast<float>(scene.atlas_height - 1);
    const int x0 = clampi(static_cast<int>(std::floor(fx)), 0, scene.atlas_width - 1);
    const int y0 = clampi(static_cast<int>(std::floor(fy)), 0, scene.atlas_height - 1);
    const int x1 = std::min(x0 + 1, scene.atlas_width - 1);
    const int y1 = std::min(y0 + 1, scene.atlas_height - 1);
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);

    auto fetch = [&](int x, int y) noexcept -> Vec3 {
        const size_t off = (static_cast<size_t>(y) * static_cast<size_t>(scene.atlas_width) + static_cast<size_t>(x)) * 4u;
        constexpr float kInv = 1.0f / 255.0f;
        return {
            std::pow(static_cast<float>(scene.atlas_rgba[off + 0u]) * kInv, 2.2f),
            std::pow(static_cast<float>(scene.atlas_rgba[off + 1u]) * kInv, 2.2f),
            std::pow(static_cast<float>(scene.atlas_rgba[off + 2u]) * kInv, 2.2f),
        };
    };

    const Vec3 c00 = fetch(x0, y0);
    const Vec3 c10 = fetch(x1, y0);
    const Vec3 c01 = fetch(x0, y1);
    const Vec3 c11 = fetch(x1, y1);
    return lerp(lerp(c00, c10, tx), lerp(c01, c11, tx), ty);
}

[[nodiscard]] std::optional<CpuHitInfo> intersect_scene_cpu(
    const Scene& scene, const Vec3& ro, const Vec3& rd) noexcept {
    std::optional<CpuHitInfo> closest;
    float best_t = 1e30f;

    for (size_t i = 0; i < scene.spheres.size(); ++i) {
        const Vec3 center = scene.spheres[i].center_radius.xyz();
        const float radius = scene.spheres[i].center_radius.w;
        const Vec3 oc = ro - center;
        const float b = dot(oc, rd);
        const float c = dot(oc, oc) - radius * radius;
        const float disc = b * b - c;
        if (disc > 0.0f) {
            const float sqrt_d = std::sqrt(disc);
            float t = -b - sqrt_d;
            if (t < 0.001f) t = -b + sqrt_d;
            if (t >= 0.001f && t < best_t) {
                best_t = t;
                const Vec3 pos = ro + rd * t;
                const Vec3 outward_n = (pos - center) / radius;
                const bool front = dot(rd, outward_n) < 0.0f;
                closest = CpuHitInfo{
                    .is_tri = false,
                    .t = t,
                    .pos = pos,
                    .normal = front ? outward_n : -outward_n,
                    .uv = {},
                    .front_face = front,
                    .idx = static_cast<int>(i),
                };
            }
        }
    }

    if (!scene.bvh_nodes.empty()) {
        const Vec3 inv_rd{
            std::fabs(rd.x) > 1e-8f ? (1.0f / rd.x) : (rd.x >= 0.0f ? 1e30f : -1e30f),
            std::fabs(rd.y) > 1e-8f ? (1.0f / rd.y) : (rd.y >= 0.0f ? 1e30f : -1e30f),
            std::fabs(rd.z) > 1e-8f ? (1.0f / rd.z) : (rd.z >= 0.0f ? 1e30f : -1e30f),
        };
        std::array<int, 64> stack{};
        int sp = 0;
        if (hit_aabb_cpu_t(scene.bvh_nodes[0].bmin_left.xyz(),
                           scene.bvh_nodes[0].bmax_count.xyz(),
                           ro, inv_rd, best_t) < 1e29f) {
            stack[static_cast<size_t>(sp++)] = 0;
        }

        while (sp > 0) {
            const int nidx = stack[static_cast<size_t>(--sp)];
            const GpuBvhNode& node = scene.bvh_nodes[static_cast<size_t>(nidx)];
            const int count = static_cast<int>(node.bmax_count.w + 0.5f);
            const int offset = static_cast<int>(node.bmin_left.w + 0.5f);
            if (count > 0) {
                for (int k = 0; k < count; ++k) {
                    const GpuTriangle& tri = scene.triangles[static_cast<size_t>(offset + k)];
                    const Vec3 v0 = tri.v0_u0.xyz();
                    const Vec3 e1 = tri.e1_v0.xyz();
                    const Vec3 e2 = tri.e2_u1.xyz();
                    const Vec3 pvec = cross(rd, e2);
                    const float det = dot(e1, pvec);
                    if (std::fabs(det) < 1e-7f) continue;
                    const float inv_det = 1.0f / det;
                    const Vec3 tvec = ro - v0;
                    const float u = dot(tvec, pvec) * inv_det;
                    if (u < 0.0f || u > 1.0f) continue;
                    const Vec3 qvec = cross(tvec, e1);
                    const float v = dot(rd, qvec) * inv_det;
                    if (v < 0.0f || u + v > 1.0f) continue;
                    const float t = dot(e2, qvec) * inv_det;
                    if (t >= 0.001f && t < best_t) {
                        best_t = t;
                        const float w = 1.0f - u - v;
                        const Vec3 out_n = normalize(tri.n0_v1.xyz() * w + tri.n1_u2.xyz() * u + tri.n2_v2.xyz() * v);
                        const bool front = dot(rd, out_n) < 0.0f;
                        const Vec2 uv0{tri.v0_u0.w, tri.e1_v0.w};
                        const Vec2 uv1{tri.e2_u1.w, tri.n0_v1.w};
                        const Vec2 uv2{tri.n1_u2.w, tri.n2_v2.w};
                        closest = CpuHitInfo{
                            .is_tri = true,
                            .t = t,
                            .pos = ro + rd * t,
                            .normal = front ? out_n : -out_n,
                            .uv = uv0 * w + uv1 * u + uv2 * v,
                            .front_face = front,
                            .idx = static_cast<int>(tri.mat_pad.x + 0.5f),
                        };
                    }
                }
            } else {
                const int li = offset;
                const int ri = offset + 1;
                const float tl = hit_aabb_cpu_t(scene.bvh_nodes[static_cast<size_t>(li)].bmin_left.xyz(),
                                                scene.bvh_nodes[static_cast<size_t>(li)].bmax_count.xyz(),
                                                ro, inv_rd, best_t);
                const float tr = hit_aabb_cpu_t(scene.bvh_nodes[static_cast<size_t>(ri)].bmin_left.xyz(),
                                                scene.bvh_nodes[static_cast<size_t>(ri)].bmax_count.xyz(),
                                                ro, inv_rd, best_t);
                if (tl < 1e29f && tr < 1e29f) {
                    if (sp + 2 <= 64) {
                        if (tl < tr) {
                            stack[static_cast<size_t>(sp++)] = ri;
                            stack[static_cast<size_t>(sp++)] = li;
                        } else {
                            stack[static_cast<size_t>(sp++)] = li;
                            stack[static_cast<size_t>(sp++)] = ri;
                        }
                    }
                } else if (tl < 1e29f) {
                    if (sp + 1 <= 64) stack[static_cast<size_t>(sp++)] = li;
                } else if (tr < 1e29f) {
                    if (sp + 1 <= 64) stack[static_cast<size_t>(sp++)] = ri;
                }
            }
        }
    }
    return closest;
}

[[nodiscard]] float schlick_cpu(float cosine, float ref_idx) noexcept {
    float r0 = (1.0f - ref_idx) / (1.0f + ref_idx);
    r0 = r0 * r0;
    return r0 + (1.0f - r0) * std::pow(1.0f - cosine, 5.0f);
}

[[nodiscard]] bool is_occluded_cpu(const Scene& scene, const Vec3& ro, const Vec3& rd) noexcept {
    for (size_t i = 0; i < scene.spheres.size(); ++i) {
        const Vec3 center = scene.spheres[i].center_radius.xyz();
        const float radius = scene.spheres[i].center_radius.w;
        const Vec3 oc = ro - center;
        const float b = dot(oc, rd);
        const float disc = b * b - (dot(oc, oc) - radius * radius);
        if (disc > 0.0f) {
            const float sd = std::sqrt(disc);
            float t = -b - sd;
            if (t < 0.001f) t = -b + sd;
            if (t >= 0.001f) return true;
        }
    }
    if (!scene.bvh_nodes.empty()) {
        const Vec3 inv_rd{
            std::fabs(rd.x) > 1e-8f ? (1.0f / rd.x) : (rd.x >= 0.0f ? 1e30f : -1e30f),
            std::fabs(rd.y) > 1e-8f ? (1.0f / rd.y) : (rd.y >= 0.0f ? 1e30f : -1e30f),
            std::fabs(rd.z) > 1e-8f ? (1.0f / rd.z) : (rd.z >= 0.0f ? 1e30f : -1e30f),
        };
        std::array<int, 64> stack{};
        int sp = 0;
        if (hit_aabb_cpu_t(scene.bvh_nodes[0].bmin_left.xyz(),
                           scene.bvh_nodes[0].bmax_count.xyz(),
                           ro, inv_rd, 1e30f) < 1e29f) {
            stack[static_cast<size_t>(sp++)] = 0;
        }
        while (sp > 0) {
            const int nidx = stack[static_cast<size_t>(--sp)];
            const GpuBvhNode& node = scene.bvh_nodes[static_cast<size_t>(nidx)];
            const int count = static_cast<int>(node.bmax_count.w + 0.5f);
            const int offset = static_cast<int>(node.bmin_left.w + 0.5f);
            if (count > 0) {
                for (int k = 0; k < count; ++k) {
                    const GpuTriangle& tri = scene.triangles[static_cast<size_t>(offset + k)];
                    const Vec3 v0 = tri.v0_u0.xyz();
                    const Vec3 e1 = tri.e1_v0.xyz();
                    const Vec3 e2 = tri.e2_u1.xyz();
                    const Vec3 pvec = cross(rd, e2);
                    const float det = dot(e1, pvec);
                    if (std::fabs(det) < 1e-7f) continue;
                    const float inv_det = 1.0f / det;
                    const Vec3 tvec = ro - v0;
                    const float u = dot(tvec, pvec) * inv_det;
                    if (u < 0.0f || u > 1.0f) continue;
                    const Vec3 qvec = cross(tvec, e1);
                    const float v = dot(rd, qvec) * inv_det;
                    if (v < 0.0f || u + v > 1.0f) continue;
                    const float t = dot(e2, qvec) * inv_det;
                    if (t >= 0.001f) return true;
                }
            } else {
                const int li = offset;
                const int ri = offset + 1;
                if (hit_aabb_cpu_t(scene.bvh_nodes[static_cast<size_t>(li)].bmin_left.xyz(),
                                   scene.bvh_nodes[static_cast<size_t>(li)].bmax_count.xyz(),
                                   ro, inv_rd, 1e30f) < 1e29f && sp + 1 <= 64) {
                    stack[static_cast<size_t>(sp++)] = li;
                }
                if (hit_aabb_cpu_t(scene.bvh_nodes[static_cast<size_t>(ri)].bmin_left.xyz(),
                                   scene.bvh_nodes[static_cast<size_t>(ri)].bmax_count.xyz(),
                                   ro, inv_rd, 1e30f) < 1e29f && sp + 1 <= 64) {
                    stack[static_cast<size_t>(sp++)] = ri;
                }
            }
        }
    }
    return false;
}

[[nodiscard]] Vec3 eval_sun_color_cpu(const Vec3& sun_dir) noexcept {
    const float warm = clampf((0.55f - sun_dir.y) / 0.35f, 0.0f, 1.0f);
    return lerp(Vec3(1.0f, 0.93f, 0.82f), Vec3(1.0f, 0.78f, 0.50f), warm);
}

[[nodiscard]] Vec3 sample_sky_cpu(const Vec3& rd,
                                  float sky_intensity,
                                  const Vec3& raw_sun_dir,
                                  float sun_direct,
                                  bool allow_sun_disc) noexcept {
    const Vec3 sun_dir = normalize(raw_sun_dir);
    const float warm = clampf((0.55f - sun_dir.y) / 0.35f, 0.0f, 1.0f);
    const float twilight = clampf((0.24f - sun_dir.y) / 0.18f, 0.0f, 1.0f);
    const float t_def = clampf(0.5f * (rd.y + 1.0f), 0.0f, 1.0f);
    const float t_warm = std::pow(clampf(rd.y * 3.2f, 0.0f, 1.0f), 0.65f);
    const float t = lerpf(t_def, t_warm, std::max(warm, twilight));
    Vec3 horizon = lerp(Vec3(0.82f, 0.88f, 0.96f), Vec3(0.92f, 0.72f, 0.52f), warm);
    horizon = lerp(horizon, Vec3(0.95f, 0.50f, 0.32f), twilight * 0.78f);
    Vec3 zenith = lerp(Vec3(0.22f, 0.42f, 0.78f), Vec3(0.10f, 0.28f, 0.68f), warm);
    zenith = lerp(zenith, Vec3(0.04f, 0.10f, 0.28f), twilight);
    const float sd = std::max(dot(rd, sun_dir), 0.0f);
    Vec3 sky = lerp(horizon, zenith, t) * sky_intensity;
    if (twilight > 0.0f) {
        const float band = std::exp(-std::fabs(rd.y) * 9.0f) * (0.28f + 0.72f * std::pow(sd, 3.0f));
        sky += Vec3(1.0f, 0.48f, 0.26f) * (band * twilight * 0.55f * sky_intensity);
    }
    const float sun = (allow_sun_disc || sun_direct <= 0.0f) ? (std::pow(sd, 128.0f) * 6.0f * sky_intensity) : 0.0f;
    const float halo = std::pow(sd, 16.0f) * 0.26f * warm * sky_intensity;
    const Vec3 sun_col = eval_sun_color_cpu(sun_dir);
    return sky + sun_col * (sun + halo);
}

[[nodiscard]] Vec3 trace_ray_cpu(const Scene& scene, Vec3 ro, Vec3 rd, int max_bounces, Rng& rng,
                                 std::optional<CpuHitInfo>* out_first_hit = nullptr) noexcept {
    Vec3 throughput(1.0f, 1.0f, 1.0f);
    Vec3 radiance(0.0f, 0.0f, 0.0f);
    bool allow_sun_disc = true;

    for (int bounce = 0; bounce < max_bounces; ++bounce) {
        const auto hit = intersect_scene_cpu(scene, ro, rd);
        if (bounce == 0 && out_first_hit) {
            *out_first_hit = hit;
        }
        if (!hit) {
            radiance += throughput * sample_sky_cpu(rd, scene.sky_intensity, scene.sun_dir,
                                                    scene.sun_direct, allow_sun_disc);
            break;
        }

        if (scene.haze_density > 0.0f) {
            const float trans = std::exp(-hit->t * scene.haze_density);
            const Vec3 sun_dir = normalize(scene.sun_dir);
            const float warm = clampf((0.55f - sun_dir.y) / 0.35f, 0.0f, 1.0f);
            const Vec3 fog_base = lerp(Vec3(0.54f, 0.66f, 0.82f), Vec3(0.68f, 0.64f, 0.66f), warm * 0.65f);
            const float sun_glow = std::pow(std::max(dot(rd, sun_dir), 0.0f), 10.0f) * (0.18f + 0.22f * warm);
            const Vec3 fog_col = (fog_base + Vec3(1.0f, 0.78f, 0.52f) * sun_glow) * scene.sky_intensity;
            radiance += throughput * (1.0f - trans) * fog_col;
            throughput *= trans;
        }

        Vec3 albedo{0.8f, 0.8f, 0.8f};
        MaterialType mat_type = MaterialType::Diffuse;
        float roughness = 0.05f;
        float ior = 1.5f;
        float emission = 0.0f;

        if (!hit->is_tri) {
            const GpuSphere& s = scene.spheres[static_cast<size_t>(hit->idx)];
            albedo = s.albedo_type.xyz();
            mat_type = static_cast<MaterialType>(static_cast<uint32_t>(s.albedo_type.w + 0.5f));
            roughness = s.params.x;
            ior = s.params.y;
            emission = s.params.z;
        } else if (hit->idx >= 0 && static_cast<size_t>(hit->idx) < scene.materials.size()) {
            const GpuMaterial& m = scene.materials[static_cast<size_t>(hit->idx)];
            albedo = m.albedo_type.xyz();
            mat_type = static_cast<MaterialType>(static_cast<uint32_t>(m.albedo_type.w + 0.5f));
            roughness = m.params.x;
            ior = m.params.y;
            emission = m.params.z;
            const int tflags = static_cast<int>(m.params.w + 0.5f);
            if ((tflags & 1) != 0) {
                albedo *= sample_atlas_linear(scene, m.tex_rect, hit->uv);
            }
            if ((tflags & 2) != 0) {
                radiance += throughput * sample_atlas_linear(scene, m.emissive_rect, hit->uv) * emission;
            }
        }

        switch (mat_type) {
            case MaterialType::Emissive:
                radiance += throughput * albedo * emission;
                bounce = max_bounces;
                break;

            case MaterialType::Diffuse: {
                if (scene.sun_direct > 0.0f) {
                    const Vec3 sdir = normalize(scene.sun_dir);
                    const Vec3 ldir = normalize(sdir + rng.random_unit_vector() * 0.012f);
                    const float ndotl = dot(hit->normal, ldir);
                    if (ndotl > 0.0f && !is_occluded_cpu(scene, hit->pos + hit->normal * 0.0025f, ldir)) {
                        radiance += throughput * albedo * (ndotl * 0.318309886f) *
                                    eval_sun_color_cpu(sdir) * scene.sun_direct;
                    }
                }
                Vec3 scatter = hit->normal + rng.random_unit_vector();
                if (length_sq(scatter) < 1e-6f) scatter = hit->normal;
                ro = hit->pos + hit->normal * 0.0015f;
                rd = normalize(scatter);
                throughput *= albedo;
                allow_sun_disc = false;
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
                if (refraction_ratio * sin_theta > 1.0f || schlick_cpu(cos_theta, refraction_ratio) > rng.next_float()) {
                    rd = normalize(reflect(rd, hit->normal));
                    ro = hit->pos + hit->normal * 0.0015f;
                } else {
                    rd = normalize(refract(rd, hit->normal, refraction_ratio));
                    ro = hit->pos - hit->normal * 0.0015f;
                }
                throughput *= albedo;
                break;
            }

            case MaterialType::Coat: {
                const float cos_theta = std::min(dot(-rd, hit->normal), 1.0f);
                const float f = schlick_cpu(cos_theta, 1.0f / std::max(ior, 1.01f));
                const float reflect_prob = clampf(f, 0.04f, 0.96f);
                if (rng.next_float() < reflect_prob) {
                    Vec3 reflected = reflect(rd, hit->normal) + rng.random_unit_vector() * roughness;
                    if (dot(reflected, hit->normal) <= 0.0f) reflected = reflect(rd, hit->normal);
                    ro = hit->pos + hit->normal * 0.0015f;
                    rd = normalize(reflected);
                    throughput *= lerp(Vec3(1.0f, 1.0f, 1.0f), albedo, 0.18f);
                } else {
                    if (scene.sun_direct > 0.0f) {
                        const Vec3 sdir = normalize(scene.sun_dir);
                        const Vec3 ldir = normalize(sdir + rng.random_unit_vector() * 0.012f);
                        const float ndotl = dot(hit->normal, ldir);
                        if (ndotl > 0.0f && !is_occluded_cpu(scene, hit->pos + hit->normal * 0.0025f, ldir)) {
                            radiance += throughput * albedo * (ndotl * 0.318309886f) *
                                        eval_sun_color_cpu(sdir) * scene.sun_direct;
                        }
                    }
                    Vec3 scatter = hit->normal + rng.random_unit_vector();
                    if (length_sq(scatter) < 1e-6f) scatter = hit->normal;
                    ro = hit->pos + hit->normal * 0.0015f;
                    rd = normalize(scatter);
                    throughput *= albedo;
                    allow_sun_disc = false;
                }
                break;
            }

            default:
                bounce = max_bounces;
                break;
        }
    }

    if (!is_finite_vec3(radiance)) radiance = Vec3(0.0f, 0.0f, 0.0f);
    radiance.x = std::min(radiance.x, 20.0f);
    radiance.y = std::min(radiance.y, 20.0f);
    radiance.z = std::min(radiance.z, 20.0f);
    return radiance;
}

void generate_primary_ray(const GpuCamera& cam, int px, int py, int w, int h,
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

} // namespace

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

[[nodiscard]] inline uint32_t rt_hash_u32(uint32_t x) noexcept {
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    x ^= x >> 16u;
    return x;
}

[[nodiscard]] inline uint32_t rt_init_rng(int px, int py, int sample_index) noexcept {
    return rt_hash_u32(static_cast<uint32_t>(px) * 1973u ^
                       static_cast<uint32_t>(py) * 9277u ^
                       static_cast<uint32_t>(sample_index + 1) * 26699u);
}

[[nodiscard]] inline Vec2 rt_subpixel_jitter(int px, int py, int sample_index) noexcept {
    const uint32_t h = rt_hash_u32(static_cast<uint32_t>(px) * 0x27d4eb2du ^
                                   static_cast<uint32_t>(py) * 0x165667b1u ^
                                   0x9e3779b9u);
    const float sx = static_cast<float>(h & 0xffffu) * (1.0f / 65536.0f);
    const float sy = static_cast<float>(h >> 16u) * (1.0f / 65536.0f);
    const float fs = static_cast<float>(sample_index);
    const float jx = sx + fs * 0.7548776662f;
    const float jy = sy + fs * 0.5698402910f;
    return {jx - std::floor(jx), jy - std::floor(jy)};
}

Vec3 cpu_trace_sample(const Scene& scene,
                      const GpuCamera& cam,
                      int px,
                      int py,
                      int width,
                      int height,
                      int sample_index,
                      int max_bounces) noexcept {
    Rng rng(rt_init_rng(px, py, sample_index));
    const Vec2 jitter = rt_subpixel_jitter(px, py, sample_index);
    Vec3 ro, rd;
    generate_primary_ray(cam, px, py, width, height, jitter.x, jitter.y, ro, rd);
    return trace_ray_cpu(scene, ro, rd, max_bounces, rng);
}

bool CpuTracer::trace_step(const Scene& scene, int max_bounces, int rows_per_step) {
    if (width_ <= 0 || height_ <= 0 || buffer_.empty()) return false;

    const float aspect = static_cast<float>(width_) / static_cast<float>(height_);
    const GpuCamera cam = scene.camera.compute_gpu_camera(aspect);

    const int end_row = std::min(next_row_ + std::max(rows_per_step, 1), height_);
    const int row_count = end_row - next_row_;
    const float w_accum = 1.0f / static_cast<float>(frame_index_ + 1);

    const auto trace_row = [&](int py) {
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
    };

    if (row_count >= 4 && width_ * row_count >= 1024) {
        unsigned int num_threads = std::thread::hardware_concurrency();
        if (num_threads == 0u) num_threads = 4u;
        num_threads = std::min(num_threads, static_cast<unsigned int>(row_count));

        if (num_threads > 1u) {
            std::atomic<int> cur_row{next_row_};
            const auto worker = [&]() {
                while (true) {
                    const int py = cur_row.fetch_add(1, std::memory_order_relaxed);
                    if (py >= end_row) break;
                    trace_row(py);
                }
            };
            std::vector<std::thread> workers;
            workers.reserve(num_threads - 1u);
            for (unsigned int i = 1u; i < num_threads; ++i) {
                workers.emplace_back(worker);
            }
            worker();
            for (auto& t : workers) t.join();
        } else {
            for (int py = next_row_; py < end_row; ++py) trace_row(py);
        }
    } else {
        for (int py = next_row_; py < end_row; ++py) trace_row(py);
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
        .is_triangle = first_hit ? first_hit->is_tri : false,
        .sphere_idx = first_hit ? first_hit->idx : -1,
        .dist = first_hit ? first_hit->t : 0.0f,
        .hit_pos = first_hit ? first_hit->pos : Vec3{},
        .normal = first_hit ? first_hit->normal : Vec3{},
        .color = color,
    };

    if (log_to_stderr) {
        if (res.hit) {
            std::fprintf(stderr,
                         "[Inspect] px=(%d,%d) HIT %s=%d dist=%.3f pos=(%.2f,%.2f,%.2f) "
                         "n=(%.2f,%.2f,%.2f) rgb=(%.2f,%.2f,%.2f)\n",
                         px, py, res.is_triangle ? "mat" : "sphere", res.sphere_idx,
                         static_cast<double>(res.dist),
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
