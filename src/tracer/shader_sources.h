#pragma once

#ifdef __wasm__
#error "src/tracer/shader_sources.h is desktop GLSL-only and must not be included in WebAssembly builds."
#endif

#include <string>
#include <string_view>

// Single Source of Truth for all GLSL shaders across:
//   - src/tracer/gpu_tracer.cpp  (GLSL 430 compute interactive)
//   - src/gfx/gfx_gl.cpp         (GLSL 430 tonemap blit)
//   - tools/render_egl.cpp       (GLSL 430 compute batch + GLSL 330 fragment FBO)
//   - tools/build_web.py         (extracts RT_GLSL_BEGIN/END blocks for WebGL 2 GLSL ES 300 es)

namespace rt::shaders {

// RT_GLSL_BEGIN:fullscreen_vert_body
inline constexpr std::string_view kGlslFullscreenVertBody = R"(vec2 pos[3] = vec2[](
    vec2(-1.0, -1.0),
    vec2( 3.0, -1.0),
    vec2(-1.0,  3.0)
);
gl_Position = vec4(pos[gl_VertexID], 0.0, 1.0);
)";
// RT_GLSL_END:fullscreen_vert_body

// RT_GLSL_BEGIN:aces_tonemap
inline constexpr std::string_view kGlslAcesTonemap = R"(vec3 aces_tonemap(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}
vec3 tonemap_linear_to_srgb(vec3 color, float exposure) {
    color = max(color, vec3(0.0)) * exposure;
    color = aces_tonemap(color);
    return pow(color, vec3(1.0 / 2.2));
}
)";
// RT_GLSL_END:aces_tonemap

// RT_GLSL_BEGIN:scene_uniforms
inline constexpr std::string_view kGlslSceneUniforms = R"(uniform sampler2D u_tex_atlas;
uniform sampler2D u_detail_tex;
uniform sampler2D u_detail_tex1;
uniform sampler2D u_detail_tex2;
uniform vec4 u_detail_rect;
uniform vec4 u_detail_rect1;
uniform vec4 u_detail_rect2;
uniform int u_detail_mat;
uniform int u_sphere_count;
uniform int u_bvh_node_count;
uniform int u_material_count;
uniform int u_tlas_root;
uniform int u_dyn_bvh_root;
uniform int u_max_bounces;
uniform float u_sky_intensity;
uniform vec4 u_sun_dir_haze;
uniform float u_sun_direct;
uniform vec4 u_cam_origin_fov;
uniform vec4 u_cam_forward_aspect;
uniform vec4 u_cam_right;
uniform vec4 u_cam_up;
)";
// RT_GLSL_END:scene_uniforms

// GLSL 430 SSBO storage bindings + unified accessors.
inline constexpr std::string_view kGlslSsboStorage = R"(struct GpuSphere {
    vec4 center_radius;
    vec4 albedo_type;
    vec4 params;
};
struct GpuTriGeom {
    vec4 v0_u0;
    vec4 e1_v0;
    vec4 e2_u1;
};
struct GpuTriShade {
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
    vec4 emissive_rect;
};
struct GpuInstance {
    vec4 pos_scale;
    vec4 rot_blas;
};

layout(std430, binding = 1) readonly buffer SphereBuffer { GpuSphere u_spheres[]; };
layout(std430, binding = 2) readonly buffer TriGeomBuffer { GpuTriGeom u_tri_geom[]; };
layout(std430, binding = 3) readonly buffer BvhBuffer { GpuBvhNode u_bvh[]; };
layout(std430, binding = 4) readonly buffer MaterialBuffer { GpuMaterial u_mats[]; };
layout(std430, binding = 5) readonly buffer InstanceBuffer { GpuInstance u_insts[]; };
layout(std430, binding = 7) readonly buffer TriShadeBuffer { GpuTriShade u_tri_shade[]; };

vec4 rt_sphere_cr(int i) { return u_spheres[i].center_radius; }
vec4 rt_sphere_at(int i) { return u_spheres[i].albedo_type; }
vec4 rt_sphere_pr(int i) { return u_spheres[i].params; }
vec4 rt_bvh_min_l(int i) { return u_bvh[i].bmin_left; }
vec4 rt_bvh_max_c(int i) { return u_bvh[i].bmax_count; }
vec4 rt_tri_w(int tri_idx, int word) {
    if (word < 3) {
        GpuTriGeom g = u_tri_geom[tri_idx];
        if (word == 0) return g.v0_u0;
        if (word == 1) return g.e1_v0;
        return g.e2_u1;
    }
    GpuTriShade s = u_tri_shade[tri_idx];
    if (word == 3) return s.n0_v1;
    if (word == 4) return s.n1_u2;
    if (word == 5) return s.n2_v2;
    return s.mat_pad;
}
vec4 rt_mat_at(int i) { return u_mats[i].albedo_type; }
vec4 rt_mat_pr(int i) { return u_mats[i].params; }
vec4 rt_mat_tr(int i) { return u_mats[i].tex_rect; }
vec4 rt_mat_er(int i) { return u_mats[i].emissive_rect; }
vec4 rt_inst_ps(int i) { return u_insts[i].pos_scale; }
vec4 rt_inst_rb(int i) { return u_insts[i].rot_blas; }
)";

// GLSL 330 core / GLSL ES 300 es RGBA32F data-texture storage + unified accessors.
// RT_GLSL_BEGIN:texel_storage
inline constexpr std::string_view kGlslTexelStorage = R"(uniform sampler2D u_sphere_tex;
uniform sampler2D u_tri_tex;
uniform sampler2D u_bvh_tex;
uniform sampler2D u_mat_tex;
uniform sampler2D u_inst_tex;

vec4 rt_fetch_vec4(sampler2D t, int idx) {
    return texelFetch(t, ivec2(idx & 1023, idx >> 10), 0);
}
vec4 rt_sphere_cr(int i) { return rt_fetch_vec4(u_sphere_tex, i * 3 + 0); }
vec4 rt_sphere_at(int i) { return rt_fetch_vec4(u_sphere_tex, i * 3 + 1); }
vec4 rt_sphere_pr(int i) { return rt_fetch_vec4(u_sphere_tex, i * 3 + 2); }
vec4 rt_bvh_min_l(int i) { return rt_fetch_vec4(u_bvh_tex, i * 2 + 0); }
vec4 rt_bvh_max_c(int i) { return rt_fetch_vec4(u_bvh_tex, i * 2 + 1); }
vec4 rt_tri_w(int tri_idx, int word) { return rt_fetch_vec4(u_tri_tex, tri_idx * 7 + word); }
vec4 rt_mat_at(int i) { return rt_fetch_vec4(u_mat_tex, i * 4 + 0); }
vec4 rt_mat_pr(int i) { return rt_fetch_vec4(u_mat_tex, i * 4 + 1); }
vec4 rt_mat_tr(int i) { return rt_fetch_vec4(u_mat_tex, i * 4 + 2); }
vec4 rt_mat_er(int i) { return rt_fetch_vec4(u_mat_tex, i * 4 + 3); }
vec4 rt_inst_ps(int i) { return rt_fetch_vec4(u_inst_tex, i * 2 + 0); }
vec4 rt_inst_rb(int i) { return rt_fetch_vec4(u_inst_tex, i * 2 + 1); }
)";
// RT_GLSL_END:texel_storage

// Path-tracing core shared verbatim across GLSL 430 core, GLSL 330 core, and GLSL ES 300 es.
// RT_GLSL_BEGIN:pathtrace_core
inline constexpr std::string_view kGlslPathTraceCore = R"(const float TWO_PI = 6.28318530718;

