#pragma once

#include "io/png_loader.h"
#include "math/math.h"
#include "math/world_pos.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

namespace rt {

enum class MaterialType : uint32_t {
    Diffuse = 0,
    Metal = 1,
    Emissive = 2,
    Dielectric = 3,
    Coat = 4
};

// Shared 1:1 across C++ CPU tracer, GLSL std430 SSBO, GLSL 330 data textures, and WGSL storage buffers.
struct alignas(16) GpuSphere {
    Vec4 center_radius; // xyz = center, w = radius
    Vec4 albedo_type;   // xyz = albedo color, w = float(MaterialType)
    Vec4 params;        // x = roughness, y = ior, z = emission_strength, w = unused
};
static_assert(std::is_trivially_copyable_v<GpuSphere>);
static_assert(std::is_standard_layout_v<GpuSphere>);
static_assert(alignof(GpuSphere) == 16);
static_assert(sizeof(GpuSphere) == 48, "GpuSphere must be 48 bytes (std430 aligned)");

struct alignas(16) GpuMaterial {
    Vec4 albedo_type;   // xyz = albedo color, w = float(MaterialType)
    Vec4 params;        // x = roughness, y = ior, z = emission_strength, w = tex_flags (bit0=albedo, bit1=emissive)
    Vec4 tex_rect;      // x = u_min, y = v_min, z = u_span, w = v_span (albedo atlas rect)
    Vec4 emissive_rect; // x = u_min, y = v_min, z = u_span, w = v_span (emissive atlas rect)
};
static_assert(std::is_trivially_copyable_v<GpuMaterial>);
static_assert(std::is_standard_layout_v<GpuMaterial>);
static_assert(alignof(GpuMaterial) == 16);
static_assert(sizeof(GpuMaterial) == 64, "GpuMaterial must be 64 bytes (std430 aligned)");

struct alignas(16) GpuTriangle {
    Vec4 v0_u0;   // xyz = v0, w = u0
    Vec4 e1_v0;   // xyz = v1 - v0, w = v0
    Vec4 e2_u1;   // xyz = v2 - v0, w = u1
    Vec4 n0_v1;   // xyz = n0, w = v1
    Vec4 n1_u2;   // xyz = n1, w = u2
    Vec4 n2_v2;   // xyz = n2, w = v2
    // Why: Stores per-building ID in unused padding float with 0 B struct growth so hover highlight never spills onto props/neighbors.
    // Depends on: src/io/proc_mesh.cpp (generate_proc_building stamps i+1; terrain/sweeps/instanced props stay 0).
    // Used by: src/scene/scene.cpp (raycast_primary), src/tracer/shader_sources.h, web/src/backend_webgpu.js.
    Vec4 mat_pad; // x = float(material_index), y = float(obj_id) (0=non-building, 1..N=building id), zw = unused
};
static_assert(std::is_trivially_copyable_v<GpuTriangle>);
static_assert(std::is_standard_layout_v<GpuTriangle>);
static_assert(alignof(GpuTriangle) == 16);
static_assert(sizeof(GpuTriangle) == 112, "GpuTriangle must be 112 bytes (std430 aligned)");

// Split GPU-only triangle buffers so BVH/TLAS intersection reads only 48 B/tri (hot)
// and fetches the 64 B normal/material payload (cold) once per winning hit.
struct alignas(16) GpuTriGeom {
    Vec4 v0_u0;
    Vec4 e1_v0;
    Vec4 e2_u1;
};
static_assert(std::is_trivially_copyable_v<GpuTriGeom>);
static_assert(std::is_standard_layout_v<GpuTriGeom>);
static_assert(alignof(GpuTriGeom) == 16);
static_assert(sizeof(GpuTriGeom) == 48, "GpuTriGeom must be 48 bytes");

struct alignas(16) GpuTriShade {
    Vec4 n0_v1;
    Vec4 n1_u2;
    Vec4 n2_v2;
    Vec4 mat_pad;
};
static_assert(std::is_trivially_copyable_v<GpuTriShade>);
static_assert(std::is_standard_layout_v<GpuTriShade>);
static_assert(alignof(GpuTriShade) == 16);
static_assert(sizeof(GpuTriShade) == 64, "GpuTriShade must be 64 bytes");
static_assert(sizeof(GpuTriangle) == sizeof(GpuTriGeom) + sizeof(GpuTriShade),
              "GpuTriangle must split cleanly into GpuTriGeom + GpuTriShade");
static_assert(offsetof(GpuTriangle, v0_u0) == offsetof(GpuTriGeom, v0_u0));
static_assert(offsetof(GpuTriangle, e1_v0) == offsetof(GpuTriGeom, e1_v0));
static_assert(offsetof(GpuTriangle, e2_u1) == offsetof(GpuTriGeom, e2_u1));
static_assert(offsetof(GpuTriangle, n0_v1) == sizeof(GpuTriGeom) + offsetof(GpuTriShade, n0_v1));
static_assert(offsetof(GpuTriangle, n1_u2) == sizeof(GpuTriGeom) + offsetof(GpuTriShade, n1_u2));
static_assert(offsetof(GpuTriangle, n2_v2) == sizeof(GpuTriGeom) + offsetof(GpuTriShade, n2_v2));
static_assert(offsetof(GpuTriangle, mat_pad) == sizeof(GpuTriGeom) + offsetof(GpuTriShade, mat_pad));

struct alignas(16) GpuBvhNode {
    Vec4 bmin_left;  // xyz = aabb min, w = float(left_child or tri_offset / inst_offset)
    Vec4 bmax_count; // xyz = aabb max, w = float(tri_count or inst_count; 0 => internal node)
};
static_assert(std::is_trivially_copyable_v<GpuBvhNode>);
static_assert(std::is_standard_layout_v<GpuBvhNode>);
static_assert(alignof(GpuBvhNode) == 16);
static_assert(sizeof(GpuBvhNode) == 32, "GpuBvhNode must be 32 bytes (std430 aligned)");

struct alignas(16) GpuInstance {
    Vec4 pos_scale; // xyz = world translation, w = uniform scale (> 0)
    Vec4 rot_blas;  // x = cos(ry), y = sin(ry), z = float(blas_root_node_idx), w = float(mat_override_idx; -1 => none)
};
static_assert(std::is_trivially_copyable_v<GpuInstance>);
static_assert(std::is_standard_layout_v<GpuInstance>);
static_assert(alignof(GpuInstance) == 16);
static_assert(sizeof(GpuInstance) == 32, "GpuInstance must be 32 bytes (std430 aligned)");

struct alignas(16) GpuCamera {
    Vec4 origin_fov;     // xyz = origin, w = vertical fov in degrees
    Vec4 forward_aspect; // xyz = forward (unit), w = aspect ratio (width/height)
    Vec4 right_pad;      // xyz = right (unit), w = 0
    Vec4 up_pad;         // xyz = up (unit), w = 0
};
static_assert(std::is_trivially_copyable_v<GpuCamera>);
static_assert(std::is_standard_layout_v<GpuCamera>);
static_assert(alignof(GpuCamera) == 16);
static_assert(sizeof(GpuCamera) == 64, "GpuCamera must be 64 bytes (std430 aligned)");

struct OrbitCamera {
    Vec3 target = {0.0f, 0.85f, 0.0f};
    float yaw = 0.35f;   // radians
    float pitch = 0.22f; // radians
    float distance = 6.2f;
    float fov_deg = 45.0f;

