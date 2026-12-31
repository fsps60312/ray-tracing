#include "io/obj_loader.h"
#include "io/ground_gen.h"
#include "io/png_loader.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace rt {
namespace {

struct Mat3 {
    float m[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
};

[[nodiscard]] Mat3 euler_xyz_deg(const Vec3& deg) noexcept {
    const float rx = deg_to_rad(deg.x);
    const float ry = deg_to_rad(deg.y);
    const float rz = deg_to_rad(deg.z);
    const float cx = std::cos(rx), sx = std::sin(rx);
    const float cy = std::cos(ry), sy = std::sin(ry);
    const float cz = std::cos(rz), sz = std::sin(rz);

    // R = Rz * Ry * Rx
    Mat3 r{};
    r.m[0][0] = cz * cy;
    r.m[0][1] = cz * sy * sx - sz * cx;
    r.m[0][2] = cz * sy * cx + sz * sx;
    r.m[1][0] = sz * cy;
    r.m[1][1] = sz * sy * sx + cz * cx;
    r.m[1][2] = sz * sy * cx - cz * sx;
    r.m[2][0] = -sy;
    r.m[2][1] = cy * sx;
    r.m[2][2] = cy * cx;
    return r;
}

[[nodiscard]] Vec3 mul_mat3(const Mat3& r, const Vec3& v) noexcept {
    return {
        r.m[0][0] * v.x + r.m[0][1] * v.y + r.m[0][2] * v.z,
        r.m[1][0] * v.x + r.m[1][1] * v.y + r.m[1][2] * v.z,
        r.m[2][0] * v.x + r.m[2][1] * v.y + r.m[2][2] * v.z,
    };
}

[[nodiscard]] Vec3 transform_point(const Vec3& p, const Mat3& rot, const MeshTransform& xf) noexcept {
    const Vec3 scaled{p.x * xf.scale.x, p.y * xf.scale.y, p.z * xf.scale.z};
    return mul_mat3(rot, scaled) + xf.translate;
}

[[nodiscard]] Vec3 transform_normal(const Vec3& n, const Mat3& rot, const MeshTransform& xf) noexcept {
    const float ix = (std::fabs(xf.scale.x) > 1e-6f) ? (1.0f / xf.scale.x) : 1.0f;
    const float iy = (std::fabs(xf.scale.y) > 1e-6f) ? (1.0f / xf.scale.y) : 1.0f;
    const float iz = (std::fabs(xf.scale.z) > 1e-6f) ? (1.0f / xf.scale.z) : 1.0f;
    return normalize(mul_mat3(rot, Vec3{n.x * ix, n.y * iy, n.z * iz}));
}

[[nodiscard]] std::string trim(std::string_view sv) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1u);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1u);
    }
    return std::string(sv);
}

struct MtlDef {
    Vec3 kd{0.78f, 0.78f, 0.78f};
    Vec3 ke{0.0f, 0.0f, 0.0f};
    Vec3 ks{0.0f, 0.0f, 0.0f};
    float ns = 0.0f;
    float pr = -1.0f;
    float pm = -1.0f;
    float ni = 1.5f;
    float d = 1.0f;
    int illum = 2;
    std::string map_kd;
    std::filesystem::path source_dir;
};

[[nodiscard]] std::optional<int> resolve_obj_index(int raw_idx, size_t count) noexcept {
    if (raw_idx > 0) {
        const auto idx = static_cast<size_t>(raw_idx - 1);
        return (idx < count) ? std::optional<int>(static_cast<int>(idx)) : std::nullopt;
    }
    if (raw_idx < 0) {
        const int idx = static_cast<int>(count) + raw_idx;
        return (idx >= 0 && static_cast<size_t>(idx) < count) ? std::optional<int>(idx) : std::nullopt;
    }
    return std::nullopt;
}

struct FaceVert {
    int v = -1;
    int vt = -1;
    int vn = -1;
};

