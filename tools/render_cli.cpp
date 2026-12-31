#include "io/scene_loader.h"
#include "math/math.h"
#include "scene/scene.h"
#include "tracer/tracer.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#ifdef RT_USE_EGL
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/gl.h>

#ifndef APIENTRY
#define APIENTRY
#endif

typedef char GLchar;
typedef ptrdiff_t GLintptr;
typedef ptrdiff_t GLsizeiptr;

#ifndef GL_SHADER_STORAGE_BUFFER
#define GL_SHADER_STORAGE_BUFFER 0x90D2
#endif
#ifndef GL_DYNAMIC_DRAW
#define GL_DYNAMIC_DRAW 0x88E8
#endif
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_COMPUTE_SHADER
#define GL_COMPUTE_SHADER 0x91B9
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_INFO_LOG_LENGTH
#define GL_INFO_LOG_LENGTH 0x8B84
#endif
#ifndef GL_RGBA32F
#define GL_RGBA32F 0x8814
#endif
#ifndef GL_READ_WRITE
#define GL_READ_WRITE 0x88BA
#endif
#ifndef GL_SHADER_IMAGE_ACCESS_BARRIER_BIT
#define GL_SHADER_IMAGE_ACCESS_BARRIER_BIT 0x00000020
#endif
#ifndef GL_TEXTURE_FETCH_BARRIER_BIT
#define GL_TEXTURE_FETCH_BARRIER_BIT 0x00000008
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif
#endif // RT_USE_EGL

