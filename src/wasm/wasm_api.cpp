#include "io/ground_gen.h"
#include "io/hero_loader.h"
#include "io/obj_parse.h"
#include "io/proc_mesh.h"
#include "io/rtb_loader.h"
#include "io/rtp_loader.h"
#include "physics/scene_collider.h"
#include "physics/vehicle_3d.h"
#include "physics/vehicle_mesh.h"
#include "scene/camera_script.h"
#include "scene/scene.h"
#include "ui/nav_overlay.h"

#include <algorithm>
#include <array>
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
static rt::RoadLabelIndex g_nav_roads;
static rt::PlaceIndex g_nav_places;
static std::vector<uint32_t> g_nav_search_ids;
static rt::NavDemGrid g_nav_dem;
static std::vector<rt::ScreenSegment> g_nav_tile_hl_tmp;
static std::vector<float> g_nav_tile_hl_buf;
static rt::StreetSignCache g_nav_sign_cache;
static std::vector<rt::SignSlotJob> g_nav_sign_jobs_tmp;
static std::vector<int32_t> g_nav_sign_jobs_buf;
static std::string g_nav_abbrev_buf;

// 3D vehicle physics SSOT state (lives inside the Wasm worker alongside the loaded Scene).
static rt::Vehicle3D g_vehicle;
static double g_vehicle_world_scale = 0.01;
static bool g_vehicle_active = false;
inline constexpr size_t kDriveTelemetryFloats = 32u;
static std::array<float, kDriveTelemetryFloats> g_drive_telemetry{};
static_assert(g_drive_telemetry.size() == kDriveTelemetryFloats, "Drive telemetry ABI must be 32 floats");
static_assert(sizeof(rt::BuildingObb) == 8u * sizeof(float), "BuildingObb ABI must be 8 floats");
static std::vector<rt::GpuTriGeom> g_drive_geom;
static std::vector<rt::GpuTriShade> g_drive_shade;
static std::vector<rt::GpuBvhNode> g_drive_bvh;
static std::vector<rt::GpuMaterial> g_drive_mats;

// Wavefront .OBJ parser SSOT staging buffers (shared by web/index.html and web/heroes.html).
static std::vector<float> g_obj_pos;
static std::vector<float> g_obj_nrm;
static std::vector<float> g_obj_uv;
static std::vector<uint32_t> g_obj_mat_ids;
static std::vector<std::string> g_obj_mtl_names;
static std::array<float, 6> g_obj_bbox{};