[[nodiscard]] bool parse_face_token(std::string_view tok,
                                    size_t v_cnt,
                                    size_t vt_cnt,
                                    size_t vn_cnt,
                                    FaceVert& out) noexcept {
    out = {};
    const size_t s1 = tok.find('/');
    const std::string_view v_str = (s1 == std::string_view::npos) ? tok : tok.substr(0u, s1);
    std::string_view vt_str{};
    std::string_view vn_str{};
    if (s1 != std::string_view::npos) {
        const size_t s2 = tok.find('/', s1 + 1u);
        if (s2 == std::string_view::npos) {
            vt_str = tok.substr(s1 + 1u);
        } else {
            vt_str = tok.substr(s1 + 1u, s2 - s1 - 1u);
            vn_str = tok.substr(s2 + 1u);
        }
    }

    auto parse_int = [](std::string_view s) noexcept -> std::optional<int> {
        if (s.empty()) return std::nullopt;
        int sign = 1;
        size_t i = 0u;
        if (s[0] == '-') { sign = -1; i = 1u; }
        else if (s[0] == '+') { i = 1u; }
        if (i >= s.size()) return std::nullopt;
        int val = 0;
        for (; i < s.size(); ++i) {
            const char ch = s[i];
            if (ch < '0' || ch > '9') return std::nullopt;
            val = val * 10 + (ch - '0');
        }
        return sign * val;
    };

    const auto rv = parse_int(v_str);
    if (!rv) return false;
    const auto iv = resolve_obj_index(*rv, v_cnt);
    if (!iv) return false;
    out.v = *iv;

    if (!vt_str.empty()) {
        if (const auto rvt = parse_int(vt_str)) {
            if (const auto ivt = resolve_obj_index(*rvt, vt_cnt)) {
                out.vt = *ivt;
            }
        }
    }
    if (!vn_str.empty()) {
        if (const auto rvn = parse_int(vn_str)) {
            if (const auto ivn = resolve_obj_index(*rvn, vn_cnt)) {
                out.vn = *ivn;
            }
        }
    }
    return true;
}

void parse_mtl_file(const std::filesystem::path& mtl_path,
                    std::unordered_map<std::string, MtlDef>& out_mtls) {
    std::ifstream in(mtl_path);
    if (!in) return;

    const std::filesystem::path mtl_dir = mtl_path.parent_path();
    std::string line;
    std::string current_name;
    while (std::getline(in, line)) {
        const std::string t = trim(line);
        if (t.empty() || t[0] == '#') continue;

        std::istringstream iss(t);
        std::string key;
        iss >> key;
        if (key == "newmtl") {
            std::string rest;
            std::getline(iss, rest);
            current_name = trim(rest);
            if (!current_name.empty()) {
                MtlDef def{};
                def.source_dir = mtl_dir;
                out_mtls[current_name] = std::move(def);
            }
        } else if (current_name.empty()) {
            continue;
        } else {
            MtlDef& m = out_mtls[current_name];
            if (key == "Kd") {
                iss >> m.kd.x >> m.kd.y >> m.kd.z;
            } else if (key == "Ke") {
                iss >> m.ke.x >> m.ke.y >> m.ke.z;
            } else if (key == "Ks") {
                iss >> m.ks.x >> m.ks.y >> m.ks.z;
            } else if (key == "Ns") {
                iss >> m.ns;
            } else if (key == "Pr") {
                iss >> m.pr;
            } else if (key == "Pm") {
                iss >> m.pm;
            } else if (key == "Ni") {
                iss >> m.ni;
            } else if (key == "d") {
                iss >> m.d;
            } else if (key == "Tr") {
                float tr = 0.0f;
                iss >> tr;
                m.d = clampf(1.0f - tr, 0.0f, 1.0f);
            } else if (key == "illum") {
                iss >> m.illum;
            } else if (key == "map_Kd") {
                std::string rest;
                std::getline(iss, rest);
                m.map_kd = trim(rest);
            }
        }
    }
}