namespace {

enum class BackendPref { Auto, Gpu, Cpu };

[[nodiscard]] float aces_channel(float x) noexcept {
    constexpr float a = 2.51f;
    constexpr float b = 0.03f;
    constexpr float c = 2.43f;
    constexpr float d = 0.59f;
    constexpr float e = 0.14f;
    return rt::clampf((x * (a * x + b)) / (x * (c * x + d) + e), 0.0f, 1.0f);
}

[[nodiscard]] uint8_t to_srgb_byte(float linear, float exposure) noexcept {
    const float exposed = std::max(linear, 0.0f) * exposure;
    const float mapped = aces_channel(exposed);
    const float gamma = std::pow(mapped, 1.0f / 2.2f);
    return static_cast<uint8_t>(rt::clampf(gamma * 255.0f + 0.5f, 0.0f, 255.0f));
}

bool write_ppm_rgb(const std::filesystem::path& out_path,
                   int width,
                   int height,
                   std::span<const rt::Vec3> accum,
                   float exposure) {
    FILE* fp = std::fopen(out_path.string().c_str(), "wb");
    if (!fp) {
        std::fprintf(stderr, "[render_cli] Failed to open %s\n", out_path.string().c_str());
        return false;
    }

    std::fprintf(fp, "P6\n%d %d\n255\n", width, height);
    std::vector<uint8_t> row_bytes(static_cast<size_t>(width) * 3u);
    for (int py = height - 1; py >= 0; --py) {
        for (int px = 0; px < width; ++px) {
            const size_t idx = static_cast<size_t>(py) * static_cast<size_t>(width) + static_cast<size_t>(px);
            const rt::Vec3& c = accum[idx];
            row_bytes[static_cast<size_t>(px) * 3u + 0u] = to_srgb_byte(c.x, exposure);
            row_bytes[static_cast<size_t>(px) * 3u + 1u] = to_srgb_byte(c.y, exposure);
            row_bytes[static_cast<size_t>(px) * 3u + 2u] = to_srgb_byte(c.z, exposure);
        }
        if (std::fwrite(row_bytes.data(), 1u, row_bytes.size(), fp) != row_bytes.size()) {
            std::fclose(fp);
            std::fprintf(stderr, "[render_cli] Write failed for %s\n", out_path.string().c_str());
            return false;
        }
    }

    std::fclose(fp);
    return true;
}

#ifdef RT_USE_EGL

constexpr int kSamplesPerPass = 8;
constexpr int kDataTexWidth = 1024;

[[nodiscard]] bool is_software_renderer(std::string_view name) noexcept {
    std::string lower;
    lower.reserve(name.size());
    for (const char ch : name) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return lower.find("llvmpipe") != std::string::npos ||
           lower.find("softpipe") != std::string::npos ||
           lower.find("swrast") != std::string::npos ||
           lower.find("swiftshader") != std::string::npos;
}

struct EglGlFuncs {
    using PFN_glCreateShader = GLuint(APIENTRY*)(GLenum);
    using PFN_glDeleteShader = void(APIENTRY*)(GLuint);
    using PFN_glShaderSource = void(APIENTRY*)(GLuint, GLsizei, const GLchar* const*, const GLint*);
    using PFN_glCompileShader = void(APIENTRY*)(GLuint);
    using PFN_glGetShaderiv = void(APIENTRY*)(GLuint, GLenum, GLint*);
    using PFN_glGetShaderInfoLog = void(APIENTRY*)(GLuint, GLsizei, GLsizei*, GLchar*);
    using PFN_glCreateProgram = GLuint(APIENTRY*)();
    using PFN_glDeleteProgram = void(APIENTRY*)(GLuint);
    using PFN_glAttachShader = void(APIENTRY*)(GLuint, GLuint);
    using PFN_glLinkProgram = void(APIENTRY*)(GLuint);
    using PFN_glGetProgramiv = void(APIENTRY*)(GLuint, GLenum, GLint*);
    using PFN_glGetProgramInfoLog = void(APIENTRY*)(GLuint, GLsizei, GLsizei*, GLchar*);
    using PFN_glUseProgram = void(APIENTRY*)(GLuint);
    using PFN_glGetUniformLocation = GLint(APIENTRY*)(GLuint, const GLchar*);
    using PFN_glUniform1i = void(APIENTRY*)(GLint, GLint);
    using PFN_glUniform1f = void(APIENTRY*)(GLint, GLfloat);
    using PFN_glUniform2f = void(APIENTRY*)(GLint, GLfloat, GLfloat);
    using PFN_glUniform4f = void(APIENTRY*)(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
    using PFN_glActiveTexture = void(APIENTRY*)(GLenum);
    using PFN_glGenVertexArrays = void(APIENTRY*)(GLsizei, GLuint*);
    using PFN_glDeleteVertexArrays = void(APIENTRY*)(GLsizei, const GLuint*);
    using PFN_glBindVertexArray = void(APIENTRY*)(GLuint);
    using PFN_glGenFramebuffers = void(APIENTRY*)(GLsizei, GLuint*);
    using PFN_glDeleteFramebuffers = void(APIENTRY*)(GLsizei, const GLuint*);
    using PFN_glBindFramebuffer = void(APIENTRY*)(GLenum, GLuint);
    using PFN_glFramebufferTexture2D = void(APIENTRY*)(GLenum, GLenum, GLenum, GLuint, GLint);
    using PFN_glCheckFramebufferStatus = GLenum(APIENTRY*)(GLenum);
    using PFN_glGenBuffers = void(APIENTRY*)(GLsizei, GLuint*);
    using PFN_glDeleteBuffers = void(APIENTRY*)(GLsizei, const GLuint*);
    using PFN_glBindBuffer = void(APIENTRY*)(GLenum, GLuint);
    using PFN_glBindBufferBase = void(APIENTRY*)(GLenum, GLuint, GLuint);
    using PFN_glBufferData = void(APIENTRY*)(GLenum, GLsizeiptr, const void*, GLenum);
    using PFN_glBindImageTexture = void(APIENTRY*)(GLuint, GLuint, GLint, GLboolean, GLint, GLenum, GLenum);
    using PFN_glDispatchCompute = void(APIENTRY*)(GLuint, GLuint, GLuint);
    using PFN_glMemoryBarrier = void(APIENTRY*)(GLbitfield);

    PFN_glCreateShader glCreateShader = nullptr;
    PFN_glDeleteShader glDeleteShader = nullptr;
    PFN_glShaderSource glShaderSource = nullptr;
    PFN_glCompileShader glCompileShader = nullptr;
    PFN_glGetShaderiv glGetShaderiv = nullptr;
    PFN_glGetShaderInfoLog glGetShaderInfoLog = nullptr;
    PFN_glCreateProgram glCreateProgram = nullptr;
    PFN_glDeleteProgram glDeleteProgram = nullptr;
    PFN_glAttachShader glAttachShader = nullptr;
    PFN_glLinkProgram glLinkProgram = nullptr;
    PFN_glGetProgramiv glGetProgramiv = nullptr;
    PFN_glGetProgramInfoLog glGetProgramInfoLog = nullptr;
    PFN_glUseProgram glUseProgram = nullptr;
    PFN_glGetUniformLocation glGetUniformLocation = nullptr;
    PFN_glUniform1i glUniform1i = nullptr;
    PFN_glUniform1f glUniform1f = nullptr;
    PFN_glUniform2f glUniform2f = nullptr;
    PFN_glUniform4f glUniform4f = nullptr;
    PFN_glActiveTexture glActiveTexture = nullptr;
    PFN_glGenVertexArrays glGenVertexArrays = nullptr;
    PFN_glDeleteVertexArrays glDeleteVertexArrays = nullptr;
    PFN_glBindVertexArray glBindVertexArray = nullptr;
    PFN_glGenFramebuffers glGenFramebuffers = nullptr;
    PFN_glDeleteFramebuffers glDeleteFramebuffers = nullptr;
    PFN_glBindFramebuffer glBindFramebuffer = nullptr;
    PFN_glFramebufferTexture2D glFramebufferTexture2D = nullptr;
    PFN_glCheckFramebufferStatus glCheckFramebufferStatus = nullptr;
    PFN_glGenBuffers glGenBuffers = nullptr;
    PFN_glDeleteBuffers glDeleteBuffers = nullptr;
    PFN_glBindBuffer glBindBuffer = nullptr;
    PFN_glBindBufferBase glBindBufferBase = nullptr;
    PFN_glBufferData glBufferData = nullptr;
    PFN_glBindImageTexture glBindImageTexture = nullptr;
    PFN_glDispatchCompute glDispatchCompute = nullptr;
    PFN_glMemoryBarrier glMemoryBarrier = nullptr;

    [[nodiscard]] bool load(bool need_compute) noexcept {
        bool ok = true;
        const auto fetch = [&](auto& fn, const char* name, bool required) {
            using FnType = std::remove_reference_t<decltype(fn)>;
            fn = reinterpret_cast<FnType>(eglGetProcAddress(name));
            if (required && !fn) {
                std::fprintf(stderr, "[render_cli] Missing GL function: %s\n", name);
                ok = false;
            }
        };
        fetch(glCreateShader, "glCreateShader", true);
        fetch(glDeleteShader, "glDeleteShader", true);
        fetch(glShaderSource, "glShaderSource", true);
        fetch(glCompileShader, "glCompileShader", true);
        fetch(glGetShaderiv, "glGetShaderiv", true);
        fetch(glGetShaderInfoLog, "glGetShaderInfoLog", true);
        fetch(glCreateProgram, "glCreateProgram", true);
        fetch(glDeleteProgram, "glDeleteProgram", true);
        fetch(glAttachShader, "glAttachShader", true);
        fetch(glLinkProgram, "glLinkProgram", true);
        fetch(glGetProgramiv, "glGetProgramiv", true);
        fetch(glGetProgramInfoLog, "glGetProgramInfoLog", true);
        fetch(glUseProgram, "glUseProgram", true);
        fetch(glGetUniformLocation, "glGetUniformLocation", true);
        fetch(glUniform1i, "glUniform1i", true);
        fetch(glUniform1f, "glUniform1f", true);
        fetch(glUniform2f, "glUniform2f", true);
        fetch(glUniform4f, "glUniform4f", true);
        fetch(glActiveTexture, "glActiveTexture", true);
        fetch(glGenVertexArrays, "glGenVertexArrays", true);
        fetch(glDeleteVertexArrays, "glDeleteVertexArrays", true);
        fetch(glBindVertexArray, "glBindVertexArray", true);
        fetch(glGenFramebuffers, "glGenFramebuffers", true);
        fetch(glDeleteFramebuffers, "glDeleteFramebuffers", true);
        fetch(glBindFramebuffer, "glBindFramebuffer", true);
        fetch(glFramebufferTexture2D, "glFramebufferTexture2D", true);
        fetch(glCheckFramebufferStatus, "glCheckFramebufferStatus", true);
        fetch(glGenBuffers, "glGenBuffers", need_compute);
        fetch(glDeleteBuffers, "glDeleteBuffers", need_compute);
        fetch(glBindBuffer, "glBindBuffer", need_compute);
        fetch(glBindBufferBase, "glBindBufferBase", need_compute);
        fetch(glBufferData, "glBufferData", need_compute);
        fetch(glBindImageTexture, "glBindImageTexture", need_compute);
        fetch(glDispatchCompute, "glDispatchCompute", need_compute);
        fetch(glMemoryBarrier, "glMemoryBarrier", need_compute);
        return ok;
    }
};

static constexpr std::string_view kComputeSrc = R"(#version 430 core
layout(local_size_x = 8, local_size_y = 8) in;

struct GpuSphere { vec4 center_radius; vec4 albedo_type; vec4 params; };
struct GpuTriangle { vec4 v0_u0; vec4 e1_v0; vec4 e2_u1; vec4 n0_v1; vec4 n1_u2; vec4 n2_v2; vec4 mat_pad; };
struct GpuBvhNode { vec4 bmin_left; vec4 bmax_count; };
struct GpuMaterial { vec4 albedo_type; vec4 params; vec4 tex_rect; };

layout(rgba32f, binding = 0) uniform image2D u_accum;
layout(std430, binding = 1) readonly buffer SphereBuffer { GpuSphere u_spheres[]; };
layout(std430, binding = 2) readonly buffer TriangleBuffer { GpuTriangle u_tris[]; };
layout(std430, binding = 3) readonly buffer BvhBuffer { GpuBvhNode u_bvh[]; };
layout(std430, binding = 4) readonly buffer MaterialBuffer { GpuMaterial u_mats[]; };

uniform sampler2D u_tex_atlas;
uniform int u_sphere_count;
uniform int u_bvh_node_count;
uniform int u_material_count;
uniform int u_sample_start;
uniform int u_sample_count;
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
    r0 *= r0;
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
vec3 trace_ray(vec3 ro, vec3 rd, inout uint rng) {
    vec3 throughput = vec3(1.0);
    vec3 radiance = vec3(0.0);
    for (int bounce = 0; bounce < u_max_bounces; ++bounce) {
        float best_t = 1e30;
        bool is_tri = false;
        int hit_idx = -1;
        vec3 hit_pos = vec3(0.0);
        vec3 hit_n = vec3(0.0, 1.0, 0.0);
        vec2 hit_uv = vec2(0.0);
        bool front = true;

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
                if (t >= 0.001 && t < best_t) {
                    best_t = t;
                    is_tri = false;
                    hit_idx = i;
                    hit_pos = ro + rd * t;
                    vec3 out_n = (hit_pos - c) / r;
                    front = dot(rd, out_n) < 0.0;
                    hit_n = front ? out_n : -out_n;
                }
            }
        }
        if (u_bvh_node_count > 0) {
            vec3 inv_rd = vec3(
                abs(rd.x) > 1e-8 ? 1.0 / rd.x : (rd.x >= 0.0 ? 1e30 : -1e30),
                abs(rd.y) > 1e-8 ? 1.0 / rd.y : (rd.y >= 0.0 ? 1e30 : -1e30),
                abs(rd.z) > 1e-8 ? 1.0 / rd.z : (rd.z >= 0.0 ? 1e30 : -1e30)
            );
            int stack[32]; int sp = 0; stack[sp++] = 0;
            while (sp > 0) {
                GpuBvhNode node = u_bvh[stack[--sp]];
                if (!hit_aabb(node.bmin_left.xyz, node.bmax_count.xyz, ro, inv_rd, best_t)) continue;
                int count = int(node.bmax_count.w + 0.5);
                int offset = int(node.bmin_left.w + 0.5);
                if (count > 0) {
                    for (int k = 0; k < count; ++k) {
                        GpuTriangle tri = u_tris[offset + k];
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
                        if (t >= 0.001 && t < best_t) {
                            float w = 1.0 - u - v;
                            vec3 out_n = normalize(tri.n0_v1.xyz * w + tri.n1_u2.xyz * u + tri.n2_v2.xyz * v);
                            best_t = t; is_tri = true; hit_idx = int(tri.mat_pad.x + 0.5);
                            hit_pos = ro + rd * t;
                            front = dot(rd, out_n) < 0.0;
                            hit_n = front ? out_n : -out_n;
                            hit_uv = vec2(tri.v0_u0.w, tri.e1_v0.w) * w + vec2(tri.e2_u1.w, tri.n0_v1.w) * u + vec2(tri.n1_u2.w, tri.n2_v2.w) * v;
                        }
                    }
                } else if (sp + 2 <= 32) {
                    stack[sp++] = offset; stack[sp++] = offset + 1;
                }
            }
        }
        if (hit_idx < 0) {
            radiance += throughput * sample_sky(rd);
            break;
        }
        vec3 albedo = vec3(0.8); int mtype = 0; float rough = 0.05; float ior = 1.5; float emis = 0.0;
        if (!is_tri) {
            GpuSphere s = u_spheres[hit_idx];
            albedo = s.albedo_type.xyz; mtype = int(s.albedo_type.w + 0.5);
            rough = s.params.x; ior = s.params.y; emis = s.params.z;
        } else if (hit_idx < u_material_count) {
            GpuMaterial m = u_mats[hit_idx];
            albedo = m.albedo_type.xyz; mtype = int(m.albedo_type.w + 0.5);
            rough = m.params.x; ior = m.params.y; emis = m.params.z;
            if (m.params.w > 0.5) {
                vec2 wuv = fract(hit_uv); wuv.y = 1.0 - wuv.y;
                vec3 tc = texture(u_tex_atlas, m.tex_rect.xy + wuv * m.tex_rect.zw).rgb;
                albedo *= pow(max(tc, vec3(0.0)), vec3(2.2));
            }
        }
        if (mtype == 2) { radiance += throughput * albedo * emis; break; }
        else if (mtype == 0) {
            vec3 sc = hit_n + random_unit_vector(rng);
            if (dot(sc, sc) < 1e-6) sc = hit_n;
            ro = hit_pos + hit_n * 0.0015; rd = normalize(sc); throughput *= albedo;
        } else if (mtype == 1) {
            vec3 refl = reflect(rd, hit_n) + random_unit_vector(rng) * rough;
            if (dot(refl, hit_n) <= 0.0) break;
            ro = hit_pos + hit_n * 0.0015; rd = normalize(refl); throughput *= albedo;
        } else if (mtype == 3) {
            float ratio = front ? (1.0 / ior) : ior;
            float ct = min(dot(-rd, hit_n), 1.0);
            float st = sqrt(max(0.0, 1.0 - ct * ct));
            if (ratio * st > 1.0 || schlick(ct, ratio) > rand01(rng)) {
                rd = normalize(reflect(rd, hit_n)); ro = hit_pos + hit_n * 0.0015;
            } else {
                rd = normalize(refract(rd, hit_n, ratio)); ro = hit_pos - hit_n * 0.0015;
            }
            throughput *= albedo;
        } else break;
    }
    if (any(isnan(radiance)) || any(isinf(radiance))) return vec3(0.0);
    return min(max(radiance, vec3(0.0)), vec3(20.0));
}

