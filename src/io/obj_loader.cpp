#include "io/obj_loader.h"
#include "io/ground_gen.h"
#include "io/png_loader.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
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
    std::string map_ke;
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
            } else if (key == "map_Ke") {
                std::string rest;
                std::getline(iss, rest);
                m.map_ke = trim(rest);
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
    const bool has_emissive_map = !def.map_ke.empty();
    if (!has_emissive_map && ke_max > 1e-4f) {
        mtype = MaterialType::Emissive;
        emission_strength = ke_max;
        albedo = def.ke / ke_max;
    } else {
        if (has_emissive_map) {
            emission_strength = (ke_max > 1e-4f) ? ke_max : 1.0f;
        }
        if (def.d < 0.85f || def.illum == 4 || def.illum == 6 || def.illum == 7) {
            mtype = MaterialType::Dielectric;
        } else if (def.pm >= 0.5f || def.illum == 3 || def.illum == 5) {
            mtype = MaterialType::Metal;
        } else if (std::max({def.ks.x, def.ks.y, def.ks.z}) > 0.5f) {
            mtype = MaterialType::Coat;
        }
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

    int emissive_tex_idx = -1;
    if (!def.map_ke.empty()) {
        const std::filesystem::path em_path = (mtl_dir / def.map_ke).lexically_normal();
        const std::string key = em_path.string();
        if (const auto it = tex_cache.find(key); it != tex_cache.end()) {
            emissive_tex_idx = it->second;
        } else if (auto img = load_png_rgba(em_path)) {
            emissive_tex_idx = static_cast<int>(scene.textures.size());
            scene.textures.push_back(std::move(*img));
            tex_cache[key] = emissive_tex_idx;
        } else {
            std::fprintf(stderr, "[obj_loader] WARN: failed to load emissive PNG texture: %s\n", key.c_str());
            tex_cache[key] = -1;
        }
    }

    const int tex_flags = ((tex_idx >= 0) ? 1 : 0) | ((emissive_tex_idx >= 0) ? 2 : 0);
    scene.materials.push_back(GpuMaterial{
        .albedo_type = Vec4(albedo, static_cast<float>(std::to_underlying(mtype))),
        .params = Vec4(roughness, ior, emission_strength, static_cast<float>(tex_flags)),
        .tex_rect = Vec4(0.0f, 0.0f, 1.0f, 1.0f),
        .emissive_rect = Vec4(0.0f, 0.0f, 1.0f, 1.0f),
    });
    scene.material_tex_index.push_back(tex_idx);
    scene.material_emissive_tex_index.push_back(emissive_tex_idx);
    return mat_idx;
}

struct ParsedRawTri {
    Vec3 p0, p1, p2;
    Vec3 n0, n1, n2;
    Vec2 uv0, uv1, uv2;
    bool has_n0 = false;
    bool has_n1 = false;
    bool has_n2 = false;
    size_t mtl_slot = 0u;
};

[[nodiscard]] std::string canonical_key(const std::filesystem::path& p,
                                        std::unordered_map<std::string, std::string>* cache = nullptr) {
    const std::string raw = p.string();
    if (cache) {
        if (const auto it = cache->find(raw); it != cache->end()) {
            return it->second;
        }
    }
    std::error_code ec;
    const auto wc = std::filesystem::weakly_canonical(p, ec);
    std::string out = (ec ? p.lexically_normal() : wc).generic_string();
    if (cache) {
        (*cache)[raw] = out;
    }
    return out;
}

[[nodiscard]] std::string make_material_cache_key(const std::filesystem::path& tex_dir,
                                                  const std::string& mtl_name,
                                                  const MaterialOverride& ov,
                                                  std::unordered_map<std::string, std::string>* path_cache = nullptr) {
    std::string key = canonical_key(tex_dir, path_cache) + "::" + mtl_name;
    if (ov.type || ov.albedo || ov.roughness || ov.ior || ov.emission) {
        char buf[160];
        std::snprintf(
            buf, sizeof(buf),
            "::ov:%d:%d:%.4f,%.4f,%.4f:%d:%.4f:%d:%.4f:%d:%.4f",
            ov.type ? static_cast<int>(*ov.type) : -1,
            ov.albedo ? 1 : 0,
            ov.albedo ? ov.albedo->x : 0.0f,
            ov.albedo ? ov.albedo->y : 0.0f,
            ov.albedo ? ov.albedo->z : 0.0f,
            ov.roughness ? 1 : 0, ov.roughness.value_or(0.0f),
            ov.ior ? 1 : 0, ov.ior.value_or(0.0f),
            ov.emission ? 1 : 0, ov.emission.value_or(0.0f));
        key += buf;
    }
    return key;
}

} // namespace

