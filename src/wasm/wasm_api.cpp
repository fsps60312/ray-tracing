#include "io/ground_gen.h"
#include "io/rtb_loader.h"
#include "io/rtp_loader.h"
#include "scene/camera_script.h"
#include "scene/scene.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#define RT_EXPORT(name) extern "C" __attribute__((export_name(#name)))

namespace {

struct WasmSceneSlot {
    rt::Scene scene;
    uint32_t tri_count = 0u;
};

static std::vector<std::unique_ptr<WasmSceneSlot>> g_scenes;
static std::vector<std::unique_ptr<rt::CameraScript>> g_scripts;
static std::string g_last_error;
static std::string g_export_json;

void set_error(std::string msg) {
    g_last_error = std::move(msg);
}

WasmSceneSlot* get_scene_slot(int32_t handle) noexcept {
    if (handle <= 0) return nullptr;
    const size_t idx = static_cast<size_t>(handle - 1);
    if (idx >= g_scenes.size()) return nullptr;
    return g_scenes[idx].get();
}

rt::CameraScript* get_script_slot(int32_t handle) noexcept {
    if (handle <= 0) return nullptr;
    const size_t idx = static_cast<size_t>(handle - 1);
    if (idx >= g_scripts.size()) return nullptr;
    return g_scripts[idx].get();
}

int32_t alloc_scene_slot(rt::Scene&& sc) {
    auto slot = std::make_unique<WasmSceneSlot>();
    slot->scene = std::move(sc);
    slot->tri_count = static_cast<uint32_t>(slot->scene.triangles.size());
    for (size_t i = 0u; i < g_scenes.size(); ++i) {
        if (!g_scenes[i]) {
            g_scenes[i] = std::move(slot);
            return static_cast<int32_t>(i + 1u);
        }
    }
    g_scenes.push_back(std::move(slot));
    return static_cast<int32_t>(g_scenes.size());
}

int32_t alloc_script_slot(rt::CameraScript&& sc) {
    auto slot = std::make_unique<rt::CameraScript>(std::move(sc));
    for (size_t i = 0u; i < g_scripts.size(); ++i) {
        if (!g_scripts[i]) {
            g_scripts[i] = std::move(slot);
            return static_cast<int32_t>(i + 1u);
        }
    }
    g_scripts.push_back(std::move(slot));
    return static_cast<int32_t>(g_scripts.size());
}

void split_scene_triangles(WasmSceneSlot& slot, bool release_interleaved) {
    auto& sc = slot.scene;
    const size_t n = sc.triangles.size();
    slot.tri_count = static_cast<uint32_t>(n);
    sc.tri_geom_cache.resize(n);
    sc.tri_shade_cache.resize(n);
    const rt::GpuTriangle* __restrict src = sc.triangles.data();
    rt::GpuTriGeom* __restrict dst_g = sc.tri_geom_cache.data();
    rt::GpuTriShade* __restrict dst_s = sc.tri_shade_cache.data();
    for (size_t i = 0u; i < n; ++i) {
        dst_g[i].v0_u0 = src[i].v0_u0;
        dst_g[i].e1_v0 = src[i].e1_v0;
        dst_g[i].e2_u1 = src[i].e2_u1;
        dst_s[i].n0_v1 = src[i].n0_v1;
        dst_s[i].n1_u2 = src[i].n1_u2;
        dst_s[i].n2_v2 = src[i].n2_v2;
        dst_s[i].mat_pad = src[i].mat_pad;
    }
    if (release_interleaved) {
        sc.triangles.clear();
        sc.triangles.shrink_to_fit();
    }
}

std::string_view safe_sv(const uint8_t* ptr, uint32_t len) noexcept {
    if (!ptr || len == 0u) return {};
    return std::string_view(reinterpret_cast<const char*>(ptr), len);
}

} // namespace

// --- Memory & error helpers ---
RT_EXPORT(rt_alloc)
uint8_t* rt_alloc(uint32_t size) {
    if (size == 0u) return nullptr;
    return static_cast<uint8_t*>(std::malloc(size));
}

RT_EXPORT(rt_free)
void rt_free(void* ptr) {
    std::free(ptr);
}

RT_EXPORT(rt_last_error)
const char* rt_last_error() {
    return g_last_error.c_str();
}

RT_EXPORT(rt_last_error_len)
uint32_t rt_last_error_len() {
    return static_cast<uint32_t>(g_last_error.size());
}