uint rt_hash_u32(uint x) {
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    x ^= x >> 16u;
    return x;
}
uint rt_init_rng(ivec2 px, int sample_idx) {
    return rt_hash_u32(uint(px.x) * 1973u ^ uint(px.y) * 9277u ^ uint(sample_idx + 1) * 26699u);
}
vec2 rt_subpixel_jitter(ivec2 px, int sample_idx) {
    // Per-pixel Cranley-Patterson shift + R2 plastic-constant low-discrepancy sequence
    uint h = rt_hash_u32(uint(px.x) * 0x27d4eb2du ^ uint(px.y) * 0x165667b1u ^ 0x9e3779b9u);
    vec2 shift = vec2(float(h & 0xffffu), float(h >> 16u)) * (1.0 / 65536.0);
    return fract(shift + float(sample_idx) * vec2(0.7548776662, 0.5698402910));
}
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
    r0 *= r0;
    float m = 1.0 - cosine;
    float m2 = m * m;
    return r0 + (1.0 - r0) * (m2 * m2 * m);
}
vec3 eval_sun_color(vec3 sun_dir) {
    float warm = clamp((0.55 - sun_dir.y) / 0.35, 0.0, 1.0);
    return mix(vec3(1.0, 0.93, 0.82), vec3(1.0, 0.78, 0.50), warm);
}
vec3 sample_sky(vec3 rd, vec3 sun_dir, bool allow_sun_disc) {
    float warm = clamp((0.55 - sun_dir.y) / 0.35, 0.0, 1.0);
    float twilight = clamp((0.24 - sun_dir.y) / 0.18, 0.0, 1.0);
    float t_def = clamp(0.5 * (rd.y + 1.0), 0.0, 1.0);
    float t_warm = pow(clamp(rd.y * 3.2, 0.0, 1.0), 0.65);
    float t = mix(t_def, t_warm, max(warm, twilight));
    vec3 horizon = mix(vec3(0.82, 0.88, 0.96), vec3(0.92, 0.72, 0.52), warm);
    horizon = mix(horizon, vec3(0.95, 0.50, 0.32), twilight * 0.78);
    vec3 zenith  = mix(vec3(0.22, 0.42, 0.78), vec3(0.10, 0.28, 0.68), warm);
    zenith = mix(zenith, vec3(0.04, 0.10, 0.28), twilight);
    float sd = max(dot(rd, sun_dir), 0.0);
    float sd2 = sd * sd;
    float sd4 = sd2 * sd2;
    float sd16 = sd4 * sd4 * sd4 * sd4;
    vec3 sky = mix(horizon, zenith, t) * u_sky_intensity;
    if (twilight > 0.0) {
        float band = exp(-abs(rd.y) * 9.0) * (0.28 + 0.72 * (sd2 * sd));
        sky += vec3(1.0, 0.48, 0.26) * (band * twilight * 0.55 * u_sky_intensity);
    }
    float sd32 = sd16 * sd16;
    float sd64 = sd32 * sd32;
    float sun = (allow_sun_disc || u_sun_direct <= 0.0) ? (sd64 * sd64 * 6.0 * u_sky_intensity) : 0.0;
    float halo = sd16 * 0.26 * warm * u_sky_intensity;
    vec3 sun_col = eval_sun_color(sun_dir);
    return sky + sun_col * (sun + halo);
}
float hit_aabb_t(vec3 bmin, vec3 bmax, vec3 ro, vec3 inv_rd, float max_t) {
    vec3 t0 = (bmin - ro) * inv_rd;
    vec3 t1 = (bmax - ro) * inv_rd;
    vec3 tmin = min(t0, t1);
    vec3 tmax = max(t0, t1);
    float enter = max(max(tmin.x, tmin.y), max(tmin.z, 0.0001));
    float exit_t = min(min(tmax.x, tmax.y), min(tmax.z, max_t));
    return exit_t >= enter ? enter : 1e30;
}
vec3 rt_primary_ray_dir(vec2 uv) {
    vec2 ndc = uv * 2.0 - 1.0;
    float half_h = tan(radians(u_cam_origin_fov.w) * 0.5);
    float half_w = half_h * u_cam_forward_aspect.w;
    return normalize(u_cam_forward_aspect.xyz +
                     u_cam_right.xyz * (ndc.x * half_w) +
                     u_cam_up.xyz * (ndc.y * half_h));
}
bool is_occluded(vec3 ro, vec3 rd) {
    if (u_sphere_count > 0) {
        for (int i = 0; i < 128; ++i) {
            if (i >= u_sphere_count) break;
            vec4 cr = rt_sphere_cr(i);
            vec3 oc = ro - cr.xyz;
            float b = dot(oc, rd);
            float disc = b * b - (dot(oc, oc) - cr.w * cr.w);
            if (disc > 0.0) {
                float sd = sqrt(disc);
                float t = -b - sd;
                if (t < 0.001) t = -b + sd;
                if (t >= 0.001) return true;
            }
        }
    }
    bool has_static = (u_bvh_node_count > 0 && u_tlas_root != 0 && rt_bvh_min_l(0).x <= rt_bvh_max_c(0).x);
    bool has_tlas = (u_tlas_root >= 0 && u_tlas_root < u_bvh_node_count);
    bool has_dyn = (u_dyn_bvh_root > 0 && u_dyn_bvh_root < u_bvh_node_count);
    if (!has_static && !has_tlas && !has_dyn) return false;
    vec3 inv_rd = vec3(
        abs(rd.x) > 1e-8 ? 1.0 / rd.x : (rd.x >= 0.0 ? 1e30 : -1e30),
        abs(rd.y) > 1e-8 ? 1.0 / rd.y : (rd.y >= 0.0 ? 1e30 : -1e30),
        abs(rd.z) > 1e-8 ? 1.0 / rd.z : (rd.z >= 0.0 ? 1e30 : -1e30)
    );
    int stack[40];
    if (has_static) {
        int sp = 0;
        if (hit_aabb_t(rt_bvh_min_l(0).xyz, rt_bvh_max_c(0).xyz, ro, inv_rd, 1e30) < 1e29) {
            stack[sp++] = 0;
        }
        for (int iter = 0; iter < 1024; ++iter) {
            if (sp <= 0) break;
            int nidx = stack[--sp];
            vec4 bmin_l = rt_bvh_min_l(nidx);
            vec4 bmax_c = rt_bvh_max_c(nidx);
            int count = int(bmax_c.w + 0.5);
            int offset = int(bmin_l.w + 0.5);
            if (count > 0) {
                for (int k = 0; k < 16; ++k) {
                    if (k >= count) break;
                    int ti = offset + k;
                    vec4 v0_u0 = rt_tri_w(ti, 0);
                    vec4 e1_v0 = rt_tri_w(ti, 1);
                    vec4 e2_u1 = rt_tri_w(ti, 2);
                    vec3 pvec = cross(rd, e2_u1.xyz);
                    float det = dot(e1_v0.xyz, pvec);
                    if (abs(det) < 1e-7) continue;
                    float inv_det = 1.0 / det;
                    vec3 tvec = ro - v0_u0.xyz;
                    float u = dot(tvec, pvec) * inv_det;
                    if (u < 0.0 || u > 1.0) continue;
                    vec3 qvec = cross(tvec, e1_v0.xyz);
                    float v = dot(rd, qvec) * inv_det;
                    if (v < 0.0 || u + v > 1.0) continue;
                    float t = dot(e2_u1.xyz, qvec) * inv_det;
                    if (t >= 0.001) return true;
                }
            } else {
                int li = offset;
                int ri = offset + 1;
                float tl = hit_aabb_t(rt_bvh_min_l(li).xyz, rt_bvh_max_c(li).xyz, ro, inv_rd, 1e30);
                float tr = hit_aabb_t(rt_bvh_min_l(ri).xyz, rt_bvh_max_c(ri).xyz, ro, inv_rd, 1e30);
                if (tl < 1e29 && tr < 1e29) {
                    if (sp + 2 <= 40) {
                        if (tl < tr) { stack[sp++] = ri; stack[sp++] = li; }
                        else { stack[sp++] = li; stack[sp++] = ri; }
                    }
                } else if (tl < 1e29) {
                    if (sp < 40) stack[sp++] = li;
                } else if (tr < 1e29) {
                    if (sp < 40) stack[sp++] = ri;
                }
            }
        }
    }
    if (has_tlas) {
        int sp = 0;
        if (hit_aabb_t(rt_bvh_min_l(u_tlas_root).xyz, rt_bvh_max_c(u_tlas_root).xyz, ro, inv_rd, 1e30) < 1e29) {
            stack[sp++] = u_tlas_root;
        }
        for (int iter = 0; iter < 512; ++iter) {
            if (sp <= 0) break;
            int nidx = stack[--sp];
            vec4 bmin_l = rt_bvh_min_l(nidx);
            vec4 bmax_c = rt_bvh_max_c(nidx);
            int count = int(bmax_c.w + 0.5);
            int offset = int(bmin_l.w + 0.5);
            if (count > 0) {
                for (int k = 0; k < 16; ++k) {
                    if (k >= count) break;
                    vec4 ps = rt_inst_ps(offset + k);
                    vec4 rb = rt_inst_rb(offset + k);
                    float sc = ps.w;
                    float inv_s = 1.0 / max(sc, 1e-5);
                    vec3 d = (ro - ps.xyz) * inv_s;
                    float cy = rb.x;
                    float sy = rb.y;
                    vec3 lro = vec3(d.x * cy - d.z * sy, d.y, d.x * sy + d.z * cy);
                    vec3 lrd = vec3(rd.x * cy - rd.z * sy, rd.y, rd.x * sy + rd.z * cy);
                    vec3 linv = vec3(
                        abs(lrd.x) > 1e-8 ? 1.0 / lrd.x : (lrd.x >= 0.0 ? 1e30 : -1e30),
                        abs(lrd.y) > 1e-8 ? 1.0 / lrd.y : (lrd.y >= 0.0 ? 1e30 : -1e30),
                        abs(lrd.z) > 1e-8 ? 1.0 / lrd.z : (lrd.z >= 0.0 ? 1e30 : -1e30)
                    );
                    int blas_root = int(rb.z + 0.5);
                    int base_sp = sp;
                    if (hit_aabb_t(rt_bvh_min_l(blas_root).xyz, rt_bvh_max_c(blas_root).xyz, lro, linv, 1e30) < 1e29 && sp < 40) {
                        stack[sp++] = blas_root;
                    }
                    for (int bi = 0; bi < 512; ++bi) {
                        if (sp <= base_sp) break;
                        int bn = stack[--sp];
                        vec4 bml = rt_bvh_min_l(bn);
                        vec4 bmc = rt_bvh_max_c(bn);
                        int bc = int(bmc.w + 0.5);
                        int bo = int(bml.w + 0.5);
                        if (bc > 0) {
                            for (int m = 0; m < 16; ++m) {
                                if (m >= bc) break;
                                int ti = bo + m;
                                vec4 v0_u0 = rt_tri_w(ti, 0);
                                vec4 e1_v0 = rt_tri_w(ti, 1);
                                vec4 e2_u1 = rt_tri_w(ti, 2);
                                vec3 pvec = cross(lrd, e2_u1.xyz);
                                float det = dot(e1_v0.xyz, pvec);
                                if (abs(det) < 1e-7) continue;
                                float inv_det = 1.0 / det;
                                vec3 tvec = lro - v0_u0.xyz;
                                float u = dot(tvec, pvec) * inv_det;
                                if (u < 0.0 || u > 1.0) continue;
                                vec3 qvec = cross(tvec, e1_v0.xyz);
                                float v = dot(lrd, qvec) * inv_det;
                                if (v < 0.0 || u + v > 1.0) continue;
                                float t = dot(e2_u1.xyz, qvec) * inv_det * sc;
                                if (t >= 0.001) return true;
                            }
                        } else {
                            float tl = hit_aabb_t(rt_bvh_min_l(bo).xyz, rt_bvh_max_c(bo).xyz, lro, linv, 1e30);
                            float tr = hit_aabb_t(rt_bvh_min_l(bo + 1).xyz, rt_bvh_max_c(bo + 1).xyz, lro, linv, 1e30);
                            if (tl < 1e29 && tr < 1e29) {
                                if (sp + 2 <= 40) {
                                    if (tl < tr) { stack[sp++] = bo + 1; stack[sp++] = bo; }
                                    else { stack[sp++] = bo; stack[sp++] = bo + 1; }
                                }
                            } else if (tl < 1e29) {
                                if (sp < 40) stack[sp++] = bo;
                            } else if (tr < 1e29) {
                                if (sp < 40) stack[sp++] = bo + 1;
                            }
                        }
                    }
                }
            } else {
                int li = offset;
                int ri = offset + 1;
                float tl = hit_aabb_t(rt_bvh_min_l(li).xyz, rt_bvh_max_c(li).xyz, ro, inv_rd, 1e30);
                float tr = hit_aabb_t(rt_bvh_min_l(ri).xyz, rt_bvh_max_c(ri).xyz, ro, inv_rd, 1e30);
                if (tl < 1e29 && tr < 1e29) {
                    if (sp + 2 <= 40) {
                        if (tl < tr) { stack[sp++] = ri; stack[sp++] = li; }
                        else { stack[sp++] = li; stack[sp++] = ri; }
                    }
                } else if (tl < 1e29) {
                    if (sp < 40) stack[sp++] = li;
                } else if (tr < 1e29) {
                    if (sp < 40) stack[sp++] = ri;
                }
            }
        }
    }
    if (u_dyn_bvh_root > 0 && u_dyn_bvh_root < u_bvh_node_count) {
        int sp = 0;
        if (hit_aabb_t(rt_bvh_min_l(u_dyn_bvh_root).xyz, rt_bvh_max_c(u_dyn_bvh_root).xyz, ro, inv_rd, 1e30) < 1e29) {
            stack[sp++] = u_dyn_bvh_root;
        }
        for (int iter = 0; iter < 512; ++iter) {
            if (sp <= 0) break;
            int nidx = stack[--sp];
            vec4 bmin_l = rt_bvh_min_l(nidx);
            vec4 bmax_c = rt_bvh_max_c(nidx);
            int count = int(bmax_c.w + 0.5);
            int offset = int(bmin_l.w + 0.5);
            if (count > 0) {
                for (int k = 0; k < 16; ++k) {
                    if (k >= count) break;
                    int ti = offset + k;
                    vec4 v0_u0 = rt_tri_w(ti, 0);
                    vec4 e1_v0 = rt_tri_w(ti, 1);
                    vec4 e2_u1 = rt_tri_w(ti, 2);
                    vec3 pvec = cross(rd, e2_u1.xyz);
                    float det = dot(e1_v0.xyz, pvec);
                    if (abs(det) < 1e-7) continue;
                    float inv_det = 1.0 / det;
                    vec3 tvec = ro - v0_u0.xyz;
                    float u = dot(tvec, pvec) * inv_det;
                    if (u < 0.0 || u > 1.0) continue;
                    vec3 qvec = cross(tvec, e1_v0.xyz);
                    float v = dot(rd, qvec) * inv_det;
                    if (v < 0.0 || u + v > 1.0) continue;
                    float t = dot(e2_u1.xyz, qvec) * inv_det;
                    if (t >= 0.0001) return true;
                }
            } else {
                int li = offset;
                int ri = offset + 1;
                float tl = hit_aabb_t(rt_bvh_min_l(li).xyz, rt_bvh_max_c(li).xyz, ro, inv_rd, 1e30);
                float tr = hit_aabb_t(rt_bvh_min_l(ri).xyz, rt_bvh_max_c(ri).xyz, ro, inv_rd, 1e30);
                if (tl < 1e29 && tr < 1e29) {
                    if (sp + 2 <= 40) {
                        if (tl < tr) { stack[sp++] = ri; stack[sp++] = li; }
                        else { stack[sp++] = li; stack[sp++] = ri; }
                    }
                } else if (tl < 1e29) {
                    if (sp < 40) stack[sp++] = li;
                } else if (tr < 1e29) {
                    if (sp < 40) stack[sp++] = ri;
                }
            }
        }
    }
    return false;
}
float g_first_hit_t = 1e20;
bool g_first_hit_is_decal = false;
// Why: Tracks per-pixel primary-hit obj_id alongside depth for zero-reset, exact single-building hover highlight.
// Depends on: GpuTriangle::mat_pad.y stamped by src/io/proc_mesh.cpp.
// Used by: build_compute_sparse_clear_shader, build_compute_sparse_reproject_shader, build_compute_sparse_scatter_shader, build_sparse_present_frag_shader.
uint g_first_hit_obj_id = 0u;
vec3 trace_ray(vec3 ro, vec3 rd, inout uint rng) {
    g_first_hit_t = 1e20;
    g_first_hit_is_decal = false;
    g_first_hit_obj_id = 0u;
    vec3 throughput = vec3(1.0);
    vec3 radiance = vec3(0.0);
    bool allow_sun_disc = true;
    vec3 sun_dir_n = normalize(u_sun_dir_haze.xyz);
    vec3 sun_col = eval_sun_color(sun_dir_n);

    for (int bounce = 0; bounce < 32; ++bounce) {
        if (bounce >= u_max_bounces) break;
        float best_t = 1e30;
        bool is_tri = false;
        int hit_idx = -1;
        int best_ti = -1;
        float best_u = 0.0;
        float best_v = 0.0;
        bool best_is_inst = false;
        float best_cy = 1.0;
        float best_sy = 0.0;
        int best_mat_ov = -1;
        uint hit_obj_id = 0u;
        vec3 hit_pos = vec3(0.0);
        vec3 hit_n = vec3(0.0, 1.0, 0.0);
        vec2 hit_uv = vec2(0.0);
        bool front = true;

        if (u_sphere_count > 0) {
            for (int i = 0; i < 128; ++i) {
                if (i >= u_sphere_count) break;
                vec4 cr = rt_sphere_cr(i);
                vec3 c = cr.xyz;
                float r = cr.w;
                vec3 oc = ro - c;
                float b = dot(oc, rd);
                float cc = dot(oc, oc) - r * r;
                float disc = b * b - cc;
                if (disc > 0.0) {
                    float sd = sqrt(disc);
                    float t = -b - sd;
                    if (t < 0.001) t = -b + sd;
                    if (t >= 0.001 && t < best_t) {
                        best_t = t;
                        is_tri = false;
                        hit_idx = i;
                        best_ti = -1;
                        hit_pos = ro + rd * t;
                        vec3 out_n = (hit_pos - c) / r;
                        front = dot(rd, out_n) < 0.0;
                        hit_n = front ? out_n : -out_n;
                    }
                }
            }
        }

        bool has_static = (u_bvh_node_count > 0 && u_tlas_root != 0 && rt_bvh_min_l(0).x <= rt_bvh_max_c(0).x);
        bool has_tlas = (u_tlas_root >= 0 && u_tlas_root < u_bvh_node_count);
        bool has_dyn = (u_dyn_bvh_root > 0 && u_dyn_bvh_root < u_bvh_node_count);
        if (has_static || has_tlas || has_dyn) {
            vec3 inv_rd = vec3(
                abs(rd.x) > 1e-8 ? 1.0 / rd.x : (rd.x >= 0.0 ? 1e30 : -1e30),
                abs(rd.y) > 1e-8 ? 1.0 / rd.y : (rd.y >= 0.0 ? 1e30 : -1e30),
                abs(rd.z) > 1e-8 ? 1.0 / rd.z : (rd.z >= 0.0 ? 1e30 : -1e30)
            );
            int stack[48];

            if (has_static) {
                int sp = 0;
                if (hit_aabb_t(rt_bvh_min_l(0).xyz, rt_bvh_max_c(0).xyz, ro, inv_rd, best_t) < best_t) {
                    stack[sp++] = 0;
                }
                for (int iter = 0; iter < 2048; ++iter) {
                    if (sp <= 0) break;
                    int nidx = stack[--sp];
                    vec4 bmin_l = rt_bvh_min_l(nidx);
                    vec4 bmax_c = rt_bvh_max_c(nidx);
                    int count = int(bmax_c.w + 0.5);
                    int offset = int(bmin_l.w + 0.5);
                    if (count > 0) {
                        for (int k = 0; k < 16; ++k) {
                            if (k >= count) break;
                            int ti = offset + k;
                            vec4 v0_u0 = rt_tri_w(ti, 0);
                            vec4 e1_v0 = rt_tri_w(ti, 1);
                            vec4 e2_u1 = rt_tri_w(ti, 2);
                            vec3 pvec = cross(rd, e2_u1.xyz);
                            float det = dot(e1_v0.xyz, pvec);
                            if (abs(det) < 1e-7) continue;
                            float inv_det = 1.0 / det;
                            vec3 tvec = ro - v0_u0.xyz;
                            float u = dot(tvec, pvec) * inv_det;
                            if (u < 0.0 || u > 1.0) continue;
                            vec3 qvec = cross(tvec, e1_v0.xyz);
                            float v = dot(rd, qvec) * inv_det;
                            if (v < 0.0 || u + v > 1.0) continue;
                            float t = dot(e2_u1.xyz, qvec) * inv_det;
                            if (t >= 0.001 && t < best_t) {
                                best_t = t;
                                best_ti = ti;
                                best_u = u;
                                best_v = v;
                                best_is_inst = false;
                                is_tri = true;
                            }
                        }
                    } else {
                        int li = offset;
                        int ri = offset + 1;
                        float tl = hit_aabb_t(rt_bvh_min_l(li).xyz, rt_bvh_max_c(li).xyz, ro, inv_rd, best_t);
                        float tr = hit_aabb_t(rt_bvh_min_l(ri).xyz, rt_bvh_max_c(ri).xyz, ro, inv_rd, best_t);
                        if (tl < best_t && tr < best_t) {
                            if (sp + 2 <= 48) {
                                if (tl < tr) { stack[sp++] = ri; stack[sp++] = li; }
                                else { stack[sp++] = li; stack[sp++] = ri; }
                            }
                        } else if (tl < best_t) {
                            if (sp + 1 <= 48) stack[sp++] = li;
                        } else if (tr < best_t) {
                            if (sp + 1 <= 48) stack[sp++] = ri;
                        }
                    }
                }
            }

            if (has_tlas) {
                int sp = 0;
                if (hit_aabb_t(rt_bvh_min_l(u_tlas_root).xyz, rt_bvh_max_c(u_tlas_root).xyz, ro, inv_rd, best_t) < best_t) {
                    stack[sp++] = u_tlas_root;
                }
                for (int iter = 0; iter < 1024; ++iter) {
                    if (sp <= 0) break;
                    int nidx = stack[--sp];
                    vec4 bmin_l = rt_bvh_min_l(nidx);
                    vec4 bmax_c = rt_bvh_max_c(nidx);
                    int count = int(bmax_c.w + 0.5);
                    int offset = int(bmin_l.w + 0.5);
                    if (count > 0) {
                        for (int k = 0; k < 16; ++k) {
                            if (k >= count) break;
                            vec4 ps = rt_inst_ps(offset + k);
                            vec4 rb = rt_inst_rb(offset + k);
                            float sc = ps.w;
                            float inv_s = 1.0 / max(sc, 1e-5);
                            vec3 d = (ro - ps.xyz) * inv_s;
                            float cy = rb.x;
                            float sy = rb.y;
                            vec3 lro = vec3(d.x * cy - d.z * sy, d.y, d.x * sy + d.z * cy);
                            vec3 lrd = vec3(rd.x * cy - rd.z * sy, rd.y, rd.x * sy + rd.z * cy);
                            vec3 linv = vec3(
                                abs(lrd.x) > 1e-8 ? 1.0 / lrd.x : (lrd.x >= 0.0 ? 1e30 : -1e30),
                                abs(lrd.y) > 1e-8 ? 1.0 / lrd.y : (lrd.y >= 0.0 ? 1e30 : -1e30),
                                abs(lrd.z) > 1e-8 ? 1.0 / lrd.z : (lrd.z >= 0.0 ? 1e30 : -1e30)
                            );
                            int blas_root = int(rb.z + 0.5);
                            int mat_ov = (rb.w >= -0.5) ? int(rb.w + 0.5) : -1;
                            int base_sp = sp;
                            float max_lt = best_t * inv_s;
                            if (hit_aabb_t(rt_bvh_min_l(blas_root).xyz, rt_bvh_max_c(blas_root).xyz, lro, linv, max_lt) < max_lt && sp < 48) {
                                stack[sp++] = blas_root;
                            }
                            for (int bi = 0; bi < 1024; ++bi) {
                                if (sp <= base_sp) break;
                                int bn = stack[--sp];
                                vec4 bml = rt_bvh_min_l(bn);
                                vec4 bmc = rt_bvh_max_c(bn);
                                int bc = int(bmc.w + 0.5);
                                int bo = int(bml.w + 0.5);
                                if (bc > 0) {
                                    for (int m = 0; m < 16; ++m) {
                                        if (m >= bc) break;
                                        int ti = bo + m;
                                        vec4 v0_u0 = rt_tri_w(ti, 0);
                                        vec4 e1_v0 = rt_tri_w(ti, 1);
                                        vec4 e2_u1 = rt_tri_w(ti, 2);
                                        vec3 pvec = cross(lrd, e2_u1.xyz);
                                        float det = dot(e1_v0.xyz, pvec);
                                        if (abs(det) < 1e-7) continue;
                                        float inv_det = 1.0 / det;
                                        vec3 tvec = lro - v0_u0.xyz;
                                        float u = dot(tvec, pvec) * inv_det;
                                        if (u < 0.0 || u > 1.0) continue;
                                        vec3 qvec = cross(tvec, e1_v0.xyz);
                                        float v = dot(lrd, qvec) * inv_det;
                                        if (v < 0.0 || u + v > 1.0) continue;
                                        float t = dot(e2_u1.xyz, qvec) * inv_det * sc;
                                        if (t >= 0.001 && t < best_t) {
                                            best_t = t;
                                            best_ti = ti;
                                            best_u = u;
                                            best_v = v;
                                            best_is_inst = true;
                                            best_cy = cy;
                                            best_sy = sy;
                                            best_mat_ov = mat_ov;
                                            is_tri = true;
                                        }
                                    }
                                } else {
                                    max_lt = best_t * inv_s;
                                    float tl = hit_aabb_t(rt_bvh_min_l(bo).xyz, rt_bvh_max_c(bo).xyz, lro, linv, max_lt);
                                    float tr = hit_aabb_t(rt_bvh_min_l(bo + 1).xyz, rt_bvh_max_c(bo + 1).xyz, lro, linv, max_lt);
                                    if (tl < max_lt && tr < max_lt) {
                                        if (sp + 2 <= 48) {
                                            if (tl < tr) { stack[sp++] = bo + 1; stack[sp++] = bo; }
                                            else { stack[sp++] = bo; stack[sp++] = bo + 1; }
                                        }
                                    } else if (tl < max_lt) {
                                        if (sp + 1 <= 48) stack[sp++] = bo;
                                    } else if (tr < max_lt) {
                                        if (sp + 1 <= 48) stack[sp++] = bo + 1;
                                    }
                                }
                            }
                        }
                    } else {
                        int li = offset;
                        int ri = offset + 1;
                        float tl = hit_aabb_t(rt_bvh_min_l(li).xyz, rt_bvh_max_c(li).xyz, ro, inv_rd, best_t);
                        float tr = hit_aabb_t(rt_bvh_min_l(ri).xyz, rt_bvh_max_c(ri).xyz, ro, inv_rd, best_t);
                        if (tl < best_t && tr < best_t) {
                            if (sp + 2 <= 48) {
                                if (tl < tr) { stack[sp++] = ri; stack[sp++] = li; }
                                else { stack[sp++] = li; stack[sp++] = ri; }
                            }
                        } else if (tl < best_t) {
                            if (sp + 1 <= 48) stack[sp++] = li;
                        } else if (tr < best_t) {
                            if (sp + 1 <= 48) stack[sp++] = ri;
                        }
                    }
                }
            }
        if (u_dyn_bvh_root > 0 && u_dyn_bvh_root < u_bvh_node_count) {
            int sp = 0;
            if (hit_aabb_t(rt_bvh_min_l(u_dyn_bvh_root).xyz, rt_bvh_max_c(u_dyn_bvh_root).xyz, ro, inv_rd, best_t) < best_t) {
                stack[sp++] = u_dyn_bvh_root;
            }
            for (int iter = 0; iter < 512; ++iter) {
                if (sp <= 0) break;
                int nidx = stack[--sp];
                vec4 bmin_l = rt_bvh_min_l(nidx);
                vec4 bmax_c = rt_bvh_max_c(nidx);
                int count = int(bmax_c.w + 0.5);
                int offset = int(bmin_l.w + 0.5);
                if (count > 0) {
                    for (int k = 0; k < 16; ++k) {
                        if (k >= count) break;
                        int ti = offset + k;
                        vec4 v0_u0 = rt_tri_w(ti, 0);
                        vec4 e1_v0 = rt_tri_w(ti, 1);
                        vec4 e2_u1 = rt_tri_w(ti, 2);
                        vec3 pvec = cross(rd, e2_u1.xyz);
                        float det = dot(e1_v0.xyz, pvec);
                        if (abs(det) < 1e-7) continue;
                        float inv_det = 1.0 / det;
                        vec3 tvec = ro - v0_u0.xyz;
                        float u = dot(tvec, pvec) * inv_det;
                        if (u < 0.0 || u > 1.0) continue;
                        vec3 qvec = cross(tvec, e1_v0.xyz);
                        float v = dot(rd, qvec) * inv_det;
                        if (v < 0.0 || u + v > 1.0) continue;
                        float t = dot(e2_u1.xyz, qvec) * inv_det;
                        if (t >= 0.0001 && t < best_t) {
                            best_t = t;
                            best_ti = ti;
                            best_u = u;
                            best_v = v;
                            best_is_inst = false;
                            best_mat_ov = -1;
                            is_tri = true;
                        }
                    }
                } else {
                    int li = offset;
                    int ri = offset + 1;
                    float tl = hit_aabb_t(rt_bvh_min_l(li).xyz, rt_bvh_max_c(li).xyz, ro, inv_rd, best_t);
                    float tr = hit_aabb_t(rt_bvh_min_l(ri).xyz, rt_bvh_max_c(ri).xyz, ro, inv_rd, best_t);
                    if (tl < best_t && tr < best_t) {
                        if (sp + 2 <= 48) {
                            if (tl < tr) { stack[sp++] = ri; stack[sp++] = li; }
                            else { stack[sp++] = li; stack[sp++] = ri; }
                        }
                    } else if (tl < best_t) {
                        if (sp + 1 <= 48) stack[sp++] = li;
                    } else if (tr < best_t) {
                        if (sp + 1 <= 48) stack[sp++] = ri;
                    }
                }
            }
        }
        }

        if (best_ti >= 0) {
            vec4 v0_u0 = rt_tri_w(best_ti, 0);
            vec4 e1_v0 = rt_tri_w(best_ti, 1);
            vec4 e2_u1 = rt_tri_w(best_ti, 2);
            vec4 n0_v1 = rt_tri_w(best_ti, 3);
            vec4 n1_u2 = rt_tri_w(best_ti, 4);
            vec4 n2_v2 = rt_tri_w(best_ti, 5);
            vec4 mat_p = rt_tri_w(best_ti, 6);
            float w = 1.0 - best_u - best_v;
            vec3 out_n = n0_v1.xyz * w + n1_u2.xyz * best_u + n2_v2.xyz * best_v;
            if (best_is_inst) {
                out_n = vec3(out_n.x * best_cy + out_n.z * best_sy, out_n.y, -out_n.x * best_sy + out_n.z * best_cy);
            }
            out_n = normalize(out_n);
            hit_idx = (best_is_inst && best_mat_ov >= 0) ? best_mat_ov : int(mat_p.x + 0.5);
            uint raw_oid = (mat_p.y > 0.5) ? uint(mat_p.y + 0.5) : 0u;
            hit_obj_id = (!best_is_inst || raw_oid >= 262144u) ? raw_oid : 0u;
            hit_pos = ro + rd * best_t;
            front = dot(rd, out_n) < 0.0;
            hit_n = front ? out_n : -out_n;
            hit_uv = vec2(v0_u0.w, e1_v0.w) * w +
                     vec2(e2_u1.w, n0_v1.w) * best_u +
                     vec2(n1_u2.w, n2_v2.w) * best_v;
        }

        if (bounce == 0) {
            g_first_hit_t = (best_t < 1e29) ? best_t : 1e20;
            g_first_hit_is_decal = is_tri && u_detail_mat >= 0 && hit_idx == u_detail_mat && best_t < 1e15;
            g_first_hit_obj_id = (is_tri && best_t < 1e15) ? hit_obj_id : 0u;
        }

        if (hit_idx < 0) {
            radiance += throughput * sample_sky(rd, sun_dir_n, allow_sun_disc);
            break;
        }

        if (u_sun_dir_haze.w > 0.0) {
            float trans = exp(-best_t * u_sun_dir_haze.w);
            float warm = clamp((0.55 - sun_dir_n.y) / 0.35, 0.0, 1.0);
            vec3 fog_base = mix(vec3(0.54, 0.66, 0.82), vec3(0.68, 0.64, 0.66), warm * 0.65);
            float hs = max(dot(rd, sun_dir_n), 0.0);
            float hs2 = hs * hs;
            float hs4 = hs2 * hs2;
            float sun_glow = (hs4 * hs4 * hs2) * (0.18 + 0.22 * warm);
            vec3 fog_col = (fog_base + vec3(1.0, 0.78, 0.52) * sun_glow) * u_sky_intensity;
            radiance += throughput * (1.0 - trans) * fog_col;
            throughput *= trans;
        }

        vec3 albedo = vec3(0.8);
        int mat_type = 0;
        float roughness = 0.05;
        float ior = 1.5;
        float emission = 0.0;

        if (!is_tri) {
            vec4 at = rt_sphere_at(hit_idx);
            vec4 pr = rt_sphere_pr(hit_idx);
            albedo = at.xyz;
            mat_type = int(at.w + 0.5);
            roughness = pr.x;
            ior = pr.y;
            emission = pr.z;
        } else if (hit_idx < u_material_count) {
            vec4 at = rt_mat_at(hit_idx);
            vec4 pr = rt_mat_pr(hit_idx);
            vec4 tr = rt_mat_tr(hit_idx);
            vec4 er = rt_mat_er(hit_idx);
            albedo = at.xyz;
            mat_type = int(at.w + 0.5);
            roughness = pr.x;
            ior = pr.y;
            emission = pr.z;
            int tflags = int(pr.w + 0.5);
            if ((tflags & 1) != 0) {
                vec2 wrapped = fract(hit_uv);
                wrapped.y = 1.0 - wrapped.y; // PNG rows are top-down
                vec3 tex_c;
                if (hit_idx == u_detail_mat) {
                    float w_rem = 1.0;
                    vec3 acc = vec3(0.0);
                    if (u_detail_rect.z > 0.0) {
                        vec2 duv = (wrapped - u_detail_rect.xy) / u_detail_rect.zw;
                        if (duv.x >= 0.0 && duv.x <= 1.0 && duv.y >= 0.0 && duv.y <= 1.0) {
                            float e = min(min(duv.x, 1.0 - duv.x), min(duv.y, 1.0 - duv.y));
                            float a = smoothstep(0.0, 0.06, e);
                            acc += texture(u_detail_tex, duv).rgb * (w_rem * a);
                            w_rem *= (1.0 - a);
                        }
                    }
                    if (w_rem > 0.001 && u_detail_rect1.z > 0.0) {
                        vec2 duv = (wrapped - u_detail_rect1.xy) / u_detail_rect1.zw;
                        if (duv.x >= 0.0 && duv.x <= 1.0 && duv.y >= 0.0 && duv.y <= 1.0) {
                            float e = min(min(duv.x, 1.0 - duv.x), min(duv.y, 1.0 - duv.y));
                            float a = smoothstep(0.0, 0.06, e);
                            acc += texture(u_detail_tex1, duv).rgb * (w_rem * a);
                            w_rem *= (1.0 - a);
                        }
                    }
                    if (w_rem > 0.001 && u_detail_rect2.z > 0.0) {
                        vec2 duv = (wrapped - u_detail_rect2.xy) / u_detail_rect2.zw;
                        if (duv.x >= 0.0 && duv.x <= 1.0 && duv.y >= 0.0 && duv.y <= 1.0) {
                            float e = min(min(duv.x, 1.0 - duv.x), min(duv.y, 1.0 - duv.y));
                            float a = smoothstep(0.0, 0.06, e);
                            acc += texture(u_detail_tex2, duv).rgb * (w_rem * a);
                            w_rem *= (1.0 - a);
                        }
                    }
                    if (w_rem > 0.001) {
                        acc += texture(u_tex_atlas, tr.xy + wrapped * tr.zw).rgb * w_rem;
                    }
                    tex_c = acc;
                } else {
                    tex_c = texture(u_tex_atlas, tr.xy + wrapped * tr.zw).rgb;
                }
                albedo *= pow(max(tex_c, vec3(0.0)), vec3(2.2));
            }
            if ((tflags & 2) != 0) {
                vec2 wrapped = fract(hit_uv);
                wrapped.y = 1.0 - wrapped.y; // PNG rows are top-down
                vec3 em_c = texture(u_tex_atlas, er.xy + wrapped * er.zw).rgb;
                vec3 em_add = throughput * pow(max(em_c, vec3(0.0)), vec3(2.2)) * emission;
                radiance += (bounce == 0) ? em_add : min(em_add, vec3(5.5));
            }
        }

        if (mat_type == 2) {
            vec3 em_add = throughput * albedo * emission;
            radiance += (bounce == 0) ? em_add : min(em_add, vec3(5.5));
            break;
        } else if (mat_type == 0) {
            if (u_sun_direct > 0.0) {
                vec3 ldir = normalize(sun_dir_n + random_unit_vector(rng) * 0.012);
                float ndotl = dot(hit_n, ldir);
                if (ndotl > 0.0 && !is_occluded(hit_pos + hit_n * 0.0025, ldir)) {
                    radiance += throughput * albedo * (ndotl * 0.318309886) * sun_col * u_sun_direct;
                }
            }
            vec3 scatter = hit_n + random_unit_vector(rng);
            if (dot(scatter, scatter) < 1e-6) scatter = hit_n;
            ro = hit_pos + hit_n * 0.0015;
            rd = normalize(scatter);
            throughput *= albedo;
            allow_sun_disc = false;
        } else if (mat_type == 1) {
            vec3 reflected = reflect(rd, hit_n) + random_unit_vector(rng) * roughness;
            if (dot(reflected, hit_n) <= 0.0) break;
            ro = hit_pos + hit_n * 0.0015;
            rd = normalize(reflected);
            throughput *= albedo;
        } else if (mat_type == 3) {
            float refraction_ratio = front ? (1.0 / ior) : ior;
            float cos_theta = min(dot(-rd, hit_n), 1.0);
            float sin_theta = sqrt(max(0.0, 1.0 - cos_theta * cos_theta));
            if (refraction_ratio * sin_theta > 1.0 || schlick(cos_theta, refraction_ratio) > rand01(rng)) {
                rd = normalize(reflect(rd, hit_n));
                ro = hit_pos + hit_n * 0.0015;
            } else {
                rd = normalize(refract(rd, hit_n, refraction_ratio));
                ro = hit_pos - hit_n * 0.0015;
            }
            throughput *= albedo;
        } else if (mat_type == 4) {
            float cos_theta = min(dot(-rd, hit_n), 1.0);
            float f = schlick(cos_theta, 1.0 / max(ior, 1.01));
            float reflect_prob = clamp(f, 0.04, 0.96);
            if (rand01(rng) < reflect_prob) {
                vec3 reflected = reflect(rd, hit_n) + random_unit_vector(rng) * roughness;
                if (dot(reflected, hit_n) <= 0.0) reflected = reflect(rd, hit_n);
                ro = hit_pos + hit_n * 0.0015;
                rd = normalize(reflected);
                throughput *= mix(vec3(1.0), albedo, 0.18);
            } else {
                if (u_sun_direct > 0.0) {
                    vec3 ldir = normalize(sun_dir_n + random_unit_vector(rng) * 0.012);
                    float ndotl = dot(hit_n, ldir);
                    if (ndotl > 0.0 && !is_occluded(hit_pos + hit_n * 0.0025, ldir)) {
                        radiance += throughput * albedo * (ndotl * 0.318309886) * sun_col * u_sun_direct;
                    }
                }
                vec3 scatter = hit_n + random_unit_vector(rng);
                if (dot(scatter, scatter) < 1e-6) scatter = hit_n;
                ro = hit_pos + hit_n * 0.0015;
                rd = normalize(scatter);
                throughput *= albedo;
                allow_sun_disc = false;
            }
        } else {
            break;
        }
        if (bounce >= 2 && bounce + 1 < u_max_bounces) {
            float p = clamp(max(throughput.x, max(throughput.y, throughput.z)), 0.10, 0.95);
            if (rand01(rng) > p) break;
            throughput *= (1.0 / p);
        }
    }
    if (any(isnan(radiance)) || any(isinf(radiance))) return vec3(0.0);
    return clamp(radiance, vec3(0.0), vec3(20.0));
}
)";
// RT_GLSL_END:pathtrace_core

