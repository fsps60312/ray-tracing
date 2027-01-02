#pragma once

#include "math/math.h"
#include "scene/scene.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rt {

// Generic on-the-fly 3D swept structure descriptor for variable-length/width/height/shape
// linear infrastructure (elevated expressways, MRT U-guideways, skybridges, floodwalls/medians,
// and raised 15 cm sidewalks).
struct ProcSweepDesc {
    enum class Profile : uint8_t {
        BoxDeck = 0,          // Chamfered box-girder road deck + Jersey parapets + optional acoustic barriers
        UGuideway = 1,        // Elevated rail/MRT concrete U-trough + dual running/guide rails
        Skybridge = 2,        // Pedestrian overpass / covered glass skywalk with optional canopy & portal ribs
        Wall = 3,             // Tapered retaining wall, river floodwall/levee, or raised boulevard median
        Sidewalk = 4,         // Raised 15 cm sidewalk slab + chiseled granite curb + barrier-free end ramps
        TunnelTube = 5,       // Enclosed underground vehicular tunnel barrel (floor, tiled walls, ceiling, LED strips, portals)
        UnderpassTrough = 6,  // Open-top descending U-ramp trough with concrete retaining walls & coping
    };

    Profile profile = Profile::BoxDeck;
    float width = 0.12f;      // Base width (meters * 0.01)
    float top_width = 0.0f;   // Optional top width for Wall (0 => 0.45 * width)
    float depth = 0.016f;     // Girder depth below pt.y (or footing embed below pt.y for Wall)
    float wall_h = 0.010f;    // Parapet/trough/railing height (or crest height above pt.y for Wall)
    float barrier_h = 0.0f;   // Acoustic sound barrier height above parapet (BoxDeck)
    float roof_h = 0.0f;      // Glass-enclosed canopy height above deck (Skybridge; 0 = open)
    float uv_v = 8.333f;      // Longitudinal UV tile rate (per world unit)

    int mat_top = 0;          // Road/track/walkway/crest material index
    int mat_side = 0;         // Girder soffit/web or wall face material index
    int mat_parapet = 0;      // Concrete parapet/trough wall material index
    int mat_rail = 0;         // Steel rails / ribs / barrier frame material index
    int mat_glass = 0;        // Glazing / balustrade / translucent acoustic panel material index
    int mat_roof = 0;         // Overhead canopy slab material index

    Vec2 center_xz{0.0f, 0.0f};
    float bound_r = 0.0f;
    std::vector<Vec3> pts;    // World-space centerline points (1 unit = 100 m)
};

// Generic variable-height support pier / column descriptor (quantized to shared BLAS meshes).
struct ProcPillarDesc {
    enum class Style : uint8_t {
        Hammerhead = 0, // Single octagonal shaft + flared haunch + T-cap beam + base plinth
        Portal = 1,     // Twin octagonal shafts + heavy crosshead beam (wide decks / crossings)
        Column = 2,     // Slim cylindrical column + top saddle bracket (skybridges / footbridges)
    };

    Style style = Style::Hammerhead;
    Vec3 top_pos{};           // World-space top soffit attachment point (local y = 0)
    float height = 0.08f;     // Total shaft height downward from top_pos (local y = -height)
    float cap_w = 0.08f;      // Cap beam / crosshead span along local X
    float rot_y_deg = 0.0f;   // Yaw around +Y in degrees
    int mat_main = 0;
    int mat_trim = 0;
};

struct ProcStationDesc {
    Vec3 ground_pos{};        // World-space ground centerline beneath station
    float deck_h = 0.105f;    // Platform deck height above ground_pos
    float length = 0.72f;     // Station hall length along local Z
    float width = 0.22f;      // Station hall width along local X
    float rot_y_deg = 0.0f;   // Yaw around +Y aligning local Z with viaduct tangent
    int mat_side = 0;         // Structural concrete deck & columns
    int mat_trim = 0;         // Dark concrete collars / plinths
    int mat_glass = 0;        // Curtain wall glazing
    int mat_roof = 0;         // Canopy roof slab
    int mat_rail = 0;         // Dark steel structural portal ribs / frames
    int mat_accent = 0;       // Metro accent fascia band
};