void main() {
    ivec2 px = ivec2(gl_GlobalInvocationID.xy);
    ivec2 size = imageSize(u_accum);
    if (px.x >= size.x || px.y >= size.y) return;
    float half_h = tan(radians(u_cam_origin_fov.w) * 0.5);
    float half_w = half_h * u_cam_forward_aspect.w;
    vec3 ro = u_cam_origin_fov.xyz;
    vec3 sum = vec3(0.0);
    for (int s = 0; s < u_sample_count; ++s) {
        int sidx = u_sample_start + s;
        uint rng = uint(px.x) * 1973u + uint(px.y) * 9277u + uint(sidx + 1) * 26699u;
        pcg_next(rng);
        vec2 uv = (vec2(px) + vec2(rand01(rng), rand01(rng))) / vec2(size);
        vec2 ndc = uv * 2.0 - 1.0;
        vec3 rd = normalize(u_cam_forward_aspect.xyz + u_cam_right.xyz * (ndc.x * half_w) + u_cam_up.xyz * (ndc.y * half_h));
        sum += trace_ray(ro, rd, rng);
    }
    vec3 prev = (u_sample_start > 0) ? imageLoad(u_accum, px).rgb : vec3(0.0);
    imageStore(u_accum, px, vec4(prev + sum, 1.0));
}
)";

static constexpr std::string_view kFragVertSrc = R"(#version 330 core
void main() {
    vec2 pos[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    gl_Position = vec4(pos[gl_VertexID], 0.0, 1.0);
}
)";