[[nodiscard]] int register_mtl(Scene& scene,
                               const std::filesystem::path& mtl_dir,
                               const MtlDef& def,
                               const MaterialOverride& ov,
                               std::unordered_map<std::string, int>& tex_cache) {
    Vec3 albedo = def.kd;
    float emission_strength = 0.0f;
    float roughness = (def.pr >= 0.0f) ? clampf(def.pr, 0.0f, 1.0f)
                                       : clampf(std::sqrt(2.0f / (std::max(def.ns, 0.0f) + 2.0f)), 0.0f, 1.0f);
    float ior = clampf(def.ni, 1.0f, 2.5f);
    MaterialType mtype = MaterialType::Diffuse;

    const float ke_max = std::max({def.ke.x, def.ke.y, def.ke.z});
    if (ke_max > 1e-4f) {
        mtype = MaterialType::Emissive;
        emission_strength = ke_max;
        albedo = def.ke / ke_max;
    } else if (def.d < 0.85f || def.illum == 4 || def.illum == 6 || def.illum == 7) {
        mtype = MaterialType::Dielectric;
    } else if (def.pm >= 0.5f || def.illum == 3 || def.illum == 5) {
        mtype = MaterialType::Metal;
    } else if (std::max({def.ks.x, def.ks.y, def.ks.z}) > 0.5f) {
        mtype = MaterialType::Coat;
    }

    if (ov.type) mtype = *ov.type;
    if (ov.albedo) albedo = *ov.albedo;
    if (ov.roughness) roughness = *ov.roughness;
    if (ov.ior) ior = *ov.ior;
    if (ov.emission) emission_strength = *ov.emission;

    int tex_idx = -1;
    const int mat_idx = static_cast<int>(scene.materials.size());
    if (!def.map_kd.empty() && !ov.albedo) {
        const std::filesystem::path tex_path = (mtl_dir / def.map_kd).lexically_normal();
        const std::string key = tex_path.string();
        if (const auto it = tex_cache.find(key); it != tex_cache.end()) {
            tex_idx = it->second;
        } else {
            std::string ext = tex_path.extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(),
                           [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            if (ext == ".rtg") {
                std::ifstream rf(tex_path, std::ios::binary | std::ios::ate);
                if (rf) {
                    const std::streamsize rsz = rf.tellg();
                    if (rsz > 0) {
                        rf.seekg(0, std::ios::beg);
                        scene.ground_rtg_bytes.resize(static_cast<size_t>(rsz));
                        if (rf.read(reinterpret_cast<char*>(scene.ground_rtg_bytes.data()), rsz)) {
                            std::string rerr;
                            if (auto img = rasterize_rtg_bytes(scene.ground_rtg_bytes, scene.ground_tex_res, &rerr)) {
                                tex_idx = static_cast<int>(scene.textures.size());
                                scene.textures.push_back(std::move(*img));
                                scene.ground_mat_index = mat_idx;
                                tex_cache[key] = tex_idx;
                            } else {
                                std::fprintf(stderr, "[obj_loader] WARN: failed to rasterize RTG %s: %s\n",
                                             key.c_str(), rerr.c_str());
                                tex_cache[key] = -1;
                            }
                        }
                    }
                } else {
                    std::fprintf(stderr, "[obj_loader] WARN: failed to open RTG: %s\n", key.c_str());
                    tex_cache[key] = -1;
                }
            } else if (auto img = load_png_rgba(tex_path)) {
                tex_idx = static_cast<int>(scene.textures.size());
                scene.textures.push_back(std::move(*img));
                tex_cache[key] = tex_idx;
            } else {
                std::fprintf(stderr, "[obj_loader] WARN: failed to load PNG texture: %s\n", key.c_str());
                tex_cache[key] = -1;
            }
        }
    }

    scene.materials.push_back(GpuMaterial{
        .albedo_type = Vec4(albedo, static_cast<float>(std::to_underlying(mtype))),
        .params = Vec4(roughness, ior, emission_strength, (tex_idx >= 0) ? 1.0f : 0.0f),
        .tex_rect = Vec4(0.0f, 0.0f, 1.0f, 1.0f),
    });
    scene.material_tex_index.push_back(tex_idx);
    return mat_idx;
}

} // namespace