[[nodiscard]] inline std::string build_compute_interactive_shader() {
    std::string s;
    s.reserve(8192);
    s += "#version 430 core\n"
         "layout(local_size_x = 8, local_size_y = 8) in;\n"
         "layout(rgba32f, binding = 0) uniform image2D u_accum;\n"
         "uniform int u_frame_index;\n";
    s += kGlslSceneUniforms;
    s += kGlslSsboStorage;
    s += kGlslPathTraceCore;
    s += R"(void main() {
    ivec2 px = ivec2(gl_GlobalInvocationID.xy);
    ivec2 size = imageSize(u_accum);
    if (px.x >= size.x || px.y >= size.y) return;

    uint rng = rt_init_rng(px, u_frame_index);
    vec2 uv = (vec2(px) + rt_subpixel_jitter(px, u_frame_index)) / vec2(size);
    vec3 ro = u_cam_origin_fov.xyz;
    vec3 rd = rt_primary_ray_dir(uv);
    vec3 sample_color = trace_ray(ro, rd, rng);

    vec3 accum = sample_color;
    if (u_frame_index > 0) {
        vec3 prev = imageLoad(u_accum, px).rgb;
        accum = mix(prev, sample_color, 1.0 / float(u_frame_index + 1));
    }
    imageStore(u_accum, px, vec4(accum, 1.0));
}
)";
    return s;
}