static constexpr std::string_view kFragTraceSrc = R"(#version 330 core
out vec4 frag_color;

uniform sampler2D u_tex_atlas;
uniform sampler2D u_sphere_tex;
uniform sampler2D u_tri_tex;
uniform sampler2D u_bvh_tex;
uniform sampler2D u_mat_tex;

uniform vec2 u_res;
uniform int u_sample_start;
uniform int u_sample_count;
uniform int u_max_bounces;
uniform float u_sky_intensity;
uniform int u_sphere_count;
uniform int u_bvh_node_count;
uniform int u_material_count;
uniform vec4 u_cam_origin_fov;
uniform vec4 u_cam_forward_aspect;
uniform vec4 u_cam_right;
uniform vec4 u_cam_up;

const float TWO_PI = 6.28318530718;

vec4 fetch_vec4(sampler2D t, int idx) {
    return texelFetch(t, ivec2(idx & 1023, idx >> 10), 0);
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
vec3 trace_ray(vec3 ro, vec3 rd, inout uint rng) {
    vec3 throughput = vec3(1.0);
    vec3 radiance = vec3(0.0);
    for (int bounce = 0; bounce < 32; ++bounce) {
        if (bounce >= u_max_bounces) break;
        float best_t = 1e30;
        bool is_tri = false;
        int hit_idx = -1;
        vec3 hit_pos = vec3(0.0);
        vec3 hit_n = vec3(0.0, 1.0, 0.0);
        vec2 hit_uv = vec2(0.0);
        bool front = true;

        for (int i = 0; i < 128; ++i) {
            if (i >= u_sphere_count) break;
            vec4 cr = fetch_vec4(u_sphere_tex, i * 3);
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
                    best_t = t; is_tri = false; hit_idx = i;
                    hit_pos = ro + rd * t;
                    vec3 out_n = (hit_pos - c) / r;
                    front = dot(rd, out_n) < 0.0;
                    hit_n = front ? out_n : -out_n;
                }
            }
        }
        if (u_bvh_node_count > 0) {
            vec3 inv_rd = vec3(
                abs(rd.x) > 1e-8 ? 1.0 / rd.x : (rd.x >= 0.0 ? 1e30 : -1e30),
                abs(rd.y) > 1e-8 ? 1.0 / rd.y : (rd.y >= 0.0 ? 1e30 : -1e30),
                abs(rd.z) > 1e-8 ? 1.0 / rd.z : (rd.z >= 0.0 ? 1e30 : -1e30)
            );
            int stack[32]; int sp = 0; stack[sp++] = 0;
            for (int iter = 0; iter < 512; ++iter) {
                if (sp <= 0) break;
                int nidx = stack[--sp];
                vec4 bmin_l = fetch_vec4(u_bvh_tex, nidx * 2);
                vec4 bmax_c = fetch_vec4(u_bvh_tex, nidx * 2 + 1);
                if (!hit_aabb(bmin_l.xyz, bmax_c.xyz, ro, inv_rd, best_t)) continue;
                int count = int(bmax_c.w + 0.5);
                int offset = int(bmin_l.w + 0.5);
                if (count > 0) {
                    for (int k = 0; k < 8; ++k) {
                        if (k >= count) break;
                        int base = (offset + k) * 7;
                        vec4 v0_u0 = fetch_vec4(u_tri_tex, base + 0);
                        vec4 e1_v0 = fetch_vec4(u_tri_tex, base + 1);
                        vec4 e2_u1 = fetch_vec4(u_tri_tex, base + 2);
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
                            vec4 n0_v1 = fetch_vec4(u_tri_tex, base + 3);
                            vec4 n1_u2 = fetch_vec4(u_tri_tex, base + 4);
                            vec4 n2_v2 = fetch_vec4(u_tri_tex, base + 5);
                            vec4 mat_p = fetch_vec4(u_tri_tex, base + 6);
                            float w = 1.0 - u - v;
                            vec3 out_n = normalize(n0_v1.xyz * w + n1_u2.xyz * u + n2_v2.xyz * v);
                            best_t = t; is_tri = true; hit_idx = int(mat_p.x + 0.5);
                            hit_pos = ro + rd * t;
                            front = dot(rd, out_n) < 0.0;
                            hit_n = front ? out_n : -out_n;
                            hit_uv = vec2(v0_u0.w, e1_v0.w) * w + vec2(e2_u1.w, n0_v1.w) * u + vec2(n1_u2.w, n2_v2.w) * v;
                        }
                    }
                } else if (sp + 2 <= 32) {
                    stack[sp++] = offset; stack[sp++] = offset + 1;
                }
            }
        }
        if (hit_idx < 0) {
            radiance += throughput * sample_sky(rd);
            break;
        }
        vec3 albedo = vec3(0.8); int mtype = 0; float rough = 0.05; float ior = 1.5; float emis = 0.0;
        if (!is_tri) {
            vec4 at = fetch_vec4(u_sphere_tex, hit_idx * 3 + 1);
            vec4 pr = fetch_vec4(u_sphere_tex, hit_idx * 3 + 2);
            albedo = at.xyz; mtype = int(at.w + 0.5);
            rough = pr.x; ior = pr.y; emis = pr.z;
        } else if (hit_idx < u_material_count) {
            vec4 at = fetch_vec4(u_mat_tex, hit_idx * 3 + 0);
            vec4 pr = fetch_vec4(u_mat_tex, hit_idx * 3 + 1);
            vec4 tr = fetch_vec4(u_mat_tex, hit_idx * 3 + 2);
            albedo = at.xyz; mtype = int(at.w + 0.5);
            rough = pr.x; ior = pr.y; emis = pr.z;
            if (pr.w > 0.5) {
                vec2 wuv = fract(hit_uv); wuv.y = 1.0 - wuv.y;
                vec3 tc = texture(u_tex_atlas, tr.xy + wuv * tr.zw).rgb;
                albedo *= pow(max(tc, vec3(0.0)), vec3(2.2));
            }
        }
        if (mtype == 2) { radiance += throughput * albedo * emis; break; }
        else if (mtype == 0) {
            vec3 sc = hit_n + random_unit_vector(rng);
            if (dot(sc, sc) < 1e-6) sc = hit_n;
            ro = hit_pos + hit_n * 0.0015; rd = normalize(sc); throughput *= albedo;
        } else if (mtype == 1) {
            vec3 refl = reflect(rd, hit_n) + random_unit_vector(rng) * rough;
            if (dot(refl, hit_n) <= 0.0) break;
            ro = hit_pos + hit_n * 0.0015; rd = normalize(refl); throughput *= albedo;
        } else if (mtype == 3) {
            float ratio = front ? (1.0 / ior) : ior;
            float ct = min(dot(-rd, hit_n), 1.0);
            float st = sqrt(max(0.0, 1.0 - ct * ct));
            if (ratio * st > 1.0 || schlick(ct, ratio) > rand01(rng)) {
                rd = normalize(reflect(rd, hit_n)); ro = hit_pos + hit_n * 0.0015;
            } else {
                rd = normalize(refract(rd, hit_n, ratio)); ro = hit_pos - hit_n * 0.0015;
            }
            throughput *= albedo;
        } else break;
    }
    if (any(isnan(radiance)) || any(isinf(radiance))) return vec3(0.0);
    return min(max(radiance, vec3(0.0)), vec3(20.0));
}

