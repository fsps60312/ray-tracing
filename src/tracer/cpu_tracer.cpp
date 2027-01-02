#include "tracer/adaptive_budget.h"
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

struct BvhStackEntry {
    int node = 0;
    float t_min = 0.0f;
};

static constexpr std::array<float, 256> kSrgbToLinear = {
    0.0000000f, 0.0000051f, 0.0000233f, 0.0000569f, 0.0001072f, 0.0001751f, 0.0002615f, 0.0003671f,
    0.0004925f, 0.0006382f, 0.0008047f, 0.0009924f, 0.0012017f, 0.0014331f, 0.0016869f, 0.0019634f,
    0.0022630f, 0.0025858f, 0.0029323f, 0.0033027f, 0.0036972f, 0.0041162f, 0.0045598f, 0.0050282f,
    0.0055217f, 0.0060406f, 0.0065850f, 0.0071550f, 0.0077510f, 0.0083731f, 0.0090215f, 0.0096963f,
    0.0103978f, 0.0111261f, 0.0118813f, 0.0126637f, 0.0134734f, 0.0143105f, 0.0151752f, 0.0160677f,
    0.0169881f, 0.0179364f, 0.0189130f, 0.0199178f, 0.0209511f, 0.0220130f, 0.0231036f, 0.0242229f,
    0.0253713f, 0.0265487f, 0.0277553f, 0.0289912f, 0.0302565f, 0.0315514f, 0.0328759f, 0.0342302f,
    0.0356144f, 0.0370285f, 0.0384727f, 0.0399472f, 0.0414519f, 0.0429870f, 0.0445526f, 0.0461488f,
    0.0477758f, 0.0494335f, 0.0511221f, 0.0528416f, 0.0545923f, 0.0563741f, 0.0581872f, 0.0600316f,
    0.0619075f, 0.0638149f, 0.0657539f, 0.0677246f, 0.0697271f, 0.0717614f, 0.0738278f, 0.0759261f,
    0.0780566f, 0.0802193f, 0.0824142f, 0.0846415f, 0.0869013f, 0.0891935f, 0.0915184f, 0.0938759f,
    0.0962661f, 0.0986892f, 0.1011452f, 0.1036341f, 0.1061561f, 0.1087111f, 0.1112994f, 0.1139209f,
    0.1165758f, 0.1192640f, 0.1219857f, 0.1247409f, 0.1275298f, 0.1303523f, 0.1332085f, 0.1360985f,
    0.1390225f, 0.1419803f, 0.1449721f, 0.1479980f, 0.1510580f, 0.1541523f, 0.1572807f, 0.1604435f,
    0.1636407f, 0.1668723f, 0.1701384f, 0.1734390f, 0.1767743f, 0.1801443f, 0.1835490f, 0.1869885f,
    0.1904629f, 0.1939722f, 0.1975164f, 0.2010957f, 0.2047101f, 0.2083597f, 0.2120444f, 0.2157644f,
    0.2195197f, 0.2233104f, 0.2271365f, 0.2309981f, 0.2348953f, 0.2388280f, 0.2427964f, 0.2468004f,
    0.2508402f, 0.2549159f, 0.2590273f, 0.2631747f, 0.2673581f, 0.2715774f, 0.2758328f, 0.2801244f,
    0.2844521f, 0.2888160f, 0.2932161f, 0.2976526f, 0.3021255f, 0.3066348f, 0.3111805f, 0.3157627f,
    0.3203815f, 0.3250370f, 0.3297290f, 0.3344578f, 0.3392233f, 0.3440257f, 0.3488648f, 0.3537409f,
    0.3586539f, 0.3636039f, 0.3685909f, 0.3736150f, 0.3786763f, 0.3837746f, 0.3889103f, 0.3940831f,
    0.3992933f, 0.4045408f, 0.4098257f, 0.4151481f, 0.4205079f, 0.4259053f, 0.4313402f, 0.4368128f,
    0.4423229f, 0.4478708f, 0.4534565f, 0.4590799f, 0.4647411f, 0.4704402f, 0.4761773f, 0.4819522f,
    0.4877652f, 0.4936162f, 0.4995053f, 0.5054325f, 0.5113978f, 0.5174014f, 0.5234432f, 0.5295232f,
    0.5356416f, 0.5417984f, 0.5479935f, 0.5542271f, 0.5604992f, 0.5668097f, 0.5731589f, 0.5795466f,
    0.5859730f, 0.5924380f, 0.5989418f, 0.6054843f, 0.6120656f, 0.6186857f, 0.6253447f, 0.6320426f,
    0.6387795f, 0.6455553f, 0.6523701f, 0.6592240f, 0.6661170f, 0.6730491f, 0.6800203f, 0.6870308f,
    0.6940805f, 0.7011695f, 0.7082978f, 0.7154654f, 0.7226725f, 0.7299189f, 0.7372048f, 0.7445302f,
    0.7518951f, 0.7592996f, 0.7667436f, 0.7742273f, 0.7817507f, 0.7893137f, 0.7969165f, 0.8045591f,
    0.8122415f, 0.8199637f, 0.8277258f, 0.8355278f, 0.8433697f, 0.8512516f, 0.8591736f, 0.8671355f,
    0.8751376f, 0.8831797f, 0.8912620f, 0.8993845f, 0.9075472f, 0.9157501f, 0.9239933f, 0.9322769f,
    0.9406007f, 0.9489649f, 0.9573696f, 0.9658147f, 0.9743002f, 0.9828263f, 0.9913928f, 1.0000000f,
};

[[nodiscard]] inline float fast_min(float a, float b) noexcept { return (a < b) ? a : b; }
[[nodiscard]] inline float fast_max(float a, float b) noexcept { return (a > b) ? a : b; }

[[nodiscard]] inline float fast_fract(float x) noexcept {
    if (std::fabs(x) > 1e7f) return x - std::floor(x);
    const int i = static_cast<int>(x);
    const float f = x - static_cast<float>(i);
    return (f < 0.0f) ? (f + 1.0f) : f;
}

[[nodiscard]] inline Vec3 make_inv_dir(const Vec3& rd) noexcept {
    return {
        std::fabs(rd.x) > 1e-8f ? (1.0f / rd.x) : (rd.x >= 0.0f ? 1e30f : -1e30f),
        std::fabs(rd.y) > 1e-8f ? (1.0f / rd.y) : (rd.y >= 0.0f ? 1e30f : -1e30f),
        std::fabs(rd.z) > 1e-8f ? (1.0f / rd.z) : (rd.z >= 0.0f ? 1e30f : -1e30f),
    };
}

[[nodiscard]] inline float hit_aabb_cpu_t(const Vec3& bmin, const Vec3& bmax,
                                          const Vec3& ro, const Vec3& inv_rd,
                                          float max_t) noexcept {
    const float t0x = (bmin.x - ro.x) * inv_rd.x;
    const float t1x = (bmax.x - ro.x) * inv_rd.x;
    const float t0y = (bmin.y - ro.y) * inv_rd.y;
    const float t1y = (bmax.y - ro.y) * inv_rd.y;
    const float t0z = (bmin.z - ro.z) * inv_rd.z;
    const float t1z = (bmax.z - ro.z) * inv_rd.z;

    const float enter = fast_max(fast_max(fast_min(t0x, t1x), fast_min(t0y, t1y)),
                                 fast_max(fast_min(t0z, t1z), 0.0001f));
    const float exit_t = fast_min(fast_min(fast_max(t0x, t1x), fast_max(t0y, t1y)),
                                  fast_min(fast_max(t0z, t1z), max_t));
    return (exit_t >= enter) ? enter : 1e30f;
}