// --- Scene lifecycle ---
RT_EXPORT(rt_load_rtb)
int32_t rt_load_rtb(const uint8_t* ptr, uint32_t len, int32_t ground_res) {
    g_last_error.clear();
    if (!ptr || len == 0u) {
        set_error("Empty RTB buffer");
        return 0;
    }
    std::string err;
    auto loaded = rt::load_rtb_bytes(std::span<const uint8_t>(ptr, len), &err, ground_res);
    if (!loaded) {
        set_error(err.empty() ? "Failed to load RTB1" : std::move(err));
        return 0;
    }
    const int32_t handle = alloc_scene_slot(std::move(*loaded));
    split_scene_triangles(*get_scene_slot(handle), true);
    return handle;
}

RT_EXPORT(rt_load_rtp)
int32_t rt_load_rtp(const uint8_t* ptr, uint32_t len, int32_t ground_res, int32_t tri_budget) {
    g_last_error.clear();
    if (!ptr || len == 0u) {
        set_error("Empty RTP buffer");
        return 0;
    }
    std::string err;
    auto loaded = rt::load_rtp_bytes(std::span<const uint8_t>(ptr, len), &err, ground_res, tri_budget, true);
    if (!loaded) {
        set_error(err.empty() ? "Failed to load RTP1" : std::move(err));
        return 0;
    }
    const int32_t handle = alloc_scene_slot(std::move(*loaded));
    split_scene_triangles(*get_scene_slot(handle), true);
    return handle;
}

RT_EXPORT(rt_scene_destroy)
void rt_scene_destroy(int32_t handle) {
    if (handle <= 0) return;
    const size_t idx = static_cast<size_t>(handle - 1);
    if (idx < g_scenes.size()) {
        g_scenes[idx].reset();
    }
}

RT_EXPORT(rt_scene_set_camera)
void rt_scene_set_camera(int32_t handle,
                         float tx, float ty, float tz,
                         float yaw, float pitch, float dist, float fov) {
    auto* slot = get_scene_slot(handle);
    if (!slot) return;
    slot->scene.camera.target = {tx, ty, tz};
    slot->scene.camera.yaw = yaw;
    slot->scene.camera.pitch = pitch;
    slot->scene.camera.distance = dist;
    slot->scene.camera.fov_deg = fov;
}

RT_EXPORT(rt_scene_set_roughness)
void rt_scene_set_roughness(int32_t handle, float roughness) {
    auto* slot = get_scene_slot(handle);
    if (!slot) return;
    slot->scene.metal_roughness = roughness;
    slot->scene.sync_material_params();
}

RT_EXPORT(rt_scene_get_meta)
void rt_scene_get_meta(int32_t handle, float* out20) {
    if (!out20) return;
    std::memset(out20, 0, sizeof(float) * 20u);
    auto* slot = get_scene_slot(handle);
    if (!slot) return;
    const auto& sc = slot->scene;
    out20[0] = sc.camera.target.x;
    out20[1] = sc.camera.target.y;
    out20[2] = sc.camera.target.z;
    out20[3] = sc.camera.yaw;
    out20[4] = sc.camera.pitch;
    out20[5] = sc.camera.distance;
    out20[6] = sc.camera.fov_deg;
    out20[7] = sc.sky_intensity;
    out20[8] = sc.metal_roughness;
    out20[9] = sc.sun_dir.x;
    out20[10] = sc.sun_dir.y;
    out20[11] = sc.sun_dir.z;
    out20[12] = sc.haze_density;
    out20[13] = sc.sun_direct;
    out20[14] = static_cast<float>(sc.ground_mat_index);
    out20[15] = static_cast<float>(sc.detail_mat_index);
    out20[16] = static_cast<float>(sc.detail_lod_tier);
    out20[17] = static_cast<float>(sc.detail_res_current);
    out20[18] = static_cast<float>(sc.tlas_root);
    out20[19] = sc.blueprint ? 1.0f : 0.0f;
}