// Concave building descriptors (LOD0-only CSG-free 2.5D primitives; see docs/CONCAVE_BUILDINGS.md).
// Why: Enables walkable 1F arcades (騎樓), 2F overpass colonnades, recessed balconies, parking ramp
//      portals, dorm courtyards/atriums, and wind-holes with zero 3D boolean CSG or distant LOD cost.
// Depends on: Vec2 (src/math/math.h).
// Used by: src/io/proc_mesh.cpp, src/io/scene_loader.cpp, src/io/rtp_loader.cpp, tests/test_cpu_tracer.cpp.
struct BuildingHoleDesc {
    std::vector<Vec2> poly_xz; // CW inner ring in world XZ (inward normals)
    float y_floor_rel = 0.0f;  // Courtyard floor height relative to y_base (0 => ground open-air)
    uint8_t flags = 0u;        // bit0 = skylight cap, bit1 = rim parapet
    int wall_mat = -1;         // -1 => inherit parent wall_mat
    int floor_mat = -1;        // -1 => inherit parent roof_mat
};

enum class RecessKind : uint8_t {
    Arcade1F = 0,       // 1F setback colonnade (騎樓) + perimeter columns + soffit + floor
    Colonnade2F = 1,    // 2F open-air setback gallery + optional guardrail + skybridge dock
    BalconyGrid = 2,    // Repeated upper-floor recessed loggia bays + low balustrades
    ParkingPortal = 3,  // Ground-floor cutout + sloped downward ramp tunnel
    SkybridgeDoor = 4,  // Upper-floor doorway cutout docking an outbound Skybridge sweep
    PassagePortal = 5,  // Ground-level alcove / through-passage
    Count = 6,
};
static_assert(static_cast<uint8_t>(RecessKind::Arcade1F) == 0u);
static_assert(static_cast<uint8_t>(RecessKind::Colonnade2F) == 1u);
static_assert(static_cast<uint8_t>(RecessKind::BalconyGrid) == 2u);
static_assert(static_cast<uint8_t>(RecessKind::ParkingPortal) == 3u);
static_assert(static_cast<uint8_t>(RecessKind::SkybridgeDoor) == 4u);
static_assert(static_cast<uint8_t>(RecessKind::PassagePortal) == 5u);
static_assert(static_cast<uint8_t>(RecessKind::Count) == 6u);

// Canonical SSOT parser for .scene `recess <kind>` tokens (rejects unknown kinds).
[[nodiscard]] constexpr std::optional<RecessKind> parse_recess_kind(std::string_view sv) noexcept {
    if (sv == "arcade1f") return RecessKind::Arcade1F;
    if (sv == "colonnade2f") return RecessKind::Colonnade2F;
    if (sv == "balcony") return RecessKind::BalconyGrid;
    if (sv == "parking") return RecessKind::ParkingPortal;
    if (sv == "skybridge") return RecessKind::SkybridgeDoor;
    if (sv == "passage") return RecessKind::PassagePortal;
    return std::nullopt;
}

struct BuildingRecessDesc {
    uint16_t edge_index = 0u;
    RecessKind kind = RecessKind::Arcade1F;
    uint8_t flags = 0u;        // bit0 = open_back, bit1 = guardrail
    float u0_frac = 0.0f;      // [0..1] along edge
    float u1_frac = 1.0f;
    float y0_rel = 0.0f;       // height above y_base (world units)
    float y1_rel = 0.038f;
    float depth = 0.036f;      // inward recess depth (world units)
    int interior_mat = -1;     // -1 => inherit parent wall_mat
    int soffit_mat = -1;       // -1 => inherit parent wall_mat
};

struct BuildingThroughVoidDesc {
    uint16_t edge_a = 0u;
    uint16_t edge_b = 0u;
    uint8_t flags = 0u;        // bit0 = guardrail
    float u0_a = 0.25f;
    float u1_a = 0.75f;
    float u0_b = 0.25f;
    float u1_b = 0.75f;
    float y0_rel = 0.0f;
    float y1_rel = 0.045f;
    int interior_mat = -1;     // -1 => inherit parent wall_mat
};

// Generic parametric extruded building footprint supporting 4-tier distance LODs.
struct ProcBuildingDesc {
    std::vector<Vec2> poly_xz;
    Vec2 obb_xz[4]{};
    Vec2 center_xz{0.0f, 0.0f};
    float y_base = 0.0f;
    float y_top = 0.1f;
    float uv_u = 0.45f;
    float uv_v = 0.48f;
    uint8_t roof_shape = 0;   // 0=flat, 1=pyramidal, 2=hipped, 3=dome
    uint8_t flags = 0;        // bit0=rooftop crown, bit1=bottom soffit cap
    int wall_mat = 0;
    int roof_mat = 0;
    // Optional LOD0-only concave modifiers (empty for standard solid extrusions).
    std::vector<BuildingHoleDesc> holes;
    std::vector<BuildingRecessDesc> recesses;
    std::vector<BuildingThroughVoidDesc> through_voids;
};