[[nodiscard]] Vec3 sample_rgba8_linear(const uint8_t* rgba, int tex_w, int tex_h, float au, float av) noexcept {
    const int max_x = tex_w - 1;
    const int max_y = tex_h - 1;
    const float fx = clampf(au, 0.0f, 1.0f) * static_cast<float>(max_x);
    const float fy = clampf(av, 0.0f, 1.0f) * static_cast<float>(max_y);
    const int x0 = static_cast<int>(fx);
    const int y0 = static_cast<int>(fy);
    const int x1 = (x0 < max_x) ? (x0 + 1) : max_x;
    const int y1 = (y0 < max_y) ? (y0 + 1) : max_y;
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);

    const size_t w = static_cast<size_t>(tex_w);
    const size_t r0 = static_cast<size_t>(y0) * w;
    const size_t r1 = static_cast<size_t>(y1) * w;
    const size_t o00 = (r0 + static_cast<size_t>(x0)) * 4u;
    const size_t o10 = (r0 + static_cast<size_t>(x1)) * 4u;
    const size_t o01 = (r1 + static_cast<size_t>(x0)) * 4u;
    const size_t o11 = (r1 + static_cast<size_t>(x1)) * 4u;

    const float r00 = kSrgbToLinear[rgba[o00 + 0u]];
    const float g00 = kSrgbToLinear[rgba[o00 + 1u]];
    const float b00 = kSrgbToLinear[rgba[o00 + 2u]];
    const float r10 = kSrgbToLinear[rgba[o10 + 0u]];
    const float g10 = kSrgbToLinear[rgba[o10 + 1u]];
    const float b10 = kSrgbToLinear[rgba[o10 + 2u]];
    const float r01 = kSrgbToLinear[rgba[o01 + 0u]];
    const float g01 = kSrgbToLinear[rgba[o01 + 1u]];
    const float b01 = kSrgbToLinear[rgba[o01 + 2u]];
    const float r11 = kSrgbToLinear[rgba[o11 + 0u]];
    const float g11 = kSrgbToLinear[rgba[o11 + 1u]];
    const float b11 = kSrgbToLinear[rgba[o11 + 2u]];

    const float r_top = r00 + (r10 - r00) * tx;
    const float g_top = g00 + (g10 - g00) * tx;
    const float b_top = b00 + (b10 - b00) * tx;
    const float r_bot = r01 + (r11 - r01) * tx;
    const float g_bot = g01 + (g11 - g01) * tx;
    const float b_bot = b01 + (b11 - b01) * tx;
    return {r_top + (r_bot - r_top) * ty,
            g_top + (g_bot - g_top) * ty,
            b_top + (b_bot - b_top) * ty};
}

[[nodiscard]] Vec3 sample_atlas_linear(const Scene& scene, const Vec4& tex_rect, const Vec2& uv) noexcept {
    if (scene.atlas_width <= 0 || scene.atlas_height <= 0 || scene.atlas_rgba.empty()) {
        return {1.0f, 1.0f, 1.0f};
    }
    const float wu = fast_fract(uv.x);
    const float wv = 1.0f - fast_fract(uv.y); // PNG rows are top-down
    return sample_rgba8_linear(scene.atlas_rgba.data(), scene.atlas_width, scene.atlas_height,
                               tex_rect.x + wu * tex_rect.z, tex_rect.y + wv * tex_rect.w);
}