void main() {
    ivec2 px = ivec2(gl_FragCoord.xy);
    float half_h = tan(radians(u_cam_origin_fov.w) * 0.5);
    float half_w = half_h * u_cam_forward_aspect.w;
    vec3 ro = u_cam_origin_fov.xyz;
    vec3 sum = vec3(0.0);
    for (int s = 0; s < u_sample_count; ++s) {
        int sidx = u_sample_start + s;
        uint rng = uint(px.x) * 1973u + uint(px.y) * 9277u + uint(sidx + 1) * 26699u;
        pcg_next(rng);
        vec2 uv = (vec2(px) + vec2(rand01(rng), rand01(rng))) / u_res;
        vec2 ndc = uv * 2.0 - 1.0;
        vec3 rd = normalize(u_cam_forward_aspect.xyz + u_cam_right.xyz * (ndc.x * half_w) + u_cam_up.xyz * (ndc.y * half_h));
        sum += trace_ray(ro, rd, rng);
    }
    frag_color = vec4(sum, 1.0);
}
)";

[[nodiscard]] GLuint compile_shader(const EglGlFuncs& gl, GLenum type, std::string_view src) {
    const GLuint sh = gl.glCreateShader(type);
    const char* data = src.data();
    const auto len = static_cast<GLint>(src.size());
    gl.glShaderSource(sh, 1, &data, &len);
    gl.glCompileShader(sh);
    GLint ok = 0;
    gl.glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint log_len = 0;
        gl.glGetShaderiv(sh, GL_INFO_LOG_LENGTH, &log_len);
        std::vector<char> log(static_cast<size_t>(log_len > 1 ? log_len : 1));
        gl.glGetShaderInfoLog(sh, static_cast<GLsizei>(log.size()), nullptr, log.data());
        std::fprintf(stderr, "[render_cli] Shader compile error:\n%s\n", log.data());
        gl.glDeleteShader(sh);
        return 0;
    }
    return sh;
}

[[nodiscard]] GLuint link_program(const EglGlFuncs& gl, GLuint s0, GLuint s1 = 0) {
    const GLuint p = gl.glCreateProgram();
    gl.glAttachShader(p, s0);
    if (s1) gl.glAttachShader(p, s1);
    gl.glLinkProgram(p);
    GLint ok = 0;
    gl.glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint log_len = 0;
        gl.glGetProgramiv(p, GL_INFO_LOG_LENGTH, &log_len);
        std::vector<char> log(static_cast<size_t>(log_len > 1 ? log_len : 1));
        gl.glGetProgramInfoLog(p, static_cast<GLsizei>(log.size()), nullptr, log.data());
        std::fprintf(stderr, "[render_cli] Program link error:\n%s\n", log.data());
        gl.glDeleteProgram(p);
        return 0;
    }
    return p;
}

