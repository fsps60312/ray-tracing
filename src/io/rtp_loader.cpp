#include "io/rtp_loader.h"
#include "io/deflate.h"
#include "io/ground_gen.h"
#include "io/hero_loader.h"
#include "io/png_loader.h"
#include "io/proc_mesh.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#ifndef __wasm__
#include <fstream>
#endif
#include <limits>
#include <memory>
#include <vector>

namespace rt {
namespace {

constexpr uint32_t kRtpVersion = 1u;
constexpr uint32_t kRtpFlagCompressed = 1u;

struct BufWriter {
    std::vector<uint8_t> data;

    void write_raw(const void* ptr, size_t n) {
        const auto* b = static_cast<const uint8_t*>(ptr);
        data.insert(data.end(), b, b + n);
    }

    template <typename T>
    void write_pod(const T& v) {
        static_assert(std::is_trivially_copyable_v<T>);
        write_raw(&v, sizeof(T));
    }
};

struct BufReader {
    std::span<const uint8_t> src;
    size_t pos = 0u;

    [[nodiscard]] bool read_raw(void* dst, size_t n) noexcept {
        if (n > src.size() - pos) return false;
        std::memcpy(dst, src.data() + pos, n);
        pos += n;
        return true;
    }

    template <typename T>
    [[nodiscard]] bool read_pod(T& out) noexcept {
        static_assert(std::is_trivially_copyable_v<T>);
        return read_raw(&out, sizeof(T));
    }
};

struct DiskBuildingHdr {
    float y_base, y_top, uv_u, uv_v;
    int32_t wall_mat, roof_mat;
    uint8_t roof_shape, flags;
    uint16_t poly_count;
};
static_assert(sizeof(DiskBuildingHdr) == 28);

struct DiskSweepHdr {
    uint8_t profile, pad0, pad1, pad2;
    float width, top_width, depth, wall_h, barrier_h, roof_h, uv_v;
    int32_t mat_top, mat_side, mat_parapet, mat_rail, mat_glass, mat_roof;
    uint32_t pt_count;
};
static_assert(sizeof(DiskSweepHdr) == 60);

struct DiskPillar {
    uint8_t style, pad0, pad1, pad2;
    float x, y, z, height, cap_w, rot_y_deg;
    int32_t mat_main, mat_trim;
};
static_assert(sizeof(DiskPillar) == 36);

struct DiskStation {
    float x, y, z, deck_h, length, width, rot_y_deg;
    int32_t mat_side, mat_trim, mat_glass, mat_roof, mat_rail, mat_accent;
};
static_assert(sizeof(DiskStation) == 52);

struct DiskPropInst {
    int32_t blas_index, mat_override;
    float x, y, z, scale, rot_y_deg;
};
static_assert(sizeof(DiskPropInst) == 28);

// Optional trailing "CONC" chunk for concave buildings (keeps RtpHeader 144 B & backward compatible).
// Why: Serializes LOD0 concave modifiers without breaking legacy RTP1 v1 readers.
// Depends on: BuildingHoleDesc / RecessKind / BuildingRecessDesc / BuildingThroughVoidDesc (src/io/proc_mesh.h).
// Used by: write_rtp_raw() and load_rtp_bytes() in src/io/rtp_loader.cpp.
struct DiskConcHdr {
    char tag[4]; // "CONC"
    uint32_t hole_count;
    uint32_t recess_count;
    uint32_t void_count;
};
static_assert(sizeof(DiskConcHdr) == 16);

// Optional trailing "TCUT" chunk for underground tunnel/underpass DEM portal cutouts.
// Why: Preserves 144 B RtpHeader ABI while storing watertight 2D portal cutout OBBs (<= 512).
struct DiskTcutHdr {
    char tag[4]; // "TCUT"
    uint32_t cutout_count;
    uint32_t reserved0;
    uint32_t reserved1;
};
static_assert(sizeof(DiskTcutHdr) == 16);
static_assert(sizeof(TerrainCutoutDesc) == 32);

// Optional trailing "HERO" chunk for on-demand streamable hero buildings (RTH1).
// Why: Stores lightweight hero metadata + LOD2 proxy BLAS index while keeping RtpHeader 144 B.
struct DiskHeroHdr {
    char tag[4]; // "HERO"
    uint32_t hero_count;
    uint32_t reserved0;
    uint32_t reserved1;
};
static_assert(sizeof(DiskHeroHdr) == 16);

struct DiskHeroEntry {
    uint32_t hero_id;
    int32_t lod2_blas_index;
    float pos[3];
    float rot_y_deg;
    float scale;
    float y_base;
    float y_top;
    float lod0_dist;
    float lod1_dist;
    float obb_xz[8]; // 4 Vec2 corners
    uint8_t slug_len;
    uint8_t pad[3];
    char slug[48];
};
static_assert(sizeof(DiskHeroEntry) == 128);
static_assert(std::is_trivially_copyable_v<DiskHeroEntry>);

struct DiskHoleHdr {
    uint32_t building_index;
    float y_floor_rel;
    int32_t wall_mat;
    int32_t floor_mat;
    uint16_t poly_count;
    uint8_t flags;
    uint8_t pad;
};
static_assert(sizeof(DiskHoleHdr) == 20);

struct DiskRecess {
    uint32_t building_index;
    uint16_t edge_index;
    uint8_t kind;
    uint8_t flags;
    float u0_frac, u1_frac, y0_rel, y1_rel, depth;
    int32_t interior_mat, soffit_mat;
};
static_assert(sizeof(DiskRecess) == 36);

struct DiskThroughVoid {
    uint32_t building_index;
    uint16_t edge_a, edge_b;
    uint8_t flags, pad0, pad1, pad2;
    float u0_a, u1_a, u0_b, u1_b, y0_rel, y1_rel;
    int32_t interior_mat;
};
static_assert(sizeof(DiskThroughVoid) == 40);

#ifndef __wasm__
void write_tris(BufWriter& w, const std::vector<GpuTriangle>& tris) {
    for (const auto& t : tris) w.write_pod(t);
}
#endif

bool read_tris(BufReader& r, uint32_t count, std::vector<GpuTriangle>& out) {
    if (count > 32000000u) return false;
    out.resize(count);
    return count == 0u || r.read_raw(out.data(), static_cast<size_t>(count) * sizeof(GpuTriangle));
}

} // namespace

#ifndef __wasm__
bool write_rtp_raw(const std::filesystem::path& path, const Scene& scene, std::string* out_error) {
    if (!scene.blueprint) {
        if (out_error) *out_error = "Scene has no procedural blueprint to export as RTP1";
        return false;
    }
    const SceneBlueprint& bp = *scene.blueprint;
    BufWriter pw;
    pw.data.reserve(64u * 1024u);

    for (const auto& s : scene.spheres) pw.write_pod(s);
    for (const auto& m : scene.materials) pw.write_pod(m);
    write_tris(pw, bp.base_triangles);

    for (const auto& bm : bp.base_blas_meshes) {
        const uint32_t tc = static_cast<uint32_t>(bm.triangles.size());
        pw.write_pod(tc);
        pw.write_pod(bm.bmin);
        pw.write_pod(bm.bmax);
        write_tris(pw, bm.triangles);
    }

    for (const auto& pi : bp.prop_instances) {
        const DiskPropInst dp{
            pi.blas_index, pi.mat_override,
            pi.pos.x, pi.pos.y, pi.pos.z, pi.scale, pi.rot_y_deg,
        };
        pw.write_pod(dp);
    }

    for (const auto& b : bp.buildings) {
        const uint16_t pc = static_cast<uint16_t>(std::min<size_t>(b.poly_xz.size(), 65535u));
        const DiskBuildingHdr bh{
            b.y_base, b.y_top, b.uv_u, b.uv_v,
            b.wall_mat, b.roof_mat,
            b.roof_shape, b.flags, pc,
        };
        pw.write_pod(bh);
        for (uint16_t i = 0u; i < pc; ++i) {
            pw.write_pod(b.poly_xz[i]);
        }
    }

    for (const auto& s : bp.sweeps) {
        const DiskSweepHdr sh{
            static_cast<uint8_t>(s.profile), 0u, 0u, 0u,
            s.width, s.top_width, s.depth, s.wall_h, s.barrier_h, s.roof_h, s.uv_v,
            s.mat_top, s.mat_side, s.mat_parapet, s.mat_rail, s.mat_glass, s.mat_roof,
            static_cast<uint32_t>(s.pts.size()),
        };
        pw.write_pod(sh);
        for (const Vec3& p : s.pts) pw.write_pod(p);
    }

    for (const auto& p : bp.pillars) {
        const DiskPillar dp{
            static_cast<uint8_t>(p.style), 0u, 0u, 0u,
            p.top_pos.x, p.top_pos.y, p.top_pos.z,
            p.height, p.cap_w, p.rot_y_deg,
            p.mat_main, p.mat_trim,
        };
        pw.write_pod(dp);
    }

    for (const auto& st : bp.stations) {
        const DiskStation ds{
            st.ground_pos.x, st.ground_pos.y, st.ground_pos.z,
            st.deck_h, st.length, st.width, st.rot_y_deg,
            st.mat_side, st.mat_trim, st.mat_glass, st.mat_roof, st.mat_rail, st.mat_accent,
        };
        pw.write_pod(ds);
    }

    // Optional backward-compatible "CONC" trailing chunk (omitted if no building uses concave primitives).
    uint32_t n_holes = 0u, n_recess = 0u, n_voids = 0u;
    for (const auto& b : bp.buildings) {
        n_holes += static_cast<uint32_t>(b.holes.size());
        n_recess += static_cast<uint32_t>(b.recesses.size());
        n_voids += static_cast<uint32_t>(b.through_voids.size());
    }
    if (n_holes > 0u || n_recess > 0u || n_voids > 0u) {
        DiskConcHdr ch{{'C', 'O', 'N', 'C'}, n_holes, n_recess, n_voids};
        pw.write_pod(ch);
        for (uint32_t bi = 0u; bi < static_cast<uint32_t>(bp.buildings.size()); ++bi) {
            for (const auto& hd : bp.buildings[bi].holes) {
                const uint16_t pc = static_cast<uint16_t>(std::min<size_t>(hd.poly_xz.size(), 65535u));
                const DiskHoleHdr dh{bi, hd.y_floor_rel, hd.wall_mat, hd.floor_mat, pc, hd.flags, 0u};
                pw.write_pod(dh);
                for (uint16_t k = 0u; k < pc; ++k) pw.write_pod(hd.poly_xz[k]);
            }
        }
        for (uint32_t bi = 0u; bi < static_cast<uint32_t>(bp.buildings.size()); ++bi) {
            for (const auto& rc : bp.buildings[bi].recesses) {
                const DiskRecess dr{
                    bi, rc.edge_index, static_cast<uint8_t>(rc.kind), rc.flags,
                    rc.u0_frac, rc.u1_frac, rc.y0_rel, rc.y1_rel, rc.depth,
                    rc.interior_mat, rc.soffit_mat,
                };
                pw.write_pod(dr);
            }
        }
        for (uint32_t bi = 0u; bi < static_cast<uint32_t>(bp.buildings.size()); ++bi) {
            for (const auto& vd : bp.buildings[bi].through_voids) {
                const DiskThroughVoid dv{
                    bi, vd.edge_a, vd.edge_b, vd.flags, 0u, 0u, 0u,
                    vd.u0_a, vd.u1_a, vd.u0_b, vd.u1_b, vd.y0_rel, vd.y1_rel,
                    vd.interior_mat,
                };
                pw.write_pod(dv);
            }
        }
    }

    // Optional backward-compatible "TCUT" trailing chunk for tunnel/underpass DEM portal cutouts.
    if (!bp.terrain_cutouts.empty()) {
        const uint32_t n_cut = static_cast<uint32_t>(std::min<size_t>(bp.terrain_cutouts.size(), 512u));
        const DiskTcutHdr th{{'T', 'C', 'U', 'T'}, n_cut, 0u, 0u};
        pw.write_pod(th);
        for (uint32_t i = 0u; i < n_cut; ++i) {
            pw.write_pod(bp.terrain_cutouts[i]);
        }
    }

    // Optional backward-compatible "HERO" trailing chunk for on-demand streamable hero buildings.
    if (!bp.heroes.empty()) {
        const uint32_t n_hero = static_cast<uint32_t>(std::min<size_t>(bp.heroes.size(), 2048u));
        const DiskHeroHdr hh{{'H', 'E', 'R', 'O'}, n_hero, 0u, 0u};
        pw.write_pod(hh);
        for (uint32_t i = 0u; i < n_hero; ++i) {
            const auto& h = bp.heroes[i];
            DiskHeroEntry de{};
            de.hero_id = h.hero_id;
            de.lod2_blas_index = h.lod2_blas_index;
            de.pos[0] = h.pos.x; de.pos[1] = h.pos.y; de.pos[2] = h.pos.z;
            de.rot_y_deg = h.rot_y_deg;
            de.scale = h.scale;
            de.y_base = h.y_base;
            de.y_top = h.y_top;
            de.lod0_dist = h.lod0_dist;
            de.lod1_dist = h.lod1_dist;
            for (int c = 0; c < 4; ++c) {
                de.obb_xz[c * 2] = h.obb_xz[c].x;
                de.obb_xz[c * 2 + 1] = h.obb_xz[c].y;
            }
            const size_t sl = std::min<size_t>(h.slug.size(), sizeof(de.slug));
            de.slug_len = static_cast<uint8_t>(sl);
            if (sl > 0u) std::memcpy(de.slug, h.slug.data(), sl);
            pw.write_pod(de);
        }
    }

    RtpHeader hdr{};
    std::memcpy(hdr.magic, "RTP1", 4);
    hdr.version = kRtpVersion;
    hdr.flags = 0u;
    hdr.payload_raw_size = static_cast<uint32_t>(pw.data.size());
    hdr.cam_target[0] = scene.camera.target.x;
    hdr.cam_target[1] = scene.camera.target.y;
    hdr.cam_target[2] = scene.camera.target.z;
    hdr.cam_yaw = scene.camera.yaw;
    hdr.cam_pitch = scene.camera.pitch;
    hdr.cam_distance = scene.camera.distance;
    hdr.cam_fov = scene.camera.fov_deg;
    hdr.sky_intensity = scene.sky_intensity;
    hdr.metal_roughness = scene.metal_roughness;
    hdr.sun_dir[0] = scene.sun_dir.x;
    hdr.sun_dir[1] = scene.sun_dir.y;
    hdr.sun_dir[2] = scene.sun_dir.z;
    hdr.haze_density = scene.haze_density;
    hdr.sun_direct = scene.sun_direct;
    hdr.sphere_count = static_cast<uint32_t>(scene.spheres.size());
    hdr.material_count = static_cast<uint32_t>(scene.materials.size());
    hdr.base_tri_count = static_cast<uint32_t>(bp.base_triangles.size());
    hdr.base_blas_count = static_cast<uint32_t>(bp.base_blas_meshes.size());
    hdr.prop_inst_count = static_cast<uint32_t>(bp.prop_instances.size());
    hdr.building_count = static_cast<uint32_t>(bp.buildings.size());
    hdr.sweep_count = static_cast<uint32_t>(bp.sweeps.size());
    hdr.pillar_count = static_cast<uint32_t>(bp.pillars.size());
    hdr.station_count = static_cast<uint32_t>(bp.stations.size());
    hdr.atlas_width = static_cast<uint32_t>(std::max(1, scene.atlas_width));
    hdr.atlas_height = static_cast<uint32_t>(std::max(1, scene.atlas_height));
    hdr.atlas_png_size = 0u;
    hdr.ground_rtg_size = static_cast<uint32_t>(scene.ground_rtg_bytes.size());
    hdr.ground_mat_index = (scene.ground_mat_index >= 0) ? static_cast<uint32_t>(scene.ground_mat_index) : 0xFFFFFFFFu;
    hdr.terrain_enabled = bp.terrain_dem.enabled ? 1u : 0u;
    hdr.terrain_nx = static_cast<uint32_t>(std::max(16, bp.terrain_dem.nx));
    hdr.terrain_nz = static_cast<uint32_t>(std::max(16, bp.terrain_dem.nz));
    hdr.terrain_mat = bp.terrain_dem.ground_mat;

    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path());
    }
    std::vector<char> io_buf(1024u * 1024u);
    std::ofstream out(path, std::ios::binary);
    out.rdbuf()->pubsetbuf(io_buf.data(), static_cast<std::streamsize>(io_buf.size()));
    if (!out) {
        if (out_error) *out_error = "Failed to open RTP output: " + path.string();
        return false;
    }
    out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    if (!scene.atlas_rgba.empty()) {
        out.write(reinterpret_cast<const char*>(scene.atlas_rgba.data()), static_cast<std::streamsize>(scene.atlas_rgba.size()));
    }
    if (!scene.ground_rtg_bytes.empty()) {
        out.write(reinterpret_cast<const char*>(scene.ground_rtg_bytes.data()), static_cast<std::streamsize>(scene.ground_rtg_bytes.size()));
    }
    if (!pw.data.empty()) {
        out.write(reinterpret_cast<const char*>(pw.data.data()), static_cast<std::streamsize>(pw.data.size()));
    }
    if (!out) {
        if (out_error) *out_error = "Failed writing RTP output: " + path.string();
        return false;
    }
    return true;
}
#endif