[[nodiscard]] std::optional<CpuHitInfo> intersect_scene_cpu(
    const Scene& scene, const Vec3& ro, const Vec3& rd) noexcept {
    float best_t = 1e30f;
    int best_sphere = -1;
    int best_tri = -1;
    float best_u = 0.0f;
    float best_v = 0.0f;
    bool best_is_dyn = false;
    bool best_is_inst = false;
    float best_cy = 1.0f;
    float best_sy = 0.0f;
    int best_mat_ov = -1;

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
                best_sphere = static_cast<int>(i);
                best_tri = -1;
            }
        }
    }

    const bool has_static = !scene.bvh_nodes.empty() && scene.tlas_root != 0 &&
                            (scene.bvh_nodes[0].bmin_left.x <= scene.bvh_nodes[0].bmax_count.x);
    const bool has_tlas = scene.tlas_root >= 0 &&
                          static_cast<size_t>(scene.tlas_root) < scene.bvh_nodes.size() &&
                          !scene.instances.empty();
    if (has_static || has_tlas) {
        const Vec3 inv_rd = make_inv_dir(rd);
        const auto* nodes = scene.bvh_nodes.data();
        const auto* tris = scene.triangles.data();
        std::array<BvhStackEntry, 64> stack{};

        if (has_static) {
            int sp = 0;
            const float root_t = hit_aabb_cpu_t(nodes[0].bmin_left.xyz(),
                                                nodes[0].bmax_count.xyz(),
                                                ro, inv_rd, best_t);
            if (root_t < best_t) {
                stack[static_cast<size_t>(sp++)] = {0, root_t};
            }
            while (sp > 0) {
                const BvhStackEntry cur = stack[static_cast<size_t>(--sp)];
                if (cur.t_min >= best_t) continue;
                const GpuBvhNode& node = nodes[static_cast<size_t>(cur.node)];
                const int count = static_cast<int>(node.bmax_count.w + 0.5f);
                const int offset = static_cast<int>(node.bmin_left.w + 0.5f);
                if (count > 0) {
                    for (int k = 0; k < count; ++k) {
                        const int ti = offset + k;
                        const GpuTriangle& tri = tris[static_cast<size_t>(ti)];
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
                            best_tri = ti;
                            best_u = u;
                            best_v = v;
                            best_is_inst = false;
                            best_sphere = -1;
                        }
                    }
                } else {
                    const int li = offset;
                    const int ri = offset + 1;
                    const float tl = hit_aabb_cpu_t(nodes[static_cast<size_t>(li)].bmin_left.xyz(),
                                                    nodes[static_cast<size_t>(li)].bmax_count.xyz(),
                                                    ro, inv_rd, best_t);
                    const float tr = hit_aabb_cpu_t(nodes[static_cast<size_t>(ri)].bmin_left.xyz(),
                                                    nodes[static_cast<size_t>(ri)].bmax_count.xyz(),
                                                    ro, inv_rd, best_t);
                    const bool hit_l = tl < best_t;
                    const bool hit_r = tr < best_t;
                    if (hit_l && hit_r) {
                        if (sp + 2 <= 64) {
                            if (tl < tr) {
                                stack[static_cast<size_t>(sp++)] = {ri, tr};
                                stack[static_cast<size_t>(sp++)] = {li, tl};
                            } else {
                                stack[static_cast<size_t>(sp++)] = {li, tl};
                                stack[static_cast<size_t>(sp++)] = {ri, tr};
                            }
                        }
                    } else if (hit_l) {
                        if (sp + 1 <= 64) stack[static_cast<size_t>(sp++)] = {li, tl};
                    } else if (hit_r) {
                        if (sp + 1 <= 64) stack[static_cast<size_t>(sp++)] = {ri, tr};
                    }
                }
            }
        }

        if (has_tlas) {
            const auto* insts = scene.instances.data();
            int sp = 0;
            const float tlas_t = hit_aabb_cpu_t(nodes[static_cast<size_t>(scene.tlas_root)].bmin_left.xyz(),
                                                nodes[static_cast<size_t>(scene.tlas_root)].bmax_count.xyz(),
                                                ro, inv_rd, best_t);
            if (tlas_t < best_t) {
                stack[static_cast<size_t>(sp++)] = {scene.tlas_root, tlas_t};
            }
            while (sp > 0) {
                const BvhStackEntry cur = stack[static_cast<size_t>(--sp)];
                if (cur.t_min >= best_t) continue;
                const GpuBvhNode& node = nodes[static_cast<size_t>(cur.node)];
                const int count = static_cast<int>(node.bmax_count.w + 0.5f);
                const int offset = static_cast<int>(node.bmin_left.w + 0.5f);
                if (count > 0) {
                    for (int k = 0; k < count; ++k) {
                        const GpuInstance& inst = insts[static_cast<size_t>(offset + k)];
                        const float sc = inst.pos_scale.w;
                        const float inv_s = 1.0f / fast_max(sc, 1e-5f);
                        const Vec3 d = (ro - inst.pos_scale.xyz()) * inv_s;
                        const float cy = inst.rot_blas.x;
                        const float sy = inst.rot_blas.y;
                        const Vec3 lro{d.x * cy - d.z * sy, d.y, d.x * sy + d.z * cy};
                        const Vec3 lrd{rd.x * cy - rd.z * sy, rd.y, rd.x * sy + rd.z * cy};
                        const Vec3 linv = make_inv_dir(lrd);
                        const int blas_root = static_cast<int>(inst.rot_blas.z + 0.5f);
                        const int mat_ov = (inst.rot_blas.w >= -0.5f) ? static_cast<int>(inst.rot_blas.w + 0.5f) : -1;
                        const int base_sp = sp;
                        float max_lt = best_t * inv_s;
                        const float blas_t = hit_aabb_cpu_t(nodes[static_cast<size_t>(blas_root)].bmin_left.xyz(),
                                                            nodes[static_cast<size_t>(blas_root)].bmax_count.xyz(),
                                                            lro, linv, max_lt);
                        if (blas_t < max_lt && sp < 64) {
                            stack[static_cast<size_t>(sp++)] = {blas_root, blas_t};
                        }
                        while (sp > base_sp) {
                            const BvhStackEntry bcur = stack[static_cast<size_t>(--sp)];
                            max_lt = best_t * inv_s;
                            if (bcur.t_min >= max_lt) continue;
                            const GpuBvhNode& bnode = nodes[static_cast<size_t>(bcur.node)];
                            const int bc = static_cast<int>(bnode.bmax_count.w + 0.5f);
                            const int bo = static_cast<int>(bnode.bmin_left.w + 0.5f);
                            if (bc > 0) {
                                for (int m = 0; m < bc; ++m) {
                                    const int ti = bo + m;
                                    const GpuTriangle& tri = tris[static_cast<size_t>(ti)];
                                    const Vec3 v0 = tri.v0_u0.xyz();
                                    const Vec3 e1 = tri.e1_v0.xyz();
                                    const Vec3 e2 = tri.e2_u1.xyz();
                                    const Vec3 pvec = cross(lrd, e2);
                                    const float det = dot(e1, pvec);
                                    if (std::fabs(det) < 1e-7f) continue;
                                    const float inv_det = 1.0f / det;
                                    const Vec3 tvec = lro - v0;
                                    const float u = dot(tvec, pvec) * inv_det;
                                    if (u < 0.0f || u > 1.0f) continue;
                                    const Vec3 qvec = cross(tvec, e1);
                                    const float v = dot(lrd, qvec) * inv_det;
                                    if (v < 0.0f || u + v > 1.0f) continue;
                                    const float t = dot(e2, qvec) * inv_det * sc;
                                    if (t >= 0.001f && t < best_t) {
                                        best_t = t;
                                        best_tri = ti;
                                        best_u = u;
                                        best_v = v;
                                        best_is_inst = true;
                                        best_cy = cy;
                                        best_sy = sy;
                                        best_mat_ov = mat_ov;
                                        best_sphere = -1;
                                    }
                                }
                            } else {
                                max_lt = best_t * inv_s;
                                const float tl = hit_aabb_cpu_t(nodes[static_cast<size_t>(bo)].bmin_left.xyz(),
                                                                nodes[static_cast<size_t>(bo)].bmax_count.xyz(),
                                                                lro, linv, max_lt);
                                const float tr = hit_aabb_cpu_t(nodes[static_cast<size_t>(bo + 1)].bmin_left.xyz(),
                                                                nodes[static_cast<size_t>(bo + 1)].bmax_count.xyz(),
                                                                lro, linv, max_lt);
                                const bool hit_l = tl < max_lt;
                                const bool hit_r = tr < max_lt;
                                if (hit_l && hit_r) {
                                    if (sp + 2 <= 64) {
                                        if (tl < tr) {
                                            stack[static_cast<size_t>(sp++)] = {bo + 1, tr};
                                            stack[static_cast<size_t>(sp++)] = {bo, tl};
                                        } else {
                                            stack[static_cast<size_t>(sp++)] = {bo, tl};
                                            stack[static_cast<size_t>(sp++)] = {bo + 1, tr};
                                        }
                                    }
                                } else if (hit_l) {
                                    if (sp + 1 <= 64) stack[static_cast<size_t>(sp++)] = {bo, tl};
                                } else if (hit_r) {
                                    if (sp + 1 <= 64) stack[static_cast<size_t>(sp++)] = {bo + 1, tr};
                                }
                            }
                        }
                    }
                } else {
                    const int li = offset;
                    const int ri = offset + 1;
                    const float tl = hit_aabb_cpu_t(nodes[static_cast<size_t>(li)].bmin_left.xyz(),
                                                    nodes[static_cast<size_t>(li)].bmax_count.xyz(),
                                                    ro, inv_rd, best_t);
                    const float tr = hit_aabb_cpu_t(nodes[static_cast<size_t>(ri)].bmin_left.xyz(),
                                                    nodes[static_cast<size_t>(ri)].bmax_count.xyz(),
                                                    ro, inv_rd, best_t);
                    const bool hit_l = tl < best_t;
                    const bool hit_r = tr < best_t;
                    if (hit_l && hit_r) {
                        if (sp + 2 <= 64) {
                            if (tl < tr) {
                                stack[static_cast<size_t>(sp++)] = {ri, tr};
                                stack[static_cast<size_t>(sp++)] = {li, tl};
                            } else {
                                stack[static_cast<size_t>(sp++)] = {li, tl};
                                stack[static_cast<size_t>(sp++)] = {ri, tr};
                            }
                        }
                    } else if (hit_l) {
                        if (sp + 1 <= 64) stack[static_cast<size_t>(sp++)] = {li, tl};
                    } else if (hit_r) {
                        if (sp + 1 <= 64) stack[static_cast<size_t>(sp++)] = {ri, tr};
                    }
                }
            }
        }
    }

    // Optional dynamic mini-BVH (e.g. player-driven 3D vehicle).
    if (!scene.dyn_bvh_nodes.empty() && !scene.dyn_tri_geom.empty() &&
        scene.dyn_tri_shade.size() == scene.dyn_tri_geom.size()) {
        const Vec3 inv_rd = make_inv_dir(rd);
        const auto* dnodes = scene.dyn_bvh_nodes.data();
        const auto* dgeom = scene.dyn_tri_geom.data();
        std::array<BvhStackEntry, 64> dstack{};
        int dsp = 0;
        const float rt = hit_aabb_cpu_t(dnodes[0].bmin_left.xyz(), dnodes[0].bmax_count.xyz(), ro, inv_rd, best_t);
        if (rt < best_t) dstack[static_cast<size_t>(dsp++)] = {0, rt};
        while (dsp > 0) {
            const BvhStackEntry cur = dstack[static_cast<size_t>(--dsp)];
            if (cur.t_min >= best_t) continue;
            const GpuBvhNode& node = dnodes[static_cast<size_t>(cur.node)];
            const int count = static_cast<int>(node.bmax_count.w + 0.5f);
            const int offset = static_cast<int>(node.bmin_left.w + 0.5f);
            if (count > 0) {
                for (int k = 0; k < count; ++k) {
                    const int ti = offset + k;
                    if (ti < 0 || static_cast<size_t>(ti) >= scene.dyn_tri_geom.size()) continue;
                    const GpuTriGeom& g = dgeom[static_cast<size_t>(ti)];
                    const Vec3 pvec = cross(rd, g.e2_u1.xyz());
                    const float det = dot(g.e1_v0.xyz(), pvec);
                    if (std::fabs(det) < 1e-7f) continue;
                    const float inv_det = 1.0f / det;
                    const Vec3 tvec = ro - g.v0_u0.xyz();
                    const float u = dot(tvec, pvec) * inv_det;
                    if (u < 0.0f || u > 1.0f) continue;
                    const Vec3 qvec = cross(tvec, g.e1_v0.xyz());
                    const float v = dot(rd, qvec) * inv_det;
                    if (v < 0.0f || u + v > 1.0f) continue;
                    const float t = dot(g.e2_u1.xyz(), qvec) * inv_det;
                    if (t >= 0.0001f && t < best_t) {
                        best_t = t;
                        best_tri = ti;
                        best_u = u;
                        best_v = v;
                        best_is_dyn = true;
                        best_is_inst = false;
                        best_mat_ov = -1;
                        best_sphere = -1;
                    }
                }
            } else {
                const int li = offset;
                const int ri = offset + 1;
                const float tl = hit_aabb_cpu_t(dnodes[static_cast<size_t>(li)].bmin_left.xyz(),
                                                dnodes[static_cast<size_t>(li)].bmax_count.xyz(),
                                                ro, inv_rd, best_t);
                const float tr = hit_aabb_cpu_t(dnodes[static_cast<size_t>(ri)].bmin_left.xyz(),
                                                dnodes[static_cast<size_t>(ri)].bmax_count.xyz(),
                                                ro, inv_rd, best_t);
                if (tl < best_t && tr < best_t) {
                    if (dsp + 2 <= 64) {
                        if (tl < tr) { dstack[static_cast<size_t>(dsp++)] = {ri, tr}; dstack[static_cast<size_t>(dsp++)] = {li, tl}; }
                        else         { dstack[static_cast<size_t>(dsp++)] = {li, tl}; dstack[static_cast<size_t>(dsp++)] = {ri, tr}; }
                    }
                } else if (tl < best_t && dsp + 1 <= 64) {
                    dstack[static_cast<size_t>(dsp++)] = {li, tl};
                } else if (tr < best_t && dsp + 1 <= 64) {
                    dstack[static_cast<size_t>(dsp++)] = {ri, tr};
                }
            }
        }
    }

    if (best_tri >= 0) {
        if (best_is_dyn) {
            const GpuTriShade& ts = scene.dyn_tri_shade[static_cast<size_t>(best_tri)];
            const float w = 1.0f - best_u - best_v;
            const Vec3 out_n = normalize(ts.n0_v1.xyz() * w + ts.n1_u2.xyz() * best_u + ts.n2_v2.xyz() * best_v);
            const bool front = dot(rd, out_n) < 0.0f;
            return CpuHitInfo{
                .is_tri = true,
                .t = best_t,
                .pos = ro + rd * best_t,
                .normal = front ? out_n : -out_n,
                .uv = {},
                .front_face = front,
                .idx = static_cast<int>(scene.materials.size()) + static_cast<int>(ts.mat_pad.x + 0.5f),
            };
        }
        const GpuTriangle& tri = scene.triangles[static_cast<size_t>(best_tri)];
        const float w = 1.0f - best_u - best_v;
        Vec3 out_n = tri.n0_v1.xyz() * w + tri.n1_u2.xyz() * best_u + tri.n2_v2.xyz() * best_v;
        if (best_is_inst) {
            out_n = Vec3{out_n.x * best_cy + out_n.z * best_sy, out_n.y,
                         -out_n.x * best_sy + out_n.z * best_cy};
        }
        out_n = normalize(out_n);
        const bool front = dot(rd, out_n) < 0.0f;
        const Vec2 uv0{tri.v0_u0.w, tri.e1_v0.w};
        const Vec2 uv1{tri.e2_u1.w, tri.n0_v1.w};
        const Vec2 uv2{tri.n1_u2.w, tri.n2_v2.w};
        return CpuHitInfo{
            .is_tri = true,
            .t = best_t,
            .pos = ro + rd * best_t,
            .normal = front ? out_n : -out_n,
            .uv = uv0 * w + uv1 * best_u + uv2 * best_v,
            .front_face = front,
            .idx = (best_is_inst && best_mat_ov >= 0) ? best_mat_ov : static_cast<int>(tri.mat_pad.x + 0.5f),
        };
    }
    if (best_sphere >= 0) {
        const Vec3 center = scene.spheres[static_cast<size_t>(best_sphere)].center_radius.xyz();
        const float radius = scene.spheres[static_cast<size_t>(best_sphere)].center_radius.w;
        const Vec3 pos = ro + rd * best_t;
        const Vec3 outward_n = (pos - center) / radius;
        const bool front = dot(rd, outward_n) < 0.0f;
        return CpuHitInfo{
            .is_tri = false,
            .t = best_t,
            .pos = pos,
            .normal = front ? outward_n : -outward_n,
            .uv = {},
            .front_face = front,
            .idx = best_sphere,
        };
    }
    return std::nullopt;
}