    void reset() noexcept;
    void look(float dx, float dy) noexcept;
    void orbit(float dx, float dy) noexcept;
    void look_angles(float d_yaw, float d_pitch) noexcept;
    void orbit_angles(float d_yaw, float d_pitch) noexcept;
    [[nodiscard]] float rad_per_pixel(int viewport_height) const noexcept;
    void touch_look(float dx, float dy, int viewport_height) noexcept;
    void touch_orbit(float dx, float dy, int viewport_height) noexcept;
    void pan(float dx, float dy) noexcept;
    void pan_screen(float dx, float dy, float ref_distance, int viewport_height) noexcept;
    void zoom(float delta) noexcept;
    void dolly_free(float pinch_px, float move_scale, int viewport_height) noexcept;
    void move_target(float forward_amt, float right_amt, float up_amt) noexcept;

    [[nodiscard]] Vec3 forward() const noexcept;
    [[nodiscard]] Vec3 right() const noexcept;
    [[nodiscard]] Vec3 up() const noexcept;
    [[nodiscard]] Vec3 position() const noexcept;
    [[nodiscard]] WorldPos world_target(TileCoord origin) const noexcept;
    [[nodiscard]] WorldPos world_position(TileCoord origin) const noexcept;
    [[nodiscard]] GpuCamera compute_gpu_camera(float aspect) const noexcept;
};

struct SceneBlueprint;
struct RtgDecoded;
class HeroStreamCache;
struct WorldManifest;
class WorldTileCache;

struct GroundDetailRequest {
    int tier = 3;          // 0=street(280m), 1=mid(900m), 2=district(2.8km), 3=disable(global)
    int resolution = 0;    // 512 draft or 1024/1536/2048 fine
    float half_win = 1.4f;
    float focus_x = 0.0f;
    float focus_z = 0.0f;
    Vec4 uv_rect{0.0f, 0.0f, 0.0f, 0.0f};
};

struct LodStats {
    float quality_scale = 1.0f;
    int tri_budget = 1850000;
    size_t total_tris = 0;
    size_t bld_lod0 = 0;
    size_t bld_lod1 = 0;
    size_t bld_lod2 = 0;
    size_t bld_lod3 = 0;
    size_t bld_culled = 0;
    size_t sweep_lod0 = 0;
    size_t sweep_lod1 = 0;
    size_t sweep_lod2 = 0;
    size_t sweep_tex_only = 0;
    size_t inst_active = 0;
    size_t inst_culled = 0;
};

// Why: Primary hit metadata distinguishing static procedural buildings (obj_id > 0) from instanced props (is_inst = true).
// Depends on: GpuTriangle::mat_pad.y stamped in src/io/proc_mesh.cpp.
// Used by: src/main.cpp, src/wasm/wasm_api.cpp (rt_scene_pick_ray), tests/test_cpu_tracer.cpp.
struct SceneRayHit {
    bool hit = false;
    bool is_tri = false;
    bool is_inst = false;
    float t = 1e30f;
    Vec3 pos{};
    Vec3 normal{0.0f, 1.0f, 0.0f};
    int mat_idx = -1;
    uint32_t obj_id = 0u;
};

struct Scene {
    Scene() = default;
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;
    Scene(Scene&&) noexcept = default;
    Scene& operator=(Scene&&) noexcept = default;