RT_EXPORT(rt_scene_step_lod)
int32_t rt_scene_step_lod(int32_t handle, int32_t tri_budget, int32_t force_rebuild) {
    auto* slot = get_scene_slot(handle);
    if (!slot || !slot->scene.blueprint) return 0;
    auto& sc = slot->scene;
    if (force_rebuild == 0) {
        const rt::Vec3 eye = sc.camera.position();
        const float dx = eye.x - sc.lod_center_xz.x;
        const float dz = eye.z - sc.lod_center_xz.y;
        const bool moved = std::hypot(dx, dz) >= 1.5f;
        const rt::Vec3 fwd = sc.camera.forward();
        const float fhz = std::hypot(fwd.x, fwd.z);
        bool turned = false;
        if (fhz > 0.08f) {
            const float nfx = fwd.x / fhz;
            const float nfz = fwd.z / fhz;
            const float dot = nfx * sc.lod_fwd_xz.x + nfz * sc.lod_fwd_xz.y;
            if (dot < 0.78f) turned = true;
        }
        if (!moved && !turned) return 0;
    }
    // Release prior GPU-side buffers before rebuilding so Wasm linear memory reuses freed pages
    std::vector<rt::GpuTriGeom>{}.swap(sc.tri_geom_cache);
    std::vector<rt::GpuTriShade>{}.swap(sc.tri_shade_cache);
    std::vector<rt::GpuTriangle>{}.swap(sc.triangles);
    std::vector<rt::GpuBvhNode>{}.swap(sc.bvh_nodes);
    std::vector<rt::GpuInstance>{}.swap(sc.instances);
    if (!sc.rebuild_adaptive_lod(tri_budget)) return 0;
    slot->tri_count = static_cast<uint32_t>(sc.triangles.size());
    split_scene_triangles(*slot, true);
    return 1;
}

RT_EXPORT(rt_scene_step_ground_detail)
int32_t rt_scene_step_ground_detail(int32_t handle, int32_t draft_only, int32_t max_res, int32_t all_rings) {
    auto* slot = get_scene_slot(handle);
    if (!slot) return 0;
    auto& sc = slot->scene;
    auto decoded = sc.ensure_rtg_decoded();
    const int max_iters = (all_rings != 0) ? (rt::Scene::kDetailRingCount * 2) : 1;
    bool changed = false;
    for (int iter = 0; iter < max_iters; ++iter) {
        auto req = sc.plan_ground_detail_update(draft_only != 0, max_res);
        if (!req) break;
        if (req->tier >= rt::Scene::kDetailRingCount || req->resolution <= 0) {
            sc.apply_ground_detail(*req, rt::ImageRgba8{});
            changed = true;
            continue;
        }
        if (!decoded) break;
        std::string err;
        auto img = rt::rasterize_rtg_decoded(
            *decoded,
            req->resolution,
            req->focus_x - req->half_win,
            req->focus_x + req->half_win,
            req->focus_z - req->half_win,
            req->focus_z + req->half_win,
            &err);
        if (!img) {
            if (!err.empty()) set_error(std::move(err));
            break;
        }
        sc.apply_ground_detail(*req, std::move(*img));
        changed = true;
    }
    return changed ? 1 : 0;
}

RT_EXPORT(rt_scene_clear_detail_dirty)
void rt_scene_clear_detail_dirty(int32_t handle, int32_t ring_idx) {
    auto* slot = get_scene_slot(handle);
    if (!slot || ring_idx < 0 || ring_idx >= rt::Scene::kDetailRingCount) return;
    slot->scene.detail_rings[static_cast<size_t>(ring_idx)].dirty = false;
}

// --- Zero-copy GPU buffer getters ---
RT_EXPORT(rt_scene_spheres_ptr)
const void* rt_scene_spheres_ptr(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return (s && !s->scene.spheres.empty()) ? s->scene.spheres.data() : nullptr;
}
RT_EXPORT(rt_scene_sphere_count)
uint32_t rt_scene_sphere_count(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return s ? static_cast<uint32_t>(s->scene.spheres.size()) : 0u;
}

RT_EXPORT(rt_scene_mats_ptr)
const void* rt_scene_mats_ptr(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return (s && !s->scene.materials.empty()) ? s->scene.materials.data() : nullptr;
}
RT_EXPORT(rt_scene_mat_count)
uint32_t rt_scene_mat_count(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return s ? static_cast<uint32_t>(s->scene.materials.size()) : 0u;
}

RT_EXPORT(rt_scene_tri_count)
uint32_t rt_scene_tri_count(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return s ? s->tri_count : 0u;
}

RT_EXPORT(rt_scene_tri_geom_ptr)
const void* rt_scene_tri_geom_ptr(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return (s && !s->scene.tri_geom_cache.empty()) ? s->scene.tri_geom_cache.data() : nullptr;
}
RT_EXPORT(rt_scene_tri_shade_ptr)
const void* rt_scene_tri_shade_ptr(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return (s && !s->scene.tri_shade_cache.empty()) ? s->scene.tri_shade_cache.data() : nullptr;
}

RT_EXPORT(rt_scene_bvh_ptr)
const void* rt_scene_bvh_ptr(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return (s && !s->scene.bvh_nodes.empty()) ? s->scene.bvh_nodes.data() : nullptr;
}
RT_EXPORT(rt_scene_bvh_count)
uint32_t rt_scene_bvh_count(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return s ? static_cast<uint32_t>(s->scene.bvh_nodes.size()) : 0u;
}