[[nodiscard]] inline std::string build_compute_batch_shader() {
    std::string s;
    s.reserve(8192);
    s += "#version 430 core\n"
         "layout(local_size_x = 8, local_size_y = 8) in;\n"
         "layout(rgba32f, binding = 0) uniform image2D u_accum;\n"
         "uniform int u_sample_start;\n"
         "uniform int u_sample_count;\n";
    s += kGlslSceneUniforms;
    s += kGlslSsboStorage;
    s += kGlslPathTraceCore;
    s += R"(void main() {
    ivec2 px = ivec2(gl_GlobalInvocationID.xy);
    ivec2 size = imageSize(u_accum);
    if (px.x >= size.x || px.y >= size.y) return;

    vec3 ro = u_cam_origin_fov.xyz;
    vec3 sum = vec3(0.0);
    for (int s = 0; s < u_sample_count; ++s) {
        int sidx = u_sample_start + s;
        uint rng = rt_init_rng(px, sidx);
        vec2 uv = (vec2(px) + rt_subpixel_jitter(px, sidx)) / vec2(size);
        sum += trace_ray(ro, rt_primary_ray_dir(uv), rng);
    }
    vec3 prev = (u_sample_start > 0) ? imageLoad(u_accum, px).rgb : vec3(0.0);
    imageStore(u_accum, px, vec4(prev + sum, 1.0));
}
)";
    return s;
}