    std::vector<GpuSphere> spheres;
    std::vector<GpuMaterial> materials;
    std::vector<GpuTriangle> triangles;
    std::vector<GpuBvhNode> bvh_nodes;
    std::vector<GpuInstance> instances;
    int tlas_root = -1;

    // Host-side BLAS / instance staging buffers consumed and cleared by finalize()
    // Why: Optional prebuilt_bvh caches immutable prop BLAS BVHs once on SceneBlueprint so
    //      adaptive LOD rebuilds skip re-running build_bvh() across all 93 prop meshes (~27 ms/LOD).
    // Depends on: build_bvh() (src/scene/bvh.h).
    // Used by: src/io/rtp_loader.cpp, src/io/scene_loader.cpp, src/scene/scene.cpp.
    struct BlasMesh {
        std::vector<GpuTriangle> triangles;
        std::vector<GpuBvhNode> prebuilt_bvh;
        Vec3 bmin{};
        Vec3 bmax{};
    };
    static void prebuild_blas_bvhs(std::vector<BlasMesh>& meshes);
    struct PendingInstance {
        int blas_index = -1;
        Vec3 pos{};
        float scale = 1.0f;
        float rot_y_deg = 0.0f;
        int mat_override = -1;
    };
    std::vector<BlasMesh> blas_meshes;
    std::vector<PendingInstance> pending_instances;

    // Optional per-material texture references (index -> index in `textures`, -1 = none)
    std::vector<ImageRgba8> textures;
    std::vector<int> material_tex_index;
    std::vector<int> material_emissive_tex_index;

    // Shelf-packed RGBA8 texture atlas generated by finalize()
    int atlas_width = 1;
    int atlas_height = 1;
    std::vector<uint8_t> atlas_rgba{255u, 255u, 255u, 255u};

    // Optional vector ground map (RTG1) for on-the-fly ground texture synthesis
    std::vector<uint8_t> ground_rtg_bytes;
    std::shared_ptr<const RtgDecoded> ground_rtg_decoded;
    int ground_mat_index = -1;
    int ground_tex_res = 2048;