[[nodiscard]] GLuint create_rgba32f_data_tex(const void* data, size_t vec4_count) {
    const size_t safe_count = std::max(vec4_count, size_t{1});
    const int tex_h = static_cast<int>((safe_count + static_cast<size_t>(kDataTexWidth) - 1u) / static_cast<size_t>(kDataTexWidth));
    std::vector<float> padded(static_cast<size_t>(kDataTexWidth) * static_cast<size_t>(tex_h) * 4u, 0.0f);
    if (data && vec4_count > 0u) {
        std::memcpy(padded.data(), data, vec4_count * 4u * sizeof(float));
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, kDataTexWidth, tex_h, 0, GL_RGBA, GL_FLOAT, padded.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

[[nodiscard]] GLuint create_rgba8_atlas_tex(int w, int h, std::span<const uint8_t> rgba) {
    GLuint tex = 0;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

class HeadlessEglContext {
public:
    HeadlessEglContext() = default;
    ~HeadlessEglContext() noexcept { destroy(); }
    HeadlessEglContext(const HeadlessEglContext&) = delete;
    HeadlessEglContext& operator=(const HeadlessEglContext&) = delete;

    [[nodiscard]] bool init(bool allow_software) {
        auto get_plat_dpy = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
            eglGetProcAddress("eglGetPlatformDisplayEXT"));
        auto query_devs = reinterpret_cast<PFNEGLQUERYDEVICESEXTPROC>(
            eglGetProcAddress("eglQueryDevicesEXT"));

        std::vector<EGLDisplay> candidates;
        if (query_devs && get_plat_dpy) {
            EGLDeviceEXT devs[8]{};
            EGLint nd = 0;
            if (query_devs(8, devs, &nd) && nd > 0) {
                for (int i = 0; i < nd; ++i) {
                    EGLDisplay cand = get_plat_dpy(EGL_PLATFORM_DEVICE_EXT, devs[i], nullptr);
                    if (cand != EGL_NO_DISPLAY) candidates.push_back(cand);
                }
            }
        }
        if (get_plat_dpy) {
            EGLDisplay cand = get_plat_dpy(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
            if (cand != EGL_NO_DISPLAY) candidates.push_back(cand);
        }

        for (EGLDisplay cand : candidates) {
            EGLint maj = 0, min = 0;
            if (!eglInitialize(cand, &maj, &min)) continue;
            if (!eglBindAPI(EGL_OPENGL_API)) { eglTerminate(cand); continue; }
            const EGLint cfg_attr[] = {
                EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
                EGL_NONE
            };
            EGLConfig cfg = nullptr;
            EGLint nc = 0;
            if (!eglChooseConfig(cand, cfg_attr, &cfg, 1, &nc) || nc == 0) {
                eglTerminate(cand); continue;
            }

            constexpr int kVersions[2][2] = {{4, 3}, {3, 3}};
            for (const auto& ver : kVersions) {
                const EGLint ctx_attr[] = {
                    EGL_CONTEXT_MAJOR_VERSION, ver[0],
                    EGL_CONTEXT_MINOR_VERSION, ver[1],
                    EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
                    EGL_NONE
                };
                EGLContext c = eglCreateContext(cand, cfg, EGL_NO_CONTEXT, ctx_attr);
                if (!c) continue;

                EGLSurface s = EGL_NO_SURFACE;
                if (!eglMakeCurrent(cand, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) {
                    const EGLint pb_attr[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
                    s = eglCreatePbufferSurface(cand, cfg, pb_attr);
                    if (s == EGL_NO_SURFACE || !eglMakeCurrent(cand, s, s, c)) {
                        if (s != EGL_NO_SURFACE) eglDestroySurface(cand, s);
                        eglDestroyContext(cand, c);
                        continue;
                    }
                }

                const char* r = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
                const std::string r_str = r ? r : "unknown";
                if (!allow_software && is_software_renderer(r_str)) {
                    eglMakeCurrent(cand, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
                    if (s != EGL_NO_SURFACE) eglDestroySurface(cand, s);
                    eglDestroyContext(cand, c);
                    break;
                }

                const bool compute = (ver[0] > 4) || (ver[0] == 4 && ver[1] >= 3);
                if (!gl.load(compute)) {
                    eglMakeCurrent(cand, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
                    if (s != EGL_NO_SURFACE) eglDestroySurface(cand, s);
                    eglDestroyContext(cand, c);
                    continue;
                }
                dpy_ = cand; ctx_ = c; surf_ = s; has_compute_ = compute; renderer_ = r_str;
                return true;
            }
            eglTerminate(cand);
        }
        return false;
    }

    void destroy() noexcept {
        if (dpy_ != EGL_NO_DISPLAY) {
            eglMakeCurrent(dpy_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (surf_ != EGL_NO_SURFACE) eglDestroySurface(dpy_, surf_);
            if (ctx_ != EGL_NO_CONTEXT) eglDestroyContext(dpy_, ctx_);
            eglTerminate(dpy_);
            dpy_ = EGL_NO_DISPLAY; ctx_ = EGL_NO_CONTEXT; surf_ = EGL_NO_SURFACE;
        }
    }

    [[nodiscard]] bool has_compute() const noexcept { return has_compute_; }
    [[nodiscard]] const std::string& renderer() const noexcept { return renderer_; }
    EglGlFuncs gl{};

private:
    EGLDisplay dpy_ = EGL_NO_DISPLAY;
    EGLContext ctx_ = EGL_NO_CONTEXT;
    EGLSurface surf_ = EGL_NO_SURFACE;
    bool has_compute_ = false;
    std::string renderer_;
};

[[nodiscard]] std::optional<std::vector<rt::Vec3>> render_scene_gpu(
    HeadlessEglContext& egl,
    const rt::Scene& scene,
    int width,
    int height,
    int spp,
    int max_bounces,
    std::string& out_mode_label) {
    const auto& gl = egl.gl;
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const rt::GpuCamera cam = scene.camera.compute_gpu_camera(aspect);

    const size_t pixel_count = static_cast<size_t>(width) * static_cast<size_t>(height);
    std::vector<float> rgba(pixel_count * 4u, 0.0f);
    const GLuint atlas_tex = create_rgba8_atlas_tex(scene.atlas_width, scene.atlas_height, scene.atlas_rgba);

    if (egl.has_compute()) {
        const GLuint cs = compile_shader(gl, GL_COMPUTE_SHADER, kComputeSrc);
        if (!cs) { glDeleteTextures(1, &atlas_tex); return std::nullopt; }
        const GLuint prog = link_program(gl, cs);
        gl.glDeleteShader(cs);
        if (!prog) { glDeleteTextures(1, &atlas_tex); return std::nullopt; }

        auto make_ssbo = [&](const void* data, size_t bytes, size_t min_bytes) {
            GLuint b = 0;
            gl.glGenBuffers(1, &b);
            gl.glBindBuffer(GL_SHADER_STORAGE_BUFFER, b);
            if (bytes > 0u) gl.glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(bytes), data, GL_DYNAMIC_DRAW);
            else {
                std::vector<uint8_t> z(min_bytes, 0u);
                gl.glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(z.size()), z.data(), GL_DYNAMIC_DRAW);
            }
            return b;
        };

        const GLuint sph_b = make_ssbo(scene.spheres.data(), scene.spheres.size() * sizeof(rt::GpuSphere), sizeof(rt::GpuSphere));
        const GLuint tri_b = make_ssbo(scene.triangles.data(), scene.triangles.size() * sizeof(rt::GpuTriangle), sizeof(rt::GpuTriangle));
        const GLuint bvh_b = make_ssbo(scene.bvh_nodes.data(), scene.bvh_nodes.size() * sizeof(rt::GpuBvhNode), sizeof(rt::GpuBvhNode));
        const GLuint mat_b = make_ssbo(scene.materials.data(), scene.materials.size() * sizeof(rt::GpuMaterial), sizeof(rt::GpuMaterial));

        GLuint tex = 0;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, width, height, 0, GL_RGBA, GL_FLOAT, nullptr);

        GLuint fbo = 0;
        gl.glGenFramebuffers(1, &fbo);
        gl.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);

        gl.glUseProgram(prog);
        gl.glBindImageTexture(0, tex, 0, GL_FALSE, 0, GL_READ_WRITE, GL_RGBA32F);
        gl.glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, sph_b);
        gl.glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, tri_b);
        gl.glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, bvh_b);
        gl.glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, mat_b);
        gl.glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, atlas_tex);
        gl.glUniform1i(gl.glGetUniformLocation(prog, "u_tex_atlas"), 0);
        gl.glUniform1i(gl.glGetUniformLocation(prog, "u_sphere_count"), static_cast<GLint>(scene.spheres.size()));
        gl.glUniform1i(gl.glGetUniformLocation(prog, "u_bvh_node_count"), static_cast<GLint>(scene.bvh_nodes.size()));
        gl.glUniform1i(gl.glGetUniformLocation(prog, "u_material_count"), static_cast<GLint>(scene.materials.size()));
        gl.glUniform1i(gl.glGetUniformLocation(prog, "u_max_bounces"), max_bounces);
        gl.glUniform1f(gl.glGetUniformLocation(prog, "u_sky_intensity"), scene.sky_intensity);
        gl.glUniform4f(gl.glGetUniformLocation(prog, "u_cam_origin_fov"), cam.origin_fov.x, cam.origin_fov.y, cam.origin_fov.z, cam.origin_fov.w);
        gl.glUniform4f(gl.glGetUniformLocation(prog, "u_cam_forward_aspect"), cam.forward_aspect.x, cam.forward_aspect.y, cam.forward_aspect.z, cam.forward_aspect.w);
        gl.glUniform4f(gl.glGetUniformLocation(prog, "u_cam_right"), cam.right_pad.x, cam.right_pad.y, cam.right_pad.z, cam.right_pad.w);
        gl.glUniform4f(gl.glGetUniformLocation(prog, "u_cam_up"), cam.up_pad.x, cam.up_pad.y, cam.up_pad.z, cam.up_pad.w);

        const GLint u_start = gl.glGetUniformLocation(prog, "u_sample_start");
        const GLint u_count = gl.glGetUniformLocation(prog, "u_sample_count");
        const auto gx = static_cast<GLuint>((width + 7) / 8);
        const auto gy = static_cast<GLuint>((height + 7) / 8);
        int pass_idx = 0;
        for (int s = 0; s < spp; s += kSamplesPerPass) {
            gl.glUniform1i(u_start, s);
            gl.glUniform1i(u_count, std::min(kSamplesPerPass, spp - s));
            gl.glDispatchCompute(gx, gy, 1);
            gl.glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
            if ((++pass_idx % 8) == 0) glFlush();
        }
        glFinish();
        glReadPixels(0, 0, width, height, GL_RGBA, GL_FLOAT, rgba.data());

        gl.glBindFramebuffer(GL_FRAMEBUFFER, 0);
        gl.glDeleteFramebuffers(1, &fbo);
        glDeleteTextures(1, &tex);
        gl.glDeleteBuffers(1, &sph_b);
        gl.glDeleteBuffers(1, &tri_b);
        gl.glDeleteBuffers(1, &bvh_b);
        gl.glDeleteBuffers(1, &mat_b);
        gl.glDeleteProgram(prog);
        out_mode_label = "GL Compute";
    } else {
        const GLuint vs = compile_shader(gl, GL_VERTEX_SHADER, kFragVertSrc);
        const GLuint fs = compile_shader(gl, GL_FRAGMENT_SHADER, kFragTraceSrc);
        if (!vs || !fs) {
            if (vs) gl.glDeleteShader(vs);
            if (fs) gl.glDeleteShader(fs);
            glDeleteTextures(1, &atlas_tex);
            return std::nullopt;
        }
        const GLuint prog = link_program(gl, vs, fs);
        gl.glDeleteShader(vs);
        gl.glDeleteShader(fs);
        if (!prog) { glDeleteTextures(1, &atlas_tex); return std::nullopt; }

        const GLuint sph_t = create_rgba32f_data_tex(scene.spheres.data(), scene.spheres.size() * 3u);
        const GLuint tri_t = create_rgba32f_data_tex(scene.triangles.data(), scene.triangles.size() * 7u);
        const GLuint bvh_t = create_rgba32f_data_tex(scene.bvh_nodes.data(), scene.bvh_nodes.size() * 2u);
        const GLuint mat_t = create_rgba32f_data_tex(scene.materials.data(), scene.materials.size() * 3u);

        GLuint vao = 0;
        gl.glGenVertexArrays(1, &vao);

        GLuint tex = 0;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, width, height, 0, GL_RGBA, GL_FLOAT, nullptr);

        GLuint fbo = 0;
        gl.glGenFramebuffers(1, &fbo);
        gl.glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
        if (gl.glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            std::fprintf(stderr, "[render_cli] RGBA32F FBO incomplete\n");
            gl.glDeleteFramebuffers(1, &fbo);
            glDeleteTextures(1, &tex);
            glDeleteTextures(1, &sph_t);
            glDeleteTextures(1, &tri_t);
            glDeleteTextures(1, &bvh_t);
            glDeleteTextures(1, &mat_t);
            glDeleteTextures(1, &atlas_tex);
            gl.glDeleteVertexArrays(1, &vao);
            gl.glDeleteProgram(prog);
            return std::nullopt;
        }

        glViewport(0, 0, width, height);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_BLEND);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);

        gl.glUseProgram(prog);
        gl.glBindVertexArray(vao);
        gl.glActiveTexture(GL_TEXTURE0 + 0u); glBindTexture(GL_TEXTURE_2D, atlas_tex);
        gl.glActiveTexture(GL_TEXTURE0 + 1u); glBindTexture(GL_TEXTURE_2D, sph_t);
        gl.glActiveTexture(GL_TEXTURE0 + 2u); glBindTexture(GL_TEXTURE_2D, tri_t);
        gl.glActiveTexture(GL_TEXTURE0 + 3u); glBindTexture(GL_TEXTURE_2D, bvh_t);
        gl.glActiveTexture(GL_TEXTURE0 + 4u); glBindTexture(GL_TEXTURE_2D, mat_t);
        gl.glUniform1i(gl.glGetUniformLocation(prog, "u_tex_atlas"), 0);
        gl.glUniform1i(gl.glGetUniformLocation(prog, "u_sphere_tex"), 1);
        gl.glUniform1i(gl.glGetUniformLocation(prog, "u_tri_tex"), 2);
        gl.glUniform1i(gl.glGetUniformLocation(prog, "u_bvh_tex"), 3);
        gl.glUniform1i(gl.glGetUniformLocation(prog, "u_mat_tex"), 4);
        gl.glUniform2f(gl.glGetUniformLocation(prog, "u_res"), static_cast<float>(width), static_cast<float>(height));
        gl.glUniform1i(gl.glGetUniformLocation(prog, "u_max_bounces"), max_bounces);
        gl.glUniform1f(gl.glGetUniformLocation(prog, "u_sky_intensity"), scene.sky_intensity);
        gl.glUniform1i(gl.glGetUniformLocation(prog, "u_sphere_count"), static_cast<GLint>(scene.spheres.size()));
        gl.glUniform1i(gl.glGetUniformLocation(prog, "u_bvh_node_count"), static_cast<GLint>(scene.bvh_nodes.size()));
        gl.glUniform1i(gl.glGetUniformLocation(prog, "u_material_count"), static_cast<GLint>(scene.materials.size()));
        gl.glUniform4f(gl.glGetUniformLocation(prog, "u_cam_origin_fov"), cam.origin_fov.x, cam.origin_fov.y, cam.origin_fov.z, cam.origin_fov.w);
        gl.glUniform4f(gl.glGetUniformLocation(prog, "u_cam_forward_aspect"), cam.forward_aspect.x, cam.forward_aspect.y, cam.forward_aspect.z, cam.forward_aspect.w);
        gl.glUniform4f(gl.glGetUniformLocation(prog, "u_cam_right"), cam.right_pad.x, cam.right_pad.y, cam.right_pad.z, cam.right_pad.w);
        gl.glUniform4f(gl.glGetUniformLocation(prog, "u_cam_up"), cam.up_pad.x, cam.up_pad.y, cam.up_pad.z, cam.up_pad.w);

        const GLint u_start = gl.glGetUniformLocation(prog, "u_sample_start");
        const GLint u_count = gl.glGetUniformLocation(prog, "u_sample_count");
        int pass_idx = 0;
        for (int s = 0; s < spp; s += kSamplesPerPass) {
            gl.glUniform1i(u_start, s);
            gl.glUniform1i(u_count, std::min(kSamplesPerPass, spp - s));
            glDrawArrays(GL_TRIANGLES, 0, 3);
            if ((++pass_idx % 8) == 0) glFlush();
        }
        glFinish();
        glReadPixels(0, 0, width, height, GL_RGBA, GL_FLOAT, rgba.data());

        glDisable(GL_BLEND);
        gl.glBindVertexArray(0);
        gl.glBindFramebuffer(GL_FRAMEBUFFER, 0);
        gl.glDeleteFramebuffers(1, &fbo);
        glDeleteTextures(1, &tex);
        glDeleteTextures(1, &sph_t);
        glDeleteTextures(1, &tri_t);
        glDeleteTextures(1, &bvh_t);
        glDeleteTextures(1, &mat_t);
        gl.glDeleteVertexArrays(1, &vao);
        gl.glDeleteProgram(prog);
        out_mode_label = "GL Fragment FBO";
    }

    glDeleteTextures(1, &atlas_tex);
    const float inv_spp = 1.0f / static_cast<float>(spp);
    std::vector<rt::Vec3> accum(pixel_count);
    for (size_t i = 0; i < pixel_count; ++i) {
        accum[i] = rt::Vec3{rgba[i * 4u + 0u] * inv_spp, rgba[i * 4u + 1u] * inv_spp, rgba[i * 4u + 2u] * inv_spp};
    }
    return accum;
}
#endif // RT_USE_EGL