[[nodiscard]] inline std::string build_fragment_batch_shader() {
    std::string s;
    s.reserve(8192);
    s += "#version 330 core\n"
         "out vec4 frag_color;\n"
         "uniform vec2 u_res;\n"
         "uniform int u_sample_start;\n"
         "uniform int u_sample_count;\n";
    s += kGlslSceneUniforms;
    s += kGlslTexelStorage;
    s += kGlslPathTraceCore;
    s += R"(void main() {
    ivec2 px = ivec2(gl_FragCoord.xy);
    vec3 ro = u_cam_origin_fov.xyz;
    vec3 sum = vec3(0.0);
    for (int s = 0; s < u_sample_count; ++s) {
        int sidx = u_sample_start + s;
        uint rng = rt_init_rng(px, sidx);
        vec2 uv = (vec2(px) + rt_subpixel_jitter(px, sidx)) / u_res;
        sum += trace_ray(ro, rt_primary_ray_dir(uv), rng);
    }
    frag_color = vec4(sum, 1.0);
}
)";
    return s;
}

[[nodiscard]] inline std::string build_fullscreen_vert_330() {
    std::string s = "#version 330 core\nvoid main() {\n";
    s += kGlslFullscreenVertBody;
    s += "}\n";
    return s;
}

[[nodiscard]] inline std::string build_compute_sparse_clear_shader() {
    return R"(#version 430 core
layout(local_size_x = 8, local_size_y = 8) in;
layout(std430, binding = 6) writeonly buffer SparseAccumBuf {
    uint accum_px[];
};
layout(r32ui, binding = 0) writeonly uniform uimage2D u_depth;
layout(r32ui, binding = 1) writeonly uniform uimage2D u_obj_id;
uniform int u_width;
uniform int u_height;
void main() {
    ivec2 px = ivec2(gl_GlobalInvocationID.xy);
    if (px.x >= u_width || px.y >= u_height) return;
    uint base = uint(px.y * u_width + px.x) * 4u;
    accum_px[base + 0u] = 0u;
    accum_px[base + 1u] = 0u;
    accum_px[base + 2u] = 0u;
    accum_px[base + 3u] = 0u;
    imageStore(u_depth, px, uvec4(0x7F800000u, 0u, 0u, 0u));
    imageStore(u_obj_id, px, uvec4(0u, 0u, 0u, 0u));
}
)";
}

