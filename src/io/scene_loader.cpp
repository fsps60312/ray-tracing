#include "io/scene_loader.h"
#include "io/hero_loader.h"
#include "io/obj_loader.h"
#include "io/proc_mesh.h"
#include "io/rtb_loader.h"
#include "io/rtp_loader.h"
#include "io/world_tile.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rt {
namespace {

using PathCache = std::unordered_map<std::string, std::filesystem::path>;

[[nodiscard]] std::filesystem::path resolve_asset_path(const std::filesystem::path& path,
                                                       const std::filesystem::path& base_dir,
                                                       PathCache* cache = nullptr) {
    std::string key;
    if (cache) {
        key = base_dir.string();
        key.push_back('|');
        key += path.string();
        if (const auto it = cache->find(key); it != cache->end()) {
            return it->second;
        }
    }
    std::filesystem::path resolved;
    if (std::filesystem::exists(path)) resolved = path;
    else if (!base_dir.empty() && std::filesystem::exists(base_dir / path)) resolved = (base_dir / path).lexically_normal();
    else if (std::filesystem::exists(std::filesystem::path("assets") / path)) {
        resolved = (std::filesystem::path("assets") / path).lexically_normal();
    } else if (std::filesystem::exists(std::filesystem::path("..") / path)) {
        resolved = (std::filesystem::path("..") / path).lexically_normal();
    } else {
        resolved = base_dir.empty() ? path : (base_dir / path).lexically_normal();
    }
    if (cache) {
        (*cache)[std::move(key)] = resolved;
    }
    return resolved;
}

void ensure_default_material(Scene& scene) {
    if (!scene.materials.empty()) return;
    scene.materials.push_back(GpuMaterial{
        .albedo_type = Vec4(0.62f, 0.63f, 0.65f, static_cast<float>(std::to_underlying(MaterialType::Diffuse))),
        .params = Vec4(0.8f, 1.5f, 0.0f, 0.0f),
        .tex_rect = Vec4(0.0f, 0.0f, 1.0f, 1.0f),
        .emissive_rect = Vec4(0.0f, 0.0f, 0.0f, 0.0f),
    });
    scene.material_tex_index.push_back(-1);
    scene.material_emissive_tex_index.push_back(-1);
}

void parse_optional_u32(std::istringstream& iss, uint32_t& out) {
    const std::streampos saved = iss.tellg();
    std::string maybe_num;
    if (iss >> maybe_num) {
        errno = 0;
        char* endp = nullptr;
        const unsigned long v = std::strtoul(maybe_num.c_str(), &endp, 10);
        if (errno == 0 && endp != maybe_num.c_str() && *endp == '\0' &&
            !maybe_num.empty() && maybe_num.front() != '-' &&
            v <= std::numeric_limits<uint32_t>::max()) {
            out = static_cast<uint32_t>(v);
        } else {
            iss.clear();
            iss.seekg(saved);
        }
    } else {
        iss.clear();
    }
}

[[nodiscard]] std::optional<MaterialType> parse_mat_type(std::string_view name) noexcept {
    if (name == "diffuse") return MaterialType::Diffuse;
    if (name == "metal") return MaterialType::Metal;
    if (name == "emissive") return MaterialType::Emissive;
    if (name == "dielectric" || name == "glass") return MaterialType::Dielectric;
    if (name == "coat") return MaterialType::Coat;
    return std::nullopt;
}

void auto_frame_scene(Scene& scene) noexcept {
    Vec3 bmin{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    Vec3 bmax{-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
    bool any = false;

    for (const auto& tri : scene.triangles) {
        const Vec3 v0 = tri.v0_u0.xyz();
        const Vec3 v1 = v0 + tri.e1_v0.xyz();
        const Vec3 v2 = v0 + tri.e2_u1.xyz();
        for (const Vec3& p : {v0, v1, v2}) {
            bmin.x = std::min(bmin.x, p.x);
            bmin.y = std::min(bmin.y, p.y);
            bmin.z = std::min(bmin.z, p.z);
            bmax.x = std::max(bmax.x, p.x);
            bmax.y = std::max(bmax.y, p.y);
            bmax.z = std::max(bmax.z, p.z);
            any = true;
        }
    }
    if (!any) return;

    const Vec3 center = (bmin + bmax) * 0.5f;
    const Vec3 ext = bmax - bmin;
    const float radius = std::max(0.5f * length(ext), 0.25f);
    scene.camera.target = center;
    scene.camera.yaw = 0.45f;
    scene.camera.pitch = 0.30f;
    scene.camera.distance = clampf(radius * 2.8f, 1.5f, 350.0f);
    scene.camera.fov_deg = 45.0f;

    // Add a subtle ground plane and warm key light if loading a standalone mesh
    if (scene.spheres.empty()) {
        const float ground_r = 80.0f;
        scene.spheres.push_back(GpuSphere{
            .center_radius = Vec4(center.x, bmin.y - ground_r, center.z, ground_r),
            .albedo_type = Vec4(0.45f, 0.47f, 0.52f, static_cast<float>(std::to_underlying(MaterialType::Diffuse))),
            .params = Vec4(0.0f, 1.0f, 0.0f, 0.0f),
        });
        scene.spheres.push_back(GpuSphere{
            .center_radius = Vec4(center.x - radius * 1.4f, center.y + radius * 2.6f, center.z + radius * 1.6f, radius * 0.7f),
            .albedo_type = Vec4(1.0f, 0.90f, 0.74f, static_cast<float>(std::to_underlying(MaterialType::Emissive))),
            .params = Vec4(0.0f, 1.0f, 6.0f, 0.0f),
        });
    }
}

[[nodiscard]] int resolve_named_mat(const Scene& scene, const ObjAssetCache& cache, const std::string& name, int fallback = 0) noexcept {
    if (const auto it = cache.named_materials.find(name); it != cache.named_materials.end()) {
        return it->second;
    }
    if (scene.materials.empty()) return 0;
    return std::clamp(fallback, 0, static_cast<int>(scene.materials.size()) - 1);
}

[[nodiscard]] bool parse_scene_stream(std::string_view text,
                                      const std::filesystem::path& base_dir,
                                      Scene& scene,
                                      ObjAssetCache& cache,
                                      SceneBlueprint& bp,
                                      bool& has_proc,
                                      PathCache& resolved_cache,
                                      bool& has_camera,
                                      int depth,
                                      std::string* out_error) {
    if (depth > 8) {
        if (out_error) *out_error = "Scene include nesting limit exceeded (> 8)";
        return false;
    }

    // Pre-scan top-level `mesh` lines and parse unique OBJ files in parallel across CPU threads.
    if (depth == 0) {
        std::vector<std::filesystem::path> mesh_paths;
        size_t pos = 0u;
        while (pos < text.size()) {
            size_t nl = text.find('\n', pos);
            if (nl == std::string_view::npos) nl = text.size();
            std::string_view lv = text.substr(pos, nl - pos);
            if (const size_t hash = lv.find('#'); hash != std::string_view::npos) lv = lv.substr(0u, hash);
            while (!lv.empty() && (lv.front() == ' ' || lv.front() == '\t')) lv.remove_prefix(1u);
            if (lv.starts_with("mesh ") || lv.starts_with("mesh\t")) {
                lv.remove_prefix(5u);
                while (!lv.empty() && (lv.front() == ' ' || lv.front() == '\t')) lv.remove_prefix(1u);
                size_t end_tok = lv.find_first_of(" \t\r");
                if (end_tok == std::string_view::npos) end_tok = lv.size();
                if (end_tok > 0u) {
                    mesh_paths.push_back(resolve_asset_path(std::filesystem::path(lv.substr(0u, end_tok)), base_dir, &resolved_cache));
                }
            }
            pos = (nl < text.size()) ? (nl + 1u) : text.size();
        }
        preload_objs_parallel(mesh_paths, cache);
    }

    std::istringstream in{std::string(text)};
    std::string line;
    while (std::getline(in, line)) {
        if (const size_t hash = line.find('#'); hash != std::string::npos) {
            line.resize(hash);
        }
        std::istringstream iss(line);
        std::string cmd;
        if (!(iss >> cmd)) continue;

        if (cmd == "sky") {
            iss >> scene.sky_intensity;
        } else if (cmd == "metal_roughness") {
            iss >> scene.metal_roughness;
        } else if (cmd == "sun") {
            Vec3 s{};
            if (iss >> s.x >> s.y >> s.z && length_sq(s) > 1e-8f) {
                scene.sun_dir = normalize(s);
            }
        } else if (cmd == "haze") {
            float h = 0.0f;
            if (iss >> h) {
                scene.haze_density = std::max(0.0f, h);
            }
        } else if (cmd == "sun_direct") {
            float sd = 0.0f;
            if (iss >> sd) {
                scene.sun_direct = std::max(0.0f, sd);
            }
        } else if (cmd == "camera") {
            std::string tok;
            while (iss >> tok) {
                if (tok == "target") iss >> scene.camera.target.x >> scene.camera.target.y >> scene.camera.target.z;
                else if (tok == "yaw") iss >> scene.camera.yaw;
                else if (tok == "pitch") iss >> scene.camera.pitch;
                else if (tok == "distance") iss >> scene.camera.distance;
                else if (tok == "fov") iss >> scene.camera.fov_deg;
            }
            has_camera = true;
        } else if (cmd == "sphere") {
            Vec3 c{0.0f, 0.0f, 0.0f};
            float r = 0.5f;
            Vec3 albedo{0.8f, 0.8f, 0.8f};
            MaterialType mtype = MaterialType::Diffuse;
            float rough = 0.0f, ior = 1.5f, emission = 0.0f;
            std::string tok;
            while (iss >> tok) {
                if (tok == "pos") iss >> c.x >> c.y >> c.z;
                else if (tok == "radius") iss >> r;
                else if (tok == "albedo") iss >> albedo.x >> albedo.y >> albedo.z;
                else if (tok == "mat") {
                    std::string mname;
                    if (iss >> mname) {
                        if (const auto mt = parse_mat_type(mname)) mtype = *mt;
                    }
                } else if (tok == "rough") iss >> rough;
                else if (tok == "ior") iss >> ior;
                else if (tok == "emission") iss >> emission;
            }
            scene.spheres.push_back(GpuSphere{
                .center_radius = Vec4(c, r),
                .albedo_type = Vec4(albedo, static_cast<float>(std::to_underlying(mtype))),
                .params = Vec4(rough, ior, emission, 0.0f),
            });
        } else if (cmd == "include") {
            std::string rel;
            if (!(iss >> rel)) continue;
            const std::filesystem::path inc_path = resolve_asset_path(rel, base_dir, &resolved_cache);
            std::ifstream inc_in(inc_path);
            if (!inc_in) {
                if (out_error) *out_error = "Failed to open included scene file: " + inc_path.string();
                return false;
            }
            std::ostringstream inc_ss;
            inc_ss << inc_in.rdbuf();
            if (!parse_scene_stream(inc_ss.str(), inc_path.parent_path(), scene, cache, bp, has_proc, resolved_cache, has_camera, depth + 1, out_error)) {
                return false;
            }
        } else if (cmd == "mtllib") {
            std::string rel;
            if (!(iss >> rel)) continue;
            const std::filesystem::path mtl_path = resolve_asset_path(rel, base_dir, &resolved_cache);
            if (!load_mtl_into_scene(scene, mtl_path, cache, out_error)) {
                return false;
            }
        } else if (cmd == "terrain_dem") {
            bp.terrain_dem.enabled = true;
            std::string tok;
            while (iss >> tok) {
                if (tok == "nx") iss >> bp.terrain_dem.nx;
                else if (tok == "nz") iss >> bp.terrain_dem.nz;
                else if (tok == "mat") {
                    std::string n;
                    if (iss >> n) bp.terrain_dem.ground_mat = resolve_named_mat(scene, cache, n);
                }
            }
            has_proc = true;
        } else if (cmd == "terrain_cutout") {
            TerrainCutoutDesc tc{};
            if (iss >> tc.cx >> tc.cz >> tc.ux >> tc.uz >> tc.hl >> tc.hw >> tc.y_floor) {
                uint32_t fl = 0u;
                if (iss >> fl) tc.flags = fl;
                if (std::isfinite(tc.cx) && std::isfinite(tc.cz) && std::isfinite(tc.ux) &&
                    std::isfinite(tc.uz) && std::isfinite(tc.hl) && std::isfinite(tc.hw) &&
                    std::isfinite(tc.y_floor) && std::hypot(tc.ux, tc.uz) >= 1e-4f &&
                    tc.hl > 0.004f && tc.hw > 0.004f &&
                    bp.terrain_cutouts.size() < 512u) {
                    bp.terrain_cutouts.push_back(tc);
                    has_proc = true;
                }
            }
        } else if (cmd == "building") {
            ProcBuildingDesc b{};
            std::string tok;
            while (iss >> tok) {
                if (tok == "y0") iss >> b.y_base;
                else if (tok == "y1") iss >> b.y_top;
                else if (tok == "uv_u") iss >> b.uv_u;
                else if (tok == "uv_v") iss >> b.uv_v;
                else if (tok == "wall") { std::string n; if (iss >> n) b.wall_mat = resolve_named_mat(scene, cache, n); }
                else if (tok == "roof_mat") { std::string n; if (iss >> n) b.roof_mat = resolve_named_mat(scene, cache, n); }
                else if (tok == "roof") {
                    std::string rn;
                    if (iss >> rn) {
                        if (rn == "pyramidal") b.roof_shape = 1u;
                        else if (rn == "hipped") b.roof_shape = 2u;
                        else if (rn == "dome") b.roof_shape = 3u;
                        else b.roof_shape = 0u;
                    }
                } else if (tok == "crown") {
                    b.flags |= 1u;
                } else if (tok == "cap_bot") {
                    b.flags |= 2u;
                } else if (tok == "pts") {
                    std::string pstr;
                    if (iss >> pstr) {
                        size_t s = 0u;
                        while (s < pstr.size()) {
                            size_t semi = pstr.find(';', s);
                            if (semi == std::string::npos) semi = pstr.size();
                            const std::string item = pstr.substr(s, semi - s);
                            Vec2 p{};
                            if (std::sscanf(item.c_str(), "%f,%f", &p.x, &p.y) == 2) {
                                b.poly_xz.push_back(p);
                            }
                            s = semi + 1u;
                        }
                    }
                } else if (tok == "hole") {
                    std::string pstr;
                    if (iss >> pstr) {
                        BuildingHoleDesc hd{};
                        size_t s = 0u;
                        while (s < pstr.size()) {
                            size_t semi = pstr.find(';', s);
                            if (semi == std::string::npos) semi = pstr.size();
                            const std::string item = pstr.substr(s, semi - s);
                            Vec2 p{};
                            if (std::sscanf(item.c_str(), "%f,%f", &p.x, &p.y) == 2) {
                                hd.poly_xz.push_back(p);
                            }
                            s = semi + 1u;
                        }
                        if (hd.poly_xz.size() >= 3u) b.holes.push_back(std::move(hd));
                    }
                } else if (tok == "hole_y0" && !b.holes.empty()) {
                    iss >> b.holes.back().y_floor_rel;
                } else if (tok == "hole_skylight" && !b.holes.empty()) {
                    b.holes.back().flags |= 1u;
                } else if (tok == "hole_parapet" && !b.holes.empty()) {
                    b.holes.back().flags |= 2u;
                } else if (tok == "recess") {
                    std::string ks;
                    uint32_t ei = 0u, fl = 0u;
                    float u0 = 0.0f, u1 = 1.0f, y0r = 0.0f, y1r = 0.038f, dp = 0.036f;
                    if (iss >> ks >> ei >> u0 >> u1 >> y0r >> y1r >> dp) {
                        parse_optional_u32(iss, fl);
                        const auto k = parse_recess_kind(ks);
                        if (k && ei <= 65535u && fl <= 255u) {
                            b.recesses.push_back(BuildingRecessDesc{
                                .edge_index = static_cast<uint16_t>(ei),
                                .kind = *k,
                                .flags = static_cast<uint8_t>(fl),
                                .u0_frac = u0,
                                .u1_frac = u1,
                                .y0_rel = y0r,
                                .y1_rel = y1r,
                                .depth = dp,
                            });
                        }
                    }
                } else if (tok == "void") {
                    uint32_t ea = 0u, eb = 0u, fl = 0u;
                    float u0a = 0.0f, u1a = 1.0f, u0b = 0.0f, u1b = 1.0f, y0r = 0.0f, y1r = 0.045f;
                    if (iss >> ea >> u0a >> u1a >> eb >> u0b >> u1b >> y0r >> y1r) {
                        parse_optional_u32(iss, fl);
                        if (ea <= 65535u && eb <= 65535u && fl <= 255u) {
                            b.through_voids.push_back(BuildingThroughVoidDesc{
                                .edge_a = static_cast<uint16_t>(ea),
                                .edge_b = static_cast<uint16_t>(eb),
                                .flags = static_cast<uint8_t>(fl),
                                .u0_a = u0a,
                                .u1_a = u1a,
                                .u0_b = u0b,
                                .u1_b = u1b,
                                .y0_rel = y0r,
                                .y1_rel = y1r,
                            });
                        }
                    }
                }
            }
            if (b.poly_xz.size() >= 3u && b.y_top > b.y_base + 0.005f) {
                compute_building_obb_and_center(b);
                bp.buildings.push_back(std::move(b));
                has_proc = true;
            }
        } else if (cmd == "sweep") {
            ProcSweepDesc d{};
            if (scene.materials.empty()) ensure_default_material(scene);
            std::string tok;
            while (iss >> tok) {
                if (tok == "profile") {
                    std::string pn;
                    if (iss >> pn) {
                        if (const auto prof = parse_sweep_profile(pn)) {
                            d.profile = *prof;
                        }
                    }
                } else if (tok == "width") iss >> d.width;
                else if (tok == "top_width") iss >> d.top_width;
                else if (tok == "depth") iss >> d.depth;
                else if (tok == "wall_h") iss >> d.wall_h;
                else if (tok == "barrier_h") iss >> d.barrier_h;
                else if (tok == "roof_h") iss >> d.roof_h;
                else if (tok == "uv_v") iss >> d.uv_v;
                else if (tok == "mat_top") { std::string n; if (iss >> n) d.mat_top = resolve_named_mat(scene, cache, n); }
                else if (tok == "mat_side") { std::string n; if (iss >> n) d.mat_side = resolve_named_mat(scene, cache, n); }
                else if (tok == "mat_parapet") { std::string n; if (iss >> n) d.mat_parapet = resolve_named_mat(scene, cache, n); }
                else if (tok == "mat_rail") { std::string n; if (iss >> n) d.mat_rail = resolve_named_mat(scene, cache, n); }
                else if (tok == "mat_glass") { std::string n; if (iss >> n) d.mat_glass = resolve_named_mat(scene, cache, n); }
                else if (tok == "mat_roof") { std::string n; if (iss >> n) d.mat_roof = resolve_named_mat(scene, cache, n); }
                else if (tok == "pts") {
                    std::string pstr;
                    if (iss >> pstr) {
                        size_t s = 0u;
                        while (s < pstr.size()) {
                            size_t semi = pstr.find(';', s);
                            if (semi == std::string::npos) semi = pstr.size();
                            const std::string item = pstr.substr(s, semi - s);
                            Vec3 p{};
                            if (std::sscanf(item.c_str(), "%f,%f,%f", &p.x, &p.y, &p.z) == 3) {
                                d.pts.push_back(p);
                            }
                            s = semi + 1u;
                        }
                    }
                }
            }
            compute_sweep_bounds(d);
            bp.sweeps.push_back(std::move(d));
            has_proc = true;
        } else if (cmd == "pillar") {
            ProcPillarDesc p{};
            if (scene.materials.empty()) ensure_default_material(scene);
            std::string tok;
            while (iss >> tok) {
                if (tok == "style") {
                    std::string sn;
                    if (iss >> sn) {
                        if (sn == "hammerhead") p.style = ProcPillarDesc::Style::Hammerhead;
                        else if (sn == "portal") p.style = ProcPillarDesc::Style::Portal;
                        else if (sn == "column") p.style = ProcPillarDesc::Style::Column;
                    }
                } else if (tok == "pos") iss >> p.top_pos.x >> p.top_pos.y >> p.top_pos.z;
                else if (tok == "height") iss >> p.height;
                else if (tok == "cap_w") iss >> p.cap_w;
                else if (tok == "rot") iss >> p.rot_y_deg;
                else if (tok == "mat") { std::string n; if (iss >> n) p.mat_main = resolve_named_mat(scene, cache, n); }
                else if (tok == "mat_trim") { std::string n; if (iss >> n) p.mat_trim = resolve_named_mat(scene, cache, n); }
            }
            bp.pillars.push_back(p);
            has_proc = true;
        } else if (cmd == "station") {
            ProcStationDesc st{};
            if (scene.materials.empty()) ensure_default_material(scene);
            std::string tok;
            while (iss >> tok) {
                if (tok == "pos") iss >> st.ground_pos.x >> st.ground_pos.y >> st.ground_pos.z;
                else if (tok == "deck_h") iss >> st.deck_h;
                else if (tok == "length") iss >> st.length;
                else if (tok == "width") iss >> st.width;
                else if (tok == "rot") iss >> st.rot_y_deg;
                else if (tok == "mat_side") { std::string n; if (iss >> n) st.mat_side = resolve_named_mat(scene, cache, n); }
                else if (tok == "mat_trim") { std::string n; if (iss >> n) st.mat_trim = resolve_named_mat(scene, cache, n); }
                else if (tok == "mat_glass") { std::string n; if (iss >> n) st.mat_glass = resolve_named_mat(scene, cache, n); }
                else if (tok == "mat_roof") { std::string n; if (iss >> n) st.mat_roof = resolve_named_mat(scene, cache, n); }
                else if (tok == "mat_rail") { std::string n; if (iss >> n) st.mat_rail = resolve_named_mat(scene, cache, n); }
                else if (tok == "mat_accent") { std::string n; if (iss >> n) st.mat_accent = resolve_named_mat(scene, cache, n); }
            }
            bp.stations.push_back(st);
            has_proc = true;
        } else if (cmd == "hero") {
            // Streamable hero building directive:
            //   hero <id> <slug> <lod2_proxy.obj> pos x y z [rot deg] [scale s] [lod0 d0] [lod1 d1] [obb hx hy hz]
            uint32_t hid = 0u;
            std::string slug;
            std::string proxy_rel;
            if (!(iss >> hid >> slug >> proxy_rel)) continue;
            if (hid == 0u || hid > kMaxHeroId || !is_valid_hero_slug(slug)) {
                if (out_error) *out_error = "Invalid hero id or slug in scene manifest: " + slug;
                return false;
            }
            for (const auto& existing : bp.heroes) {
                if (existing.hero_id == hid) {
                    if (out_error) *out_error = "Duplicate hero id in scene manifest: " + slug;
                    return false;
                }
            }
            HeroBuildingDesc h{};
            h.hero_id = hid;
            h.slug = std::move(slug);
            float obb_hx = 0.0f, obb_hy = 0.0f, obb_hz = 0.0f;
            bool has_obb = false;
            std::string tok;
            while (iss >> tok) {
                if (tok == "pos") iss >> h.pos.x >> h.pos.y >> h.pos.z;
                else if (tok == "rot") iss >> h.rot_y_deg;
                else if (tok == "scale") iss >> h.scale;
                else if (tok == "lod0") iss >> h.lod0_dist;
                else if (tok == "lod1") iss >> h.lod1_dist;
                else if (tok == "obb") {
                    if (iss >> obb_hx >> obb_hy >> obb_hz) has_obb = true;
                }
            }
            if (!(h.scale > 1e-6f)) h.scale = 1.0f;
            if (!(h.lod0_dist > 0.0f)) h.lod0_dist = 8.0f;
            if (!(h.lod1_dist >= h.lod0_dist)) h.lod1_dist = std::max(h.lod0_dist * 2.0f, 18.0f);

            const std::filesystem::path obj_path = resolve_asset_path(proxy_rel, base_dir, &resolved_cache);
            MeshTransform xf{};
            xf.translate = h.pos;
            xf.rotate_deg = {0.0f, h.rot_y_deg, 0.0f};
            xf.scale = {h.scale, h.scale, h.scale};
            const size_t prev_insts = scene.pending_instances.size();
            if (!append_obj_instance_to_scene(scene, obj_path, xf, {}, out_error, &cache)) {
                return false;
            }
            if (scene.pending_instances.size() == prev_insts + 1u) {
                int blas_idx = scene.pending_instances.back().blas_index;
                scene.pending_instances.pop_back();
                if (blas_idx >= 0 && static_cast<size_t>(blas_idx) < scene.blas_meshes.size()) {
                    const float stamp = static_cast<float>(kHeroObjIdBase + h.hero_id);
                    auto& bm = scene.blas_meshes[static_cast<size_t>(blas_idx)];
                    const bool already_stamped = !bm.triangles.empty() &&
                                                 bm.triangles.front().mat_pad.y > 0.5f &&
                                                 std::fabs(bm.triangles.front().mat_pad.y - stamp) > 0.5f;
                    if (already_stamped) {
                        Scene::BlasMesh cloned = bm;
                        blas_idx = static_cast<int>(scene.blas_meshes.size());
                        scene.blas_meshes.push_back(std::move(cloned));
                    }
                    auto& target_bm = scene.blas_meshes[static_cast<size_t>(blas_idx)];
                    Vec3 bmin{1e30f, 1e30f, 1e30f};
                    Vec3 bmax{-1e30f, -1e30f, -1e30f};
                    for (auto& tri : target_bm.triangles) {
                        tri.mat_pad.y = stamp;
                        const Vec3 v0{tri.v0_u0.x, tri.v0_u0.y, tri.v0_u0.z};
                        const Vec3 v1 = v0 + Vec3{tri.e1_v0.x, tri.e1_v0.y, tri.e1_v0.z};
                        const Vec3 v2 = v0 + Vec3{tri.e2_u1.x, tri.e2_u1.y, tri.e2_u1.z};
                        const auto expand_bb = [&](const Vec3& p) {
                            bmin = {std::min(bmin.x, p.x), std::min(bmin.y, p.y), std::min(bmin.z, p.z)};
                            bmax = {std::max(bmax.x, p.x), std::max(bmax.y, p.y), std::max(bmax.z, p.z)};
                        };
                        expand_bb(v0);
                        expand_bb(v1);
                        expand_bb(v2);
                    }
                    if (!has_obb && !target_bm.triangles.empty()) {
                        obb_hx = std::max(0.02f, 0.5f * (bmax.x - bmin.x) * h.scale);
                        obb_hy = std::max(0.02f, 0.5f * (bmax.y - bmin.y) * h.scale);
                        obb_hz = std::max(0.02f, 0.5f * (bmax.z - bmin.z) * h.scale);
                        h.y_base = h.pos.y + bmin.y * h.scale;
                        h.y_top = h.pos.y + bmax.y * h.scale;
                    } else {
                        h.y_base = h.pos.y;
                        h.y_top = h.pos.y + 2.0f * std::max(0.02f, obb_hy);
                    }
                    const float ry = deg_to_rad(h.rot_y_deg);
                    const float cy = std::cos(ry), sy = std::sin(ry);
                    const float lx[4] = {-obb_hx, obb_hx, obb_hx, -obb_hx};
                    const float lz[4] = {-obb_hz, -obb_hz, obb_hz, obb_hz};
                    for (int ci = 0; ci < 4; ++ci) {
                        h.obb_xz[ci] = {
                            h.pos.x + lx[ci] * cy + lz[ci] * sy,
                            h.pos.z - lx[ci] * sy + lz[ci] * cy,
                        };
                    }
                    h.lod2_blas_index = blas_idx;
                }
            }
            bp.heroes.push_back(std::move(h));
            has_proc = true;
        } else if (cmd == "mesh" || cmd == "instance") {
            const bool is_inst = (cmd == "instance");
            std::string rel;
            if (!(iss >> rel)) continue;
            MeshTransform xf{};
            MaterialOverride ov{};
            std::string tok;
            while (iss >> tok) {
                if (tok == "pos") iss >> xf.translate.x >> xf.translate.y >> xf.translate.z;
                else if (tok == "rot") iss >> xf.rotate_deg.x >> xf.rotate_deg.y >> xf.rotate_deg.z;
                else if (tok == "scale") {
                    float sx = 1.0f;
                    if (iss >> sx) {
                        const auto saved = iss.tellg();
                        float sy = 1.0f, sz = 1.0f;
                        if ((iss >> sy >> sz)) {
                            xf.scale = {sx, sy, sz};
                        } else {
                            iss.clear();
                            iss.seekg(saved);
                            xf.scale = {sx, sx, sx};
                        }
                    }
                } else if (tok == "mat") {
                    std::string mname;
                    if (iss >> mname) ov.type = parse_mat_type(mname);
                } else if (tok == "albedo") {
                    Vec3 a{};
                    if (iss >> a.x >> a.y >> a.z) ov.albedo = a;
                } else if (tok == "rough") {
                    float v = 0.0f;
                    if (iss >> v) ov.roughness = v;
                } else if (tok == "ior") {
                    float v = 1.5f;
                    if (iss >> v) ov.ior = v;
                } else if (tok == "emission") {
                    float v = 0.0f;
                    if (iss >> v) ov.emission = v;
                }
            }
            const std::filesystem::path obj_path = resolve_asset_path(rel, base_dir, &resolved_cache);
            const bool ok = is_inst
                                ? append_obj_instance_to_scene(scene, obj_path, xf, ov, out_error, &cache)
                                : append_obj_to_scene(scene, obj_path, xf, ov, out_error, &cache);
            if (!ok) {
                return false;
            }
        }
    }
    return true;
}

[[nodiscard]] std::optional<Scene> load_manifest_scene(const std::filesystem::path& path,
                                                       std::string* out_error,
                                                       int ground_res) {
    std::ifstream in(path);
    if (!in) {
        if (out_error) *out_error = "Failed to open scene file: " + path.string();
        return std::nullopt;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return load_scene_from_text(ss.str(), path.parent_path(), out_error, ground_res);
}

} // namespace

std::optional<Scene> load_scene_from_text(std::string_view text,
                                          const std::filesystem::path& base_dir,
                                          std::string* out_error,
                                          int ground_res) {
    Scene scene;
    scene.dirty = true;
    scene.ground_tex_res = std::clamp(ground_res, 256, 4096);
    bool has_camera = false;
    bool has_proc = false;
    ObjAssetCache cache;
    auto bp = std::make_shared<SceneBlueprint>();
    PathCache resolved_cache;

    if (!parse_scene_stream(text, base_dir, scene, cache, *bp, has_proc, resolved_cache, has_camera, 0, out_error)) {
        return std::nullopt;
    }
    if (scene.spheres.empty() && scene.triangles.empty() && scene.pending_instances.empty() && !has_proc) {
        if (out_error) *out_error = "Scene manifest contains no geometry";
        return std::nullopt;
    }
    if (has_proc) {
        bp->base_triangles = std::move(scene.triangles);
        bp->base_blas_meshes = std::move(scene.blas_meshes);
        bp->prop_instances = std::move(scene.pending_instances);
        Scene::prebuild_blas_bvhs(bp->base_blas_meshes);
        scene.triangles.clear();
        scene.blas_meshes.clear();
        scene.pending_instances.clear();
        scene.blueprint = std::move(bp);
        scene.hero_cache = std::make_shared<HeroStreamCache>();
    }
    if (!has_camera) {
        if (scene.blueprint) {
            scene.camera.target = {0.0f, 0.0f, 0.0f};
            scene.camera.distance = 8.0f;
        } else {
            auto_frame_scene(scene);
        }
    }
    scene.finalize();
    return scene;
}

std::optional<Scene> load_scene_from_file(const std::filesystem::path& path,
                                          std::string* out_error,
                                          int ground_res,
                                          bool build_initial_lod) {
    const std::filesystem::path resolved = resolve_asset_path(path, {});
    std::string ext = resolved.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(),
                   [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });

    if (ext == ".obj") {
        Scene scene;
        scene.sky_intensity = 1.0f;
        scene.metal_roughness = 0.08f;
        scene.ground_tex_res = std::clamp(ground_res, 256, 4096);
        if (!append_obj_to_scene(scene, resolved, {}, {}, out_error)) {
            return std::nullopt;
        }
        auto_frame_scene(scene);
        scene.finalize();
        return scene;
    }
    if (ext == ".scene") {
        return load_manifest_scene(resolved, out_error, ground_res);
    }
    if (ext == ".rtb") {
        return load_rtb_file(resolved, out_error, ground_res);
    }
    if (ext == ".rtp") {
        return load_rtp_file(resolved, out_error, ground_res, 1850000, build_initial_lod);
    }
    if (ext == ".rtw") {
        return load_world_scene_from_rtw_file(resolved, out_error, std::clamp(ground_res, 256, 2048));
    }
    if (out_error) {
        *out_error = "Unsupported scene format '" + ext + "' (expected .obj, .scene, .rtb, .rtp, or .rtw)";
    }
    return std::nullopt;
}

} // namespace rt