struct ParsedObjData {
    std::filesystem::path base_dir;
    std::unordered_map<std::string, MtlDef> mtl_defs;
    std::vector<std::string> mtl_names;
    std::vector<ParsedRawTri> tris;
};

namespace {

inline void skip_ws(const char*& p, const char* end) noexcept {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r')) ++p;
}

[[nodiscard]] inline std::string_view next_token(const char*& p, const char* end) noexcept {
    skip_ws(p, end);
    const char* s = p;
    while (p < end && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') ++p;
    return std::string_view(s, static_cast<size_t>(p - s));
}

[[nodiscard]] inline bool parse_float_tok(const char*& p, const char* end, float& out) noexcept {
    skip_ws(p, end);
    if (p >= end || *p == '\n') return false;
    char* next = nullptr;
    out = std::strtof(p, &next);
    if (next == p) return false;
    p = next;
    return true;
}

[[nodiscard]] std::shared_ptr<ParsedObjData> parse_obj_file(const std::filesystem::path& obj_path,
                                                            std::string* out_error) {
    std::ifstream in(obj_path, std::ios::binary | std::ios::ate);
    if (!in) {
        if (out_error) *out_error = "Failed to open OBJ file: " + obj_path.string();
        return nullptr;
    }

    const std::streamoff fsize_off = in.tellg();
    std::string buf;
    if (fsize_off > 0) {
        buf.resize(static_cast<size_t>(fsize_off));
        in.seekg(0, std::ios::beg);
        if (!in.read(buf.data(), fsize_off)) {
            if (out_error) *out_error = "Failed to read OBJ file: " + obj_path.string();
            return nullptr;
        }
    } else {
        std::ostringstream ss;
        ss << in.rdbuf();
        buf = ss.str();
    }
    // Null-terminate guarantee is already provided by std::string, safe for std::strtof.

    auto parsed = std::make_shared<ParsedObjData>();
    parsed->base_dir = obj_path.parent_path();

    const size_t est = buf.size() / 96u;
    std::vector<Vec3> positions;
    std::vector<Vec2> texcoords;
    std::vector<Vec3> normals;
    positions.reserve(est);
    texcoords.reserve(est / 2u);
    normals.reserve(est / 4u);
    parsed->tris.reserve(est);

    std::unordered_map<std::string, size_t> slot_map;
    auto get_slot = [&](const std::string& name) -> size_t {
        if (const auto it = slot_map.find(name); it != slot_map.end()) return it->second;
        const size_t idx = parsed->mtl_names.size();
        parsed->mtl_names.push_back(name);
        slot_map[name] = idx;
        return idx;
    };

    size_t active_slot = get_slot("");
    std::vector<FaceVert> face;
    face.reserve(8u);

    const char* p = buf.data();
    const char* const buf_end = p + buf.size();
    while (p < buf_end) {
        const char* line_end = static_cast<const char*>(std::memchr(p, '\n', static_cast<size_t>(buf_end - p)));
        if (!line_end) line_end = buf_end;

        const char* lp = p;
        skip_ws(lp, line_end);
        const char* le = line_end;
        while (le > lp && (*(le - 1) == '\r' || *(le - 1) == ' ' || *(le - 1) == '\t')) --le;

        if (lp < le && *lp != '#') {
            const char c0 = *lp;
            const char c1 = (lp + 1 < le) ? *(lp + 1) : '\0';
            if (c0 == 'v' && (c1 == ' ' || c1 == '\t')) {
                lp += 1;
                Vec3 v{};
                if (parse_float_tok(lp, le, v.x) && parse_float_tok(lp, le, v.y) && parse_float_tok(lp, le, v.z)) {
                    positions.push_back(v);
                }
            } else if (c0 == 'v' && c1 == 't' && (lp + 2 < le && (*(lp + 2) == ' ' || *(lp + 2) == '\t'))) {
                lp += 2;
                Vec2 uv{};
                if (parse_float_tok(lp, le, uv.x) && parse_float_tok(lp, le, uv.y)) {
                    texcoords.push_back(uv);
                }
            } else if (c0 == 'v' && c1 == 'n' && (lp + 2 < le && (*(lp + 2) == ' ' || *(lp + 2) == '\t'))) {
                lp += 2;
                Vec3 n{};
                if (parse_float_tok(lp, le, n.x) && parse_float_tok(lp, le, n.y) && parse_float_tok(lp, le, n.z)) {
                    normals.push_back(n);
                }
            } else if (c0 == 'f' && (c1 == ' ' || c1 == '\t')) {
                lp += 1;
                face.clear();
                while (lp < le) {
                    const std::string_view tok = next_token(lp, le);
                    if (tok.empty()) break;
                    FaceVert fv{};
                    if (parse_face_token(tok, positions.size(), texcoords.size(), normals.size(), fv)) {
                        face.push_back(fv);
                    }
                }
                if (face.size() >= 3u) {
                    for (size_t i = 1u; i + 1u < face.size(); ++i) {
                        const FaceVert& f0 = face[0];
                        const FaceVert& f1 = face[i];
                        const FaceVert& f2 = face[i + 1u];

                        ParsedRawTri tri{};
                        tri.p0 = positions[static_cast<size_t>(f0.v)];
                        tri.p1 = positions[static_cast<size_t>(f1.v)];
                        tri.p2 = positions[static_cast<size_t>(f2.v)];
                        tri.has_n0 = (f0.vn >= 0 && length_sq(normals[static_cast<size_t>(f0.vn)]) > 1e-6f);
                        tri.has_n1 = (f1.vn >= 0 && length_sq(normals[static_cast<size_t>(f1.vn)]) > 1e-6f);
                        tri.has_n2 = (f2.vn >= 0 && length_sq(normals[static_cast<size_t>(f2.vn)]) > 1e-6f);
                        if (tri.has_n0) tri.n0 = normals[static_cast<size_t>(f0.vn)];
                        if (tri.has_n1) tri.n1 = normals[static_cast<size_t>(f1.vn)];
                        if (tri.has_n2) tri.n2 = normals[static_cast<size_t>(f2.vn)];
                        tri.uv0 = (f0.vt >= 0) ? texcoords[static_cast<size_t>(f0.vt)] : Vec2{0.0f, 0.0f};
                        tri.uv1 = (f1.vt >= 0) ? texcoords[static_cast<size_t>(f1.vt)] : Vec2{0.0f, 0.0f};
                        tri.uv2 = (f2.vt >= 0) ? texcoords[static_cast<size_t>(f2.vt)] : Vec2{0.0f, 0.0f};
                        tri.mtl_slot = active_slot;
                        parsed->tris.push_back(tri);
                    }
                }
            } else {
                const std::string_view key = next_token(lp, le);
                if (key == "mtllib") {
                    const std::string mtl_name = trim(std::string_view(lp, static_cast<size_t>(le - lp)));
                    if (!mtl_name.empty()) {
                        parse_mtl_file(parsed->base_dir / mtl_name, parsed->mtl_defs);
                    }
                } else if (key == "usemtl") {
                    active_slot = get_slot(trim(std::string_view(lp, static_cast<size_t>(le - lp))));
                }
            }
        }

        p = (line_end < buf_end) ? (line_end + 1) : buf_end;
    }

    if (parsed->tris.empty()) {
        if (out_error) *out_error = "No valid triangles loaded from: " + obj_path.string();
        return nullptr;
    }
    return parsed;
}

} // namespace

void preload_objs_parallel(const std::vector<std::filesystem::path>& obj_paths,
                           ObjAssetCache& asset_cache) {
    if (obj_paths.size() < 2u) return;
    std::vector<std::string> keys;
    std::vector<std::filesystem::path> unique_paths;
    std::unordered_map<std::string, bool> queued;
    keys.reserve(obj_paths.size());
    unique_paths.reserve(obj_paths.size());
    for (const auto& p : obj_paths) {
        const std::string key = canonical_key(p, &asset_cache.path_key_cache);
        if (asset_cache.obj_cache.find(key) != asset_cache.obj_cache.end()) continue;
        if (queued.find(key) != queued.end()) continue;
        queued[key] = true;
        keys.push_back(key);
        unique_paths.push_back(p);
    }
    if (unique_paths.size() < 2u) return;

    unsigned int nthreads = std::thread::hardware_concurrency();
    if (nthreads == 0u) nthreads = 4u;
    const size_t workers = std::min<size_t>(nthreads, unique_paths.size());

    std::vector<std::shared_ptr<ParsedObjData>> results(unique_paths.size());
    std::atomic<size_t> next_idx{0u};
    auto worker = [&]() {
        while (true) {
            const size_t i = next_idx.fetch_add(1u, std::memory_order_relaxed);
            if (i >= unique_paths.size()) break;
            results[i] = parse_obj_file(unique_paths[i], nullptr);
        }
    };

    std::vector<std::thread> threads;
    threads.reserve(workers - 1u);
    for (size_t i = 1u; i < workers; ++i) threads.emplace_back(worker);
    worker();
    for (auto& th : threads) th.join();

    for (size_t i = 0u; i < keys.size(); ++i) {
        if (results[i]) {
            asset_cache.obj_cache.emplace(std::move(keys[i]), std::move(results[i]));
        }
    }
}

bool load_mtl_into_scene(Scene& scene,
                         const std::filesystem::path& mtl_path,
                         ObjAssetCache& asset_cache,
                         std::string* out_error) {
    if (!std::filesystem::exists(mtl_path)) {
        if (out_error) *out_error = "Failed to open MTL file: " + mtl_path.string();
        return false;
    }
    std::unordered_map<std::string, MtlDef> mtls;
    parse_mtl_file(mtl_path, mtls);
    const MaterialOverride no_ov{};
    const std::filesystem::path fallback_dir = mtl_path.parent_path();
    for (const auto& [name, def] : mtls) {
        const std::filesystem::path tex_dir = def.source_dir.empty() ? fallback_dir : def.source_dir;
        const std::string mkey = make_material_cache_key(tex_dir, name, no_ov, &asset_cache.path_key_cache);
        int mat_idx = -1;
        if (const auto it = asset_cache.mat_cache.find(mkey); it != asset_cache.mat_cache.end()) {
            mat_idx = it->second;
        } else {
            mat_idx = register_mtl(scene, tex_dir, def, no_ov, asset_cache.tex_cache);
            asset_cache.mat_cache[mkey] = mat_idx;
        }
        asset_cache.named_materials[name] = mat_idx;
    }
    return true;
}

bool append_obj_to_scene(Scene& scene,
                         const std::filesystem::path& obj_path,
                         const MeshTransform& xform,
                         const MaterialOverride& mat_override,
                         std::string* out_error,
                         ObjAssetCache* asset_cache) {
    ObjAssetCache local_cache;
    ObjAssetCache& cache = asset_cache ? *asset_cache : local_cache;

    const std::string obj_key = canonical_key(obj_path, &cache.path_key_cache);
    std::shared_ptr<ParsedObjData> parsed;
    if (const auto it = cache.obj_cache.find(obj_key); it != cache.obj_cache.end()) {
        parsed = it->second;
    } else {
        parsed = parse_obj_file(obj_path, out_error);
        if (!parsed) return false;
        cache.obj_cache[obj_key] = parsed;
    }

    std::vector<int> slot_to_mat(parsed->mtl_names.size(), -1);
    auto resolve_slot_mat = [&](size_t slot) -> int {
        int& cached_idx = slot_to_mat[slot];
        if (cached_idx >= 0) return cached_idx;
        const std::string& mtl_name = parsed->mtl_names[slot];
        MtlDef def{};
        if (!mtl_name.empty()) {
            if (const auto it = parsed->mtl_defs.find(mtl_name); it != parsed->mtl_defs.end()) {
                def = it->second;
            }
        }
        const std::filesystem::path tex_dir = def.source_dir.empty() ? parsed->base_dir : def.source_dir;
        const std::string mkey = make_material_cache_key(tex_dir, mtl_name, mat_override, &cache.path_key_cache);
        if (const auto it = cache.mat_cache.find(mkey); it != cache.mat_cache.end()) {
            cached_idx = it->second;
            if (!mtl_name.empty()) cache.named_materials.try_emplace(mtl_name, cached_idx);
            return cached_idx;
        }
        cached_idx = register_mtl(scene, tex_dir, def, mat_override, cache.tex_cache);
        cache.mat_cache[mkey] = cached_idx;
        if (!mtl_name.empty()) cache.named_materials[mtl_name] = cached_idx;
        return cached_idx;
    };

    const Mat3 rot = euler_xyz_deg(xform.rotate_deg);
    const size_t initial_tris = scene.triangles.size();
    scene.triangles.reserve(initial_tris + parsed->tris.size());

    for (const ParsedRawTri& rt : parsed->tris) {
        const Vec3 p0 = transform_point(rt.p0, rot, xform);
        const Vec3 p1 = transform_point(rt.p1, rot, xform);
        const Vec3 p2 = transform_point(rt.p2, rot, xform);
        const Vec3 e1 = p1 - p0;
        const Vec3 e2 = p2 - p0;
        const Vec3 face_cross = cross(e1, e2);
        const float area2 = length(face_cross);
        if (area2 < 1e-11f) continue; // skip degenerate triangle (preserves mm/cm prop details)
        const Vec3 flat_n = face_cross * (1.0f / area2);

        const Vec3 n0 = rt.has_n0 ? transform_normal(rt.n0, rot, xform) : flat_n;
        const Vec3 n1 = rt.has_n1 ? transform_normal(rt.n1, rot, xform) : flat_n;
        const Vec3 n2 = rt.has_n2 ? transform_normal(rt.n2, rot, xform) : flat_n;
        const int mat_idx = resolve_slot_mat(rt.mtl_slot);

        scene.triangles.push_back(GpuTriangle{
            .v0_u0 = Vec4(p0, rt.uv0.x),
            .e1_v0 = Vec4(e1, rt.uv0.y),
            .e2_u1 = Vec4(e2, rt.uv1.x),
            .n0_v1 = Vec4(n0, rt.uv1.y),
            .n1_u2 = Vec4(n1, rt.uv2.x),
            .n2_v2 = Vec4(n2, rt.uv2.y),
            .mat_pad = Vec4(static_cast<float>(mat_idx), 0.0f, 0.0f, 0.0f),
        });
    }

    if (scene.triangles.size() == initial_tris) {
        if (out_error) *out_error = "No valid triangles loaded from: " + obj_path.string();
        return false;
    }
    scene.dirty = true;
    return true;
}

bool append_obj_instance_to_scene(Scene& scene,
                                  const std::filesystem::path& obj_path,
                                  const MeshTransform& xform,
                                  const MaterialOverride& mat_override,
                                  std::string* out_error,
                                  ObjAssetCache* asset_cache) {
    // Non-uniform scale or X/Z rotation falls back to flattened world-space mesh.
    if (!asset_cache ||
        std::fabs(xform.rotate_deg.x) > 1e-4f ||
        std::fabs(xform.rotate_deg.z) > 1e-4f ||
        std::fabs(xform.scale.x - xform.scale.y) > 1e-4f ||
        std::fabs(xform.scale.x - xform.scale.z) > 1e-4f ||
        xform.scale.x <= 1e-5f) {
        return append_obj_to_scene(scene, obj_path, xform, mat_override, out_error, asset_cache);
    }

    ObjAssetCache& cache = *asset_cache;
    const std::string obj_key = canonical_key(obj_path, &cache.path_key_cache);
    int blas_idx = -1;
    if (const auto bit = cache.blas_cache.find(obj_key); bit != cache.blas_cache.end()) {
        blas_idx = bit->second;
    } else {
        std::shared_ptr<ParsedObjData> parsed;
        if (const auto it = cache.obj_cache.find(obj_key); it != cache.obj_cache.end()) {
            parsed = it->second;
        } else {
            parsed = parse_obj_file(obj_path, out_error);
            if (!parsed) return false;
            cache.obj_cache[obj_key] = parsed;
        }

        const MaterialOverride no_ov{};
        std::vector<int> slot_to_mat(parsed->mtl_names.size(), -1);
        auto resolve_slot_mat = [&](size_t slot) -> int {
            int& cached_idx = slot_to_mat[slot];
            if (cached_idx >= 0) return cached_idx;
            const std::string& mtl_name = parsed->mtl_names[slot];
            MtlDef def{};
            if (!mtl_name.empty()) {
                if (const auto it = parsed->mtl_defs.find(mtl_name); it != parsed->mtl_defs.end()) {
                    def = it->second;
                }
            }
            const std::filesystem::path tex_dir = def.source_dir.empty() ? parsed->base_dir : def.source_dir;
            const std::string mkey = make_material_cache_key(tex_dir, mtl_name, no_ov, &cache.path_key_cache);
            if (const auto it = cache.mat_cache.find(mkey); it != cache.mat_cache.end()) {
                cached_idx = it->second;
                if (!mtl_name.empty()) cache.named_materials.try_emplace(mtl_name, cached_idx);
                return cached_idx;
            }
            cached_idx = register_mtl(scene, tex_dir, def, no_ov, cache.tex_cache);
            cache.mat_cache[mkey] = cached_idx;
            if (!mtl_name.empty()) cache.named_materials[mtl_name] = cached_idx;
            return cached_idx;
        };

        Scene::BlasMesh bm{};
        bm.bmin = {1e30f, 1e30f, 1e30f};
        bm.bmax = {-1e30f, -1e30f, -1e30f};
        bm.triangles.reserve(parsed->tris.size());
        for (const ParsedRawTri& rt : parsed->tris) {
            const Vec3 p0 = rt.p0;
            const Vec3 p1 = rt.p1;
            const Vec3 p2 = rt.p2;
            const Vec3 e1 = p1 - p0;
            const Vec3 e2 = p2 - p0;
            const Vec3 face_cross = cross(e1, e2);
            const float area2 = length(face_cross);
            if (area2 < 1e-11f) continue;
            const Vec3 flat_n = face_cross * (1.0f / area2);
            const Vec3 n0 = rt.has_n0 ? normalize(rt.n0) : flat_n;
            const Vec3 n1 = rt.has_n1 ? normalize(rt.n1) : flat_n;
            const Vec3 n2 = rt.has_n2 ? normalize(rt.n2) : flat_n;
            const int mat_idx = resolve_slot_mat(rt.mtl_slot);
            for (const Vec3& p : {p0, p1, p2}) {
                bm.bmin.x = std::min(bm.bmin.x, p.x);
                bm.bmin.y = std::min(bm.bmin.y, p.y);
                bm.bmin.z = std::min(bm.bmin.z, p.z);
                bm.bmax.x = std::max(bm.bmax.x, p.x);
                bm.bmax.y = std::max(bm.bmax.y, p.y);
                bm.bmax.z = std::max(bm.bmax.z, p.z);
            }
            bm.triangles.push_back(GpuTriangle{
                .v0_u0 = Vec4(p0, rt.uv0.x),
                .e1_v0 = Vec4(e1, rt.uv0.y),
                .e2_u1 = Vec4(e2, rt.uv1.x),
                .n0_v1 = Vec4(n0, rt.uv1.y),
                .n1_u2 = Vec4(n1, rt.uv2.x),
                .n2_v2 = Vec4(n2, rt.uv2.y),
                .mat_pad = Vec4(static_cast<float>(mat_idx), 0.0f, 0.0f, 0.0f),
            });
        }
        if (bm.triangles.empty()) {
            if (out_error) *out_error = "No valid triangles loaded from: " + obj_path.string();
            return false;
        }
        blas_idx = static_cast<int>(scene.blas_meshes.size());
        scene.blas_meshes.push_back(std::move(bm));
        cache.blas_cache[obj_key] = blas_idx;
    }

    int mat_ov_idx = -1;
    if (mat_override.type || mat_override.albedo || mat_override.roughness ||
        mat_override.ior || mat_override.emission) {
        const std::string ov_key = make_material_cache_key({}, "__inst_ov__", mat_override, &cache.path_key_cache);
        if (const auto it = cache.mat_cache.find(ov_key); it != cache.mat_cache.end()) {
            mat_ov_idx = it->second;
        } else {
            MtlDef ov_def{};
            mat_ov_idx = register_mtl(scene, {}, ov_def, mat_override, cache.tex_cache);
            cache.mat_cache[ov_key] = mat_ov_idx;
        }
    }

    scene.pending_instances.push_back(Scene::PendingInstance{
        .blas_index = blas_idx,
        .pos = xform.translate,
        .scale = xform.scale.x,
        .rot_y_deg = xform.rotate_deg.y,
        .mat_override = mat_ov_idx,
    });
    scene.dirty = true;
    return true;
}

bool append_obj_to_scene(Scene& scene,
                         const std::filesystem::path& obj_path,
                         const MeshTransform& xform,
                         const MaterialOverride& mat_override,
                         std::string* out_error,
                         std::unordered_map<std::string, int>* shared_tex_cache) {
    if (!shared_tex_cache) {
        return append_obj_to_scene(scene, obj_path, xform, mat_override, out_error, static_cast<ObjAssetCache*>(nullptr));
    }
    ObjAssetCache cache;
    cache.tex_cache = *shared_tex_cache;
    const bool ok = append_obj_to_scene(scene, obj_path, xform, mat_override, out_error, &cache);
    *shared_tex_cache = std::move(cache.tex_cache);
    return ok;
}

} // namespace rt