[[nodiscard]] inline std::string build_compute_sparse_reproject_shader() {
    return R"(#version 430 core
layout(local_size_x = 8, local_size_y = 8) in;
layout(std430, binding = 6) readonly buffer PrevAccumBuf {
    uvec4 prev_accum[];
};
layout(std430, binding = 7) buffer CurAccumBuf {
    uint cur_accum[];
};
uniform usampler2D u_prev_depth;
uniform usampler2D u_prev_obj_id;
layout(r32ui, binding = 0) uniform uimage2D u_cur_depth;
layout(r32ui, binding = 1) writeonly uniform uimage2D u_cur_obj_id;
uniform int u_width;
uniform int u_height;
uniform int u_frame_seed;
uniform vec4 u_prev_cam_origin_fov;
uniform vec4 u_prev_cam_forward_aspect;
uniform vec4 u_prev_cam_right;
uniform vec4 u_prev_cam_up;
uniform vec4 u_cur_cam_origin_fov;
uniform vec4 u_cur_cam_forward_aspect;
uniform vec4 u_cur_cam_right;
uniform vec4 u_cur_cam_up;

uint rt_hash_u32(uint x) {
    x ^= x >> 16u;
    x *= 0x7feb352du;
    x ^= x >> 15u;
    x *= 0x846ca68bu;
    x ^= x >> 16u;
    return x;
}

void main() {
    ivec2 prev_px = ivec2(gl_GlobalInvocationID.xy);
    if (prev_px.x >= u_width || prev_px.y >= u_height) return;

    uint idx = uint(prev_px.y * u_width + prev_px.x);
    uvec4 pv = prev_accum[idx];
    uint cnt = pv.w;
    if (cnt == 0u) return;

    uint d_bits = texelFetch(u_prev_depth, prev_px, 0).r;
    if (d_bits == 0x7F800000u) return;
    uint prev_oid = texelFetch(u_prev_obj_id, prev_px, 0).r;
    bool is_decal = (d_bits & 1u) != 0u;
    float d = uintBitsToFloat(d_bits & 0xFFFFFFFEu);

    // Retain ~75% of previous color history to age out stale shading, while keeping 100% of reprojected depth.
    uint h = rt_hash_u32(uint(prev_px.x) * 1973u ^ uint(prev_px.y) * 9277u ^ uint(u_frame_seed) * 26699u);
    bool keep_color = (h & 3u) != 0u;

    vec2 prev_uv = (vec2(prev_px) + 0.5) / vec2(float(u_width), float(u_height));
    vec2 pndc = prev_uv * 2.0 - 1.0;
    float p_half_h = tan(radians(u_prev_cam_origin_fov.w) * 0.5);
    float p_half_w = p_half_h * u_prev_cam_forward_aspect.w;
    vec3 prev_rd = normalize(u_prev_cam_forward_aspect.xyz +
                             u_prev_cam_right.xyz * (pndc.x * p_half_w) +
                             u_prev_cam_up.xyz * (pndc.y * p_half_h));

    bool is_sky = (d >= 1e15);
    vec3 dir_from_cur;
    float new_d;
    if (is_sky) {
        dir_from_cur = prev_rd;
        new_d = 1e20;
    } else {
        vec3 world_pos = u_prev_cam_origin_fov.xyz + prev_rd * d;
        vec3 rel = world_pos - u_cur_cam_origin_fov.xyz;
        new_d = length(rel);
        if (new_d < 1e-4) return;
        dir_from_cur = rel / new_d;
    }

    float z = dot(dir_from_cur, u_cur_cam_forward_aspect.xyz);
    if (z <= 1e-4) return;
    float c_half_h = tan(radians(u_cur_cam_origin_fov.w) * 0.5);
    float c_half_w = c_half_h * u_cur_cam_forward_aspect.w;
    float ndc_x = dot(dir_from_cur, u_cur_cam_right.xyz) / (z * c_half_w);
    float ndc_y = dot(dir_from_cur, u_cur_cam_up.xyz) / (z * c_half_h);
    vec2 cur_uv = vec2(ndc_x, ndc_y) * 0.5 + 0.5;
    if (cur_uv.x < 0.0 || cur_uv.x >= 1.0 || cur_uv.y < 0.0 || cur_uv.y >= 1.0) return;

    ivec2 new_px = ivec2(cur_uv * vec2(float(u_width), float(u_height)));
    if (new_px.x < 0 || new_px.x >= u_width || new_px.y < 0 || new_px.y >= u_height) return;

    uint new_d_bits = (is_sky ? floatBitsToUint(1e20) : floatBitsToUint(new_d)) & 0xFFFFFFFEu;
    if (is_decal && !is_sky) new_d_bits |= 1u;
    uint old_d_bits = imageAtomicMin(u_cur_depth, new_px, new_d_bits);
    if (new_d_bits > old_d_bits) return;
    imageStore(u_cur_obj_id, new_px, uvec4(prev_oid, 0u, 0u, 0u));
    if (!keep_color) return;

    float inv_cnt = 1.0 / float(cnt);
    uint nr = uint(float(pv.x) * inv_cnt + 0.5);
    uint ng = uint(float(pv.y) * inv_cnt + 0.5);
    uint nb = uint(float(pv.z) * inv_cnt + 0.5);
    uint dst_base = uint(new_px.y * u_width + new_px.x) * 4u;
    atomicExchange(cur_accum[dst_base + 0u], nr);
    atomicExchange(cur_accum[dst_base + 1u], ng);
    atomicExchange(cur_accum[dst_base + 2u], nb);
    atomicExchange(cur_accum[dst_base + 3u], 1u);
}
)";
}

[[nodiscard]] inline std::string build_compute_sparse_scatter_shader() {
    std::string s;
    s.reserve(8192);
    s += "#version 430 core\n"
         "layout(local_size_x = 8, local_size_y = 8) in;\n"
         "layout(r32ui, binding = 0) uniform uimage2D u_depth_out;\n"
         "layout(r32ui, binding = 1) writeonly uniform uimage2D u_obj_id_out;\n"
         "layout(std430, binding = 6) buffer SparseAccumBuf {\n"
         "    uint accum_px[];\n"
         "};\n"
         "uniform int u_grid_w;\n"
         "uniform int u_grid_h;\n"
         "uniform int u_width;\n"
         "uniform int u_height;\n"
         "uniform int u_frame_seed;\n";
    s += kGlslSceneUniforms;
    s += kGlslSsboStorage;
    s += kGlslPathTraceCore;
    s += R"(void main() {
    ivec2 cell = ivec2(gl_GlobalInvocationID.xy);
    if (cell.x >= u_grid_w || cell.y >= u_grid_h) return;

    uint seed_f = rt_hash_u32(uint(u_frame_seed) * 747796405u + 2891336453u);
    uint rng = rt_hash_u32(uint(cell.x) * 1973u ^ uint(cell.y) * 9277u ^ seed_f);
    // Stratified 2D jitter: randomized inside each cell so 8x8 workgroups stay FOV-coherent.
    vec2 uv = (vec2(cell) + vec2(rand01(rng), rand01(rng))) / vec2(float(u_grid_w), float(u_grid_h));
    vec3 ro = u_cam_origin_fov.xyz;
    vec3 rd = rt_primary_ray_dir(uv);
    vec3 col = trace_ray(ro, rd, rng);

    ivec2 px = clamp(ivec2(uv * vec2(float(u_width), float(u_height))),
                     ivec2(0), ivec2(u_width - 1, u_height - 1));
    uint d_packed = (floatBitsToUint(g_first_hit_t) & 0xFFFFFFFEu) |
                    ((g_first_hit_is_decal && g_first_hit_t < 1e15) ? 1u : 0u);
    uint old_d = imageAtomicMin(u_depth_out, px, d_packed);
    if (d_packed <= old_d) {
        imageStore(u_obj_id_out, px, uvec4(g_first_hit_obj_id, 0u, 0u, 0u));
    }
    uint base = uint(px.y * u_width + px.x) * 4u;
    atomicAdd(accum_px[base + 0u], uint(clamp(col.r, 0.0, 20.0) * 4096.0 + 0.5));
    atomicAdd(accum_px[base + 1u], uint(clamp(col.g, 0.0, 20.0) * 4096.0 + 0.5));
    atomicAdd(accum_px[base + 2u], uint(clamp(col.b, 0.0, 20.0) * 4096.0 + 0.5));
    atomicAdd(accum_px[base + 3u], 1u);
}
)";
    return s;
}

[[nodiscard]] inline std::string build_compute_pull_ssbo_shader() {
    return R"(#version 430 core
layout(local_size_x = 8, local_size_y = 8) in;
layout(std430, binding = 6) readonly buffer SparseAccumBuf {
    uvec4 accum_px[];
};
layout(rgba16f, binding = 0) writeonly uniform image2D u_dst;
uniform int u_src_w;
uniform int u_src_h;
uniform int u_dst_w;
uniform int u_dst_h;
void main() {
    ivec2 dst_px = ivec2(gl_GlobalInvocationID.xy);
    if (dst_px.x >= u_dst_w || dst_px.y >= u_dst_h) return;

    ivec2 base_px = dst_px * 2;
    vec3 sum_rgb = vec3(0.0);
    int known_cnt = 0;
    for (int dy = 0; dy < 2; ++dy) {
        int sy = base_px.y + dy;
        if (sy >= u_src_h) continue;
        int row = sy * u_src_w;
        for (int dx = 0; dx < 2; ++dx) {
            int sx = base_px.x + dx;
            if (sx >= u_src_w) continue;
            uvec4 v = accum_px[row + sx];
            if (v.w > 0u) {
                float inv = 1.0 / (4096.0 * float(v.w));
                sum_rgb += vec3(v.xyz) * inv;
                known_cnt += 1;
            }
        }
    }
    if (known_cnt > 0) {
        float out_a = float(known_cnt) * 0.25;
        vec3 mean_rgb = sum_rgb / float(known_cnt);
        imageStore(u_dst, dst_px, vec4(mean_rgb * out_a, out_a));
    } else {
        imageStore(u_dst, dst_px, vec4(0.0));
    }
}
)";
}

[[nodiscard]] inline std::string build_compute_pyr_bottom_shader() {
    return R"(#version 430 core
layout(local_size_x = 16, local_size_y = 16) in;
layout(rgba16f, binding = 0) uniform image2D u_io;
uniform int u_w;
uniform int u_h;

shared vec4 s0[32][32];
shared vec4 s1[16][16];
shared vec4 s2[8][8];
shared vec4 s3[4][4];
shared vec4 s4[2][2];
shared vec4 s5;

vec4 pull4(vec4 a, vec4 b, vec4 c, vec4 d) {
    vec4 acc = a + b + c + d;
    if (acc.a > 1e-6) {
        float out_a = min(acc.a, 1.0);
        return vec4((acc.rgb / acc.a) * out_a, out_a);
    }
    return vec4(0.0);
}

vec4 push1(vec4 fine, vec4 coarse) {
    vec3 c_rgb = (coarse.a > 1e-5) ? (coarse.rgb / coarse.a) : vec3(0.0);
    vec3 m_rgb = c_rgb * (1.0 - fine.a) + fine.rgb;
    float out_a = max(fine.a, coarse.a);
    return vec4(m_rgb * out_a, out_a);
}

void main() {
    int lx = int(gl_LocalInvocationID.x);
    int ly = int(gl_LocalInvocationID.y);
    int x0 = lx * 2;
    int y0 = ly * 2;

    s0[y0 + 0][x0 + 0] = (x0 + 0 < u_w && y0 + 0 < u_h) ? imageLoad(u_io, ivec2(x0 + 0, y0 + 0)) : vec4(0.0);
    s0[y0 + 0][x0 + 1] = (x0 + 1 < u_w && y0 + 0 < u_h) ? imageLoad(u_io, ivec2(x0 + 1, y0 + 0)) : vec4(0.0);
    s0[y0 + 1][x0 + 0] = (x0 + 0 < u_w && y0 + 1 < u_h) ? imageLoad(u_io, ivec2(x0 + 0, y0 + 1)) : vec4(0.0);
    s0[y0 + 1][x0 + 1] = (x0 + 1 < u_w && y0 + 1 < u_h) ? imageLoad(u_io, ivec2(x0 + 1, y0 + 1)) : vec4(0.0);
    barrier();

    s1[ly][lx] = pull4(s0[y0 + 0][x0 + 0], s0[y0 + 0][x0 + 1], s0[y0 + 1][x0 + 0], s0[y0 + 1][x0 + 1]);
    barrier();

    if (lx < 8 && ly < 8) {
        s2[ly][lx] = pull4(s1[y0 + 0][x0 + 0], s1[y0 + 0][x0 + 1], s1[y0 + 1][x0 + 0], s1[y0 + 1][x0 + 1]);
    }
    barrier();

    if (lx < 4 && ly < 4) {
        s3[ly][lx] = pull4(s2[y0 + 0][x0 + 0], s2[y0 + 0][x0 + 1], s2[y0 + 1][x0 + 0], s2[y0 + 1][x0 + 1]);
    }
    barrier();

    if (lx < 2 && ly < 2) {
        s4[ly][lx] = pull4(s3[y0 + 0][x0 + 0], s3[y0 + 0][x0 + 1], s3[y0 + 1][x0 + 0], s3[y0 + 1][x0 + 1]);
    }
    barrier();

    if (lx == 0 && ly == 0) {
        s5 = pull4(s4[0][0], s4[0][1], s4[1][0], s4[1][1]);
    }
    barrier();

    if (lx < 2 && ly < 2) {
        s4[ly][lx] = push1(s4[ly][lx], s5);
    }
    barrier();

    if (lx < 4 && ly < 4) {
        s3[ly][lx] = push1(s3[ly][lx], s4[ly >> 1][lx >> 1]);
    }
    barrier();

    if (lx < 8 && ly < 8) {
        s2[ly][lx] = push1(s2[ly][lx], s3[ly >> 1][lx >> 1]);
    }
    barrier();

    s1[ly][lx] = push1(s1[ly][lx], s2[ly >> 1][lx >> 1]);
    barrier();

    vec4 c = s1[ly][lx];
    if (x0 + 0 < u_w && y0 + 0 < u_h) imageStore(u_io, ivec2(x0 + 0, y0 + 0), push1(s0[y0 + 0][x0 + 0], c));
    if (x0 + 1 < u_w && y0 + 0 < u_h) imageStore(u_io, ivec2(x0 + 1, y0 + 0), push1(s0[y0 + 0][x0 + 1], c));
    if (x0 + 0 < u_w && y0 + 1 < u_h) imageStore(u_io, ivec2(x0 + 0, y0 + 1), push1(s0[y0 + 1][x0 + 0], c));
    if (x0 + 1 < u_w && y0 + 1 < u_h) imageStore(u_io, ivec2(x0 + 1, y0 + 1), push1(s0[y0 + 1][x0 + 1], c));
}
)";
}