// Oriented 2D terrain portal cutout rectangle (clipped cleanly out of warped DEM quads in proc_mesh.cpp).
// Why: Opens watertight entrances for underground vehicular tunnels & descending underpass troughs
//      without 3D boolean CSG, coarse DEM chasms, or shader changes (packed in RTP1 trailing "TCUT" chunk).
struct TerrainCutoutDesc {
    float cx = 0.0f;       // World X center
    float cz = 0.0f;       // World Z center
    float ux = 1.0f;       // Unit axis X along tunnel/trough
    float uz = 0.0f;       // Unit axis Z along tunnel/trough
    float hl = 0.0f;       // Half-length along u (world units)
    float hw = 0.0f;       // Half-width perpendicular to u (world units)
    float y_floor = 0.0f;  // Reference floor elevation (world units)
    uint32_t flags = 0u;   // bit0 = open underpass trough, bit1 = hillside bore mouth
};
static_assert(sizeof(TerrainCutoutDesc) == 32);

// Generic camera-adaptive DEM terrain mesh descriptor driven by Scene::ground_rtg_bytes.
struct ProcTerrainDemDesc {
    bool enabled = false;
    int nx = 112;
    int nz = 140;
    int ground_mat = -1;
};

// On-demand streamable hero building descriptor stored in RTP1 trailing "HERO" chunk.
// Why: Keeps RTP1 small (only <=150-tri LOD2 skyline proxy resident) while streaming high-detail
//      RTH1 local BLASes on demand via HeroStreamCache with zero static BVH rebuilds.
// Depends on: HeroStreamCache / is_valid_hero_slug (src/io/hero_loader.h).
// Used by: src/io/rtp_loader.cpp, src/io/proc_mesh.cpp, src/io/scene_loader.cpp, src/ui/nav_overlay.cpp.
struct HeroBuildingDesc {
    uint32_t hero_id = 0u;
    std::string slug;
    Vec3 pos{};
    float rot_y_deg = 0.0f;
    float scale = 1.0f;
    Vec2 obb_xz[4]{};
    float y_base = 0.0f;
    float y_top = 0.0f;
    int32_t lod2_blas_index = -1;
    float lod0_dist = 5.5f;
    float lod1_dist = 16.0f;
};

// Complete parametric blueprint held on Scene for on-the-fly multi-LOD camera-adaptive rebuilds.
struct SceneBlueprint {
    SceneBlueprint() = default;
    SceneBlueprint(const SceneBlueprint&) = delete;
    SceneBlueprint& operator=(const SceneBlueprint&) = delete;
    SceneBlueprint(SceneBlueprint&&) noexcept = default;
    SceneBlueprint& operator=(SceneBlueprint&&) noexcept = default;

    std::vector<GpuTriangle> base_triangles;
    std::vector<Scene::BlasMesh> base_blas_meshes;
    std::vector<Scene::PendingInstance> prop_instances;
    ProcTerrainDemDesc terrain_dem;
    std::vector<TerrainCutoutDesc> terrain_cutouts;
    std::vector<ProcBuildingDesc> buildings;
    std::vector<ProcSweepDesc> sweeps;
    std::vector<ProcPillarDesc> pillars;
    std::vector<ProcStationDesc> stations;
    std::vector<HeroBuildingDesc> heroes;
};

static_assert(static_cast<uint8_t>(ProcSweepDesc::Profile::BoxDeck) == 0u);
static_assert(static_cast<uint8_t>(ProcSweepDesc::Profile::UGuideway) == 1u);
static_assert(static_cast<uint8_t>(ProcSweepDesc::Profile::Skybridge) == 2u);
static_assert(static_cast<uint8_t>(ProcSweepDesc::Profile::Wall) == 3u);
static_assert(static_cast<uint8_t>(ProcSweepDesc::Profile::Sidewalk) == 4u);
static_assert(static_cast<uint8_t>(ProcSweepDesc::Profile::TunnelTube) == 5u);
static_assert(static_cast<uint8_t>(ProcSweepDesc::Profile::UnderpassTrough) == 6u);
static_assert(static_cast<uint8_t>(ProcPillarDesc::Style::Hammerhead) == 0u);
static_assert(static_cast<uint8_t>(ProcPillarDesc::Style::Portal) == 1u);
static_assert(static_cast<uint8_t>(ProcPillarDesc::Style::Column) == 2u);