    // Optional 3-ring nested camera-local detail clipmap (near/mid/far simultaneous LODs)
    static constexpr int kDetailRingCount = 3;
    struct GroundDetailRing {
        int width = 1;
        int height = 1;
        std::vector<uint8_t> rgba{255u, 255u, 255u, 0u};
        Vec4 uv_rect{0.0f, 0.0f, 0.0f, 0.0f};    // z > 0 => ring active
        Vec4 world_rect{0.0f, 0.0f, 0.0f, 0.0f}; // x0, z0, x1, z1 in world units
        int res_current = 0;                     // 0 (inactive/empty) | 512 (draft) .. 2048 (fine)
        Vec2 center_xz{1e9f, 1e9f};
        uint32_t content_gen = 0u;
        bool dirty = false;
    };
    struct SurfaceDecalRing {
        int width = 1;
        int height = 1;
        std::vector<uint8_t> rgba{0u, 0u, 0u, 0u}; // premultiplied RGBA8 (alpha=0 => transparent)
        Vec4 world_rect{0.0f, 0.0f, 0.0f, 0.0f};   // x0, z0, x1, z1 in world units
        bool dirty = false;
    };
    std::array<GroundDetailRing, kDetailRingCount> detail_rings{};
    std::array<SurfaceDecalRing, kDetailRingCount> decal_rings{};
    bool decals_enabled = false;
    // Why: Active building hover highlight state (display-shader only; zero path-tracer accumulation reset).
    // Depends on: rt::resolve_hover_pick (src/ui/nav_overlay.cpp) in src/main.cpp.
    // Used by: src/tracer/gpu_tracer.cpp -> src/gfx/gfx_gl.cpp -> src/tracer/shader_sources.h.
    Vec4 hover_bld_box{0.0f, 0.0f, 0.0f, 0.0f}; // cx, cz, hx, hz in world units
    Vec4 hover_bld_rot{1.0f, 0.0f, 0.010f, 0.0f}; // cos_a, sin_a, pad, unused
    Vec4 hover_bld_y{0.0f, 0.0f, 0.0f, 0.0f};     // y_base, y_top (y_top <= y_base => unconstrained Y)
    bool hover_bld_enabled = false;
    uint32_t hover_bld_obj_id = 0u;
    int detail_mat_index = -1;
    int detail_lod_tier = -1;     // finest active ring 0..2, or 3 = global-only
    int detail_res_current = 0;   // resolution of finest active ring

    // Runtime-only dynamic 3D Taipei street-name sign atlas & BLAS tracking (not serialized in RTP1)
    int sign_atlas_y0 = -1;
    int sign_mat_base = -1;
    int sign_cantilever_blas_idx = -1;
    int sign_pole_blas_idx = -1;
    int sign_cantilever_blas_root = -1;
    int sign_pole_blas_root = -1;

    // Optional on-the-fly parametric blueprint for camera-adaptive multi-level LOD generation
    std::shared_ptr<SceneBlueprint> blueprint;
    // Bounded thread-safe LRU cache of on-demand streamed RTH1 hero building BLAS meshes.
    // Why: Caps Wasm (<=16 MB) & Desktop (<=48 MB) RAM across 200-500+ streamable heroes.
    // Depends on: HeroStreamCache (src/io/hero_loader.h).
    // Used by: src/io/proc_mesh.cpp, src/scene/async_updater.cpp, src/wasm/wasm_api.cpp, src/main.cpp.
    std::shared_ptr<HeroStreamCache> hero_cache;
    // Optional large-world tiled streaming manifest ("RTW1") and bounded LRU 2 km tile cache ("RTT1").
    // Why: Enables island/planet-scale worlds with O(1) active RAM & < 5 ms TLAS-only moves.
    // Depends on: WorldManifest / WorldTileCache (src/io/world_tile.h).
    // Used by: src/io/world_tile.cpp, src/ui/nav_overlay.cpp, tools/render_cli.cpp.
    std::shared_ptr<WorldManifest> world_manifest;
    std::shared_ptr<WorldTileCache> world_tiles;
    // Optional pre-split hot/cold GPU triangle buffers produced off-thread by AsyncSceneUpdater
    std::vector<GpuTriGeom> tri_geom_cache;
    std::vector<GpuTriShade> tri_shade_cache;
    LodStats lod_stats{};
    Vec2 lod_center_xz{1e9f, 1e9f};
    Vec3 lod_eye_pos{1e9f, 1e9f, 1e9f};
    Vec2 lod_fwd_xz{0.0f, -1.0f};
    int tri_budget = 1850000;