[[nodiscard]] std::vector<rt::Vec3> render_scene_cpu(
    const rt::Scene& scene,
    int width,
    int height,
    int spp,
    int max_bounces,
    unsigned int& out_threads) {
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const rt::GpuCamera cam = scene.camera.compute_gpu_camera(aspect);
    const size_t pixel_count = static_cast<size_t>(width) * static_cast<size_t>(height);
    std::vector<rt::Vec3> accum(pixel_count, rt::Vec3{0.0f, 0.0f, 0.0f});

    std::atomic<int> next_row{0};
    unsigned int num_threads = std::thread::hardware_concurrency();
    if (num_threads == 0u) num_threads = 4u;
    num_threads = std::min(num_threads, static_cast<unsigned int>(std::max(height, 1)));
    out_threads = num_threads;

    const auto worker = [&]() {
        while (true) {
            const int py = next_row.fetch_add(1, std::memory_order_relaxed);
            if (py >= height) break;
            for (int px = 0; px < width; ++px) {
                rt::Vec3 sum{0.0f, 0.0f, 0.0f};
                for (int s = 0; s < spp; ++s) {
                    sum += rt::cpu_trace_sample(scene, cam, px, py, width, height, s, max_bounces);
                }
                accum[static_cast<size_t>(py) * static_cast<size_t>(width) + static_cast<size_t>(px)] =
                    sum / static_cast<float>(spp);
            }
        }
    };

    std::vector<std::thread> threads;
    threads.reserve(num_threads);
    for (unsigned int i = 0; i < num_threads; ++i) threads.emplace_back(worker);
    for (auto& t : threads) t.join();
    return accum;
}

} // namespace