RT_EXPORT(rt_scene_insts_ptr)
const void* rt_scene_insts_ptr(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return (s && !s->scene.instances.empty()) ? s->scene.instances.data() : nullptr;
}
RT_EXPORT(rt_scene_inst_count)
uint32_t rt_scene_inst_count(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return s ? static_cast<uint32_t>(s->scene.instances.size()) : 0u;
}

RT_EXPORT(rt_scene_tlas_root)
int32_t rt_scene_tlas_root(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return s ? s->scene.tlas_root : -1;
}

RT_EXPORT(rt_scene_atlas_ptr)
const uint8_t* rt_scene_atlas_ptr(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return (s && !s->scene.atlas_rgba.empty()) ? s->scene.atlas_rgba.data() : nullptr;
}
RT_EXPORT(rt_scene_atlas_w)
int32_t rt_scene_atlas_w(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return s ? s->scene.atlas_width : 0;
}
RT_EXPORT(rt_scene_atlas_h)
int32_t rt_scene_atlas_h(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return s ? s->scene.atlas_height : 0;
}

RT_EXPORT(rt_scene_detail_ptr)
const uint8_t* rt_scene_detail_ptr(int32_t handle, int32_t ring_idx) {
    auto* s = get_scene_slot(handle);
    if (!s || ring_idx < 0 || ring_idx >= rt::Scene::kDetailRingCount) return nullptr;
    const auto& r = s->scene.detail_rings[static_cast<size_t>(ring_idx)];
    return r.rgba.empty() ? nullptr : r.rgba.data();
}
RT_EXPORT(rt_scene_detail_w)
int32_t rt_scene_detail_w(int32_t handle, int32_t ring_idx) {
    auto* s = get_scene_slot(handle);
    if (!s || ring_idx < 0 || ring_idx >= rt::Scene::kDetailRingCount) return 0;
    return s->scene.detail_rings[static_cast<size_t>(ring_idx)].width;
}
RT_EXPORT(rt_scene_detail_h)
int32_t rt_scene_detail_h(int32_t handle, int32_t ring_idx) {
    auto* s = get_scene_slot(handle);
    if (!s || ring_idx < 0 || ring_idx >= rt::Scene::kDetailRingCount) return 0;
    return s->scene.detail_rings[static_cast<size_t>(ring_idx)].height;
}
RT_EXPORT(rt_scene_detail_dirty)
int32_t rt_scene_detail_dirty(int32_t handle, int32_t ring_idx) {
    auto* s = get_scene_slot(handle);
    if (!s || ring_idx < 0 || ring_idx >= rt::Scene::kDetailRingCount) return 0;
    return s->scene.detail_rings[static_cast<size_t>(ring_idx)].dirty ? 1 : 0;
}
RT_EXPORT(rt_scene_detail_uv_rect)
void rt_scene_detail_uv_rect(int32_t handle, int32_t ring_idx, float* out4) {
    if (!out4) return;
    std::memset(out4, 0, sizeof(float) * 4u);
    auto* s = get_scene_slot(handle);
    if (!s || ring_idx < 0 || ring_idx >= rt::Scene::kDetailRingCount) return;
    const auto& u = s->scene.detail_rings[static_cast<size_t>(ring_idx)].uv_rect;
    out4[0] = u.x; out4[1] = u.y; out4[2] = u.z; out4[3] = u.w;
}
RT_EXPORT(rt_scene_detail_mat_index)
int32_t rt_scene_detail_mat_index(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return s ? s->scene.detail_mat_index : -1;
}
RT_EXPORT(rt_scene_detail_lod_tier)
int32_t rt_scene_detail_lod_tier(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return s ? s->scene.detail_lod_tier : rt::Scene::kDetailRingCount;
}
RT_EXPORT(rt_scene_detail_res_current)
int32_t rt_scene_detail_res_current(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return s ? s->scene.detail_res_current : 0;
}

// --- CameraScript C ABI ---
RT_EXPORT(rt_script_parse)
int32_t rt_script_parse(const uint8_t* ptr, uint32_t len) {
    g_last_error.clear();
    if (!ptr || len == 0u) {
        set_error("Empty camera script JSON");
        return 0;
    }
    std::string err;
    auto parsed = rt::parse_camera_script_json(safe_sv(ptr, len), &err);
    if (!parsed) {
        set_error(err.empty() ? "Failed to parse camera script JSON" : std::move(err));
        return 0;
    }
    return alloc_script_slot(std::move(*parsed));
}

