#include "io/obj_parse.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <unordered_map>
#include <utility>

namespace rt {
namespace {

[[nodiscard]] std::string trim_sv(std::string_view sv) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1u);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1u);
    }
    return std::string(sv);
}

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
            if (val > 200000000) return std::nullopt;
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

inline void skip_ws(const char*& p, const char* end) noexcept {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r')) ++p;
}

[[nodiscard]] inline std::string_view next_token(const char*& p, const char* end) noexcept {
    skip_ws(p, end);
    const char* s = p;
    while (p < end && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') ++p;
    return std::string_view(s, static_cast<size_t>(p - s));
}

// Bounds-safe float parser for arbitrary non-null-terminated string_views.
[[nodiscard]] inline bool parse_float_tok(const char*& p, const char* end, float& out) noexcept {
    const std::string_view tok = next_token(p, end);
    if (tok.empty() || tok.size() >= 64u) return false;
    char buf[64];
    std::memcpy(buf, tok.data(), tok.size());
    buf[tok.size()] = '\0';
    char* next = nullptr;
    out = std::strtof(buf, &next);
    return next != buf;
}

} // namespace

ParsedObjText parse_obj_text(std::string_view text) {
    ParsedObjText parsed{};
    const size_t est = text.size() / 96u;
    std::vector<Vec3> positions;
    std::vector<Vec2> texcoords;
    std::vector<Vec3> normals;
    positions.reserve(est);
    texcoords.reserve(est / 2u);
    normals.reserve(est / 4u);
    parsed.tris.reserve(est);

    std::unordered_map<std::string, size_t> slot_map;
    auto get_slot = [&](const std::string& name) -> size_t {
        if (const auto it = slot_map.find(name); it != slot_map.end()) return it->second;
        const size_t idx = parsed.mtl_names.size();
        parsed.mtl_names.push_back(name);
        slot_map[name] = idx;
        return idx;
    };

    size_t active_slot = get_slot("");
    std::vector<FaceVert> face;
    face.reserve(8u);

    Vec3 bmin{1e30f, 1e30f, 1e30f};
    Vec3 bmax{-1e30f, -1e30f, -1e30f};

    const char* p = text.data();
    const char* const buf_end = p + text.size();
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
                    bmin = {std::min(bmin.x, v.x), std::min(bmin.y, v.y), std::min(bmin.z, v.z)};
                    bmax = {std::max(bmax.x, v.x), std::max(bmax.y, v.y), std::max(bmax.z, v.z)};
                    parsed.has_bounds = true;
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
                        parsed.tris.push_back(tri);
                    }
                }
            } else {
                const std::string_view key = next_token(lp, le);
                if (key == "mtllib") {
                    std::string mtl_name = trim_sv(std::string_view(lp, static_cast<size_t>(le - lp)));
                    if (!mtl_name.empty()) {
                        parsed.mtl_libs.push_back(std::move(mtl_name));
                    }
                } else if (key == "usemtl") {
                    active_slot = get_slot(trim_sv(std::string_view(lp, static_cast<size_t>(le - lp))));
                }
            }
        }

        p = (line_end < buf_end) ? (line_end + 1) : buf_end;
    }

    if (parsed.has_bounds) {
        parsed.bmin = bmin;
        parsed.bmax = bmax;
    }
    return parsed;
}

} // namespace rt