    // Floating-origin integer tile anchor (2 km x 2 km per tile; {0,0} = Taipei Main Station).
    // Why: Keeps camera/BVH/shader local float32 coordinates bounded in [-10, +10) (< 0.1 mm precision)
    //      across whole-Taiwan / planet-scale worlds without double-precision shader math.
    // Depends on: TileCoord / WorldPos (src/math/world_pos.h).
    // Used by: Scene::rebase_floating_origin(), OrbitCamera::world_target()/world_position(),
    //          src/ui/nav_overlay.{h,cpp}, docs/LARGE_WORLD_ARCHITECTURE.md.
    TileCoord origin_tile{};
    OrbitCamera camera;
    float sky_intensity = 1.0f;
    float metal_roughness = 0.08f;
    Vec3 sun_dir = {-0.460179f, 0.664703f, 0.562441f}; // normalize(-0.45, 0.65, 0.55)
    float haze_density = 0.0f;
    float sun_direct = 0.0f;
    bool dirty = true;
    bool atlas_dirty = true;
    bool materials_dirty = false;

    // Reserved dynamic mini-BVH tail slice (e.g. player-driven 3D vehicle) with zero extra GPU bindings
    static constexpr size_t kMaxDynTris = 1024u;
    static constexpr size_t kMaxDynBvh = 1024u;
    static constexpr size_t kMaxDynMats = 16u;
    std::vector<GpuTriGeom> dyn_tri_geom;
    std::vector<GpuTriShade> dyn_tri_shade;
    std::vector<GpuBvhNode> dyn_bvh_nodes;
    std::vector<GpuMaterial> dyn_materials;
    bool dyn_dirty = false;

    [[nodiscard]] bool rebase_floating_origin() noexcept;
    void sync_material_params() noexcept;
    void pack_texture_atlas();
    void rebuild_acceleration(bool consume_staging = true);
    void detect_sign_blases() noexcept;
    [[nodiscard]] SceneRayHit raycast_primary(const Vec3& ro, const Vec3& rd,
                                              float max_t = 1e30f,
                                              float min_t = 0.001f) const noexcept;
    void finalize();
    bool rebuild_adaptive_lod(int budget = 0);
    bool update_adaptive_lod(float move_threshold = 1.2f);
    std::shared_ptr<const RtgDecoded> ensure_rtg_decoded();
    // Plans ALL stale/missing/deactivated ground detail rings ordered largest-ring-first (T2 -> T1 -> T0).
    // Why: Prioritizing largest rings prevents fast camera movement from starving T2/T1 and dropping all ground detail,
    //      while allowing multi-core desktop hosts to rasterize multiple stale rings concurrently across idle CPU cores.
    [[nodiscard]] std::vector<GroundDetailRequest> plan_ground_detail_updates(bool draft_only = false,
                                                                              int max_res = 2048) const;
    // Returns the highest-priority single ring update (largest stale ring first via plan_ground_detail_updates).
    [[nodiscard]] std::optional<GroundDetailRequest> plan_ground_detail_update(bool draft_only = false,
                                                                               int max_res = 2048) const;
    void apply_ground_detail(const GroundDetailRequest& req, ImageRgba8&& img);
    bool update_ground_detail(int detail_res = 2048);
};
static_assert(Scene::kDetailRingCount == 3, "Shaders expect exactly 3 nested ground detail rings");

struct ScenePreset {
    std::string_view id;
    std::string_view name;
    std::string_view description;
    Scene (*build)();
};

[[nodiscard]] Scene create_default_scene();
[[nodiscard]] Scene create_cornell_orbs_scene();
[[nodiscard]] Scene create_crystal_shrine_scene();
[[nodiscard]] Scene create_taipei_city_scene();
[[nodiscard]] std::span<const ScenePreset> get_scene_presets() noexcept;
[[nodiscard]] std::optional<Scene> create_scene_by_id(std::string_view id);

} // namespace rt
