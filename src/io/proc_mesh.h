#pragma once

#include "math/math.h"
#include "scene/scene.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace rt {

// Generic on-the-fly 3D swept structure descriptor for variable-length/width/height/shape
// linear infrastructure (elevated expressways, MRT U-guideways, skybridges, floodwalls/medians).
struct ProcSweepDesc {
    enum class Profile {
        BoxDeck,    // Chamfered box-girder road deck + Jersey parapets + optional acoustic barriers
        UGuideway,  // Elevated rail/MRT concrete U-trough + dual running/guide rails
        Skybridge,  // Pedestrian overpass / covered glass skywalk with optional canopy & portal ribs
        Wall,       // Tapered retaining wall, river floodwall/levee, or raised boulevard median
        Sidewalk,   // Raised 15 cm sidewalk slab + chiseled granite curb + barrier-free end ramps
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

    std::vector<Vec3> pts;    // World-space centerline points (1 unit = 100 m)
};

// Generic variable-height support pier / column descriptor (quantized to shared BLAS meshes).
struct ProcPillarDesc {
    enum class Style {
        Hammerhead, // Single octagonal shaft + flared haunch + T-cap beam + base plinth
        Portal,     // Twin octagonal shafts + heavy crosshead beam (wide decks / crossings)
        Column,     // Slim cylindrical column + top saddle bracket (skybridges / footbridges)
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

struct ProcBlasCache {
    std::unordered_map<std::string, int> pillar_blas;
    std::unordered_map<std::string, int> station_blas;
};

// Appends mitered swept geometry with true geometric outward normals into `scene.triangles`.
void generate_proc_sweep(Scene& scene, const ProcSweepDesc& desc);

// Reuses (or builds once) a quantized local-space BLAS mesh for the pillar style/height/width
// and appends a PendingInstance seated flush at `desc.top_pos`.
void generate_proc_pillar(Scene& scene, const ProcPillarDesc& desc, ProcBlasCache& cache);

// Reuses (or builds once) a quantized local-space BLAS mesh for an elevated steel-and-glass
// transit station hall and appends a PendingInstance seated at `desc.ground_pos`.
void generate_proc_station(Scene& scene, const ProcStationDesc& desc, ProcBlasCache& cache);

} // namespace rt