[[nodiscard]] inline std::string build_compute_pull_shader() {
    return R"(#version 430 core
layout(local_size_x = 8, local_size_y = 8) in;
uniform sampler2D u_src;
layout(rgba16f, binding = 0) writeonly uniform image2D u_dst;
uniform int u_src_w;
uniform int u_src_h;
uniform int u_dst_w;
uniform int u_dst_h;
void main() {
    ivec2 dst_px = ivec2(gl_GlobalInvocationID.xy);
    if (dst_px.x >= u_dst_w || dst_px.y >= u_dst_h) return;

    // 4 hardware bilinear taps on premultiplied RGBA reproduce the exact (1,3,3,1)^2 tent filter.
    vec2 inv_src = 1.0 / vec2(float(u_src_w), float(u_src_h));
    vec2 b = vec2(dst_px * 2);
    vec4 acc = textureLod(u_src, (b + vec2(0.25, 0.25)) * inv_src, 0.0)
             + textureLod(u_src, (b + vec2(1.75, 0.25)) * inv_src, 0.0)
             + textureLod(u_src, (b + vec2(0.25, 1.75)) * inv_src, 0.0)
             + textureLod(u_src, (b + vec2(1.75, 1.75)) * inv_src, 0.0);
    if (acc.a > 1e-6) {
        float out_a = min(acc.a, 1.0);
        vec3 mean_rgb = acc.rgb / acc.a;
        imageStore(u_dst, dst_px, vec4(mean_rgb * out_a, out_a));
    } else {
        imageStore(u_dst, dst_px, vec4(0.0));
    }
}
)";
}

[[nodiscard]] inline std::string build_compute_push_shader() {
    return R"(#version 430 core
layout(local_size_x = 8, local_size_y = 8) in;
uniform sampler2D u_coarse;
layout(rgba16f, binding = 0) uniform image2D u_dst;
uniform int u_dst_w;
uniform int u_dst_h;
void main() {
    ivec2 px = ivec2(gl_GlobalInvocationID.xy);
    if (px.x >= u_dst_w || px.y >= u_dst_h) return;
    vec2 uv = (vec2(px) + 0.5) / vec2(float(u_dst_w), float(u_dst_h));
    vec4 c_raw = textureLod(u_coarse, uv, 0.0);
    vec3 coarse_rgb = (c_raw.a > 1e-5) ? (c_raw.rgb / c_raw.a) : vec3(0.0);
    vec4 cur = imageLoad(u_dst, px);
    vec3 mean_rgb = coarse_rgb * (1.0 - cur.a) + cur.rgb;
    float out_a = max(cur.a, c_raw.a);
    imageStore(u_dst, px, vec4(mean_rgb * out_a, out_a));
}
)";
}