int main(int argc, char** argv) {
    std::string_view scene_arg = "all";
    std::string file_arg;
    BackendPref backend_pref = BackendPref::Auto;
    int width = 800;
    int height = 450;
    int spp = 512;
    int max_bounces = 8;
    float exposure = 1.0f;
    std::string out_dir = "docs/renders";

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        auto next_val = [&]() -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "[render_cli] Missing value for %.*s\n",
                             static_cast<int>(arg.size()), arg.data());
                std::exit(2);
            }
            return argv[++i];
        };

        if (arg == "--scene") scene_arg = next_val();
        else if (arg == "--file") file_arg = next_val();
        else if (arg == "--backend") {
            const std::string_view b(next_val());
            if (b == "auto") backend_pref = BackendPref::Auto;
            else if (b == "gpu") backend_pref = BackendPref::Gpu;
            else if (b == "cpu") backend_pref = BackendPref::Cpu;
            else { std::fprintf(stderr, "[render_cli] Unknown backend: %.*s\n", static_cast<int>(b.size()), b.data()); return 2; }
        }
        else if (arg == "--width") width = std::atoi(next_val());
        else if (arg == "--height") height = std::atoi(next_val());
        else if (arg == "--spp") spp = std::atoi(next_val());
        else if (arg == "--bounces") max_bounces = std::atoi(next_val());
        else if (arg == "--exposure") exposure = static_cast<float>(std::atof(next_val()));
        else if (arg == "--out-dir") out_dir = next_val();
        else {
            std::fprintf(stderr,
                         "Usage: render_cli [--scene <id|all> | --file <path.obj|path.scene>] "
                         "[--backend <auto|gpu|cpu>] [--width W] [--height H] [--spp N] "
                         "[--bounces B] [--exposure E] [--out-dir DIR]\n");
            return 2;
        }
    }

    if (width <= 0 || height <= 0 || spp <= 0 || max_bounces <= 0) {
        std::fprintf(stderr, "[render_cli] Invalid numeric parameters.\n");
        return 2;
    }

#ifdef RT_USE_EGL
    HeadlessEglContext egl;
    bool use_gpu = false;
    if (backend_pref != BackendPref::Cpu) {
        use_gpu = egl.init(backend_pref == BackendPref::Gpu);
        if (!use_gpu && backend_pref == BackendPref::Gpu) {
            std::fprintf(stderr, "[render_cli] ERROR: --backend gpu requested, but no EGL OpenGL context available.\n");
            return 1;
        }
    }
#else
    if (backend_pref == BackendPref::Gpu) {
        std::fprintf(stderr, "[render_cli] ERROR: built without EGL support (-DRT_USE_EGL).\n");
        return 1;
    }
#endif

    std::filesystem::create_directories(out_dir);

    auto render_one = [&](const std::string& id, const rt::Scene& scene) -> bool {
        const std::filesystem::path out_path = std::filesystem::path(out_dir) / (id + ".ppm");
        const auto t0 = std::chrono::steady_clock::now();

        std::optional<std::vector<rt::Vec3>> gpu_pixels;
        std::string gpu_label;
#ifdef RT_USE_EGL
        if (use_gpu) {
            gpu_pixels = render_scene_gpu(egl, scene, width, height, spp, max_bounces, gpu_label);
            if (!gpu_pixels && backend_pref == BackendPref::Gpu) return false;
        }
#endif
        if (gpu_pixels) {
            const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            if (!write_ppm_rgb(out_path, width, height, *gpu_pixels, exposure)) return false;
#ifdef RT_USE_EGL
            std::printf("[render_cli] GPU (%s | %s): wrote %s (%dx%d, %d spp, %d bounces, %zu tri) in %.2fs\n",
                        gpu_label.c_str(), egl.renderer().c_str(), out_path.string().c_str(),
                        width, height, spp, max_bounces, scene.triangles.size(), sec);
#endif
        } else {
            unsigned int nthreads = 0u;
            const auto cpu_pixels = render_scene_cpu(scene, width, height, spp, max_bounces, nthreads);
            const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            if (!write_ppm_rgb(out_path, width, height, cpu_pixels, exposure)) return false;
            std::printf("[render_cli] CPU (%u threads): wrote %s (%dx%d, %d spp, %d bounces, %zu tri) in %.2fs\n",
                        nthreads, out_path.string().c_str(), width, height, spp, max_bounces, scene.triangles.size(), sec);
        }
        return true;
    };

    if (!file_arg.empty()) {
        std::string err;
        auto scene = rt::load_scene_from_file(file_arg, &err);
        if (!scene) {
            std::fprintf(stderr, "[render_cli] ERROR: %s\n", err.c_str());
            return 1;
        }
        const std::string stem = std::filesystem::path(file_arg).stem().string();
        return render_one(stem, *scene) ? 0 : 1;
    }

    const auto presets = rt::get_scene_presets();
    bool rendered_any = false;
    for (const auto& preset : presets) {
        if (scene_arg != "all" && scene_arg != preset.id) continue;
        rendered_any = true;
        if (!render_one(std::string(preset.id), preset.build())) return 1;
    }
    if (!rendered_any) {
        std::fprintf(stderr, "[render_cli] Unknown scene id: %.*s\n",
                     static_cast<int>(scene_arg.size()), scene_arg.data());
        return 1;
    }
    return 0;
}