[[nodiscard]] inline float schlick_cpu(float cosine, float ref_idx) noexcept {
    float r0 = (1.0f - ref_idx) / (1.0f + ref_idx);
    r0 = r0 * r0;
    const float m = 1.0f - cosine;
    const float m2 = m * m;
    return r0 + (1.0f - r0) * (m2 * m2 * m);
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
    const bool has_static = !scene.bvh_nodes.empty() && scene.tlas_root != 0 &&
                            (scene.bvh_nodes[0].bmin_left.x <= scene.bvh_nodes[0].bmax_count.x);
    const bool has_tlas = scene.tlas_root >= 0 &&
                          static_cast<size_t>(scene.tlas_root) < scene.bvh_nodes.size() &&
                          !scene.instances.empty();
    const bool has_dyn = !scene.dyn_bvh_nodes.empty() && !scene.dyn_tri_geom.empty();
    if (!has_static && !has_tlas && !has_dyn) return false;

    const Vec3 inv_rd = make_inv_dir(rd);
    const auto* nodes = scene.bvh_nodes.data();
    const auto* tris = scene.triangles.data();
    std::array<int, 64> stack{};

    if (has_static) {
        int sp = 0;
        if (hit_aabb_cpu_t(nodes[0].bmin_left.xyz(), nodes[0].bmax_count.xyz(),
                           ro, inv_rd, 1e30f) < 1e29f) {
            stack[static_cast<size_t>(sp++)] = 0;
        }
        while (sp > 0) {
            const int nidx = stack[static_cast<size_t>(--sp)];
            const GpuBvhNode& node = nodes[static_cast<size_t>(nidx)];
            const int count = static_cast<int>(node.bmax_count.w + 0.5f);
            const int offset = static_cast<int>(node.bmin_left.w + 0.5f);
            if (count > 0) {
                for (int k = 0; k < count; ++k) {
                    const GpuTriangle& tri = tris[static_cast<size_t>(offset + k)];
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
                if (hit_aabb_cpu_t(nodes[static_cast<size_t>(li)].bmin_left.xyz(),
                                   nodes[static_cast<size_t>(li)].bmax_count.xyz(),
                                   ro, inv_rd, 1e30f) < 1e29f && sp + 1 <= 64) {
                    stack[static_cast<size_t>(sp++)] = li;
                }
                if (hit_aabb_cpu_t(nodes[static_cast<size_t>(ri)].bmin_left.xyz(),
                                   nodes[static_cast<size_t>(ri)].bmax_count.xyz(),
                                   ro, inv_rd, 1e30f) < 1e29f && sp + 1 <= 64) {
                    stack[static_cast<size_t>(sp++)] = ri;
                }
            }
        }
    }
    if (has_tlas) {
        const auto* insts = scene.instances.data();
        int sp = 0;
        if (hit_aabb_cpu_t(nodes[static_cast<size_t>(scene.tlas_root)].bmin_left.xyz(),
                           nodes[static_cast<size_t>(scene.tlas_root)].bmax_count.xyz(),
                           ro, inv_rd, 1e30f) < 1e29f) {
            stack[static_cast<size_t>(sp++)] = scene.tlas_root;
        }
        while (sp > 0) {
            const int nidx = stack[static_cast<size_t>(--sp)];
            const GpuBvhNode& node = nodes[static_cast<size_t>(nidx)];
            const int count = static_cast<int>(node.bmax_count.w + 0.5f);
            const int offset = static_cast<int>(node.bmin_left.w + 0.5f);
            if (count > 0) {
                for (int k = 0; k < count; ++k) {
                    const GpuInstance& inst = insts[static_cast<size_t>(offset + k)];
                    const float sc = inst.pos_scale.w;
                    const float inv_s = 1.0f / fast_max(sc, 1e-5f);
                    const Vec3 d = (ro - inst.pos_scale.xyz()) * inv_s;
                    const float cy = inst.rot_blas.x;
                    const float sy = inst.rot_blas.y;
                    const Vec3 lro{d.x * cy - d.z * sy, d.y, d.x * sy + d.z * cy};
                    const Vec3 lrd{rd.x * cy - rd.z * sy, rd.y, rd.x * sy + rd.z * cy};
                    const Vec3 linv = make_inv_dir(lrd);
                    const int blas_root = static_cast<int>(inst.rot_blas.z + 0.5f);
                    const int base_sp = sp;
                    if (hit_aabb_cpu_t(nodes[static_cast<size_t>(blas_root)].bmin_left.xyz(),
                                       nodes[static_cast<size_t>(blas_root)].bmax_count.xyz(),
                                       lro, linv, 1e30f) < 1e29f && sp < 64) {
                        stack[static_cast<size_t>(sp++)] = blas_root;
                    }
                    while (sp > base_sp) {
                        const int bn = stack[static_cast<size_t>(--sp)];
                        const GpuBvhNode& bnode = nodes[static_cast<size_t>(bn)];
                        const int bc = static_cast<int>(bnode.bmax_count.w + 0.5f);
                        const int bo = static_cast<int>(bnode.bmin_left.w + 0.5f);
                        if (bc > 0) {
                            for (int m = 0; m < bc; ++m) {
                                const GpuTriangle& tri = tris[static_cast<size_t>(bo + m)];
                                const Vec3 v0 = tri.v0_u0.xyz();
                                const Vec3 e1 = tri.e1_v0.xyz();
                                const Vec3 e2 = tri.e2_u1.xyz();
                                const Vec3 pvec = cross(lrd, e2);
                                const float det = dot(e1, pvec);
                                if (std::fabs(det) < 1e-7f) continue;
                                const float inv_det = 1.0f / det;
                                const Vec3 tvec = lro - v0;
                                const float u = dot(tvec, pvec) * inv_det;
                                if (u < 0.0f || u > 1.0f) continue;
                                const Vec3 qvec = cross(tvec, e1);
                                const float v = dot(lrd, qvec) * inv_det;
                                if (v < 0.0f || u + v > 1.0f) continue;
                                const float t = dot(e2, qvec) * inv_det * sc;
                                if (t >= 0.001f) return true;
                            }
                        } else {
                            if (hit_aabb_cpu_t(nodes[static_cast<size_t>(bo)].bmin_left.xyz(),
                                               nodes[static_cast<size_t>(bo)].bmax_count.xyz(),
                                               lro, linv, 1e30f) < 1e29f && sp < 64) {
                                stack[static_cast<size_t>(sp++)] = bo;
                            }
                            if (hit_aabb_cpu_t(nodes[static_cast<size_t>(bo + 1)].bmin_left.xyz(),
                                               nodes[static_cast<size_t>(bo + 1)].bmax_count.xyz(),
                                               lro, linv, 1e30f) < 1e29f && sp < 64) {
                                stack[static_cast<size_t>(sp++)] = bo + 1;
                            }
                        }
                    }
                }
            } else {
                const int li = offset;
                const int ri = offset + 1;
                if (hit_aabb_cpu_t(nodes[static_cast<size_t>(li)].bmin_left.xyz(),
                                   nodes[static_cast<size_t>(li)].bmax_count.xyz(),
                                   ro, inv_rd, 1e30f) < 1e29f && sp < 64) {
                    stack[static_cast<size_t>(sp++)] = li;
                }
                if (hit_aabb_cpu_t(nodes[static_cast<size_t>(ri)].bmin_left.xyz(),
                                   nodes[static_cast<size_t>(ri)].bmax_count.xyz(),
                                   ro, inv_rd, 1e30f) < 1e29f && sp < 64) {
                    stack[static_cast<size_t>(sp++)] = ri;
                }
            }
        }
    }
    if (has_dyn) {
        const Vec3 dyn_inv_rd = make_inv_dir(rd);
        const auto* dnodes = scene.dyn_bvh_nodes.data();
        const auto* dgeom = scene.dyn_tri_geom.data();
        std::array<int, 64> dstack{};
        int dsp = 0;
        if (hit_aabb_cpu_t(dnodes[0].bmin_left.xyz(), dnodes[0].bmax_count.xyz(), ro, dyn_inv_rd, 1e30f) < 1e29f) {
            dstack[static_cast<size_t>(dsp++)] = 0;
        }
        while (dsp > 0) {
            const GpuBvhNode& node = dnodes[static_cast<size_t>(dstack[static_cast<size_t>(--dsp)])];
            const int count = static_cast<int>(node.bmax_count.w + 0.5f);
            const int offset = static_cast<int>(node.bmin_left.w + 0.5f);
            if (count > 0) {
                for (int k = 0; k < count; ++k) {
                    const GpuTriGeom& g = dgeom[static_cast<size_t>(offset + k)];
                    const Vec3 pvec = cross(rd, g.e2_u1.xyz());
                    const float det = dot(g.e1_v0.xyz(), pvec);
                    if (std::fabs(det) < 1e-7f) continue;
                    const float inv_det = 1.0f / det;
                    const Vec3 tvec = ro - g.v0_u0.xyz();
                    const float u = dot(tvec, pvec) * inv_det;
                    if (u < 0.0f || u > 1.0f) continue;
                    const Vec3 qvec = cross(tvec, g.e1_v0.xyz());
                    const float v = dot(rd, qvec) * inv_det;
                    if (v < 0.0f || u + v > 1.0f) continue;
                    if (dot(g.e2_u1.xyz(), qvec) * inv_det >= 0.0001f) return true;
                }
            } else {
                const int li = offset, ri = offset + 1;
                if (hit_aabb_cpu_t(dnodes[static_cast<size_t>(li)].bmin_left.xyz(),
                                   dnodes[static_cast<size_t>(li)].bmax_count.xyz(), ro, dyn_inv_rd, 1e30f) < 1e29f && dsp < 64) {
                    dstack[static_cast<size_t>(dsp++)] = li;
                }
                if (hit_aabb_cpu_t(dnodes[static_cast<size_t>(ri)].bmin_left.xyz(),
                                   dnodes[static_cast<size_t>(ri)].bmax_count.xyz(), ro, dyn_inv_rd, 1e30f) < 1e29f && dsp < 64) {
                    dstack[static_cast<size_t>(dsp++)] = ri;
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
                                  const Vec3& sun_dir,
                                  float sun_direct,
                                  bool allow_sun_disc) noexcept {
    const float warm = clampf((0.55f - sun_dir.y) / 0.35f, 0.0f, 1.0f);
    const float twilight = clampf((0.24f - sun_dir.y) / 0.18f, 0.0f, 1.0f);
    const float t_def = clampf(0.5f * (rd.y + 1.0f), 0.0f, 1.0f);
    const float t_warm = std::pow(clampf(rd.y * 3.2f, 0.0f, 1.0f), 0.65f);
    const float t = lerpf(t_def, t_warm, fast_max(warm, twilight));
    Vec3 horizon = lerp(Vec3(0.82f, 0.88f, 0.96f), Vec3(0.92f, 0.72f, 0.52f), warm);
    horizon = lerp(horizon, Vec3(0.95f, 0.50f, 0.32f), twilight * 0.78f);
    Vec3 zenith = lerp(Vec3(0.22f, 0.42f, 0.78f), Vec3(0.10f, 0.28f, 0.68f), warm);
    zenith = lerp(zenith, Vec3(0.04f, 0.10f, 0.28f), twilight);
    const float sd = fast_max(dot(rd, sun_dir), 0.0f);
    const float sd2 = sd * sd;
    const float sd4 = sd2 * sd2;
    const float sd16 = sd4 * sd4 * sd4 * sd4;
    Vec3 sky = lerp(horizon, zenith, t) * sky_intensity;
    if (twilight > 0.0f) {
        const float band = std::exp(-std::fabs(rd.y) * 9.0f) * (0.28f + 0.72f * (sd2 * sd));
        sky += Vec3(1.0f, 0.48f, 0.26f) * (band * twilight * 0.55f * sky_intensity);
    }
    const float sd32 = sd16 * sd16;
    const float sd64 = sd32 * sd32;
    const float sun = (allow_sun_disc || sun_direct <= 0.0f) ? (sd64 * sd64 * 6.0f * sky_intensity) : 0.0f;
    const float halo = sd16 * 0.26f * warm * sky_intensity;
    const Vec3 sun_col = eval_sun_color_cpu(sun_dir);
    return sky + sun_col * (sun + halo);
}

[[nodiscard]] Vec3 trace_ray_cpu(const Scene& scene, Vec3 ro, Vec3 rd, int max_bounces, Rng& rng,
                                 std::optional<CpuHitInfo>* out_first_hit = nullptr) noexcept {
    Vec3 throughput(1.0f, 1.0f, 1.0f);
    Vec3 radiance(0.0f, 0.0f, 0.0f);
    bool allow_sun_disc = true;
    const Vec3 sun_dir_n = normalize(scene.sun_dir);
    const Vec3 sun_col = eval_sun_color_cpu(sun_dir_n);

    for (int bounce = 0; bounce < max_bounces; ++bounce) {
        const auto hit = intersect_scene_cpu(scene, ro, rd);
        if (bounce == 0 && out_first_hit) {
            *out_first_hit = hit;
        }
        if (!hit) {
            radiance += throughput * sample_sky_cpu(rd, scene.sky_intensity, sun_dir_n,
                                                    scene.sun_direct, allow_sun_disc);
            break;
        }

        if (scene.haze_density > 0.0f) {
            const float trans = std::exp(-hit->t * scene.haze_density);
            const float warm = clampf((0.55f - sun_dir_n.y) / 0.35f, 0.0f, 1.0f);
            const Vec3 fog_base = lerp(Vec3(0.54f, 0.66f, 0.82f), Vec3(0.68f, 0.64f, 0.66f), warm * 0.65f);
            const float hs = fast_max(dot(rd, sun_dir_n), 0.0f);
            const float hs2 = hs * hs;
            const float hs4 = hs2 * hs2;
            const float sun_glow = (hs4 * hs4 * hs2) * (0.18f + 0.22f * warm);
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
        } else if (hit->idx >= 0 && static_cast<size_t>(hit->idx) < scene.materials.size() + scene.dyn_materials.size()) {
            const GpuMaterial& m = (static_cast<size_t>(hit->idx) < scene.materials.size())
                ? scene.materials[static_cast<size_t>(hit->idx)]
                : scene.dyn_materials[static_cast<size_t>(hit->idx) - scene.materials.size()];
            albedo = m.albedo_type.xyz();
            mat_type = static_cast<MaterialType>(static_cast<uint32_t>(m.albedo_type.w + 0.5f));
            roughness = m.params.x;
            ior = m.params.y;
            emission = m.params.z;
            const int tflags = static_cast<int>(m.params.w + 0.5f);
            if ((tflags & 1) != 0) {
                Vec3 tex_c{};
                if (hit->idx == scene.detail_mat_index) {
                    const float wu = fast_fract(hit->uv.x);
                    const float wv = 1.0f - fast_fract(hit->uv.y);
                    float w_rem = 1.0f;
                    auto smooth01 = [](float e) noexcept -> float {
                        const float t = clampf(e / 0.06f, 0.0f, 1.0f);
                        return t * t * (3.0f - 2.0f * t);
                    };
                    for (int r = 0; r < Scene::kDetailRingCount && w_rem > 0.001f; ++r) {
                        const auto& ring = scene.detail_rings[static_cast<size_t>(r)];
                        if (ring.uv_rect.z <= 0.0f || ring.width <= 0 || ring.height <= 0 || ring.rgba.empty()) continue;
                        const float du = (wu - ring.uv_rect.x) / ring.uv_rect.z;
                        const float dv = (wv - ring.uv_rect.y) / ring.uv_rect.w;
                        if (du >= 0.0f && du <= 1.0f && dv >= 0.0f && dv <= 1.0f) {
                            const float e = std::min(std::min(du, 1.0f - du), std::min(dv, 1.0f - dv));
                            const float a = smooth01(e);
                            tex_c += sample_rgba8_linear(ring.rgba.data(), ring.width, ring.height, du, dv) * (w_rem * a);
                            w_rem *= (1.0f - a);
                        }
                    }
                    if (w_rem > 0.001f) {
                        tex_c += sample_atlas_linear(scene, m.tex_rect, hit->uv) * w_rem;
                    }
                } else {
                    tex_c = sample_atlas_linear(scene, m.tex_rect, hit->uv);
                }
                albedo *= tex_c;
            }
            if ((tflags & 2) != 0) {
                const Vec3 em_add = throughput * sample_atlas_linear(scene, m.emissive_rect, hit->uv) * emission;
                radiance += (bounce == 0) ? em_add : Vec3{std::min(em_add.x, 5.5f), std::min(em_add.y, 5.5f), std::min(em_add.z, 5.5f)};
            }
        }

        switch (mat_type) {
            case MaterialType::Emissive: {
                const Vec3 em_add = throughput * albedo * emission;
                radiance += (bounce == 0) ? em_add : Vec3{std::min(em_add.x, 5.5f), std::min(em_add.y, 5.5f), std::min(em_add.z, 5.5f)};
                bounce = max_bounces;
                break;
            }

            case MaterialType::Diffuse: {
                if (scene.sun_direct > 0.0f) {
                    const Vec3 ldir = normalize(sun_dir_n + rng.random_unit_vector() * 0.012f);
                    const float ndotl = dot(hit->normal, ldir);
                    if (ndotl > 0.0f && !is_occluded_cpu(scene, hit->pos + hit->normal * 0.0025f, ldir)) {
                        radiance += throughput * albedo * (ndotl * 0.318309886f) *
                                    sun_col * scene.sun_direct;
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
                const float cos_theta = fast_min(dot(-rd, hit->normal), 1.0f);
                const float sin_theta = std::sqrt(fast_max(0.0f, 1.0f - cos_theta * cos_theta));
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
                const float cos_theta = fast_min(dot(-rd, hit->normal), 1.0f);
                const float f = schlick_cpu(cos_theta, 1.0f / fast_max(ior, 1.01f));
                const float reflect_prob = clampf(f, 0.04f, 0.96f);
                if (rng.next_float() < reflect_prob) {
                    Vec3 reflected = reflect(rd, hit->normal) + rng.random_unit_vector() * roughness;
                    if (dot(reflected, hit->normal) <= 0.0f) reflected = reflect(rd, hit->normal);
                    ro = hit->pos + hit->normal * 0.0015f;
                    rd = normalize(reflected);
                    throughput *= lerp(Vec3(1.0f, 1.0f, 1.0f), albedo, 0.18f);
                } else {
                    if (scene.sun_direct > 0.0f) {
                        const Vec3 ldir = normalize(sun_dir_n + rng.random_unit_vector() * 0.012f);
                        const float ndotl = dot(hit->normal, ldir);
                        if (ndotl > 0.0f && !is_occluded_cpu(scene, hit->pos + hit->normal * 0.0025f, ldir)) {
                            radiance += throughput * albedo * (ndotl * 0.318309886f) *
                                        sun_col * scene.sun_direct;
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

        // Unbiased Russian Roulette path termination after 3 bounces.
        if (bounce >= 3 && bounce + 1 < max_bounces) {
            const float p = clampf(fast_max(throughput.x, fast_max(throughput.y, throughput.z)), 0.05f, 0.95f);
            if (rng.next_float() > p) break;
            throughput *= (1.0f / p);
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
    const size_t n = static_cast<size_t>(width_) * static_cast<size_t>(height_);
    buffer_.assign(n * 4u, 0.0f);
    sparse_rgb_.assign(n, Vec3{0.0f, 0.0f, 0.0f});
    sparse_cnt_.assign(n, 0u);
    frame_index_ = 0;
    next_row_ = 0;
    known_pixels_ = 0;
    total_rays_ = 0u;
}

void CpuTracer::reset_accumulation() noexcept {
    frame_index_ = 0;
    next_row_ = 0;
    known_pixels_ = 0;
    total_rays_ = 0u;
    std::ranges::fill(buffer_, 0.0f);
    std::ranges::fill(sparse_rgb_, Vec3{0.0f, 0.0f, 0.0f});
    std::ranges::fill(sparse_cnt_, 0u);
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
    return {fast_fract(jx), fast_fract(jy)};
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

void CpuTracer::trace_sparse_frame(const Scene& scene, int max_bounces, int ray_count, bool clear_accum) {
    if (width_ <= 0 || height_ <= 0 || buffer_.empty()) return;
    const size_t px_count = static_cast<size_t>(width_) * static_cast<size_t>(height_);
    if (sparse_rgb_.size() != px_count) {
        sparse_rgb_.assign(px_count, Vec3{0.0f, 0.0f, 0.0f});
        sparse_cnt_.assign(px_count, 0u);
        known_pixels_ = 0;
        total_rays_ = 0u;
    }
    if (clear_accum) {
        std::ranges::fill(sparse_rgb_, Vec3{0.0f, 0.0f, 0.0f});
        std::ranges::fill(sparse_cnt_, 0u);
        known_pixels_ = 0;
        total_rays_ = 0u;
        frame_index_ = 0;
    }

    const int safe_rays = std::max(1, ray_count);
    int grid_w = 1, grid_h = 1;
    compute_stratified_grid(safe_rays, width_, height_, grid_w, grid_h);
    const int total_cells = grid_w * grid_h;
    const float inv_gw = 1.0f / static_cast<float>(grid_w);
    const float inv_gh = 1.0f / static_cast<float>(grid_h);

    const float aspect = static_cast<float>(width_) / static_cast<float>(height_);
    const GpuCamera cam = scene.camera.compute_gpu_camera(aspect);
    const uint32_t seed_base = rt_hash_u32(sparse_seed_++ * 747796405u + 2891336453u);

    // 1. Multi-threaded stratified 2D FOV ray scatter (1:1 with GPU 8x8 tile-coherent shader).
    struct RaySample {
        uint32_t idx;
        Vec3 rgb;
    };
    unsigned int num_threads = std::thread::hardware_concurrency();
    if (num_threads == 0u) num_threads = 4u;
    num_threads = std::min(num_threads, static_cast<unsigned int>(std::max(1, total_cells / 64)));
    if (num_threads == 0u) num_threads = 1u;

    std::vector<std::vector<RaySample>> buckets(num_threads);
    const auto trace_chunk = [&](unsigned int tid) {
        const int r0 = static_cast<int>((static_cast<uint64_t>(tid) * static_cast<uint64_t>(total_cells)) / num_threads);
        const int r1 = static_cast<int>((static_cast<uint64_t>(tid + 1u) * static_cast<uint64_t>(total_cells)) / num_threads);
        auto& out = buckets[tid];
        out.reserve(static_cast<size_t>(std::max(0, r1 - r0)));
        const float fov_rad = deg_to_rad(cam.origin_fov.w);
        const float half_h = std::tan(fov_rad * 0.5f);
        const float half_w = half_h * cam.forward_aspect.w;
        const Vec3 ro = cam.origin_fov.xyz();
        const Vec3 fwd = cam.forward_aspect.xyz();
        const Vec3 rgt = cam.right_pad.xyz();
        const Vec3 up = cam.up_pad.xyz();
        for (int rid = r0; rid < r1; ++rid) {
            const int cx = rid % grid_w;
            const int cy = rid / grid_w;
            Rng rng(rt_hash_u32(static_cast<uint32_t>(cx) * 1973u ^ static_cast<uint32_t>(cy) * 9277u ^ seed_base));
            const float u = (static_cast<float>(cx) + rng.next_float()) * inv_gw;
            const float v = (static_cast<float>(cy) + rng.next_float()) * inv_gh;
            const float ndc_x = u * 2.0f - 1.0f;
            const float ndc_y = v * 2.0f - 1.0f;
            const Vec3 rd = normalize(fwd + rgt * (ndc_x * half_w) + up * (ndc_y * half_h));
            const Vec3 col = trace_ray_cpu(scene, ro, rd, max_bounces, rng);
            const int px = clampi(static_cast<int>(u * static_cast<float>(width_)), 0, width_ - 1);
            const int py = clampi(static_cast<int>(v * static_cast<float>(height_)), 0, height_ - 1);
            out.push_back(RaySample{
                static_cast<uint32_t>(py * width_ + px),
                Vec3{clampf(col.x, 0.0f, 20.0f), clampf(col.y, 0.0f, 20.0f), clampf(col.z, 0.0f, 20.0f)},
            });
        }
    };
    if (num_threads > 1u) {
        std::vector<std::thread> ths;
        ths.reserve(num_threads - 1u);
        for (unsigned int ti = 1u; ti < num_threads; ++ti) ths.emplace_back(trace_chunk, ti);
        trace_chunk(0u);
        for (auto& t : ths) t.join();
    } else {
        trace_chunk(0u);
    }

    for (const auto& bk : buckets) {
        for (const auto& s : bk) {
            if (sparse_cnt_[s.idx] == 0u) ++known_pixels_;
            sparse_rgb_[s.idx] += s.rgb;
            ++sparse_cnt_[s.idx];
        }
    }
    total_rays_ += static_cast<uint64_t>(total_cells);
    ++frame_index_;

    // 2. Build Pull-Push RGBA pyramid from accumulated known pixels.
    struct CpuPyr {
        int w = 0;
        int h = 0;
        std::vector<float> rgba;
    };
    std::vector<CpuPyr> pyr;
    {
        CpuPyr base{width_, height_, std::vector<float>(px_count * 4u, 0.0f)};
        for (size_t i = 0u; i < px_count; ++i) {
            if (sparse_cnt_[i] > 0u) {
                const float inv = 1.0f / static_cast<float>(sparse_cnt_[i]);
                base.rgba[i * 4u + 0u] = sparse_rgb_[i].x * inv;
                base.rgba[i * 4u + 1u] = sparse_rgb_[i].y * inv;
                base.rgba[i * 4u + 2u] = sparse_rgb_[i].z * inv;
                base.rgba[i * 4u + 3u] = 1.0f;
            }
        }
        pyr.push_back(std::move(base));
        int lw = width_;
        int lh = height_;
        while (lw > 8 || lh > 8) {
            lw = std::max(1, (lw + 1) / 2);
            lh = std::max(1, (lh + 1) / 2);
            pyr.push_back(CpuPyr{lw, lh, std::vector<float>(static_cast<size_t>(lw) * static_cast<size_t>(lh) * 4u, 0.0f)});
        }
    }

    // Pull pass (4x4 tent filter weighted by alpha)
    static constexpr float kTent[4] = {1.0f, 3.0f, 3.0f, 1.0f};
    for (size_t lv = 1u; lv < pyr.size(); ++lv) {
        const CpuPyr& src = pyr[lv - 1u];
        CpuPyr& dst = pyr[lv];
        for (int dy = 0; dy < dst.h; ++dy) {
            const int by = dy * 2;
            for (int dx = 0; dx < dst.w; ++dx) {
                const int bx = dx * 2;
                Vec3 sum_rgb{0.0f, 0.0f, 0.0f};
                float sum_w = 0.0f;
                for (int oy = -1; oy <= 2; ++oy) {
                    const int sy = clampi(by + oy, 0, src.h - 1);
                    const float wy = kTent[oy + 1];
                    for (int ox = -1; ox <= 2; ++ox) {
                        const int sx = clampi(bx + ox, 0, src.w - 1);
                        const float k = wy * kTent[ox + 1];
                        const size_t si = (static_cast<size_t>(sy) * static_cast<size_t>(src.w) + static_cast<size_t>(sx)) * 4u;
                        const float a = src.rgba[si + 3u];
                        if (a > 0.0f) {
                            const float w = a * k;
                            sum_rgb.x += src.rgba[si + 0u] * w;
                            sum_rgb.y += src.rgba[si + 1u] * w;
                            sum_rgb.z += src.rgba[si + 2u] * w;
                            sum_w += w;
                        }
                    }
                }
                const size_t di = (static_cast<size_t>(dy) * static_cast<size_t>(dst.w) + static_cast<size_t>(dx)) * 4u;
                if (sum_w > 1e-6f) {
                    const float inv = 1.0f / sum_w;
                    dst.rgba[di + 0u] = sum_rgb.x * inv;
                    dst.rgba[di + 1u] = sum_rgb.y * inv;
                    dst.rgba[di + 2u] = sum_rgb.z * inv;
                    dst.rgba[di + 3u] = clampf(sum_w / 16.0f, 0.0f, 1.0f);
                }
            }
        }
    }

    auto sample_bilinear = [](const CpuPyr& img, float u, float v) -> Vec4 {
        const float fx = clampf(u * static_cast<float>(img.w) - 0.5f, 0.0f, static_cast<float>(std::max(0, img.w - 1)));
        const float fy = clampf(v * static_cast<float>(img.h) - 0.5f, 0.0f, static_cast<float>(std::max(0, img.h - 1)));
        const int x0 = static_cast<int>(fx);
        const int y0 = static_cast<int>(fy);
        const int x1 = std::min(x0 + 1, img.w - 1);
        const int y1 = std::min(y0 + 1, img.h - 1);
        const float tx = fx - static_cast<float>(x0);
        const float ty = fy - static_cast<float>(y0);
        auto fetch = [&](int x, int y) -> Vec4 {
            const size_t o = (static_cast<size_t>(y) * static_cast<size_t>(img.w) + static_cast<size_t>(x)) * 4u;
            return {img.rgba[o + 0u], img.rgba[o + 1u], img.rgba[o + 2u], img.rgba[o + 3u]};
        };
        const Vec4 c00 = fetch(x0, y0), c10 = fetch(x1, y0);
        const Vec4 c01 = fetch(x0, y1), c11 = fetch(x1, y1);
        const Vec4 c0{lerpf(c00.x, c10.x, tx), lerpf(c00.y, c10.y, tx), lerpf(c00.z, c10.z, tx), lerpf(c00.w, c10.w, tx)};
        const Vec4 c1{lerpf(c01.x, c11.x, tx), lerpf(c01.y, c11.y, tx), lerpf(c01.z, c11.z, tx), lerpf(c01.w, c11.w, tx)};
        return {lerpf(c0.x, c1.x, ty), lerpf(c0.y, c1.y, ty), lerpf(c0.z, c1.z, ty), lerpf(c0.w, c1.w, ty)};
    };

    // Push intermediate levels back down
    for (size_t lv = pyr.size() - 1u; lv >= 2u; --lv) {
        const CpuPyr& coarse = pyr[lv];
        CpuPyr& dst = pyr[lv - 1u];
        const float inv_w = 1.0f / static_cast<float>(dst.w);
        const float inv_h = 1.0f / static_cast<float>(dst.h);
        for (int py = 0; py < dst.h; ++py) {
            const float v = (static_cast<float>(py) + 0.5f) * inv_h;
            for (int px = 0; px < dst.w; ++px) {
                const float u = (static_cast<float>(px) + 0.5f) * inv_w;
                const Vec4 c = sample_bilinear(coarse, u, v);
                const size_t o = (static_cast<size_t>(py) * static_cast<size_t>(dst.w) + static_cast<size_t>(px)) * 4u;
                const float a = dst.rgba[o + 3u];
                if (a > 1e-5f) {
                    dst.rgba[o + 0u] = lerpf(c.x, dst.rgba[o + 0u], a);
                    dst.rgba[o + 1u] = lerpf(c.y, dst.rgba[o + 1u], a);
                    dst.rgba[o + 2u] = lerpf(c.z, dst.rgba[o + 2u], a);
                } else {
                    dst.rgba[o + 0u] = c.x;
                    dst.rgba[o + 1u] = c.y;
                    dst.rgba[o + 2u] = c.z;
                }
                dst.rgba[o + 3u] = std::max(a, c.w);
            }
        }
    }

    // Final base push into `buffer_` with 5x5 local Shepard IDW interpolation
    const CpuPyr& base_known = pyr[0];
    const CpuPyr& coarse = (pyr.size() >= 2u) ? pyr[1] : pyr[0];
    const float inv_w = 1.0f / static_cast<float>(width_);
    const float inv_h = 1.0f / static_cast<float>(height_);
    for (int py = 0; py < height_; ++py) {
        const float v = (static_cast<float>(py) + 0.5f) * inv_h;
        for (int px = 0; px < width_; ++px) {
            const size_t o = (static_cast<size_t>(py) * static_cast<size_t>(width_) + static_cast<size_t>(px)) * 4u;
            if (sparse_cnt_[static_cast<size_t>(py) * static_cast<size_t>(width_) + static_cast<size_t>(px)] > 0u) {
                buffer_[o + 0u] = base_known.rgba[o + 0u];
                buffer_[o + 1u] = base_known.rgba[o + 1u];
                buffer_[o + 2u] = base_known.rgba[o + 2u];
                buffer_[o + 3u] = 1.0f;
                continue;
            }
            const float u = (static_cast<float>(px) + 0.5f) * inv_w;
            const Vec4 c = sample_bilinear(coarse, u, v);
            Vec3 idw{0.0f, 0.0f, 0.0f};
            float w_sum = 0.0f;
            for (int dy = -2; dy <= 2; ++dy) {
                const int sy = clampi(py + dy, 0, height_ - 1);
                for (int dx = -2; dx <= 2; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    const int sx = clampi(px + dx, 0, width_ - 1);
                    const size_t si = static_cast<size_t>(sy) * static_cast<size_t>(width_) + static_cast<size_t>(sx);
                    if (sparse_cnt_[si] > 0u) {
                        const float w = 1.0f / static_cast<float>(dx * dx + dy * dy);
                        idw.x += base_known.rgba[si * 4u + 0u] * w;
                        idw.y += base_known.rgba[si * 4u + 1u] * w;
                        idw.z += base_known.rgba[si * 4u + 2u] * w;
                        w_sum += w;
                    }
                }
            }
            Vec3 out_rgb{c.x, c.y, c.z};
            if (w_sum > 1e-6f) {
                const float blend = clampf(w_sum * 0.65f, 0.0f, 1.0f);
                const float inv = 1.0f / w_sum;
                out_rgb.x = lerpf(c.x, idw.x * inv, blend);
                out_rgb.y = lerpf(c.y, idw.y * inv, blend);
                out_rgb.z = lerpf(c.z, idw.z * inv, blend);
            }
            buffer_[o + 0u] = out_rgb.x;
            buffer_[o + 1u] = out_rgb.y;
            buffer_[o + 2u] = out_rgb.z;
            buffer_[o + 3u] = 1.0f;
        }
    }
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
