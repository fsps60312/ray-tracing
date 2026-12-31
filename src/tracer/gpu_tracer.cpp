#include "tracer/tracer.h"
#include "gfx/gfx.h"

#include <cstdio>
#include <span>
#include <string_view>

namespace rt {

static constexpr std::string_view kRayTraceComputeSrc = R"(#version 430 core
layout(local_size_x = 8, local_size_y = 8) in;

struct GpuSphere {
    vec4 center_radius;
    vec4 albedo_type;
    vec4 params;
};
struct GpuTriangle {
    vec4 v0_u0;
    vec4 e1_v0;
    vec4 e2_u1;
    vec4 n0_v1;
    vec4 n1_u2;
    vec4 n2_v2;
    vec4 mat_pad;
};
struct GpuBvhNode {
    vec4 bmin_left;
    vec4 bmax_count;
};
struct GpuMaterial {
    vec4 albedo_type;
    vec4 params;
    vec4 tex_rect;
};

layout(rgba32f, binding = 0) uniform image2D u_accum;
layout(std430, binding = 1) readonly buffer SphereBuffer { GpuSphere u_spheres[]; };
layout(std430, binding = 2) readonly buffer TriangleBuffer { GpuTriangle u_tris[]; };
layout(std430, binding = 3) readonly buffer BvhBuffer { GpuBvhNode u_bvh[]; };
layout(std430, binding = 4) readonly buffer MaterialBuffer { GpuMaterial u_mats[]; };

uniform sampler2D u_tex_atlas;
uniform int u_sphere_count;
uniform int u_bvh_node_count;
uniform int u_material_count;
uniform int u_frame_index;
uniform int u_max_bounces;
uniform float u_sky_intensity;

uniform vec4 u_cam_origin_fov;
uniform vec4 u_cam_forward_aspect;
uniform vec4 u_cam_right;
uniform vec4 u_cam_up;

const float TWO_PI = 6.28318530718;

uint pcg_next(inout uint state) {
    state = state * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}
float rand01(inout uint state) { return float(pcg_next(state)) * (1.0 / 4294967296.0); }
vec3 random_unit_vector(inout uint state) {
    float z = rand01(state) * 2.0 - 1.0;
    float a = rand01(state) * TWO_PI;
    float r = sqrt(max(0.0, 1.0 - z * z));
    return vec3(r * cos(a), r * sin(a), z);
}
float schlick(float cosine, float ref_idx) {
    float r0 = (1.0 - ref_idx) / (1.0 + ref_idx);
    r0 = r0 * r0;
    return r0 + (1.0 - r0) * pow(1.0 - cosine, 5.0);
}
vec3 sample_sky(vec3 rd) {
    float t = clamp(0.5 * (rd.y + 1.0), 0.0, 1.0);
    vec3 sky = mix(vec3(0.82, 0.88, 0.96), vec3(0.22, 0.42, 0.78), t) * u_sky_intensity;
    vec3 sun_dir = normalize(vec3(-0.45, 0.65, 0.55));
    float sun = pow(max(dot(rd, sun_dir), 0.0), 128.0) * 6.0 * u_sky_intensity;
    return sky + vec3(1.0, 0.93, 0.82) * sun;
}

bool hit_aabb(vec3 bmin, vec3 bmax, vec3 ro, vec3 inv_rd, float max_t) {
    vec3 t0 = (bmin - ro) * inv_rd;
    vec3 t1 = (bmax - ro) * inv_rd;
    vec3 tmin = min(t0, t1);
    vec3 tmax = max(t0, t1);
    float enter = max(max(tmin.x, tmin.y), max(tmin.z, 0.001));
    float exit_t = min(min(tmax.x, tmax.y), min(tmax.z, max_t));
    return exit_t >= enter;
}

struct HitInfo {
    bool hit;
    bool is_tri;
    float t;
    vec3 pos;
    vec3 normal;
    vec2 uv;
    bool front_face;
    int idx;
};

HitInfo intersect_scene(vec3 ro, vec3 rd) {
    HitInfo rec;
    rec.hit = false;
    rec.is_tri = false;
    rec.t = 1e30;
    rec.pos = vec3(0.0);
    rec.normal = vec3(0.0, 1.0, 0.0);
    rec.uv = vec2(0.0);
    rec.front_face = true;
    rec.idx = -1;

    for (int i = 0; i < u_sphere_count; ++i) {
        vec3 c = u_spheres[i].center_radius.xyz;
        float r = u_spheres[i].center_radius.w;
        vec3 oc = ro - c;
        float b = dot(oc, rd);
        float cc = dot(oc, oc) - r * r;
        float disc = b * b - cc;
        if (disc > 0.0) {
            float sd = sqrt(disc);
            float t = -b - sd;
            if (t < 0.001) t = -b + sd;
            if (t >= 0.001 && t < rec.t) {
                rec.hit = true;
                rec.is_tri = false;
                rec.t = t;
                rec.idx = i;
                rec.pos = ro + rd * t;
                vec3 out_n = (rec.pos - c) / r;
                rec.front_face = dot(rd, out_n) < 0.0;
                rec.normal = rec.front_face ? out_n : -out_n;
            }
        }
    }

    if (u_bvh_node_count > 0) {
        vec3 inv_rd = vec3(
            abs(rd.x) > 1e-8 ? 1.0 / rd.x : (rd.x >= 0.0 ? 1e30 : -1e30),
            abs(rd.y) > 1e-8 ? 1.0 / rd.y : (rd.y >= 0.0 ? 1e30 : -1e30),
            abs(rd.z) > 1e-8 ? 1.0 / rd.z : (rd.z >= 0.0 ? 1e30 : -1e30)
        );
        int stack[32];
        int sp = 0;
        stack[sp++] = 0;

        while (sp > 0) {
            int nidx = stack[--sp];
            GpuBvhNode node = u_bvh[nidx];
            if (!hit_aabb(node.bmin_left.xyz, node.bmax_count.xyz, ro, inv_rd, rec.t)) {
                continue;
            }
            int count = int(node.bmax_count.w + 0.5);
            int offset = int(node.bmin_left.w + 0.5);
            if (count > 0) {
                for (int k = 0; k < count; ++k) {
                    int ti = offset + k;
                    GpuTriangle tri = u_tris[ti];
                    vec3 v0 = tri.v0_u0.xyz;
                    vec3 e1 = tri.e1_v0.xyz;
                    vec3 e2 = tri.e2_u1.xyz;
                    vec3 pvec = cross(rd, e2);
                    float det = dot(e1, pvec);
                    if (abs(det) < 1e-7) continue;
                    float inv_det = 1.0 / det;
                    vec3 tvec = ro - v0;
                    float u = dot(tvec, pvec) * inv_det;
                    if (u < 0.0 || u > 1.0) continue;
                    vec3 qvec = cross(tvec, e1);
                    float v = dot(rd, qvec) * inv_det;
                    if (v < 0.0 || u + v > 1.0) continue;
                    float t = dot(e2, qvec) * inv_det;
                    if (t >= 0.001 && t < rec.t) {
                        float w = 1.0 - u - v;
                        vec3 out_n = normalize(tri.n0_v1.xyz * w + tri.n1_u2.xyz * u + tri.n2_v2.xyz * v);
                        rec.hit = true;
                        rec.is_tri = true;
                        rec.t = t;
                        rec.idx = int(tri.mat_pad.x + 0.5);
                        rec.pos = ro + rd * t;
                        rec.front_face = dot(rd, out_n) < 0.0;
                        rec.normal = rec.front_face ? out_n : -out_n;
                        vec2 uv0 = vec2(tri.v0_u0.w, tri.e1_v0.w);
                        vec2 uv1 = vec2(tri.e2_u1.w, tri.n0_v1.w);
                        vec2 uv2 = vec2(tri.n1_u2.w, tri.n2_v2.w);
                        rec.uv = uv0 * w + uv1 * u + uv2 * v;
                    }
                }
            } else if (sp + 2 <= 32) {
                stack[sp++] = offset;
                stack[sp++] = offset + 1;
            }
        }
    }
    return rec;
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

        vec3 albedo = vec3(0.8);
        int mat_type = 0;
        float roughness = 0.05;
        float ior = 1.5;
        float emission = 0.0;

        if (!rec.is_tri) {
            GpuSphere s = u_spheres[rec.idx];
            albedo = s.albedo_type.xyz;
            mat_type = int(s.albedo_type.w + 0.5);
            roughness = s.params.x;
            ior = s.params.y;
            emission = s.params.z;
        } else if (rec.idx >= 0 && rec.idx < u_material_count) {
            GpuMaterial m = u_mats[rec.idx];
            albedo = m.albedo_type.xyz;
            mat_type = int(m.albedo_type.w + 0.5);
            roughness = m.params.x;
            ior = m.params.y;
            emission = m.params.z;
            if (m.params.w > 0.5) {
                vec2 wrapped = fract(rec.uv);
                wrapped.y = 1.0 - wrapped.y; // PNG rows are top-down
                vec2 atlas_uv = m.tex_rect.xy + wrapped * m.tex_rect.zw;
                vec3 tex_c = texture(u_tex_atlas, atlas_uv).rgb;
                albedo *= pow(max(tex_c, vec3(0.0)), vec3(2.2));
            }
        }

        if (mat_type == 2) {
            radiance += throughput * albedo * emission;
            break;
        } else if (mat_type == 0) {
            vec3 scatter = rec.normal + random_unit_vector(rng);
            if (dot(scatter, scatter) < 1e-6) scatter = rec.normal;
            ro = rec.pos + rec.normal * 0.0015;
            rd = normalize(scatter);
            throughput *= albedo;
        } else if (mat_type == 1) {
            vec3 reflected = reflect(rd, rec.normal) + random_unit_vector(rng) * roughness;
            if (dot(reflected, rec.normal) <= 0.0) break;
            ro = rec.pos + rec.normal * 0.0015;
            rd = normalize(reflected);
            throughput *= albedo;
        } else if (mat_type == 3) {
            float refraction_ratio = rec.front_face ? (1.0 / ior) : ior;
            float cos_theta = min(dot(-rd, rec.normal), 1.0);
            float sin_theta = sqrt(max(0.0, 1.0 - cos_theta * cos_theta));
            if (refraction_ratio * sin_theta > 1.0 || schlick(cos_theta, refraction_ratio) > rand01(rng)) {
                rd = normalize(reflect(rd, rec.normal));
                ro = rec.pos + rec.normal * 0.0015;
            } else {
                rd = normalize(refract(rd, rec.normal, refraction_ratio));
                ro = rec.pos - rec.normal * 0.0015;
            }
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
    if (px.x >= size.x || px.y >= size.y) return;

    uint rng = uint(px.x) * 1973u + uint(px.y) * 9277u + uint(u_frame_index + 1) * 26699u;
    pcg_next(rng);
    vec2 uv = (vec2(px) + vec2(rand01(rng), rand01(rng))) / vec2(size);
    vec2 ndc = uv * 2.0 - 1.0;

    float fov_rad = radians(u_cam_origin_fov.w);
    float half_h = tan(fov_rad * 0.5);
    float half_w = half_h * u_cam_forward_aspect.w;
    vec3 ro = u_cam_origin_fov.xyz;
    vec3 rd = normalize(u_cam_forward_aspect.xyz + u_cam_right.xyz * (ndc.x * half_w) + u_cam_up.xyz * (ndc.y * half_h));

    vec3 sample_color = trace_ray(ro, rd, rng);
    if (any(isnan(sample_color)) || any(isinf(sample_color))) sample_color = vec3(0.0);
    sample_color = min(sample_color, vec3(20.0));

    vec3 accum = sample_color;
    if (u_frame_index > 0) {
        vec3 prev = imageLoad(u_accum, px).rgb;
        accum = mix(prev, sample_color, 1.0 / float(u_frame_index + 1));
    }
    imageStore(u_accum, px, vec4(accum, 1.0));
}
)";

struct GpuTracer::Impl {
    GpuProgram compute_prog;
    GpuBuffer sphere_ssbo;
    GpuBuffer tri_ssbo;
    GpuBuffer bvh_ssbo;
    GpuBuffer mat_ssbo;
    GpuTexture tex_atlas;
    GpuTexture accum_tex;
    int width = 0;
    int height = 0;
    int frame_index = 0;
};

GpuTracer::GpuTracer() noexcept = default;
GpuTracer::~GpuTracer() noexcept = default;
GpuTracer::GpuTracer(GpuTracer&&) noexcept = default;
GpuTracer& GpuTracer::operator=(GpuTracer&&) noexcept = default;

bool GpuTracer::init(int width, int height) {
    auto impl = std::make_unique<Impl>();
    impl->compute_prog = gfx_create_compute_program(kRayTraceComputeSrc);
    if (!impl->compute_prog) {
        std::fprintf(stderr, "[GpuTracer] Failed to compile compute shader.\n");
        return false;
    }
    impl->width = width > 0 ? width : 1;
    impl->height = height > 0 ? height : 1;
    impl->accum_tex = gfx_create_texture_rgba32f(impl->width, impl->height);
    impl->frame_index = 0;
    impl_ = std::move(impl);
    return true;
}

void GpuTracer::resize(int width, int height) {
    if (!impl_ || width <= 0 || height <= 0) return;
    if (width == impl_->width && height == impl_->height) return;
    impl_->width = width;
    impl_->height = height;
    impl_->accum_tex = gfx_create_texture_rgba32f(width, height);
    impl_->frame_index = 0;
}

void GpuTracer::reset_accumulation() noexcept {
    if (impl_) {
        impl_->frame_index = 0;
    }
}

void GpuTracer::render_frame(Scene& scene, int max_bounces) {
    if (!impl_ || !impl_->compute_prog || !impl_->accum_tex ||
        impl_->width <= 0 || impl_->height <= 0) {
        return;
    }

    auto upload_or_create = [](GpuBuffer& buf, auto span_data, const auto& dummy) {
        if (span_data.empty()) {
            const std::span<const std::remove_cvref_t<decltype(dummy)>> one{&dummy, 1u};
            if (!buf) buf = gfx_create_ssbo(one);
            else gfx_update_ssbo(buf, one);
        } else {
            if (!buf) buf = gfx_create_ssbo(span_data);
            else gfx_update_ssbo(buf, span_data);
        }
    };

    if (!impl_->sphere_ssbo || scene.dirty) {
        static const GpuSphere kDummySphere{};
        static const GpuTriangle kDummyTri{};
        static const GpuBvhNode kDummyNode{};
        static const GpuMaterial kDummyMat{};

        upload_or_create(impl_->sphere_ssbo, std::span<const GpuSphere>{scene.spheres}, kDummySphere);
        upload_or_create(impl_->tri_ssbo, std::span<const GpuTriangle>{scene.triangles}, kDummyTri);
        upload_or_create(impl_->bvh_ssbo, std::span<const GpuBvhNode>{scene.bvh_nodes}, kDummyNode);
        upload_or_create(impl_->mat_ssbo, std::span<const GpuMaterial>{scene.materials}, kDummyMat);
        impl_->tex_atlas = gfx_create_texture_rgba8(scene.atlas_width, scene.atlas_height, scene.atlas_rgba);
        scene.dirty = false;
        impl_->frame_index = 0;
    }

    const float aspect = static_cast<float>(impl_->width) / static_cast<float>(impl_->height);
    const GpuCamera cam = scene.camera.compute_gpu_camera(aspect);

    gfx_dispatch_compute(
        impl_->compute_prog,
        impl_->accum_tex,
        impl_->sphere_ssbo,
        static_cast<int>(scene.spheres.size()),
        impl_->tri_ssbo,
        impl_->bvh_ssbo,
        static_cast<int>(scene.bvh_nodes.size()),
        impl_->mat_ssbo,
        static_cast<int>(scene.materials.size()),
        impl_->tex_atlas,
        cam,
        impl_->width,
        impl_->height,
        impl_->frame_index,
        max_bounces,
        scene.sky_intensity);

    ++impl_->frame_index;
}

const GpuTexture& GpuTracer::texture() const noexcept {
    static const GpuTexture kEmpty{};
    return impl_ ? impl_->accum_tex : kEmpty;
}

int GpuTracer::frame_index() const noexcept { return impl_ ? impl_->frame_index : 0; }
int GpuTracer::width() const noexcept { return impl_ ? impl_->width : 0; }
int GpuTracer::height() const noexcept { return impl_ ? impl_->height : 0; }

} // namespace rt