RT_EXPORT(rt_script_destroy)
void rt_script_destroy(int32_t sh) {
    if (sh <= 0) return;
    const size_t idx = static_cast<size_t>(sh - 1);
    if (idx < g_scripts.size()) g_scripts[idx].reset();
}

RT_EXPORT(rt_script_duration)
float rt_script_duration(int32_t sh) {
    auto* s = get_script_slot(sh);
    return s ? s->duration() : 0.0f;
}

RT_EXPORT(rt_script_loop)
int32_t rt_script_loop(int32_t sh) {
    auto* s = get_script_slot(sh);
    return (s && s->loop) ? 1 : 0;
}

RT_EXPORT(rt_script_bounces)
int32_t rt_script_bounces(int32_t sh) {
    auto* s = get_script_slot(sh);
    return s ? s->bounces : 0;
}

RT_EXPORT(rt_script_name_ptr)
const char* rt_script_name_ptr(int32_t sh) {
    auto* s = get_script_slot(sh);
    return s ? s->name.c_str() : "";
}
RT_EXPORT(rt_script_name_len)
uint32_t rt_script_name_len(int32_t sh) {
    auto* s = get_script_slot(sh);
    return s ? static_cast<uint32_t>(s->name.size()) : 0u;
}

RT_EXPORT(rt_script_preset_ptr)
const char* rt_script_preset_ptr(int32_t sh) {
    auto* s = get_script_slot(sh);
    return s ? s->preset.c_str() : "";
}
RT_EXPORT(rt_script_preset_len)
uint32_t rt_script_preset_len(int32_t sh) {
    auto* s = get_script_slot(sh);
    return s ? static_cast<uint32_t>(s->preset.size()) : 0u;
}

RT_EXPORT(rt_script_eval)
int32_t rt_script_eval(int32_t sh, float time_sec, float* out16) {
    auto* s = get_script_slot(sh);
    if (!s || !out16) return 0;
    const rt::CameraSample smp = s->evaluate(time_sec);
    out16[0] = smp.camera.target.x;
    out16[1] = smp.camera.target.y;
    out16[2] = smp.camera.target.z;
    out16[3] = smp.camera.yaw;
    out16[4] = smp.camera.pitch;
    out16[5] = smp.camera.distance;
    out16[6] = smp.camera.fov_deg;
    out16[7] = smp.has_lighting ? 1.0f : 0.0f;
    out16[8] = smp.sun.x;
    out16[9] = smp.sun.y;
    out16[10] = smp.sun.z;
    out16[11] = smp.sky;
    out16[12] = smp.sun_direct;
    out16[13] = smp.haze;
    out16[14] = smp.exposure;
    out16[15] = smp.is_cut ? 1.0f : 0.0f;
    return 1;
}

RT_EXPORT(rt_camera_export_json)
uint32_t rt_camera_export_json(const float* cam_and_light_14,
                               int32_t bounces,
                               int32_t width,
                               int32_t height,
                               int32_t tri_budget,
                               const uint8_t* name_ptr, uint32_t name_len,
                               const uint8_t* preset_ptr, uint32_t preset_len,
                               const uint8_t* scene_ptr, uint32_t scene_len,
                               const uint8_t* fallback_ptr, uint32_t fallback_len) {
    if (!cam_and_light_14) {
        g_export_json.clear();
        return 0u;
    }
    rt::Scene tmp;
    tmp.camera.target = {cam_and_light_14[0], cam_and_light_14[1], cam_and_light_14[2]};
    tmp.camera.yaw = cam_and_light_14[3];
    tmp.camera.pitch = cam_and_light_14[4];
    tmp.camera.distance = cam_and_light_14[5];
    tmp.camera.fov_deg = cam_and_light_14[6];
    tmp.sun_dir = {cam_and_light_14[7], cam_and_light_14[8], cam_and_light_14[9]};
    tmp.sky_intensity = cam_and_light_14[10];
    tmp.sun_direct = cam_and_light_14[11];
    tmp.haze_density = cam_and_light_14[12];
    const float exposure = cam_and_light_14[13];
    tmp.tri_budget = tri_budget;
    (void)width;
    (void)height;
    g_export_json = rt::serialize_camera_snapshot_json(
        tmp,
        exposure,
        bounces,
        safe_sv(name_ptr, name_len),
        safe_sv(preset_ptr, preset_len),
        safe_sv(scene_ptr, scene_len),
        safe_sv(fallback_ptr, fallback_len));
    return static_cast<uint32_t>(g_export_json.size());
}

RT_EXPORT(rt_export_buf_ptr)
const char* rt_export_buf_ptr() {
    return g_export_json.c_str();
}