void fill_drive_telemetry(const rt::VehicleTelemetry& t) {
    g_drive_telemetry[0] = static_cast<float>(t.speed_kmh);
    g_drive_telemetry[1] = static_cast<float>(t.speed_ms);
    g_drive_telemetry[2] = static_cast<float>(t.rpm);
    g_drive_telemetry[3] = static_cast<float>(t.gear);
    g_drive_telemetry[4] = static_cast<float>(t.steer_deg);
    g_drive_telemetry[5] = static_cast<float>(t.throttle);
    g_drive_telemetry[6] = static_cast<float>(t.brake);
    g_drive_telemetry[7] = t.handbrake ? 1.0f : 0.0f;
    g_drive_telemetry[8] = static_cast<float>(t.g_lat);
    g_drive_telemetry[9] = static_cast<float>(t.g_lon);
    g_drive_telemetry[10] = static_cast<float>(t.pitch_deg);
    g_drive_telemetry[11] = static_cast<float>(t.roll_deg);
    g_drive_telemetry[12] = static_cast<float>(t.grounded_count);
    for (size_t i = 0u; i < 4u; ++i) {
        g_drive_telemetry[13u + i] = static_cast<float>(t.wheel_comp[i]);
        g_drive_telemetry[17u + i] = static_cast<float>(t.wheel_slip[i]);
    }
    g_drive_telemetry[21] = static_cast<float>(t.car_pos_world[0]);
    g_drive_telemetry[22] = static_cast<float>(t.car_pos_world[1]);
    g_drive_telemetry[23] = static_cast<float>(t.car_pos_world[2]);
    g_drive_telemetry[24] = static_cast<float>(t.car_yaw_rad);
    g_drive_telemetry[25] = static_cast<float>(t.cam_eye[0]);
    g_drive_telemetry[26] = static_cast<float>(t.cam_eye[1]);
    g_drive_telemetry[27] = static_cast<float>(t.cam_eye[2]);
    g_drive_telemetry[28] = static_cast<float>(t.cam_target[0]);
    g_drive_telemetry[29] = static_cast<float>(t.cam_target[1]);
    g_drive_telemetry[30] = static_cast<float>(t.cam_target[2]);
    g_drive_telemetry[31] = t.cam_fov;
}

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
    (void)rt::ensure_street_sign_atlas(*loaded);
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
        const float dy = std::fabs(eye.y - sc.lod_eye_pos.y);
        const float xz_thresh = (eye.y < 1.5f) ? 0.75f : 1.5f;
        const bool moved = std::hypot(dx, dz) >= xz_thresh || dy >= 0.45f;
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
RT_EXPORT(rt_scene_detail_world_rect)
void rt_scene_detail_world_rect(int32_t handle, int32_t ring_idx, float* out4) {
    if (!out4) return;
    std::memset(out4, 0, sizeof(float) * 4u);
    auto* s = get_scene_slot(handle);
    if (!s || ring_idx < 0 || ring_idx >= rt::Scene::kDetailRingCount) return;
    const auto& w = s->scene.detail_rings[static_cast<size_t>(ring_idx)].world_rect;
    out4[0] = w.x; out4[1] = w.y; out4[2] = w.z; out4[3] = w.w;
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

RT_EXPORT(rt_scene_sign_atlas_y0)
int32_t rt_scene_sign_atlas_y0(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return s ? s->scene.sign_atlas_y0 : -1;
}
RT_EXPORT(rt_scene_sign_mat_base)
int32_t rt_scene_sign_mat_base(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return s ? s->scene.sign_mat_base : -1;
}
RT_EXPORT(rt_scene_sign_cantilever_root)
int32_t rt_scene_sign_cantilever_root(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return s ? s->scene.sign_cantilever_blas_root : -1;
}
RT_EXPORT(rt_scene_sign_pole_root)
int32_t rt_scene_sign_pole_root(int32_t handle) {
    auto* s = get_scene_slot(handle);
    return s ? s->scene.sign_pole_blas_root : -1;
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

// --- Navigation & Taipei Road Overlay SSOT C ABI ---
RT_EXPORT(rt_nav_set_dem)
void rt_nav_set_dem(const float* heights_m, int32_t nx, int32_t nz,
                    float x0, float x1, float z0, float z1) {
    if (!heights_m || nx < 2 || nz < 2 || x1 <= x0 || z1 <= z0) return;
    const size_t n = static_cast<size_t>(nx) * static_cast<size_t>(nz);
    g_nav_dem.heights_m.assign(heights_m, heights_m + n);
    g_nav_dem.nx = nx;
    g_nav_dem.nz = nz;
    g_nav_dem.x0 = x0;
    g_nav_dem.x1 = x1;
    g_nav_dem.z0 = z0;
    g_nav_dem.z1 = z1;
}

RT_EXPORT(rt_nav_load_json)
int32_t rt_nav_load_json(const uint8_t* ptr, uint32_t len) {
    if (!ptr || len == 0u) return 0;
    if (!g_nav_roads.load_from_json(safe_sv(ptr, len), false)) return 0;
    return static_cast<int32_t>(g_nav_roads.anchor_count());
}

RT_EXPORT(rt_nav_load_fallback)
int32_t rt_nav_load_fallback() {
    g_nav_roads.load_fallback_taipei(false);
    return static_cast<int32_t>(g_nav_roads.anchor_count());
}

RT_EXPORT(rt_nav_anchor_count)
uint32_t rt_nav_anchor_count() {
    return static_cast<uint32_t>(g_nav_roads.anchor_count());
}

RT_EXPORT(rt_nav_name_primary_ptr)
const char* rt_nav_name_primary_ptr(uint32_t nid) {
    const auto& ns = g_nav_roads.names();
    return (nid < ns.size()) ? ns[nid].primary.c_str() : "";
}
RT_EXPORT(rt_nav_name_primary_len)
uint32_t rt_nav_name_primary_len(uint32_t nid) {
    const auto& ns = g_nav_roads.names();
    return (nid < ns.size()) ? static_cast<uint32_t>(ns[nid].primary.size()) : 0u;
}
RT_EXPORT(rt_nav_name_secondary_ptr)
const char* rt_nav_name_secondary_ptr(uint32_t nid) {
    const auto& ns = g_nav_roads.names();
    return (nid < ns.size()) ? ns[nid].secondary.c_str() : "";
}
RT_EXPORT(rt_nav_name_secondary_len)
uint32_t rt_nav_name_secondary_len(uint32_t nid) {
    const auto& ns = g_nav_roads.names();
    return (nid < ns.size()) ? static_cast<uint32_t>(ns[nid].secondary.size()) : 0u;
}

RT_EXPORT(rt_nav_query_pose)
void rt_nav_query_pose(float tx, float ty, float tz,
                       float yaw, float pitch, float dist, float fov,
                       int32_t is_taipei, double* out12) {
    if (!out12) return;
    std::memset(out12, 0, sizeof(double) * 12u);
    rt::OrbitCamera cam{};
    cam.target = {tx, ty, tz};
    cam.yaw = yaw;
    cam.pitch = pitch;
    cam.distance = dist;
    cam.fov_deg = fov;
    const rt::Vec3 eye = cam.position();
    const rt::CameraHeading hdg = rt::compute_camera_heading(cam);
    out12[0] = static_cast<double>(hdg.heading_deg);
    out12[1] = static_cast<double>(hdg.pitch_deg);
    out12[2] = static_cast<double>(hdg.cardinal_idx);
    out12[3] = static_cast<double>(eye.x);
    out12[4] = static_cast<double>(eye.y);
    out12[5] = static_cast<double>(eye.z);
    out12[9] = -1.0;
    out12[11] = -1.0;
    if (is_taipei != 0) {
        const rt::GeoLatLon ll = rt::world_xz_to_wgs84(eye.x, eye.z);
        const float gy = g_nav_dem.sample_y(eye.x, eye.z);
        const float alt_m = std::max(0.0f, (eye.y - gy) * 100.0f);
        out12[6] = ll.lat;
        out12[7] = ll.lon;
        out12[8] = static_cast<double>(alt_m);
        if (g_nav_roads.loaded()) {
            const rt::NearestRoadResult nr = g_nav_roads.find_nearest(eye.x, eye.z);
            if (nr.found) {
                out12[9] = static_cast<double>(nr.primary_name_idx);
                out12[10] = static_cast<double>(nr.primary_dist_m);
                if (nr.has_cross) out12[11] = static_cast<double>(nr.cross_name_idx);
            }
        }
    }
}

// Why: Single source of truth for Web ray picking; returns primary hit world pos, material class,
//      building obj_id (0 for non-buildings/instanced props), and is_inst flag.
// Depends on: Scene::raycast_primary (src/scene/scene.cpp).
// Used by: web/src/wasm_bridge.js (pickRay).
RT_EXPORT(rt_scene_pick_ray)
int32_t rt_scene_pick_ray(int32_t handle,
                          float sx, float sy,
                          float tx, float ty, float tz,
                          float yaw, float pitch, float dist, float fov,
                          float vp_left, float vp_top, float vp_w, float vp_h,
                          float* out7) {
    if (out7) {
        out7[0] = 0.0f; out7[1] = 0.0f; out7[2] = 0.0f; out7[3] = 0.0f;
        out7[4] = 0.0f; out7[5] = 0.0f; out7[6] = 0.0f;
    }
    auto* slot = get_scene_slot(handle);
    if (!slot || vp_w <= 1.0f || vp_h <= 1.0f) return 0;
    const float u = (sx - vp_left) / vp_w;
    const float v = (sy - vp_top) / vp_h;
    if (u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) return 0;
    rt::OrbitCamera cam{};
    cam.target = {tx, ty, tz};
    cam.yaw = yaw;
    cam.pitch = pitch;
    cam.distance = dist;
    cam.fov_deg = fov;
    const float ndc_x = u * 2.0f - 1.0f;
    const float ndc_y = 1.0f - v * 2.0f;
    const float aspect = vp_w / std::max(1.0f, vp_h);
    const float half_h = std::tan(rt::deg_to_rad(cam.fov_deg * 0.5f));
    const float half_w = half_h * aspect;
    const rt::Vec3 ro = cam.position();
    const rt::Vec3 rd = rt::normalize(cam.forward() + cam.right() * (ndc_x * half_w) + cam.up() * (ndc_y * half_h));
    const rt::SceneRayHit rh = slot->scene.raycast_primary(ro, rd);
    if (!rh.hit || !rh.is_tri) {
        return 0;
    }
    const bool is_ground = (slot->scene.ground_mat_index < 0 || rh.mat_idx == slot->scene.ground_mat_index);
    if (out7) {
        out7[0] = is_ground ? 1.0f : -1.0f;
        out7[1] = rh.pos.x;
        out7[2] = rh.pos.y;
        out7[3] = rh.pos.z;
        out7[4] = rh.t;
        out7[5] = static_cast<float>(rh.obj_id);
        out7[6] = rh.is_inst ? 1.0f : 0.0f;
    }
    return is_ground ? 1 : 2;
}

RT_EXPORT(rt_nav_tile_highlight)
int32_t rt_nav_tile_highlight(uint32_t nid,
                              float wx0, float wz0, float wx1, float wz1,
                              int32_t tex_res, float* out_half_width_px) {
    if (!g_nav_roads.loaded()) {
        g_nav_tile_hl_buf.clear();
        if (out_half_width_px) *out_half_width_px = 0.0f;
        return 0;
    }
    float hw = 4.0f;
    g_nav_roads.query_tile_road_highlight(nid, wx0, wz0, wx1, wz1, tex_res, g_nav_tile_hl_tmp, hw);
    if (out_half_width_px) *out_half_width_px = hw;
    g_nav_tile_hl_buf.resize(g_nav_tile_hl_tmp.size() * 4u);
    for (size_t i = 0u; i < g_nav_tile_hl_tmp.size(); ++i) {
        const auto& s = g_nav_tile_hl_tmp[i];
        g_nav_tile_hl_buf[i * 4u + 0u] = s.x0;
        g_nav_tile_hl_buf[i * 4u + 1u] = s.y0;
        g_nav_tile_hl_buf[i * 4u + 2u] = s.x1;
        g_nav_tile_hl_buf[i * 4u + 3u] = s.y1;
    }
    return static_cast<int32_t>(g_nav_tile_hl_tmp.size());
}

RT_EXPORT(rt_nav_tile_hl_ptr)
const float* rt_nav_tile_hl_ptr() {
    return g_nav_tile_hl_buf.empty() ? nullptr : g_nav_tile_hl_buf.data();
}

RT_EXPORT(rt_nav_reset_sign_cache)
void rt_nav_reset_sign_cache() {
    g_nav_sign_cache.reset();
    g_nav_sign_jobs_tmp.clear();
    g_nav_sign_jobs_buf.clear();
}

RT_EXPORT(rt_nav_assign_sign_slots)
int32_t rt_nav_assign_sign_slots(float* inst_ptr, uint32_t inst_count,
                                 int32_t cantilever_root, int32_t pole_root,
                                 int32_t sign_mat_base, uint32_t* out_assigned_count) {
    g_nav_sign_jobs_tmp.clear();
    g_nav_sign_jobs_buf.clear();
    if (out_assigned_count) *out_assigned_count = 0u;
    if (!inst_ptr || inst_count == 0u || !g_nav_roads.loaded()) return 0;
    auto* typed = reinterpret_cast<rt::GpuInstance*>(inst_ptr);
    const size_t assigned = rt::assign_street_sign_instances(
        std::span<rt::GpuInstance>(typed, static_cast<size_t>(inst_count)),
        cantilever_root, pole_root, sign_mat_base,
        g_nav_roads, g_nav_sign_cache, g_nav_sign_jobs_tmp);
    if (out_assigned_count) *out_assigned_count = static_cast<uint32_t>(assigned);
    g_nav_sign_jobs_buf.resize(g_nav_sign_jobs_tmp.size() * 3u);
    for (size_t i = 0u; i < g_nav_sign_jobs_tmp.size(); ++i) {
        g_nav_sign_jobs_buf[i * 3u + 0u] = g_nav_sign_jobs_tmp[i].slot;
        g_nav_sign_jobs_buf[i * 3u + 1u] = (g_nav_sign_jobs_tmp[i].name_idx == UINT32_MAX)
                                               ? -1
                                               : static_cast<int32_t>(g_nav_sign_jobs_tmp[i].name_idx);
        g_nav_sign_jobs_buf[i * 3u + 2u] = g_nav_sign_jobs_tmp[i].is_cantilever ? 1 : 0;
    }
    return static_cast<int32_t>(g_nav_sign_jobs_tmp.size());
}

RT_EXPORT(rt_nav_sign_jobs_ptr)
const int32_t* rt_nav_sign_jobs_ptr() {
    return g_nav_sign_jobs_buf.empty() ? nullptr : g_nav_sign_jobs_buf.data();
}

RT_EXPORT(rt_nav_abbrev_en)
uint32_t rt_nav_abbrev_en(const uint8_t* ptr, uint32_t len, uint8_t* out_ptr, uint32_t out_cap) {
    if (!ptr || len == 0u) return 0u;
    g_nav_abbrev_buf = rt::abbreviate_taipei_road_en(safe_sv(ptr, len));
    if (out_ptr && out_cap > 0u) {
        const size_t n = std::min<size_t>(g_nav_abbrev_buf.size(), static_cast<size_t>(out_cap));
        std::memcpy(out_ptr, g_nav_abbrev_buf.data(), n);
        return static_cast<uint32_t>(n);
    }
    return static_cast<uint32_t>(g_nav_abbrev_buf.size());
}

// ============================================================================
// Taipei Addresses & Store/Church/Parking PlaceIndex SSOT API
// ============================================================================

RT_EXPORT(rt_nav_load_places)
int32_t rt_nav_load_places(const uint8_t* ptr, uint32_t len) {
    if (!ptr || len == 0u) return 0;
    if (!g_nav_places.load_from_rtpl(std::span<const uint8_t>{ptr, static_cast<size_t>(len)})) return 0;
    return static_cast<int32_t>(g_nav_places.count());
}

RT_EXPORT(rt_nav_pick_place_xz)
int32_t rt_nav_pick_place_xz(float wx, float wz, float max_dist_w) {
    if (!g_nav_places.loaded()) return -1;
    const uint32_t id = g_nav_places.pick_at_world_xz(wx, wz, max_dist_w);
    return (id == UINT32_MAX) ? -1 : static_cast<int32_t>(id);
}

RT_EXPORT(rt_nav_place_addr_ptr)
const char* rt_nav_place_addr_ptr(uint32_t id) {
    const auto sv = g_nav_places.addr_of(id);
    return sv.empty() ? nullptr : sv.data();
}

RT_EXPORT(rt_nav_place_addr_len)
uint32_t rt_nav_place_addr_len(uint32_t id) {
    return static_cast<uint32_t>(g_nav_places.addr_of(id).size());
}

RT_EXPORT(rt_nav_place_store_ptr)
const char* rt_nav_place_store_ptr(uint32_t id) {
    const auto sv = g_nav_places.store_of(id);
    return sv.empty() ? nullptr : sv.data();
}

RT_EXPORT(rt_nav_place_store_len)
uint32_t rt_nav_place_store_len(uint32_t id) {
    return static_cast<uint32_t>(g_nav_places.store_of(id).size());
}

RT_EXPORT(rt_nav_place_center)
int32_t rt_nav_place_center(uint32_t id, float* out3) {
    if (!out3) return 0;
    float cx = 0.0f, cz = 0.0f, cr = 0.1f;
    if (!g_nav_places.center_of(id, cx, cz, cr)) return 0;
    out3[0] = cx;
    out3[1] = cz;
    out3[2] = cr;
    return 1;
}

// Why: O(1) lookup of a hovered building's oriented bounding box from its exact obj_id (avoids linear polygon scan).
// Depends on: rt::get_blueprint_building_obb (src/ui/nav_overlay.cpp).
// Used by: web/src/wasm_bridge.js (pickRay).
RT_EXPORT(rt_scene_building_obb_by_id)
int32_t rt_scene_building_obb_by_id(int32_t handle, uint32_t obj_id, float* out8) {
    if (!out8 || obj_id == 0u) return 0;
    const WasmSceneSlot* slot = get_scene_slot(handle);
    if (!slot) return 0;
    rt::BuildingObb obb{};
    if (!rt::get_blueprint_building_obb(&slot->scene, obj_id, obb)) return 0;
    for (size_t i = 0u; i < obb.size(); ++i) out8[i] = obb[i];
    return 1;
}

// Why: Single-source-of-truth hover-pick classifier shared with C++ desktop (src/main.cpp).
// Depends on: rt::resolve_hover_pick (src/ui/nav_overlay.cpp), g_nav_roads, g_nav_places.
// Used by: web/src/overlay.js (rtPickRoadAtClientPos).
RT_EXPORT(rt_nav_resolve_hover_pick)
int32_t rt_nav_resolve_hover_pick(int32_t hit, int32_t is_ground, int32_t is_inst,
                                  uint32_t obj_id, float hit_x, float hit_z, float hit_t,
                                  const float* opt_obb8, float* out13) {
    rt::BuildingObb in_obb{};
    if (opt_obb8) {
        for (size_t i = 0u; i < in_obb.size(); ++i) in_obb[i] = opt_obb8[i];
    }
    const rt::HoverPickResult hp = rt::resolve_hover_pick(
        rt::HoverPickInput{
            .hit = hit != 0,
            .is_ground = is_ground != 0,
            .is_inst = is_inst != 0,
            .obj_id = obj_id,
            .hit_x = hit_x,
            .hit_z = hit_z,
            .hit_t = hit_t,
            .opt_obb = opt_obb8 ? &in_obb : nullptr,
        },
        g_nav_roads.loaded() ? &g_nav_roads : nullptr,
        g_nav_places.loaded() ? &g_nav_places : nullptr);
    if (out13) {
        out13[0] = (hp.road_nid == UINT32_MAX) ? -1.0f : static_cast<float>(hp.road_nid);
        out13[1] = (hp.place_id == UINT32_MAX) ? -1.0f : static_cast<float>(hp.place_id);
        out13[2] = hp.bld_enabled ? 1.0f : 0.0f;
        out13[3] = static_cast<float>(hp.bld_obj_id);
        out13[4] = hp.pad;
        for (size_t i = 0u; i < hp.obb.size(); ++i) out13[5u + i] = hp.obb[i];
    }
    return (hp.road_nid != UINT32_MAX || hp.place_id != UINT32_MAX) ? 1 : 0;
}

RT_EXPORT(rt_nav_search_places)
uint32_t rt_nav_search_places(const uint8_t* ptr, uint32_t len, uint32_t max_results) {
    if (!ptr || len == 0u || !g_nav_places.loaded()) {
        g_nav_search_ids.clear();
        return 0u;
    }
    return static_cast<uint32_t>(g_nav_places.search(safe_sv(ptr, len), g_nav_search_ids,
                                                     std::min<uint32_t>(max_results, 32u)));
}

RT_EXPORT(rt_nav_search_ids_ptr)
const uint32_t* rt_nav_search_ids_ptr() {
    return g_nav_search_ids.empty() ? nullptr : g_nav_search_ids.data();
}

// ============================================================================
// Double-Precision 6-DOF Vehicle Physics SSOT API
// ============================================================================

RT_EXPORT(rt_drive_init)
int32_t rt_drive_init(int32_t scene_handle, float world_scale,
                      float spawn_x, float spawn_z, float yaw_rad) {
    WasmSceneSlot* slot = get_scene_slot(scene_handle);
    if (!slot || world_scale <= 1e-6f) return 0;
    g_vehicle_world_scale = static_cast<double>(world_scale);
    const rt::SceneCollider3D collider(&slot->scene, g_vehicle_world_scale,
                                       g_nav_dem.heights_m.empty() ? nullptr : &g_nav_dem);
    g_vehicle.spawn_on_ground(collider,
                              static_cast<double>(spawn_x) / g_vehicle_world_scale,
                              static_cast<double>(spawn_z) / g_vehicle_world_scale,
                              static_cast<double>(yaw_rad));
    g_vehicle_active = true;
    const rt::VehicleCameraPose cam = g_vehicle.compute_camera(
        rt::VehicleCameraMode::Chase, collider, g_vehicle_world_scale, 1.0 / 60.0);
    rt::build_dynamic_vehicle_mesh(g_vehicle, g_vehicle_world_scale,
                                   g_drive_geom, g_drive_shade, g_drive_bvh, g_drive_mats);
    fill_drive_telemetry(g_vehicle.telemetry(g_vehicle_world_scale, cam, rt::VehicleCameraMode::Chase));
    return 1;
}

RT_EXPORT(rt_drive_reset)
int32_t rt_drive_reset(int32_t scene_handle, float spawn_x, float spawn_z, float yaw_rad) {
    return rt_drive_init(scene_handle, static_cast<float>(g_vehicle_world_scale), spawn_x, spawn_z, yaw_rad);
}

RT_EXPORT(rt_drive_flip)
int32_t rt_drive_flip(int32_t scene_handle, int32_t cam_mode,
                      float orbit_yaw_offset, float orbit_pitch) {
    if (!g_vehicle_active) return 0;
    WasmSceneSlot* slot = get_scene_slot(scene_handle);
    if (!slot) return 0;
    const rt::SceneCollider3D collider(&slot->scene, g_vehicle_world_scale,
                                       g_nav_dem.heights_m.empty() ? nullptr : &g_nav_dem);
    g_vehicle.flip_upright(collider);
    const int cm = std::clamp(cam_mode, 0, static_cast<int>(rt::VehicleCameraMode::Count) - 1);
    const auto mode = static_cast<rt::VehicleCameraMode>(cm);
    const rt::VehicleCameraPose cam = g_vehicle.compute_camera(
        mode, collider, g_vehicle_world_scale, 1.0 / 60.0,
        static_cast<double>(orbit_yaw_offset), static_cast<double>(orbit_pitch));
    rt::build_dynamic_vehicle_mesh(g_vehicle, g_vehicle_world_scale,
                                   g_drive_geom, g_drive_shade, g_drive_bvh, g_drive_mats);
    fill_drive_telemetry(g_vehicle.telemetry(g_vehicle_world_scale, cam, mode));
    return 1;
}

RT_EXPORT(rt_drive_step)
int32_t rt_drive_step(int32_t scene_handle, float dt,
                      float throttle, float brake, float steer,
                      int32_t handbrake, int32_t cam_mode,
                      float orbit_yaw_offset, float orbit_pitch) {
    if (!g_vehicle_active) return 0;
    WasmSceneSlot* slot = get_scene_slot(scene_handle);
    if (!slot) return 0;
    const rt::SceneCollider3D collider(&slot->scene, g_vehicle_world_scale,
                                       g_nav_dem.heights_m.empty() ? nullptr : &g_nav_dem);
    rt::VehicleInput inp{};
    inp.throttle = static_cast<double>(throttle);
    inp.brake = static_cast<double>(brake);
    inp.steer = static_cast<double>(steer);
    inp.handbrake = (handbrake != 0);
    g_vehicle.step(static_cast<double>(dt), inp, collider);

    const int cm = std::clamp(cam_mode, 0, static_cast<int>(rt::VehicleCameraMode::Count) - 1);
    const auto mode = static_cast<rt::VehicleCameraMode>(cm);
    const rt::VehicleCameraPose cam = g_vehicle.compute_camera(
        mode, collider, g_vehicle_world_scale, static_cast<double>(dt),
        static_cast<double>(orbit_yaw_offset), static_cast<double>(orbit_pitch));
    rt::build_dynamic_vehicle_mesh(g_vehicle, g_vehicle_world_scale,
                                   g_drive_geom, g_drive_shade, g_drive_bvh, g_drive_mats);
    fill_drive_telemetry(g_vehicle.telemetry(g_vehicle_world_scale, cam, mode));
    return 1;
}

RT_EXPORT(rt_drive_telemetry_ptr)
const float* rt_drive_telemetry_ptr() { return g_drive_telemetry.data(); }

RT_EXPORT(rt_drive_dyn_geom_ptr)
const float* rt_drive_dyn_geom_ptr() {
    return g_drive_geom.empty() ? nullptr : reinterpret_cast<const float*>(g_drive_geom.data());
}
RT_EXPORT(rt_drive_dyn_shade_ptr)
const float* rt_drive_dyn_shade_ptr() {
    return g_drive_shade.empty() ? nullptr : reinterpret_cast<const float*>(g_drive_shade.data());
}
RT_EXPORT(rt_drive_dyn_bvh_ptr)
const float* rt_drive_dyn_bvh_ptr() {
    return g_drive_bvh.empty() ? nullptr : reinterpret_cast<const float*>(g_drive_bvh.data());
}
RT_EXPORT(rt_drive_dyn_mats_ptr)
const float* rt_drive_dyn_mats_ptr() {
    return g_drive_mats.empty() ? nullptr : reinterpret_cast<const float*>(g_drive_mats.data());
}
RT_EXPORT(rt_drive_dyn_tri_count)
uint32_t rt_drive_dyn_tri_count() { return static_cast<uint32_t>(g_drive_geom.size()); }
RT_EXPORT(rt_drive_dyn_bvh_count)
uint32_t rt_drive_dyn_bvh_count() { return static_cast<uint32_t>(g_drive_bvh.size()); }
RT_EXPORT(rt_drive_dyn_mat_count)
uint32_t rt_drive_dyn_mat_count() { return static_cast<uint32_t>(g_drive_mats.size()); }

// ============================================================================
// On-Demand Hero Building Streaming SSOT API (RTH1 + HeroStreamCache)
// ============================================================================

// Why: Enables O(1) hero streaming gate in Web Preview (zero worker IPC when scene has no heroes).
// Depends on: SceneBlueprint::heroes (src/io/proc_mesh.h).
// Used by: web/src/wasm_bridge.js (loadRtp).
RT_EXPORT(rt_scene_hero_count)
uint32_t rt_scene_hero_count(int32_t handle) {
    const WasmSceneSlot* slot = get_scene_slot(handle);
    if (!slot || !slot->scene.blueprint) return 0u;
    return static_cast<uint32_t>(slot->scene.blueprint->heroes.size());
}

// Why: Single-source-of-truth priority selector shared with Desktop C++ (plan_next_missing_hero).
// Depends on: rt::plan_next_missing_hero (src/io/proc_mesh.cpp).
// Used by: web/src/wasm_bridge.js (nextMissingHero).
RT_EXPORT(rt_scene_hero_next_missing)
uint32_t rt_scene_hero_next_missing(int32_t handle,
                                    const uint32_t* skip_ids_ptr,
                                    uint32_t skip_count,
                                    uint8_t* out_slug_ptr,
                                    uint32_t out_slug_cap,
                                    uint32_t* out_slug_len) {
    if (out_slug_len) *out_slug_len = 0u;
    const WasmSceneSlot* slot = get_scene_slot(handle);
    if (!slot || !slot->scene.blueprint) return 0u;
    std::span<const uint32_t> skip_span{};
    if (skip_ids_ptr && skip_count > 0u) {
        skip_span = std::span<const uint32_t>{skip_ids_ptr, static_cast<size_t>(skip_count)};
    }
    const int idx = rt::plan_next_missing_hero(*slot->scene.blueprint,
                                               slot->scene.hero_cache.get(),
                                               slot->scene.camera,
                                               skip_span);
    if (idx < 0) return 0u;
    const auto& h = slot->scene.blueprint->heroes[static_cast<size_t>(idx)];
    if (out_slug_ptr && out_slug_cap > 0u) {
        const size_t n = std::min<size_t>(h.slug.size(), static_cast<size_t>(out_slug_cap));
        std::memcpy(out_slug_ptr, h.slug.data(), n);
        if (out_slug_len) *out_slug_len = static_cast<uint32_t>(n);
    } else if (out_slug_len) {
        *out_slug_len = static_cast<uint32_t>(h.slug.size());
    }
    return h.hero_id;
}

// Why: Decodes fetched RTH1 hero bytes directly into the bounded Wasm LRU HeroStreamCache (<=16 MB).
// Depends on: rt::load_rth_bytes, rt::HeroStreamCache (src/io/hero_loader.cpp).
// Used by: web/src/wasm_bridge.js (uploadHeroRth).
RT_EXPORT(rt_scene_hero_upload_rth)
int32_t rt_scene_hero_upload_rth(int32_t handle, uint32_t hero_id,
                                 const uint8_t* ptr, uint32_t len) {
    WasmSceneSlot* slot = get_scene_slot(handle);
    if (!slot || hero_id == 0u || !ptr || len == 0u) {
        g_last_error = "Invalid hero upload arguments";
        return 0;
    }
    if (!slot->scene.hero_cache) {
        slot->scene.hero_cache = std::make_shared<rt::HeroStreamCache>();
    }
    std::string err;
    auto asset = rt::load_rth_bytes(std::span<const uint8_t>{ptr, static_cast<size_t>(len)},
                                    hero_id, rt::kHeroObjIdBase + hero_id, &err);
    if (!asset) {
        g_last_error = err.empty() ? "Failed to decode RTH1 hero payload" : err;
        return 0;
    }
    slot->scene.hero_cache->insert(hero_id, std::move(*asset));
    return 1;
}

// Why: Exposes resident LRU hero count for telemetry & test assertions.
// Depends on: rt::HeroStreamCache::count (src/io/hero_loader.h).
// Used by: web/src/wasm_bridge.js (nextMissingHero / uploadHeroRth).
RT_EXPORT(rt_scene_hero_resident_count)
uint32_t rt_scene_hero_resident_count(int32_t handle) {
    const WasmSceneSlot* slot = get_scene_slot(handle);
    if (!slot || !slot->scene.hero_cache) return 0u;
    return static_cast<uint32_t>(slot->scene.hero_cache->count());
}

// ============================================================================
// Wavefront .OBJ Text Parser SSOT API (shared with src/io/obj_loader.cpp)
// ============================================================================

// Why: Single source of truth for parsing .obj files in C++ and JavaScript (web/index.html & web/heroes.html).
// Depends on: rt::parse_obj_text (src/io/obj_parse.cpp).
// Used by: web/src/obj_loader.js, web/src/heroes.html.
RT_EXPORT(rt_obj_parse)
uint32_t rt_obj_parse(const uint8_t* ptr, uint32_t len) {
    g_obj_pos.clear();
    g_obj_nrm.clear();
    g_obj_uv.clear();
    g_obj_mat_ids.clear();
    g_obj_mtl_names.clear();
    g_obj_bbox = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    if (!ptr || len == 0u) return 0u;

    rt::ParsedObjText parsed = rt::parse_obj_text(safe_sv(ptr, len));
    g_obj_mtl_names = std::move(parsed.mtl_names);
    if (parsed.has_bounds) {
        g_obj_bbox = {parsed.bmin.x, parsed.bmin.y, parsed.bmin.z,
                      parsed.bmax.x, parsed.bmax.y, parsed.bmax.z};
    }

    const size_t n = parsed.tris.size();
    g_obj_pos.reserve(n * 9u);
    g_obj_nrm.reserve(n * 9u);
    g_obj_uv.reserve(n * 6u);
    g_obj_mat_ids.reserve(n);

    for (const rt::ParsedRawTri& t : parsed.tris) {
        const rt::Vec3 e1 = t.p1 - t.p0;
        const rt::Vec3 e2 = t.p2 - t.p0;
        const rt::Vec3 fc = rt::cross(e1, e2);
        const float fc_sq = rt::length_sq(fc);
        if (!(fc_sq > 1e-16f)) continue;
        const rt::Vec3 fn = fc / std::sqrt(fc_sq);
        const rt::Vec3 n0 = t.has_n0 ? rt::normalize(t.n0) : fn;
        const rt::Vec3 n1 = t.has_n1 ? rt::normalize(t.n1) : fn;
        const rt::Vec3 n2 = t.has_n2 ? rt::normalize(t.n2) : fn;

        g_obj_pos.insert(g_obj_pos.end(), {t.p0.x, t.p0.y, t.p0.z, t.p1.x, t.p1.y, t.p1.z, t.p2.x, t.p2.y, t.p2.z});
        g_obj_nrm.insert(g_obj_nrm.end(), {n0.x, n0.y, n0.z, n1.x, n1.y, n1.z, n2.x, n2.y, n2.z});
        g_obj_uv.insert(g_obj_uv.end(), {t.uv0.x, t.uv0.y, t.uv1.x, t.uv1.y, t.uv2.x, t.uv2.y});
        g_obj_mat_ids.push_back(static_cast<uint32_t>(t.mtl_slot));
    }
    return static_cast<uint32_t>(g_obj_mat_ids.size());
}

RT_EXPORT(rt_obj_pos_ptr)
const float* rt_obj_pos_ptr() { return g_obj_pos.empty() ? nullptr : g_obj_pos.data(); }

RT_EXPORT(rt_obj_nrm_ptr)
const float* rt_obj_nrm_ptr() { return g_obj_nrm.empty() ? nullptr : g_obj_nrm.data(); }

RT_EXPORT(rt_obj_uv_ptr)
const float* rt_obj_uv_ptr() { return g_obj_uv.empty() ? nullptr : g_obj_uv.data(); }

RT_EXPORT(rt_obj_mat_ids_ptr)
const uint32_t* rt_obj_mat_ids_ptr() { return g_obj_mat_ids.empty() ? nullptr : g_obj_mat_ids.data(); }

RT_EXPORT(rt_obj_bbox_ptr)
const float* rt_obj_bbox_ptr() { return g_obj_bbox.data(); }

RT_EXPORT(rt_obj_mtl_count)
uint32_t rt_obj_mtl_count() { return static_cast<uint32_t>(g_obj_mtl_names.size()); }

RT_EXPORT(rt_obj_mtl_name_ptr)
const char* rt_obj_mtl_name_ptr(uint32_t idx) {
    if (idx >= g_obj_mtl_names.size()) return nullptr;
    return g_obj_mtl_names[idx].data();
}

RT_EXPORT(rt_obj_mtl_name_len)
uint32_t rt_obj_mtl_name_len(uint32_t idx) {
    if (idx >= g_obj_mtl_names.size()) return 0u;
    return static_cast<uint32_t>(g_obj_mtl_names[idx].size());
}