[[nodiscard]] inline std::string build_sparse_present_frag_shader() {
    std::string s = "#version 430 core\n"
                    "in vec2 v_uv;\n"
                    "out vec4 frag_color;\n"
                    "layout(std430, binding = 6) readonly buffer SparseAccumBuf {\n"
                    "    uvec4 accum_px[];\n"
                    "};\n"
                    "uniform sampler2D u_coarse;\n"
                    "uniform usampler2D u_depth;\n"
                    "uniform usampler2D u_obj_id;\n"
                    "uniform sampler2D u_decal_tex0;\n"
                    "uniform sampler2D u_decal_tex1;\n"
                    "uniform sampler2D u_decal_tex2;\n"
                    "uniform vec4 u_decal_rect0;\n"
                    "uniform vec4 u_decal_rect1;\n"
                    "uniform vec4 u_decal_rect2;\n"
                    "uniform vec4 u_cam_origin_fov;\n"
                    "uniform vec4 u_cam_forward_aspect;\n"
                    "uniform vec4 u_cam_right;\n"
                    "uniform vec4 u_cam_up;\n"
                    "uniform int u_decal_enabled;\n"
                    "uniform int u_hover_bld_enabled;\n"
                    "uniform int u_hover_bld_obj_id;\n"
                    "uniform vec4 u_hover_bld_box;\n"
                    "uniform vec4 u_hover_bld_rot;\n"
                    "uniform vec4 u_hover_bld_y;\n"
                    "uniform int u_width;\n"
                    "uniform int u_height;\n"
                    "uniform float u_exposure;\n"
                    "uniform int u_use_coarse;\n";
    s += kGlslAcesTonemap;
    s += R"(vec3 cam_ray_dir(ivec2 cq) {
    vec2 uv_cam = (vec2(cq) + 0.5) / vec2(float(u_width), float(u_height));
    vec2 ndc = uv_cam * 2.0 - 1.0;
    float hh = tan(radians(u_cam_origin_fov.w) * 0.5);
    float hw = hh * u_cam_forward_aspect.w;
    return normalize(u_cam_forward_aspect.xyz +
                     u_cam_right.xyz * (ndc.x * hw) +
                     u_cam_up.xyz * (ndc.y * hh));
}
bool ray_hover_obb(vec3 ro, vec3 rd, float extra_y_hi, float pad_min, out float t_enter, out float t_exit) {
    vec2 rel = ro.xz - u_hover_bld_box.xy;
    float ca = u_hover_bld_rot.x;
    float sa = u_hover_bld_rot.y;
    float pad = max(u_hover_bld_rot.z, pad_min);
    vec3 lo = vec3(rel.x * ca + rel.y * sa, ro.y, -rel.x * sa + rel.y * ca);
    vec3 ld = vec3(rd.x * ca + rd.z * sa, rd.y, -rd.x * sa + rd.z * ca);
    float y_lo = (u_hover_bld_y.y > u_hover_bld_y.x) ? (u_hover_bld_y.x - 0.02) : -0.2;
    float y_hi = (u_hover_bld_y.y > u_hover_bld_y.x) ? (u_hover_bld_y.y + extra_y_hi) : 6.0;
    vec3 bmin = vec3(-(u_hover_bld_box.z + pad), y_lo, -(u_hover_bld_box.w + pad));
    vec3 bmax = vec3( (u_hover_bld_box.z + pad), y_hi,  (u_hover_bld_box.w + pad));
    float tmin = 0.0;
    float tmax = 1e20;
    for (int i = 0; i < 3; ++i) {
        float d_i = (i == 0) ? ld.x : ((i == 1) ? ld.y : ld.z);
        float o_i = (i == 0) ? lo.x : ((i == 1) ? lo.y : lo.z);
        float mn = (i == 0) ? bmin.x : ((i == 1) ? bmin.y : bmin.z);
        float mx = (i == 0) ? bmax.x : ((i == 1) ? bmax.y : bmax.z);
        if (abs(d_i) < 1e-6) {
            if (o_i < mn || o_i > mx) return false;
        } else {
            float inv = 1.0 / d_i;
            float t0 = (mn - o_i) * inv;
            float t1 = (mx - o_i) * inv;
            if (t0 > t1) { float tmp = t0; t0 = t1; t1 = tmp; }
            tmin = max(tmin, t0);
            tmax = min(tmax, t1);
            if (tmin > tmax) return false;
        }
    }
    t_enter = tmin;
    t_exit = tmax;
    return tmax > 0.0;
}
// Why: Single predicate classifying traced pixels for both Mode A (exact procedural building ID)
//      and Mode B (non-blueprint hero landmark fallback), so sky/ground/other buildings always vote negative.
// Depends on: u_depth, u_obj_id, u_hover_bld_* uniforms.
// Used by: in_hover_bld() (parity with web/src/backend_webgpu.js).
bool is_traced_in_hover(ivec2 cq, uint db, uint oid, uint target_oid) {
    if (target_oid > 0u) {
        return oid == target_oid;
    }
    if ((db & 1u) != 0u || oid != 0u) return false;
    float hit_t = uintBitsToFloat(db & 0xFFFFFFFEu);
    if (hit_t >= 1e15) return false; // sky NEVER belongs to a hovered landmark
    vec3 wp = u_cam_origin_fov.xyz + cam_ray_dir(cq) * hit_t;
    vec2 d_xz = wp.xz - u_hover_bld_box.xy;
    float lx = d_xz.x * u_hover_bld_rot.x + d_xz.y * u_hover_bld_rot.y;
    float lz = -d_xz.x * u_hover_bld_rot.y + d_xz.y * u_hover_bld_rot.x;
    float pad = u_hover_bld_rot.z;
    if (abs(lx) > u_hover_bld_box.z + pad || abs(lz) > u_hover_bld_box.w + pad) return false;
    if (u_hover_bld_y.y > u_hover_bld_y.x && (wp.y < u_hover_bld_y.x - 0.02 || wp.y > u_hover_bld_y.y + 0.04)) return false;
    return true;
}
bool in_hover_bld(ivec2 q) {
    ivec2 cq = clamp(q, ivec2(0), ivec2(u_width - 1, u_height - 1));
    uint db = texelFetch(u_depth, cq, 0).r;
    uint oid = texelFetch(u_obj_id, cq, 0).r;
    uint target_oid = (u_hover_bld_obj_id > 0) ? uint(u_hover_bld_obj_id) : 0u;
    if (db != 0x7F800000u) {
        return is_traced_in_hover(cq, db, oid, target_oid);
    }
    // Why: Unified neighbor vote for untraced sparse pixels in BOTH Mode A and Mode B prevents
    //      the 600 m landmark OBB from lighting up empty sky (sky neighbors vote negative).
    if (u_hover_bld_box.z > 0.0) {
        float t_enter = 0.0;
        float t_exit = 0.0;
        float extra_y = (target_oid > 0u) ? 0.25 : 0.04;
        float pad_min = (target_oid > 0u) ? 0.015 : 0.0;
        if (!ray_hover_obb(u_cam_origin_fov.xyz, cam_ray_dir(cq), extra_y, pad_min, t_enter, t_exit)) return false;
    }
    float score = 0.0;
    for (int dy = -2; dy <= 2; ++dy) {
        int sy = clamp(cq.y + dy, 0, u_height - 1);
        for (int dx = -2; dx <= 2; ++dx) {
            if ((dx == 0 && dy == 0) || (abs(dx) + abs(dy) > 3)) continue;
            ivec2 sq = ivec2(clamp(cq.x + dx, 0, u_width - 1), sy);
            uint nb = texelFetch(u_depth, sq, 0).r;
            if (nb == 0x7F800000u) continue;
            uint n_oid = texelFetch(u_obj_id, sq, 0).r;
            float wt = 1.0 / float(dx * dx + dy * dy);
            score += is_traced_in_hover(sq, nb, n_oid, target_oid) ? wt : -wt;
        }
    }
    return score > 0.0;
}
void main() {
    ivec2 px = clamp(ivec2(v_uv * vec2(float(u_width), float(u_height))),
                     ivec2(0), ivec2(u_width - 1, u_height - 1));
    uvec4 cur = accum_px[px.y * u_width + px.x];
    vec3 out_rgb;
    if (cur.w > 0u) {
        float inv = 1.0 / (4096.0 * float(cur.w));
        out_rgb = vec3(cur.xyz) * inv;
    } else if (u_use_coarse != 0) {
        vec4 c_raw = textureLod(u_coarse, v_uv, 0.0);
        vec3 coarse_rgb = (c_raw.a > 1e-5) ? (c_raw.rgb / c_raw.a) : vec3(0.0);
        vec3 idw_rgb = vec3(0.0);
        float w_sum = 0.0;
        for (int dy = -1; dy <= 1; ++dy) {
            int sy = clamp(px.y + dy, 0, u_height - 1);
            int row = sy * u_width;
            for (int dx = -1; dx <= 1; ++dx) {
                if (dx == 0 && dy == 0) continue;
                int sx = clamp(px.x + dx, 0, u_width - 1);
                uvec4 sv = accum_px[row + sx];
                if (sv.w > 0u) {
                    float sinv = 1.0 / (4096.0 * float(sv.w));
                    float w = (dx == 0 || dy == 0) ? 1.0 : 0.5;
                    idw_rgb += vec3(sv.xyz) * (sinv * w);
                    w_sum += w;
                }
            }
        }
        out_rgb = coarse_rgb;
        if (w_sum > 1e-6) {
            out_rgb = mix(coarse_rgb, idw_rgb / w_sum, clamp(w_sum * 0.65, 0.0, 1.0));
        }
    } else {
        vec3 idw_rgb = vec3(0.0);
        float w_sum = 0.0;
        for (int dy = -2; dy <= 2; ++dy) {
            int sy = clamp(px.y + dy, 0, u_height - 1);
            int row = sy * u_width;
            for (int dx = -2; dx <= 2; ++dx) {
                if (dx == 0 && dy == 0) continue;
                int sx = clamp(px.x + dx, 0, u_width - 1);
                uvec4 sv = accum_px[row + sx];
                if (sv.w > 0u) {
                    float sinv = 1.0 / (4096.0 * float(sv.w));
                    float w = 1.0 / float(dx * dx + dy * dy);
                    idw_rgb += vec3(sv.xyz) * (sinv * w);
                    w_sum += w;
                }
            }
        }
        out_rgb = (w_sum > 1e-6) ? (idw_rgb / w_sum) : vec3(0.0);
    }
    vec3 srgb = tonemap_linear_to_srgb(out_rgb, u_exposure);
    if (u_decal_enabled != 0) {
        vec3 ro = u_cam_origin_fov.xyz;
        vec3 rd = cam_ray_dir(px);
        uint db = texelFetch(u_depth, px, 0).r;
        bool has_wp = false;
        vec3 wp = vec3(0.0);
        if (db != 0x7F800000u) {
            if ((db & 1u) != 0u) {
                float hit_t = uintBitsToFloat(db & 0xFFFFFFFEu);
                wp = ro + rd * hit_t;
                has_wp = true;
            }
        } else {
            float min_gnd_t = 1e30;
            vec3 gnd_wp = vec3(0.0);
            float min_occ_t = 1e30;
            for (int dy = -1; dy <= 1; ++dy) {
                int sy = clamp(px.y + dy, 0, u_height - 1);
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    int sx = clamp(px.x + dx, 0, u_width - 1);
                    uint nb = texelFetch(u_depth, ivec2(sx, sy), 0).r;
                    if (nb == 0x7F800000u) continue;
                    float nbt = uintBitsToFloat(nb & 0xFFFFFFFEu);
                    if ((nb & 1u) != 0u) {
                        if (nbt < min_gnd_t) { min_gnd_t = nbt; gnd_wp = ro + cam_ray_dir(ivec2(sx, sy)) * nbt; }
                    } else if (nbt < min_occ_t) { min_occ_t = nbt; }
                }
            }
            if (min_gnd_t > 1e29) {
                const ivec2 taps[16] = ivec2[16](
                    ivec2(-2,0), ivec2(2,0), ivec2(0,-2), ivec2(0,2),
                    ivec2(-2,-2), ivec2(2,-2), ivec2(-2,2), ivec2(2,2),
                    ivec2(-4,0), ivec2(4,0), ivec2(0,-4), ivec2(0,4),
                    ivec2(-4,-4), ivec2(4,-4), ivec2(-4,4), ivec2(4,4)
                );
                for (int ti = 0; ti < 16; ++ti) {
                    ivec2 q = clamp(px + taps[ti], ivec2(0), ivec2(u_width - 1, u_height - 1));
                    uint nb = texelFetch(u_depth, q, 0).r;
                    if (nb == 0x7F800000u) continue;
                    float nbt = uintBitsToFloat(nb & 0xFFFFFFFEu);
                    if ((nb & 1u) != 0u) {
                        if (nbt < min_gnd_t) { min_gnd_t = nbt; gnd_wp = ro + cam_ray_dir(q) * nbt; }
                    } else if (nbt < min_occ_t) { min_occ_t = nbt; }
                }
            }
            if (min_gnd_t < 1e29 && rd.y < -1e-4) {
                float t_plane = (gnd_wp.y - ro.y) / rd.y;
                if (t_plane > 0.0 && t_plane < 1e4 && min_occ_t >= t_plane - 0.02) {
                    wp = ro + rd * t_plane;
                    has_wp = true;
                }
            }
        }
        if (has_wp) {
            vec4 dec = vec4(0.0);
            float w_rem = 1.0;
            if (u_decal_rect0.z > 0.0) {
                vec2 duv = (wp.xz - u_decal_rect0.xy) * u_decal_rect0.zw;
                if (duv.x >= 0.0 && duv.x <= 1.0 && duv.y >= 0.0 && duv.y <= 1.0) {
                    float e = min(min(duv.x, 1.0 - duv.x), min(duv.y, 1.0 - duv.y));
                    float fade = smoothstep(0.0, 0.06, e);
                    vec4 s0 = textureLod(u_decal_tex0, duv, 0.0);
                    dec += s0 * (w_rem * fade);
                    w_rem *= (1.0 - fade);
                }
            }
            if (w_rem > 0.004 && u_decal_rect1.z > 0.0) {
                vec2 duv = (wp.xz - u_decal_rect1.xy) * u_decal_rect1.zw;
                if (duv.x >= 0.0 && duv.x <= 1.0 && duv.y >= 0.0 && duv.y <= 1.0) {
                    float e = min(min(duv.x, 1.0 - duv.x), min(duv.y, 1.0 - duv.y));
                    float fade = smoothstep(0.0, 0.06, e);
                    vec4 s1 = textureLod(u_decal_tex1, duv, 0.0);
                    dec += s1 * (w_rem * fade);
                    w_rem *= (1.0 - fade);
                }
            }
            if (w_rem > 0.004 && u_decal_rect2.z > 0.0) {
                vec2 duv = (wp.xz - u_decal_rect2.xy) * u_decal_rect2.zw;
                if (duv.x >= 0.0 && duv.x <= 1.0 && duv.y >= 0.0 && duv.y <= 1.0) {
                    float e = min(min(duv.x, 1.0 - duv.x), min(duv.y, 1.0 - duv.y));
                    float fade = smoothstep(0.0, 0.06, e);
                    vec4 s2 = textureLod(u_decal_tex2, duv, 0.0);
                    dec += s2 * (w_rem * fade);
                }
            }
            if (dec.a > 0.004) {
                float lum = dot(srgb, vec3(0.299, 0.587, 0.114));
                float shade = clamp(0.48 + lum * 1.40, 0.48, 1.15);
                srgb = srgb * (1.0 - clamp(dec.a, 0.0, 1.0)) + clamp(dec.rgb * shade, vec3(0.0), vec3(1.0));
            }
        }
    }
    if (u_hover_bld_enabled != 0 && in_hover_bld(px)) {
        bool is_edge = !in_hover_bld(px + ivec2(-2, 0)) ||
                       !in_hover_bld(px + ivec2(2, 0)) ||
                       !in_hover_bld(px + ivec2(0, -2)) ||
                       !in_hover_bld(px + ivec2(0, 2));
        vec3 tint = vec3(1.0, 0.84, 0.30);
        srgb = clamp(mix(srgb, tint, 0.24) + tint * 0.06, vec3(0.0), vec3(1.0));
        if (is_edge) {
            srgb = mix(srgb, vec3(1.0, 0.94, 0.48), 0.82);
        }
    }
    frag_color = vec4(srgb, 1.0);
}
)";
    return s;
}

[[nodiscard]] inline std::string build_tonemap_vert_shader() {
    std::string s = "#version 430 core\nout vec2 v_uv;\nvoid main() {\n";
    s += kGlslFullscreenVertBody;
    s += "v_uv = pos[gl_VertexID] * 0.5 + 0.5;\n}\n";
    return s;
}

[[nodiscard]] inline std::string build_tonemap_frag_shader() {
    std::string s = "#version 430 core\nin vec2 v_uv;\nout vec4 frag_color;\n"
                    "uniform sampler2D u_accum;\nuniform float u_exposure;\n";
    s += kGlslAcesTonemap;
    s += "void main() {\n"
         "    vec3 color = texture(u_accum, v_uv).rgb;\n"
         "    frag_color = vec4(tonemap_linear_to_srgb(color, u_exposure), 1.0);\n"
         "}\n";
    return s;
}

} // namespace rt::shaders