bool append_obj_to_scene(Scene& scene,
                         const std::filesystem::path& obj_path,
                         const MeshTransform& xform,
                         const MaterialOverride& mat_override,
                         std::string* out_error,
                         std::unordered_map<std::string, int>* shared_tex_cache) {
    std::ifstream in(obj_path);
    if (!in) {
        if (out_error) *out_error = "Failed to open OBJ file: " + obj_path.string();
        return false;
    }

    const std::filesystem::path base_dir = obj_path.parent_path();
    const Mat3 rot = euler_xyz_deg(xform.rotate_deg);

    std::vector<Vec3> positions;
    std::vector<Vec2> texcoords;
    std::vector<Vec3> normals;
    std::unordered_map<std::string, MtlDef> mtl_defs;
    std::unordered_map<std::string, int> mat_cache;
    std::unordered_map<std::string, int> local_tex_cache;
    auto& tex_cache = shared_tex_cache ? *shared_tex_cache : local_tex_cache;

    int active_mat = -1;
    std::string active_mtl_name;

    auto ensure_material = [&]() -> int {
        if (active_mat >= 0) return active_mat;
        const std::string key = active_mtl_name;
        if (const auto it = mat_cache.find(key); it != mat_cache.end()) {
            active_mat = it->second;
            return active_mat;
        }
        MtlDef def{};
        if (!key.empty()) {
            if (const auto it = mtl_defs.find(key); it != mtl_defs.end()) {
                def = it->second;
            }
        }
        const std::filesystem::path tex_dir = def.source_dir.empty() ? base_dir : def.source_dir;
        active_mat = register_mtl(scene, tex_dir, def, mat_override, tex_cache);
        mat_cache[key] = active_mat;
        return active_mat;
    };

    const size_t initial_tris = scene.triangles.size();
    std::string line;
    std::vector<FaceVert> face;

    while (std::getline(in, line)) {
        const std::string t = trim(line);
        if (t.empty() || t[0] == '#') continue;

        std::istringstream iss(t);
        std::string key;
        iss >> key;

        if (key == "v") {
            Vec3 p{};
            if (iss >> p.x >> p.y >> p.z) {
                positions.push_back(transform_point(p, rot, xform));
            }
        } else if (key == "vt") {
            Vec2 uv{};
            if (iss >> uv.x >> uv.y) {
                texcoords.push_back(uv);
            }
        } else if (key == "vn") {
            Vec3 n{};
            if (iss >> n.x >> n.y >> n.z) {
                normals.push_back(transform_normal(n, rot, xform));
            }
        } else if (key == "mtllib") {
            std::string rest;
            std::getline(iss, rest);
            const std::string mtl_name = trim(rest);
            if (!mtl_name.empty()) {
                parse_mtl_file(base_dir / mtl_name, mtl_defs);
            }
        } else if (key == "usemtl") {
            std::string rest;
            std::getline(iss, rest);
            active_mtl_name = trim(rest);
            active_mat = -1;
        } else if (key == "f") {
            face.clear();
            std::string tok;
            while (iss >> tok) {
                FaceVert fv{};
                if (parse_face_token(tok, positions.size(), texcoords.size(), normals.size(), fv)) {
                    face.push_back(fv);
                }
            }
            if (face.size() < 3u) continue;

            const int mat_idx = ensure_material();
            for (size_t i = 1u; i + 1u < face.size(); ++i) {
                const FaceVert& f0 = face[0];
                const FaceVert& f1 = face[i];
                const FaceVert& f2 = face[i + 1u];

                const Vec3& p0 = positions[static_cast<size_t>(f0.v)];
                const Vec3& p1 = positions[static_cast<size_t>(f1.v)];
                const Vec3& p2 = positions[static_cast<size_t>(f2.v)];
                const Vec3 e1 = p1 - p0;
                const Vec3 e2 = p2 - p0;
                const Vec3 face_cross = cross(e1, e2);
                const float area2 = length(face_cross);
                if (area2 < 1e-8f) continue; // skip degenerate triangle
                const Vec3 flat_n = face_cross * (1.0f / area2);

                const Vec3 n0 = (f0.vn >= 0 && length_sq(normals[static_cast<size_t>(f0.vn)]) > 1e-6f)
                                    ? normals[static_cast<size_t>(f0.vn)]
                                    : flat_n;
                const Vec3 n1 = (f1.vn >= 0 && length_sq(normals[static_cast<size_t>(f1.vn)]) > 1e-6f)
                                    ? normals[static_cast<size_t>(f1.vn)]
                                    : flat_n;
                const Vec3 n2 = (f2.vn >= 0 && length_sq(normals[static_cast<size_t>(f2.vn)]) > 1e-6f)
                                    ? normals[static_cast<size_t>(f2.vn)]
                                    : flat_n;

                const Vec2 uv0 = (f0.vt >= 0) ? texcoords[static_cast<size_t>(f0.vt)] : Vec2{0.0f, 0.0f};
                const Vec2 uv1 = (f1.vt >= 0) ? texcoords[static_cast<size_t>(f1.vt)] : Vec2{0.0f, 0.0f};
                const Vec2 uv2 = (f2.vt >= 0) ? texcoords[static_cast<size_t>(f2.vt)] : Vec2{0.0f, 0.0f};

                scene.triangles.push_back(GpuTriangle{
                    .v0_u0 = Vec4(p0, uv0.x),
                    .e1_v0 = Vec4(e1, uv0.y),
                    .e2_u1 = Vec4(e2, uv1.x),
                    .n0_v1 = Vec4(n0, uv1.y),
                    .n1_u2 = Vec4(n1, uv2.x),
                    .n2_v2 = Vec4(n2, uv2.y),
                    .mat_pad = Vec4(static_cast<float>(mat_idx), 0.0f, 0.0f, 0.0f),
                });
            }
        }
    }

    if (scene.triangles.size() == initial_tris) {
        if (out_error) *out_error = "No valid triangles loaded from: " + obj_path.string();
        return false;
    }
    scene.dirty = true;
    return true;
}

} // namespace rt