std::optional<Scene> load_rtp_bytes(std::span<const uint8_t> bytes,
                                    std::string* out_error,
                                    int ground_res,
                                    int tri_budget,
                                    bool build_initial_lod) {
    if (bytes.size() < sizeof(RtpHeader)) {
        if (out_error) *out_error = "RTP file too small for header";
        return std::nullopt;
    }
    RtpHeader hdr{};
    std::memcpy(&hdr, bytes.data(), sizeof(RtpHeader));
    if (std::memcmp(hdr.magic, "RTP1", 4) != 0 || hdr.version != kRtpVersion) {
        if (out_error) *out_error = "Invalid RTP1 header/version";
        return std::nullopt;
    }
    if (hdr.atlas_width == 0u || hdr.atlas_height == 0u || hdr.atlas_width > 8192u || hdr.atlas_height > 8192u) {
        if (out_error) *out_error = "Invalid RTP1 atlas dimensions";
        return std::nullopt;
    }

    size_t offset = sizeof(RtpHeader);
    const bool is_comp = (hdr.flags & kRtpFlagCompressed) != 0u;
    const size_t atlas_size = is_comp
                                  ? static_cast<size_t>(hdr.atlas_png_size)
                                  : static_cast<size_t>(hdr.atlas_width) * static_cast<size_t>(hdr.atlas_height) * 4u;
    if (atlas_size > bytes.size() - offset) {
        if (out_error) *out_error = "Truncated RTP1 atlas block";
        return std::nullopt;
    }
    const std::span<const uint8_t> atlas_span(bytes.data() + offset, atlas_size);
    offset += atlas_size;

    if (static_cast<size_t>(hdr.ground_rtg_size) > bytes.size() - offset) {
        if (out_error) *out_error = "Truncated RTP1 ground RTG1 block";
        return std::nullopt;
    }
    const std::span<const uint8_t> rtg_span(bytes.data() + offset, hdr.ground_rtg_size);
    offset += hdr.ground_rtg_size;

    const std::span<const uint8_t> payload_comp(bytes.data() + offset, bytes.size() - offset);
    std::vector<uint8_t> raw_payload;
    std::span<const uint8_t> payload_span;
    if (is_comp) {
        if (!inflate_zlib(payload_comp, raw_payload, static_cast<size_t>(hdr.payload_raw_size))) {
            if (out_error) *out_error = "Failed to inflate RTP1 zlib payload";
            return std::nullopt;
        }
        payload_span = raw_payload;
    } else {
        if (payload_comp.size() < hdr.payload_raw_size) {
            if (out_error) *out_error = "Truncated RTP1 raw payload";
            return std::nullopt;
        }
        payload_span = payload_comp.subspan(0u, hdr.payload_raw_size);
    }

    Scene scene;
    scene.camera.target = {hdr.cam_target[0], hdr.cam_target[1], hdr.cam_target[2]};
    scene.camera.yaw = hdr.cam_yaw;
    scene.camera.pitch = hdr.cam_pitch;
    scene.camera.distance = hdr.cam_distance;
    scene.camera.fov_deg = hdr.cam_fov;
    scene.sky_intensity = hdr.sky_intensity;
    scene.metal_roughness = hdr.metal_roughness;
    scene.sun_dir = {hdr.sun_dir[0], hdr.sun_dir[1], hdr.sun_dir[2]};
    scene.haze_density = hdr.haze_density;
    scene.sun_direct = hdr.sun_direct;
    scene.ground_tex_res = std::clamp(ground_res, 256, 4096);
    scene.tri_budget = std::max(2000, tri_budget);

    if (is_comp) {
        auto img = decode_png_rgba(atlas_span);
        if (!img) {
            if (out_error) *out_error = "Failed to decode RTP1 atlas PNG";
            return std::nullopt;
        }
        scene.atlas_width = img->width;
        scene.atlas_height = img->height;
        scene.atlas_rgba = std::move(img->pixels);
    } else {
        scene.atlas_width = static_cast<int>(hdr.atlas_width);
        scene.atlas_height = static_cast<int>(hdr.atlas_height);
        scene.atlas_rgba.assign(atlas_span.begin(), atlas_span.end());
    }
    scene.atlas_dirty = true;

    if (!rtg_span.empty()) {
        scene.ground_rtg_bytes.assign(rtg_span.begin(), rtg_span.end());
        if (hdr.ground_mat_index != 0xFFFFFFFFu) {
            scene.ground_mat_index = static_cast<int>(hdr.ground_mat_index);
        }
    }

    BufReader r{payload_span, 0u};
    scene.spheres.resize(hdr.sphere_count);
    if (hdr.sphere_count > 0u && !r.read_raw(scene.spheres.data(), static_cast<size_t>(hdr.sphere_count) * sizeof(GpuSphere))) {
        if (out_error) *out_error = "Corrupt RTP1 spheres";
        return std::nullopt;
    }
    scene.materials.resize(hdr.material_count);
    if (hdr.material_count > 0u && !r.read_raw(scene.materials.data(), static_cast<size_t>(hdr.material_count) * sizeof(GpuMaterial))) {
        if (out_error) *out_error = "Corrupt RTP1 materials";
        return std::nullopt;
    }

    auto bp = std::make_shared<SceneBlueprint>();
    bp->terrain_dem.enabled = (hdr.terrain_enabled != 0u);
    bp->terrain_dem.nx = static_cast<int>(hdr.terrain_nx);
    bp->terrain_dem.nz = static_cast<int>(hdr.terrain_nz);
    bp->terrain_dem.ground_mat = hdr.terrain_mat;

    if (!read_tris(r, hdr.base_tri_count, bp->base_triangles)) {
        if (out_error) *out_error = "Corrupt RTP1 base triangles";
        return std::nullopt;
    }

    bp->base_blas_meshes.resize(hdr.base_blas_count);
    for (uint32_t i = 0u; i < hdr.base_blas_count; ++i) {
        uint32_t tc = 0u;
        auto& bm = bp->base_blas_meshes[i];
        if (!r.read_pod(tc) || !r.read_pod(bm.bmin) || !r.read_pod(bm.bmax) || !read_tris(r, tc, bm.triangles)) {
            if (out_error) *out_error = "Corrupt RTP1 BLAS mesh";
            return std::nullopt;
        }
    }

    bp->prop_instances.reserve(hdr.prop_inst_count);
    for (uint32_t i = 0u; i < hdr.prop_inst_count; ++i) {
        DiskPropInst dp{};
        if (!r.read_pod(dp)) {
            if (out_error) *out_error = "Corrupt RTP1 prop instance";
            return std::nullopt;
        }
        bp->prop_instances.push_back(Scene::PendingInstance{
            .blas_index = dp.blas_index,
            .pos = {dp.x, dp.y, dp.z},
            .scale = dp.scale,
            .rot_y_deg = dp.rot_y_deg,
            .mat_override = dp.mat_override,
        });
    }

    bp->buildings.resize(hdr.building_count);
    for (uint32_t i = 0u; i < hdr.building_count; ++i) {
        DiskBuildingHdr bh{};
        if (!r.read_pod(bh)) {
            if (out_error) *out_error = "Corrupt RTP1 building header";
            return std::nullopt;
        }
        auto& b = bp->buildings[i];
        b.y_base = bh.y_base;
        b.y_top = bh.y_top;
        b.uv_u = bh.uv_u;
        b.uv_v = bh.uv_v;
        b.wall_mat = bh.wall_mat;
        b.roof_mat = bh.roof_mat;
        b.roof_shape = bh.roof_shape;
        b.flags = bh.flags;
        b.poly_xz.resize(bh.poly_count);
        if (bh.poly_count > 0u && !r.read_raw(b.poly_xz.data(), static_cast<size_t>(bh.poly_count) * sizeof(Vec2))) {
            if (out_error) *out_error = "Corrupt RTP1 building polygon";
            return std::nullopt;
        }
        compute_building_obb_and_center(b);
    }

    bp->sweeps.resize(hdr.sweep_count);
    for (uint32_t i = 0u; i < hdr.sweep_count; ++i) {
        DiskSweepHdr sh{};
        if (!r.read_pod(sh) || sh.pt_count > 1000000u) {
            if (out_error) *out_error = "Corrupt RTP1 sweep header";
            return std::nullopt;
        }
        auto& s = bp->sweeps[i];
        s.profile = static_cast<ProcSweepDesc::Profile>(std::min<uint8_t>(sh.profile, 6u));
        s.width = sh.width;
        s.top_width = sh.top_width;
        s.depth = sh.depth;
        s.wall_h = sh.wall_h;
        s.barrier_h = sh.barrier_h;
        s.roof_h = sh.roof_h;
        s.uv_v = sh.uv_v;
        s.mat_top = sh.mat_top;
        s.mat_side = sh.mat_side;
        s.mat_parapet = sh.mat_parapet;
        s.mat_rail = sh.mat_rail;
        s.mat_glass = sh.mat_glass;
        s.mat_roof = sh.mat_roof;
        s.pts.resize(sh.pt_count);
        if (sh.pt_count > 0u && !r.read_raw(s.pts.data(), static_cast<size_t>(sh.pt_count) * sizeof(Vec3))) {
            if (out_error) *out_error = "Corrupt RTP1 sweep points";
            return std::nullopt;
        }
        compute_sweep_bounds(s);
    }

    bp->pillars.reserve(hdr.pillar_count);
    for (uint32_t i = 0u; i < hdr.pillar_count; ++i) {
        DiskPillar dp{};
        if (!r.read_pod(dp)) {
            if (out_error) *out_error = "Corrupt RTP1 pillar";
            return std::nullopt;
        }
        bp->pillars.push_back(ProcPillarDesc{
            .style = static_cast<ProcPillarDesc::Style>(std::min<uint8_t>(dp.style, 2u)),
            .top_pos = {dp.x, dp.y, dp.z},
            .height = dp.height,
            .cap_w = dp.cap_w,
            .rot_y_deg = dp.rot_y_deg,
            .mat_main = dp.mat_main,
            .mat_trim = dp.mat_trim,
        });
    }

    bp->stations.reserve(hdr.station_count);
    for (uint32_t i = 0u; i < hdr.station_count; ++i) {
        DiskStation ds{};
        if (!r.read_pod(ds)) {
            if (out_error) *out_error = "Corrupt RTP1 station";
            return std::nullopt;
        }
        bp->stations.push_back(ProcStationDesc{
            .ground_pos = {ds.x, ds.y, ds.z},
            .deck_h = ds.deck_h,
            .length = ds.length,
            .width = ds.width,
            .rot_y_deg = ds.rot_y_deg,
            .mat_side = ds.mat_side,
            .mat_trim = ds.mat_trim,
            .mat_glass = ds.mat_glass,
            .mat_roof = ds.mat_roof,
            .mat_rail = ds.mat_rail,
            .mat_accent = ds.mat_accent,
        });
    }

    // Optional backward-compatible trailing tagged chunks ("CONC" concave buildings, "TCUT" tunnel DEM cutouts).
    while (r.src.size() - r.pos >= 4u) {
        if (std::memcmp(r.src.data() + r.pos, "CONC", 4) == 0) {
            DiskConcHdr ch{};
            if (!r.read_pod(ch)) {
                if (out_error) *out_error = "Corrupt RTP1 CONC header";
                return std::nullopt;
            }
            for (uint32_t i = 0u; i < ch.hole_count; ++i) {
                DiskHoleHdr dh{};
                if (!r.read_pod(dh) || dh.building_index >= bp->buildings.size() || !std::isfinite(dh.y_floor_rel)) {
                    if (out_error) *out_error = "Corrupt RTP1 CONC hole";
                    return std::nullopt;
                }
                BuildingHoleDesc hd{};
                hd.y_floor_rel = dh.y_floor_rel;
                hd.wall_mat = dh.wall_mat;
                hd.floor_mat = dh.floor_mat;
                hd.flags = dh.flags;
                hd.poly_xz.resize(dh.poly_count);
                if (dh.poly_count > 0u &&
                    !r.read_raw(hd.poly_xz.data(), static_cast<size_t>(dh.poly_count) * sizeof(Vec2))) {
                    if (out_error) *out_error = "Corrupt RTP1 CONC hole polygon";
                    return std::nullopt;
                }
                for (const Vec2& p : hd.poly_xz) {
                    if (!std::isfinite(p.x) || !std::isfinite(p.y)) {
                        if (out_error) *out_error = "Corrupt RTP1 CONC hole vertex";
                        return std::nullopt;
                    }
                }
                bp->buildings[dh.building_index].holes.push_back(std::move(hd));
            }
            for (uint32_t i = 0u; i < ch.recess_count; ++i) {
                DiskRecess dr{};
                if (!r.read_pod(dr) || dr.building_index >= bp->buildings.size() ||
                    dr.kind >= static_cast<uint8_t>(RecessKind::Count) ||
                    !std::isfinite(dr.u0_frac) || !std::isfinite(dr.u1_frac) ||
                    !std::isfinite(dr.y0_rel) || !std::isfinite(dr.y1_rel) || !std::isfinite(dr.depth)) {
                    if (out_error) *out_error = "Corrupt RTP1 CONC recess";
                    return std::nullopt;
                }
                bp->buildings[dr.building_index].recesses.push_back(BuildingRecessDesc{
                    .edge_index = dr.edge_index,
                    .kind = static_cast<RecessKind>(dr.kind),
                    .flags = dr.flags,
                    .u0_frac = dr.u0_frac,
                    .u1_frac = dr.u1_frac,
                    .y0_rel = dr.y0_rel,
                    .y1_rel = dr.y1_rel,
                    .depth = dr.depth,
                    .interior_mat = dr.interior_mat,
                    .soffit_mat = dr.soffit_mat,
                });
            }
            for (uint32_t i = 0u; i < ch.void_count; ++i) {
                DiskThroughVoid dv{};
                if (!r.read_pod(dv) || dv.building_index >= bp->buildings.size() ||
                    !std::isfinite(dv.u0_a) || !std::isfinite(dv.u1_a) ||
                    !std::isfinite(dv.u0_b) || !std::isfinite(dv.u1_b) ||
                    !std::isfinite(dv.y0_rel) || !std::isfinite(dv.y1_rel)) {
                    if (out_error) *out_error = "Corrupt RTP1 CONC void";
                    return std::nullopt;
                }
                bp->buildings[dv.building_index].through_voids.push_back(BuildingThroughVoidDesc{
                    .edge_a = dv.edge_a,
                    .edge_b = dv.edge_b,
                    .flags = dv.flags,
                    .u0_a = dv.u0_a,
                    .u1_a = dv.u1_a,
                    .u0_b = dv.u0_b,
                    .u1_b = dv.u1_b,
                    .y0_rel = dv.y0_rel,
                    .y1_rel = dv.y1_rel,
                    .interior_mat = dv.interior_mat,
                });
            }
        } else if (std::memcmp(r.src.data() + r.pos, "TCUT", 4) == 0) {
            DiskTcutHdr th{};
            if (!r.read_pod(th) || th.cutout_count > 512u ||
                bp->terrain_cutouts.size() + th.cutout_count > 512u) {
                if (out_error) *out_error = "Corrupt RTP1 TCUT header";
                return std::nullopt;
            }
            bp->terrain_cutouts.reserve(bp->terrain_cutouts.size() + th.cutout_count);
            for (uint32_t i = 0u; i < th.cutout_count; ++i) {
                TerrainCutoutDesc tc{};
                if (!r.read_pod(tc) ||
                    !std::isfinite(tc.cx) || !std::isfinite(tc.cz) ||
                    !std::isfinite(tc.ux) || !std::isfinite(tc.uz) ||
                    !std::isfinite(tc.hl) || !std::isfinite(tc.hw) ||
                    !std::isfinite(tc.y_floor) || std::hypot(tc.ux, tc.uz) < 1e-4f ||
                    tc.hl <= 0.004f || tc.hw <= 0.004f) {
                    if (out_error) *out_error = "Corrupt RTP1 TCUT cutout";
                    return std::nullopt;
                }
                bp->terrain_cutouts.push_back(tc);
            }
        } else if (std::memcmp(r.src.data() + r.pos, "HERO", 4) == 0) {
            DiskHeroHdr hh{};
            if (!r.read_pod(hh) || hh.hero_count > 2048u ||
                bp->heroes.size() + hh.hero_count > 2048u) {
                if (out_error) *out_error = "Corrupt RTP1 HERO header";
                return std::nullopt;
            }
            bp->heroes.reserve(bp->heroes.size() + hh.hero_count);
            for (uint32_t i = 0u; i < hh.hero_count; ++i) {
                DiskHeroEntry de{};
                if (!r.read_pod(de) || de.hero_id == 0u || de.hero_id > kMaxHeroId ||
                    de.slug_len == 0u || de.slug_len > sizeof(de.slug) ||
                    !std::isfinite(de.pos[0]) || !std::isfinite(de.pos[1]) || !std::isfinite(de.pos[2]) ||
                    !std::isfinite(de.rot_y_deg) || !std::isfinite(de.scale) || de.scale <= 0.0f ||
                    !std::isfinite(de.y_base) || !std::isfinite(de.y_top) ||
                    !std::isfinite(de.lod0_dist) || !std::isfinite(de.lod1_dist) ||
                    de.lod0_dist <= 0.0f || de.lod1_dist < de.lod0_dist) {
                    if (out_error) *out_error = "Corrupt RTP1 HERO entry";
                    return std::nullopt;
                }
                const std::string slug(de.slug, de.slug_len);
                if (!is_valid_hero_slug(slug)) {
                    if (out_error) *out_error = "Unsafe RTP1 HERO slug";
                    return std::nullopt;
                }
                if (de.lod2_blas_index >= 0 &&
                    static_cast<size_t>(de.lod2_blas_index) >= bp->base_blas_meshes.size()) {
                    if (out_error) *out_error = "Out-of-range RTP1 HERO lod2_blas_index";
                    return std::nullopt;
                }
                HeroBuildingDesc hd{};
                hd.hero_id = de.hero_id;
                hd.slug = slug;
                hd.pos = {de.pos[0], de.pos[1], de.pos[2]};
                hd.rot_y_deg = de.rot_y_deg;
                hd.scale = de.scale;
                hd.y_base = de.y_base;
                hd.y_top = de.y_top;
                hd.lod2_blas_index = de.lod2_blas_index;
                hd.lod0_dist = de.lod0_dist;
                hd.lod1_dist = de.lod1_dist;
                for (int c = 0; c < 4; ++c) {
                    if (!std::isfinite(de.obb_xz[c * 2]) || !std::isfinite(de.obb_xz[c * 2 + 1])) {
                        if (out_error) *out_error = "Non-finite RTP1 HERO obb_xz";
                        return std::nullopt;
                    }
                    hd.obb_xz[c] = {de.obb_xz[c * 2], de.obb_xz[c * 2 + 1]};
                }
                // Reject duplicate hero_ids and clone shared LOD2 proxy BLAS before stamping obj_id.
                for (const auto& existing : bp->heroes) {
                    if (existing.hero_id == hd.hero_id) {
                        if (out_error) *out_error = "Duplicate RTP1 HERO hero_id";
                        return std::nullopt;
                    }
                }
                if (hd.lod2_blas_index >= 0) {
                    const float oid_f = static_cast<float>(kHeroObjIdBase + hd.hero_id);
                    auto& bm = bp->base_blas_meshes[static_cast<size_t>(hd.lod2_blas_index)];
                    const bool shared_other = !bm.triangles.empty() &&
                                              bm.triangles.front().mat_pad.y > 0.5f &&
                                              std::fabs(bm.triangles.front().mat_pad.y - oid_f) > 0.5f;
                    if (shared_other) {
                        Scene::BlasMesh cloned = bm;
                        hd.lod2_blas_index = static_cast<int32_t>(bp->base_blas_meshes.size());
                        bp->base_blas_meshes.push_back(std::move(cloned));
                    }
                    for (auto& tri : bp->base_blas_meshes[static_cast<size_t>(hd.lod2_blas_index)].triangles) {
                        tri.mat_pad.y = oid_f;
                    }
                }
                bp->heroes.push_back(std::move(hd));
            }
        } else {
            break;
        }
    }

    // Re-rasterize embedded RTG1 ground texture into the already-packed atlas slot (if present)
    if (!scene.ground_rtg_bytes.empty() && scene.ground_mat_index >= 0 &&
        static_cast<size_t>(scene.ground_mat_index) < scene.materials.size()) {
        const auto& gm = scene.materials[static_cast<size_t>(scene.ground_mat_index)];
        if ((static_cast<int>(gm.params.w + 0.5f) & 1) != 0) {
            const int x0 = static_cast<int>(std::lround(gm.tex_rect.x * static_cast<float>(scene.atlas_width) - 0.5f));
            const int y0 = static_cast<int>(std::lround(gm.tex_rect.y * static_cast<float>(scene.atlas_height) - 0.5f));
            const int tw = static_cast<int>(std::lround(gm.tex_rect.z * static_cast<float>(scene.atlas_width))) + 1;
            const int th = static_cast<int>(std::lround(gm.tex_rect.w * static_cast<float>(scene.atlas_height))) + 1;
            const int want = std::clamp(std::max(tw, th), 256, 4096);
            if (x0 >= 0 && y0 >= 0 && tw == th && x0 + tw <= scene.atlas_width && y0 + th <= scene.atlas_height) {
                if (auto gimg = rasterize_rtg_bytes(scene.ground_rtg_bytes, want)) {
                    for (int y = 0; y < gimg->height; ++y) {
                        const size_t srow = static_cast<size_t>(y) * static_cast<size_t>(gimg->width) * 4u;
                        const size_t drow = (static_cast<size_t>(y0 + y) * static_cast<size_t>(scene.atlas_width) +
                                             static_cast<size_t>(x0)) * 4u;
                        std::copy_n(gimg->pixels.data() + srow, static_cast<size_t>(gimg->width) * 4u,
                                    scene.atlas_rgba.data() + drow);
                    }
                }
            }
        }
    }

    // Prebuild immutable prop & hero-LOD2 BLAS BVHs once before sharing SceneBlueprint across LOD rebuilds.
    Scene::prebuild_blas_bvhs(bp->base_blas_meshes);

    scene.blueprint = std::move(bp);
    scene.hero_cache = std::make_shared<HeroStreamCache>();
    scene.detect_sign_blases();
    if (build_initial_lod) {
        scene.rebuild_adaptive_lod(scene.tri_budget);
    }
    return scene;
}

#ifndef __wasm__
std::optional<Scene> load_rtp_file(const std::filesystem::path& path,
                                   std::string* out_error,
                                   int ground_res,
                                   int tri_budget,
                                   bool build_initial_lod) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        if (out_error) *out_error = "Failed to open RTP file: " + path.string();
        return std::nullopt;
    }
    const std::streamsize sz = in.tellg();
    if (sz <= 0) {
        if (out_error) *out_error = "Empty RTP file: " + path.string();
        return std::nullopt;
    }
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    if (!in.read(reinterpret_cast<char*>(buf.data()), sz)) {
        if (out_error) *out_error = "Failed reading RTP file: " + path.string();
        return std::nullopt;
    }
    return load_rtp_bytes(buf, out_error, ground_res, tri_budget, build_initial_lod);
}
#endif

} // namespace rt