[[nodiscard]] constexpr std::optional<ProcSweepDesc::Profile> parse_sweep_profile(std::string_view sv) noexcept {
    if (sv == "box_deck") return ProcSweepDesc::Profile::BoxDeck;
    if (sv == "u_guideway") return ProcSweepDesc::Profile::UGuideway;
    if (sv == "skybridge") return ProcSweepDesc::Profile::Skybridge;
    if (sv == "wall") return ProcSweepDesc::Profile::Wall;
    if (sv == "sidewalk") return ProcSweepDesc::Profile::Sidewalk;
    if (sv == "tunnel_tube") return ProcSweepDesc::Profile::TunnelTube;
    if (sv == "underpass_trough") return ProcSweepDesc::Profile::UnderpassTrough;
    return std::nullopt;
}

struct ProcBlasCache {
    std::unordered_map<std::string, int> pillar_blas;
    std::unordered_map<std::string, int> station_blas;
};

void compute_building_obb_and_center(ProcBuildingDesc& b);
void compute_sweep_bounds(ProcSweepDesc& s);

// Appends mitered swept geometry with true geometric outward normals into `scene.triangles`.
void generate_proc_sweep(Scene& scene, const ProcSweepDesc& desc);
void generate_proc_sweep_lod(Scene& scene, const ProcSweepDesc& desc, int lod);

// Reuses (or builds once) a quantized local-space BLAS mesh for the pillar style/height/width.
void generate_proc_pillar(Scene& scene, const ProcPillarDesc& desc, ProcBlasCache& cache);
void generate_proc_pillar_lod(Scene& scene, const ProcPillarDesc& desc, ProcBlasCache& cache, int lod);

// Reuses (or builds once) a quantized local-space BLAS mesh for an elevated transit station hall.
void generate_proc_station(Scene& scene, const ProcStationDesc& desc, ProcBlasCache& cache);
void generate_proc_station_lod(Scene& scene, const ProcStationDesc& desc, ProcBlasCache& cache, int lod);

// Extrudes a building footprint at LOD 0 (exact + roof/crown), LOD 1 (exact tall / OBB short), or LOD 2/3 (OBB prism).
// Why: Stamps obj_id (i+1 in rebuild_scene_from_blueprint) into GpuTriangle::mat_pad.y for exact per-building hover isolation.
// Depends on: GpuTriangle::mat_pad.y (src/scene/scene.h).
// Used by: rebuild_scene_from_blueprint (src/io/proc_mesh.cpp) -> raycast_primary / GLSL / WGSL shaders; tests/test_cpu_tracer.cpp.
void generate_proc_building(std::vector<GpuTriangle>& out, const ProcBuildingDesc& b, int lod, uint32_t obj_id = 0u);

// Synthesizes a watertight camera-adaptive warped terrain grid directly from RTG1 DEM bytes,
// cleanly 2D-clipping any active tunnel/underpass portal cutouts out of intersecting quads.
void generate_proc_terrain_dem(Scene& scene,
                               const ProcTerrainDemDesc& desc,
                               Vec2 cam_xz,
                               std::span<const TerrainCutoutDesc> cutouts = {},
                               float cutout_max_dist = 16.0f,
                               float hillside_max_dist = 3.5f);

// Solves adaptive quality scale via binary search to maximize detail within `tri_budget`,
// skips distant low/flush sweeps to eliminate z-fighting, culls sub-pixel props, and rebuilds BVH/TLAS.
void rebuild_scene_from_blueprint(Scene& scene, int tri_budget);

// Picks the nearest uncached streamable hero within its lod1_dist (SSOT priority for Desktop & Web).
// Returns index into bp.heroes, or -1 if no nearby hero needs streaming.
[[nodiscard]] int plan_next_missing_hero(const SceneBlueprint& bp,
                                         const HeroStreamCache* cache,
                                         const OrbitCamera& cam,
                                         std::span<const uint32_t> skip_hero_ids = {}) noexcept;

} // namespace rt
