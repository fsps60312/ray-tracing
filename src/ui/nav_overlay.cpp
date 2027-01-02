#include "ui/nav_overlay.h"
#include "io/deflate.h"
#include "io/ground_gen.h"
#include "io/proc_mesh.h"
#ifndef __wasm__
#include "ui/font8x8.h"
#endif
#if !defined(RT_NAV_NO_UI) && !defined(__wasm__)
#include "ui/ui.h"
#endif
#if !defined(__wasm__) && defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifndef __wasm__
#include <fstream>
#include <iterator>
#endif
#include <unordered_map>

namespace rt {
namespace {

constexpr double kPiD = 3.14159265358979323846;
constexpr double kTwdA = 6378137.0;
constexpr double kTwdF = 1.0 / 298.257222101;
constexpr double kTwdE2 = 2.0 * kTwdF - kTwdF * kTwdF;
constexpr double kTwdEp2 = kTwdE2 / (1.0 - kTwdE2);
constexpr double kTwdK0 = 0.9999;
constexpr double kTwdLon0 = 121.0 * kPiD / 180.0;
constexpr double kTwdFe = 250000.0;
constexpr double kOriginLat = 25.0478;
constexpr double kOriginLon = 121.5170;
constexpr double kMetersPerUnit = 100.0;

double meridional_arc(double phi) noexcept {
    const double e2 = kTwdE2;
    const double e4 = e2 * e2;
    const double e6 = e4 * e2;
    return kTwdA * (
        (1.0 - e2 / 4.0 - 3.0 * e4 / 64.0 - 5.0 * e6 / 256.0) * phi
        - (3.0 * e2 / 8.0 + 3.0 * e4 / 32.0 + 45.0 * e6 / 1024.0) * std::sin(2.0 * phi)
        + (15.0 * e4 / 256.0 + 45.0 * e6 / 1024.0) * std::sin(4.0 * phi)
        - (35.0 * e6 / 3072.0) * std::sin(6.0 * phi));
}

void wgs84_to_twd97(double lat_deg, double lon_deg, double& out_e, double& out_n) noexcept {
    const double phi = lat_deg * kPiD / 180.0;
    const double lam = lon_deg * kPiD / 180.0;
    const double sp = std::sin(phi);
    const double cp = std::cos(phi);
    const double tp = std::tan(phi);
    const double n = kTwdA / std::sqrt(1.0 - kTwdE2 * sp * sp);
    const double t = tp * tp;
    const double c = kTwdEp2 * cp * cp;
    const double a = (lam - kTwdLon0) * cp;
    const double a2 = a * a;
    const double a3 = a2 * a;
    const double a4 = a2 * a2;
    const double a5 = a4 * a;
    const double a6 = a4 * a2;
    const double m = meridional_arc(phi);
    out_e = kTwdFe + kTwdK0 * n * (
        a + (1.0 - t + c) * a3 / 6.0
        + (5.0 - 18.0 * t + t * t + 72.0 * c - 58.0 * kTwdEp2) * a5 / 120.0);
    out_n = kTwdK0 * (
        m + n * tp * (
            a2 / 2.0
            + (5.0 - t + 9.0 * c + 4.0 * c * c) * a4 / 24.0
            + (61.0 - 58.0 * t + t * t + 600.0 * c - 330.0 * kTwdEp2) * a6 / 720.0));
}

void get_taipei_origin_en(double& out_e, double& out_n) noexcept {
    static double origin_e = 0.0;
    static double origin_n = 0.0;
    static bool origin_ready = false;
    if (!origin_ready) {
        wgs84_to_twd97(kOriginLat, kOriginLon, origin_e, origin_n);
        origin_ready = true;
    }
    out_e = origin_e;
    out_n = origin_n;
}

void wgs84_to_world_xz(double lat_deg, double lon_deg, float& out_x, float& out_z) noexcept {
    double oe = 0.0, on = 0.0, e = 0.0, n = 0.0;
    get_taipei_origin_en(oe, on);
    wgs84_to_twd97(lat_deg, lon_deg, e, n);
    out_x = static_cast<float>((e - oe) / kMetersPerUnit);
    out_z = static_cast<float>(-(n - on) / kMetersPerUnit);
}

void skip_ws(std::string_view s, size_t& pos) noexcept {
    while (pos < s.size()) {
        const char ch = s[pos];
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') ++pos;
        else break;
    }
}

int hex_val(char ch) noexcept {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

bool parse_hex4(std::string_view s, size_t pos, uint32_t& out) noexcept {
    if (pos + 4u > s.size()) return false;
    uint32_t v = 0u;
    for (size_t i = 0u; i < 4u; ++i) {
        const int h = hex_val(s[pos + i]);
        if (h < 0) return false;
        v = (v << 4u) | static_cast<uint32_t>(h);
    }
    out = v;
    return true;
}

void append_utf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6u)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

bool parse_json_string(std::string_view s, size_t& pos, std::string& out, bool& all_ascii) {
    skip_ws(s, pos);
    if (pos >= s.size() || s[pos] != '"') return false;
    ++pos;
    out.clear();
    all_ascii = true;
    while (pos < s.size()) {
        const unsigned char ch = static_cast<unsigned char>(s[pos++]);
        if (ch == '"') return true;
        if (ch == '\\') {
            if (pos >= s.size()) return false;
            const char esc = s[pos++];
            switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t cp = 0u;
                    if (!parse_hex4(s, pos, cp)) return false;
                    pos += 4u;
                    if (cp >= 0xD800u && cp <= 0xDBFFu &&
                        pos + 6u <= s.size() && s[pos] == '\\' && s[pos + 1u] == 'u') {
                        uint32_t low = 0u;
                        if (parse_hex4(s, pos + 2u, low) && low >= 0xDC00u && low <= 0xDFFFu) {
                            pos += 6u;
                            cp = 0x10000u + (((cp - 0xD800u) << 10u) | (low - 0xDC00u));
                        }
                    }
                    if (cp >= 0x80u || cp < 0x20u) all_ascii = false;
                    append_utf8(out, cp);
                    break;
                }
                default: out.push_back(esc); break;
            }
        } else {
            if (ch >= 128u || ch < 32u) all_ascii = false;
            out.push_back(static_cast<char>(ch));
        }
    }
    return false;
}

bool parse_int(std::string_view s, size_t& pos, int64_t& out) noexcept {
    skip_ws(s, pos);
    if (pos >= s.size()) return false;
    bool neg = false;
    if (s[pos] == '-') { neg = true; ++pos; }
    if (pos >= s.size() || s[pos] < '0' || s[pos] > '9') return false;
    int64_t val = 0;
    while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') {
        val = val * 10 + static_cast<int64_t>(s[pos++] - '0');
    }
    out = neg ? -val : val;
    return true;
}

bool is_all_ascii_sv(std::string_view s) noexcept {
    for (char ch : s) {
        const auto c = static_cast<unsigned char>(ch);
        if (c >= 0x80u || c < 0x20u) return false;
    }
    return true;
}

bool is_word_char(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

void replace_word_token(std::string& s, std::string_view from, std::string_view to) {
    size_t pos = 0u;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        const bool ok_left = (pos == 0u) || !is_word_char(s[pos - 1u]);
        const size_t end = pos + from.size();
        const bool ok_right = (end >= s.size()) || !is_word_char(s[end]);
        if (ok_left && ok_right) {
            s.replace(pos, from.size(), to);
            pos += to.size();
        } else {
            pos += 1u;
        }
    }
}

#if !defined(RT_NAV_NO_UI) && !defined(__wasm__)
std::string truncate_ascii(std::string_view s, size_t max_len) {
    if (s.size() <= max_len) return std::string(s);
    if (max_len <= 3u) return std::string(s.substr(0u, max_len));
    std::string out(s.substr(0u, max_len - 3u));
    out += "...";
    return out;
}
#endif

} // namespace

std::string normalize_ascii_punctuation(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0u; i < s.size();) {
        const unsigned char b = static_cast<unsigned char>(s[i]);
        if (b == 0xE2u && i + 2u < s.size() &&
            static_cast<unsigned char>(s[i + 1u]) == 0x80u) {
            const unsigned char b2 = static_cast<unsigned char>(s[i + 2u]);
            if (b2 == 0x98u || b2 == 0x99u) { out.push_back('\''); i += 3u; continue; }
            if (b2 == 0x93u || b2 == 0x94u) { out.push_back('-'); i += 3u; continue; }
        }
        if (b >= 0x20u && b < 0x80u) {
            out.push_back(static_cast<char>(b));
        }
        ++i;
    }
    return out;
}

std::string abbreviate_taipei_road_en(std::string_view en) {
    std::string out = normalize_ascii_punctuation(en);
    replace_word_token(out, "Section", "Sec.");
    replace_word_token(out, "Boulevard", "Blvd.");
    replace_word_token(out, "Avenue", "Ave.");
    replace_word_token(out, "Road", "Rd.");
    replace_word_token(out, "Street", "St.");
    replace_word_token(out, "North", "N.");
    replace_word_token(out, "South", "S.");
    replace_word_token(out, "East", "E.");
    replace_word_token(out, "West", "W.");
    replace_word_token(out, "Lane", "Ln.");
    replace_word_token(out, "Alley", "Aly.");
    return out;
}

std::string pick_ascii_road_label(const RoadName& rn) {
    if (is_all_ascii_sv(rn.primary) && !rn.primary.empty()) {
        return rn.primary;
    }
    if (!rn.secondary.empty()) {
        return normalize_ascii_punctuation(rn.secondary);
    }
    return normalize_ascii_punctuation(rn.primary);
}

float NavDemGrid::sample_y(float x, float z) const noexcept {
    if (nx < 2 || nz < 2 || x1 <= x0 || z1 <= z0 ||
        heights_m.size() < static_cast<size_t>(nx) * static_cast<size_t>(nz)) {
        return 0.05f;
    }
    const float fx = clampf((x - x0) / (x1 - x0), 0.0f, 1.0f) * static_cast<float>(nx - 1);
    const float fz = clampf((z - z0) / (z1 - z0), 0.0f, 1.0f) * static_cast<float>(nz - 1);
    const int i0 = std::clamp(static_cast<int>(std::floor(fx)), 0, nx - 2);
    const int j0 = std::clamp(static_cast<int>(std::floor(fz)), 0, nz - 2);
    const float tx = fx - static_cast<float>(i0);
    const float tz = fz - static_cast<float>(j0);
    const size_t w = static_cast<size_t>(nx);
    const float h00 = heights_m[static_cast<size_t>(j0) * w + static_cast<size_t>(i0)];
    const float h10 = heights_m[static_cast<size_t>(j0) * w + static_cast<size_t>(i0 + 1)];
    const float h01 = heights_m[static_cast<size_t>(j0 + 1) * w + static_cast<size_t>(i0)];
    const float h11 = heights_m[static_cast<size_t>(j0 + 1) * w + static_cast<size_t>(i0 + 1)];
    return ((h00 * (1.0f - tx) + h10 * tx) * (1.0f - tz) + (h01 * (1.0f - tx) + h11 * tx) * tz) * 0.01f;
}

float NavGroundSampler::sample_y(float x, float z) const noexcept {
    if (rtg != nullptr) {
        const auto& d = *rtg;
        if (d.hdr.dem_nx >= 2u && d.hdr.dem_nz >= 2u && d.hdr.x1 > d.hdr.x0 && d.hdr.z1 > d.hdr.z0) {
            const int dnx = static_cast<int>(d.hdr.dem_nx);
            const int dnz = static_cast<int>(d.hdr.dem_nz);
            const float fx = clampf((x - d.hdr.x0) / (d.hdr.x1 - d.hdr.x0), 0.0f, 1.0f) * static_cast<float>(dnx - 1);
            const float fz = clampf((z - d.hdr.z0) / (d.hdr.z1 - d.hdr.z0), 0.0f, 1.0f) * static_cast<float>(dnz - 1);
            const int i0 = std::clamp(static_cast<int>(std::floor(fx)), 0, dnx - 2);
            const int j0 = std::clamp(static_cast<int>(std::floor(fz)), 0, dnz - 2);
            const float tx = fx - static_cast<float>(i0);
            const float tz = fz - static_cast<float>(j0);
            const float h00 = static_cast<float>(d.dem_dm[static_cast<size_t>(j0 * dnx + i0)]) * 0.001f;
            const float h10 = static_cast<float>(d.dem_dm[static_cast<size_t>(j0 * dnx + i0 + 1)]) * 0.001f;
            const float h01 = static_cast<float>(d.dem_dm[static_cast<size_t>((j0 + 1) * dnx + i0)]) * 0.001f;
            const float h11 = static_cast<float>(d.dem_dm[static_cast<size_t>((j0 + 1) * dnx + i0 + 1)]) * 0.001f;
            return (h00 * (1.0f - tx) + h10 * tx) * (1.0f - tz) + (h01 * (1.0f - tx) + h11 * tx) * tz;
        }
    }
    if (grid != nullptr) {
        return grid->sample_y(x, z);
    }
    return 0.05f;
}

GeoLatLon world_xz_to_wgs84(float x, float z) noexcept {
    double origin_e = 0.0;
    double origin_n = 0.0;
    get_taipei_origin_en(origin_e, origin_n);
    const double easting = origin_e + static_cast<double>(x) * kMetersPerUnit;
    const double northing = origin_n - static_cast<double>(z) * kMetersPerUnit;
    const double dx = easting - kTwdFe;
    const double m = northing / kTwdK0;
    const double s1 = std::sqrt(1.0 - kTwdE2);
    const double e1 = (1.0 - s1) / (1.0 + s1);
    const double e2 = kTwdE2;
    const double e4 = e2 * e2;
    const double e6 = e4 * e2;
    const double mu = m / (kTwdA * (1.0 - e2 / 4.0 - 3.0 * e4 / 64.0 - 5.0 * e6 / 256.0));
    const double e1_2 = e1 * e1;
    const double e1_3 = e1_2 * e1;
    const double e1_4 = e1_2 * e1_2;
    const double phi1 = mu
        + (1.5 * e1 - (27.0 / 32.0) * e1_3) * std::sin(2.0 * mu)
        + ((21.0 / 16.0) * e1_2 - (55.0 / 32.0) * e1_4) * std::sin(4.0 * mu)
        + ((151.0 / 96.0) * e1_3) * std::sin(6.0 * mu)
        + ((1097.0 / 512.0) * e1_4) * std::sin(8.0 * mu);
    const double sp = std::sin(phi1);
    const double cp = std::cos(phi1);
    const double tp = std::tan(phi1);
    const double denom = 1.0 - e2 * sp * sp;
    const double n1 = kTwdA / std::sqrt(denom);
    const double r1 = kTwdA * (1.0 - e2) / std::pow(denom, 1.5);
    const double t1 = tp * tp;
    const double c1 = kTwdEp2 * cp * cp;
    const double d = dx / (n1 * kTwdK0);
    const double d2 = d * d;
    const double d3 = d2 * d;
    const double d4 = d2 * d2;
    const double d5 = d4 * d;
    const double d6 = d4 * d2;
    const double lat = phi1 - (n1 * tp / r1) * (
        d2 / 2.0
        - (5.0 + 3.0 * t1 + 10.0 * c1 - 4.0 * c1 * c1 - 9.0 * kTwdEp2) * d4 / 24.0
        + (61.0 + 90.0 * t1 + 298.0 * c1 + 45.0 * t1 * t1 - 252.0 * kTwdEp2 - 3.0 * c1 * c1) * d6 / 720.0);
    const double lon = kTwdLon0 + (
        d - (1.0 + 2.0 * t1 + c1) * d3 / 6.0
        + (5.0 - 2.0 * c1 + 28.0 * t1 - 3.0 * c1 * c1 + 8.0 * kTwdEp2 + 24.0 * t1 * t1) * d5 / 120.0) / cp;
    return GeoLatLon{lat * 180.0 / kPiD, lon * 180.0 / kPiD};
}

int compute_cardinal_index(float heading_deg) noexcept {
    float h = std::fmod(heading_deg + 360.0f, 360.0f);
    if (h < 0.0f) h += 360.0f;
    return static_cast<int>(std::lround(h / 45.0f)) % 8;
}

CameraHeading compute_camera_heading(const OrbitCamera& cam) noexcept {
    static constexpr std::array<const char*, 8> kCardinals = {{
        "N", "NE", "E", "SE", "S", "SW", "W", "NW"
    }};
    const Vec3 fwd = cam.forward();
    float hdg = std::fmod(std::atan2(fwd.x, -fwd.z) * 180.0f / static_cast<float>(kPiD) + 360.0f, 360.0f);
    if (hdg >= 360.0f) hdg -= 360.0f;
    const int idx = compute_cardinal_index(hdg);
    const float pitch = std::asin(clampf(fwd.y, -1.0f, 1.0f)) * 180.0f / static_cast<float>(kPiD);
    return CameraHeading{hdg, pitch, idx, kCardinals[static_cast<size_t>(idx)]};
}

void RoadLabelIndex::clear() {
    names_.clear();
    anchors_.clear();
    major_indices_.clear();
    grid_.clear();
    lines_by_name_.clear();
    line_count_ = 0u;
}

void RoadLabelIndex::add_anchor_internal(uint32_t name_idx, uint8_t hw_class,
                                         float x, float z, float tx, float tz) {
    const float ln = std::hypot(tx, tz);
    if (ln > 1e-4f) {
        tx /= ln;
        tz /= ln;
    } else {
        tx = 1.0f;
        tz = 0.0f;
    }
    const uint32_t idx = static_cast<uint32_t>(anchors_.size());
    anchors_.push_back(Anchor{name_idx, hw_class, x, z, tx, tz});
    const int cx = static_cast<int>(std::floor(x / kCellSize));
    const int cz = static_cast<int>(std::floor(z / kCellSize));
    grid_[cell_key(cx, cz)].push_back(idx);
    if (hw_class >= 3u) major_indices_.push_back(idx);
}

bool RoadLabelIndex::load_from_json(std::string_view text, bool ascii_only) {
    clear();
    if (text.size() < 20u) return false;

    int64_t version = 1;
    const size_t ver_key = text.find("\"version\"");
    if (ver_key != std::string_view::npos) {
        size_t vpos = text.find(':', ver_key);
        if (vpos != std::string_view::npos) {
            ++vpos;
            int64_t parsed_v = 1;
            if (parse_int(text, vpos, parsed_v)) version = parsed_v;
        }
    }
    const bool has_tangents = (version >= 2);

    const size_t names_key = text.find("\"names\"");
    if (names_key == std::string_view::npos) return false;
    size_t pos = text.find('[', names_key);
    if (pos == std::string_view::npos) return false;
    ++pos;

    std::vector<int32_t> raw_to_mapped;
    raw_to_mapped.reserve(6000u);
    std::string tok;
    while (pos < text.size()) {
        skip_ws(text, pos);
        if (pos >= text.size()) return false;
        if (text[pos] == ']') { ++pos; break; }
        if (text[pos] == ',') { ++pos; continue; }
        if (text[pos] != '[') return false;
        ++pos;

        std::string first_tok;
        std::string second_tok;
        std::string chosen_ascii;
        while (pos < text.size()) {
            skip_ws(text, pos);
            if (pos >= text.size()) return false;
            if (text[pos] == ']') { ++pos; break; }
            if (text[pos] == ',') { ++pos; continue; }
            bool is_ascii = false;
            if (!parse_json_string(text, pos, tok, is_ascii)) return false;
            if (ascii_only) {
                if (is_ascii && !tok.empty()) chosen_ascii = tok;
            } else if (!tok.empty()) {
                if (first_tok.empty()) first_tok = tok;
                else if (second_tok.empty() && tok != first_tok) second_tok = tok;
            }
        }

        if (ascii_only) {
            if (!chosen_ascii.empty()) {
                raw_to_mapped.push_back(static_cast<int32_t>(names_.size()));
                names_.push_back(RoadName{std::move(chosen_ascii), {}});
            } else {
                raw_to_mapped.push_back(-1);
            }
        } else {
            raw_to_mapped.push_back(static_cast<int32_t>(names_.size()));
            names_.push_back(RoadName{std::move(first_tok), std::move(second_tok)});
        }
    }

    const size_t anc_key = text.find("\"anchors\"", pos);
    if (anc_key == std::string_view::npos) return false;
    pos = text.find('[', anc_key);
    if (pos == std::string_view::npos) return false;
    ++pos;

    anchors_.reserve(35000u);
    while (pos < text.size()) {
        skip_ws(text, pos);
        if (pos >= text.size()) break;
        if (text[pos] == ']') { ++pos; break; }
        if (text[pos] == ',') { ++pos; continue; }
        int64_t nid = 0, hw = 0, x100 = 0, z100 = 0, tx100 = 100, tz100 = 0;
        if (!parse_int(text, pos, nid)) return false;
        skip_ws(text, pos); if (pos < text.size() && text[pos] == ',') ++pos;
        if (!parse_int(text, pos, hw)) return false;
        skip_ws(text, pos); if (pos < text.size() && text[pos] == ',') ++pos;
        if (!parse_int(text, pos, x100)) return false;
        skip_ws(text, pos); if (pos < text.size() && text[pos] == ',') ++pos;
        if (!parse_int(text, pos, z100)) return false;
        if (has_tangents) {
            skip_ws(text, pos); if (pos < text.size() && text[pos] == ',') ++pos;
            if (!parse_int(text, pos, tx100)) return false;
            skip_ws(text, pos); if (pos < text.size() && text[pos] == ',') ++pos;
            if (!parse_int(text, pos, tz100)) return false;
        }
        if (nid < 0 || static_cast<size_t>(nid) >= raw_to_mapped.size()) continue;
        const int32_t mapped = raw_to_mapped[static_cast<size_t>(nid)];
        if (mapped < 0) continue;

        const float x = static_cast<float>(x100) * 0.01f;
        const float z = static_cast<float>(z100) * 0.01f;
        const float tx = static_cast<float>(tx100) * 0.01f;
        const float tz = static_cast<float>(tz100) * 0.01f;
        const uint8_t hwc = static_cast<uint8_t>(std::clamp<int64_t>(hw, 0, 15));
        add_anchor_internal(static_cast<uint32_t>(mapped), hwc, x, z, tx, tz);
    }

    lines_by_name_.resize(names_.size());
    const size_t lines_key = text.find("\"lines\"", pos);
    if (lines_key != std::string_view::npos) {
        size_t lpos = text.find('[', lines_key);
        if (lpos != std::string_view::npos) {
            ++lpos;
            while (lpos < text.size()) {
                skip_ws(text, lpos);
                if (lpos >= text.size() || text[lpos] == ']') break;
                if (text[lpos] == ',') { ++lpos; continue; }
                int64_t nid = 0, npts = 0;
                if (!parse_int(text, lpos, nid)) break;
                skip_ws(text, lpos); if (lpos < text.size() && text[lpos] == ',') ++lpos;
                if (!parse_int(text, lpos, npts)) break;
                if (npts < 2 || npts > 65536) break;

                int32_t mapped = -1;
                if (nid >= 0 && static_cast<size_t>(nid) < raw_to_mapped.size()) {
                    mapped = raw_to_mapped[static_cast<size_t>(nid)];
                }
                Polyline poly;
                if (mapped >= 0) poly.xz.reserve(static_cast<size_t>(npts) * 2u);
                bool ok = true;
                for (int64_t k = 0; k < npts; ++k) {
                    int64_t px = 0, pz = 0;
                    skip_ws(text, lpos); if (lpos < text.size() && text[lpos] == ',') ++lpos;
                    if (!parse_int(text, lpos, px)) { ok = false; break; }
                    skip_ws(text, lpos); if (lpos < text.size() && text[lpos] == ',') ++lpos;
                    if (!parse_int(text, lpos, pz)) { ok = false; break; }
                    if (mapped >= 0) {
                        poly.xz.push_back(static_cast<float>(px) * 0.01f);
                        poly.xz.push_back(static_cast<float>(pz) * 0.01f);
                    }
                }
                if (!ok) break;
                if (mapped >= 0 && poly.xz.size() >= 4u) {
                    lines_by_name_[static_cast<size_t>(mapped)].push_back(std::move(poly));
                    ++line_count_;
                }
            }
        }
    }

    return !anchors_.empty();
}

void RoadLabelIndex::load_fallback_taipei(bool ascii_only) {
    struct FallbackRoad {
        const char* zh;
        const char* en;
        uint8_t hw;
        double lat;
        double lon;
        float tx;
        float tz;
    };
    static constexpr std::array<FallbackRoad, 19> kFallback = {{
        {"忠孝西路", "Zhongxiao W Rd", 4u, 25.0462, 121.5170, 1.0f, 0.0f},
        {"忠孝東路", "Zhongxiao E Rd", 4u, 25.0415, 121.5450, 1.0f, 0.0f},
        {"信義路", "Xinyi Rd", 4u, 25.0332, 121.5435, 1.0f, 0.0f},
        {"信義路五段", "Xinyi Rd Sec 5", 4u, 25.0329, 121.5648, 1.0f, 0.0f},
        {"仁愛路", "Ren'ai Rd", 4u, 25.0378, 121.5400, 1.0f, 0.0f},
        {"南京東路", "Nanjing E Rd", 4u, 25.0520, 121.5435, 1.0f, 0.0f},
        {"民權東路", "Minquan E Rd", 4u, 25.0622, 121.5435, 1.0f, 0.0f},
        {"復興南路", "Fuxing S Rd", 4u, 25.0365, 121.5438, 0.0f, 1.0f},
        {"復興北路", "Fuxing N Rd", 4u, 25.0565, 121.5438, 0.0f, 1.0f},
        {"敦化南路", "Dunhua S Rd", 4u, 25.0330, 121.5492, 0.0f, 1.0f},
        {"敦化北路", "Dunhua N Rd", 4u, 25.0565, 121.5492, 0.0f, 1.0f},
        {"中山北路", "Zhongshan N Rd", 4u, 25.0560, 121.5228, 0.0f, 1.0f},
        {"基隆路", "Keelung Rd", 4u, 25.0345, 121.5605, 0.25f, 0.97f},
        {"市民大道", "Civic Blvd", 5u, 25.0472, 121.5350, 1.0f, 0.0f},
        {"建國高架", "Jianguo Expy", 5u, 25.0430, 121.5370, 0.0f, 1.0f},
        {"新生高架", "Xinsheng Expy", 5u, 25.0520, 121.5276, 0.0f, 1.0f},
        {"大直橋", "Dazhi Bridge", 5u, 25.0762, 121.5442, 0.0f, 1.0f},
        {"台北橋", "Taipei Bridge", 5u, 25.0634, 121.5056, 1.0f, 0.0f},
        {"忠孝橋", "Zhongxiao Bridge", 5u, 25.0501, 121.5009, 1.0f, 0.0f},
    }};

    clear();
    names_.reserve(kFallback.size());
    anchors_.reserve(kFallback.size());
    lines_by_name_.resize(kFallback.size());
    for (size_t i = 0u; i < kFallback.size(); ++i) {
        const auto& r = kFallback[i];
        float x = 0.0f, z = 0.0f;
        wgs84_to_world_xz(r.lat, r.lon, x, z);
        if (ascii_only) {
            names_.push_back(RoadName{r.en, {}});
        } else {
            names_.push_back(RoadName{r.zh, r.en});
        }
        const float ln = std::hypot(r.tx, r.tz);
        const float ux = ln > 1e-4f ? (r.tx / ln) : 1.0f;
        const float uz = ln > 1e-4f ? (r.tz / ln) : 0.0f;
        add_anchor_internal(static_cast<uint32_t>(i), r.hw, x, z, ux, uz);
        Polyline poly;
        poly.xz = {x - ux * 3.0f, z - uz * 3.0f, x + ux * 3.0f, z + uz * 3.0f};
        lines_by_name_[i].push_back(std::move(poly));
        ++line_count_;
    }
}

#ifndef __wasm__
bool RoadLabelIndex::load_from_file(const std::string& path, bool ascii_only) {
    clear();
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;
    const std::string text((std::istreambuf_iterator<char>(ifs)),
                           std::istreambuf_iterator<char>());
    return load_from_json(text, ascii_only);
}

bool RoadLabelIndex::load_default_taipei(bool ascii_only) {
    static constexpr std::array<const char*, 4> kCandidates = {{
        "assets/taipei/road_labels.json",
        "../assets/taipei/road_labels.json",
        "taipei/road_labels.json",
        "build/taipei/road_labels.json",
    }};
    for (const char* p : kCandidates) {
        if (load_from_file(p, ascii_only)) return true;
    }
    return false;
}
#endif

NearestRoadResult RoadLabelIndex::find_nearest(float ex, float ez) const {
    NearestRoadResult res{};
    if (anchors_.empty()) return res;
    const int cx = static_cast<int>(std::floor(ex / kCellSize));
    const int cz = static_cast<int>(std::floor(ez / kCellSize));
    int best_i = -1;
    int cross_i = -1;
    float best_d2 = 1e30f;
    float cross_d2 = 1e30f;

    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const auto it = grid_.find(cell_key(cx + dx, cz + dz));
            if (it == grid_.end()) continue;
            for (const uint32_t idx : it->second) {
                const auto& a = anchors_[idx];
                const float dxw = a.x - ex;
                const float dzw = a.z - ez;
                const float d2 = dxw * dxw + dzw * dzw;
                if (d2 < best_d2) {
                    if (best_i >= 0 && anchors_[static_cast<size_t>(best_i)].name_idx != a.name_idx) {
                        cross_i = best_i;
                        cross_d2 = best_d2;
                    }
                    best_i = static_cast<int>(idx);
                    best_d2 = d2;
                } else if (best_i >= 0 &&
                           anchors_[static_cast<size_t>(best_i)].name_idx != a.name_idx &&
                           d2 < cross_d2) {
                    cross_i = static_cast<int>(idx);
                    cross_d2 = d2;
                }
            }
        }
    }
    if (best_i < 0) return res;
    const uint32_t pnid = anchors_[static_cast<size_t>(best_i)].name_idx;
    res.found = true;
    res.primary_name_idx = pnid;
    res.primary = names_[pnid].primary;
    res.primary_en = names_[pnid].secondary;
    res.primary_dist_m = std::sqrt(best_d2) * 100.0f;
    if (cross_i >= 0) {
        const float cd = std::sqrt(cross_d2) * 100.0f;
        if (cd <= 130.0f) {
            const uint32_t cnid = anchors_[static_cast<size_t>(cross_i)].name_idx;
            res.has_cross = true;
            res.cross_name_idx = cnid;
            res.cross = names_[cnid].primary;
            res.cross_dist_m = cd;
        }
    }
    return res;
}

uint32_t RoadLabelIndex::pick_road_at_world_xz(float wx, float wz, float hit_t) const {
    if (anchors_.empty()) return UINT32_MAX;
    const int cx = static_cast<int>(std::floor(wx / kCellSize));
    const int cz = static_cast<int>(std::floor(wz / kCellSize));
    struct Cand { uint32_t nid; uint8_t hw; };
    std::vector<Cand> cands;
    cands.reserve(32u);
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const auto it = grid_.find(cell_key(cx + dx, cz + dz));
            if (it == grid_.end()) continue;
            for (const uint32_t idx : it->second) {
                const auto& a = anchors_[idx];
                bool found = false;
                for (auto& c : cands) {
                    if (c.nid == a.name_idx) {
                        if (a.hw_class > c.hw) c.hw = a.hw_class;
                        found = true;
                        break;
                    }
                }
                if (!found) cands.push_back(Cand{a.name_idx, a.hw_class});
            }
        }
    }

    auto seg_d2 = [](float px, float pz, float ax, float az, float bx, float bz) noexcept -> float {
        const float abx = bx - ax, abz = bz - az;
        const float ab2 = abx * abx + abz * abz;
        float t = 0.0f;
        if (ab2 > 1e-10f) {
            t = clampf(((px - ax) * abx + (pz - az) * abz) / ab2, 0.0f, 1.0f);
        }
        const float dx = px - (ax + abx * t);
        const float dz = pz - (az + abz * t);
        return dx * dx + dz * dz;
    };
    auto road_half_w = [](uint8_t hw) noexcept -> float {
        if (hw >= 5u) return 0.15f;
        if (hw == 4u) return 0.135f;
        if (hw == 3u) return 0.105f;
        if (hw == 2u) return 0.080f;
        return 0.055f;
    };

    const float dist_tol = 0.02f + std::min(0.25f, hit_t * 0.008f);
    float best_d = 1e30f;
    uint32_t best_nid = UINT32_MAX;
    for (const auto& c : cands) {
        const auto& polys = lines_for_name(c.nid);
        if (polys.empty()) continue;
        float min_d2 = 1e30f;
        for (const auto& poly : polys) {
            const size_t npts = poly.xz.size() / 2u;
            for (size_t k = 0u; k + 1u < npts; ++k) {
                const float d2 = seg_d2(wx, wz,
                                        poly.xz[k * 2u], poly.xz[k * 2u + 1u],
                                        poly.xz[(k + 1u) * 2u], poly.xz[(k + 1u) * 2u + 1u]);
                if (d2 < min_d2) min_d2 = d2;
            }
        }
        const float max_r = road_half_w(c.hw) + dist_tol;
        if (min_d2 <= max_r * max_r) {
            const float d = std::sqrt(min_d2);
            if (d < best_d) { best_d = d; best_nid = c.nid; }
        }
    }
    if (best_nid == UINT32_MAX) {
        for (int dz = -1; dz <= 1; ++dz) {
            for (int dx = -1; dx <= 1; ++dx) {
                const auto it = grid_.find(cell_key(cx + dx, cz + dz));
                if (it == grid_.end()) continue;
                for (const uint32_t idx : it->second) {
                    const auto& a = anchors_[idx];
                    const float max_r = road_half_w(a.hw_class) + dist_tol;
                    const float d2 = (a.x - wx) * (a.x - wx) + (a.z - wz) * (a.z - wz);
                    if (d2 <= max_r * max_r) {
                        const float d = std::sqrt(d2);
                        if (d < best_d) { best_d = d; best_nid = a.name_idx; }
                    }
                }
            }
        }
    }
    return best_nid;
}

uint32_t RoadLabelIndex::find_road_for_sign(float wx, float wz,
                                            float dir_x, float dir_z,
                                            bool want_parallel) const {
    if (anchors_.empty()) return UINT32_MAX;
    const float dl = std::hypot(dir_x, dir_z);
    const float ux = (dl > 1e-4f) ? (dir_x / dl) : 1.0f;
    const float uz = (dl > 1e-4f) ? (dir_z / dl) : 0.0f;
    const int cx = static_cast<int>(std::floor(wx / kCellSize));
    const int cz = static_cast<int>(std::floor(wz / kCellSize));
    uint32_t best_nid = UINT32_MAX;
    float best_score = 1e30f;
    constexpr float kMaxDist = 0.65f; // 65 m
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const auto it = grid_.find(cell_key(cx + dx, cz + dz));
            if (it == grid_.end()) continue;
            for (const uint32_t idx : it->second) {
                const auto& a = anchors_[idx];
                const float d = std::hypot(a.x - wx, a.z - wz);
                if (d > kMaxDist) continue;
                const float align = std::fabs(a.tx * ux + a.tz * uz);
                const bool orient_ok = want_parallel ? (align >= 0.65f) : (align <= 0.50f);
                const float score = d + (orient_ok ? 0.0f : 0.45f) - static_cast<float>(a.hw_class) * 0.015f;
                if (score < best_score) {
                    best_score = score;
                    best_nid = a.name_idx;
                }
            }
        }
    }
    return best_nid;
}

bool ensure_street_sign_atlas(Scene& scene) {
    if (scene.sign_atlas_y0 >= 0) return true;
    if (scene.sign_cantilever_blas_idx < 0 && scene.sign_pole_blas_idx < 0) return false;
    if (scene.atlas_width < kSignSlotW || scene.atlas_height <= 0) return false;

    const int cols = scene.atlas_width / kSignSlotW;
    if (cols <= 0) return false;
    const int rows = (kSignSlotCount + cols - 1) / cols;
    const int band_h = rows * kSignSlotH;
    const int old_h = scene.atlas_height;
    const int new_h = old_h + band_h;
    const float v_scale = static_cast<float>(old_h) / static_cast<float>(new_h);

    // Rescale existing atlas vertical UVs so existing textures remain pixel-exact.
    for (auto& m : scene.materials) {
        m.tex_rect.y *= v_scale;
        m.tex_rect.w *= v_scale;
        m.emissive_rect.y *= v_scale;
        m.emissive_rect.w *= v_scale;
    }

    // Append Taipei emerald-green (#006B46) backing strip at bottom of atlas.
    const size_t old_bytes = static_cast<size_t>(scene.atlas_width) * static_cast<size_t>(old_h) * 4u;
    const size_t add_px = static_cast<size_t>(scene.atlas_width) * static_cast<size_t>(band_h);
    if (scene.atlas_rgba.size() < old_bytes) {
        scene.atlas_rgba.resize(old_bytes, 255u);
    }
    scene.atlas_rgba.resize(old_bytes + add_px * 4u);
    for (size_t i = 0u; i < add_px; ++i) {
        const size_t o = old_bytes + i * 4u;
        scene.atlas_rgba[o + 0u] = 0u;
        scene.atlas_rgba[o + 1u] = 107u;
        scene.atlas_rgba[o + 2u] = 70u;
        scene.atlas_rgba[o + 3u] = 255u;
    }
    scene.atlas_height = new_h;
    scene.sign_atlas_y0 = old_h;
    scene.atlas_dirty = true;

    const float inv_w = 1.0f / static_cast<float>(scene.atlas_width);
    const float inv_h = 1.0f / static_cast<float>(new_h);
    scene.sign_mat_base = static_cast<int>(scene.materials.size());
    scene.materials.reserve(scene.materials.size() + static_cast<size_t>(kSignSlotCount) * 2u);
    // 0..63: cantilever LED backlit double-sided lightbox; 64..127: street-light pole reflective sign.
    for (int pass = 0; pass < 2; ++pass) {
        const bool is_cant = (pass == 0);
        const float rough = is_cant ? 0.22f : 0.18f;
        const float ior = is_cant ? 1.48f : 1.50f;
        const float emis = is_cant ? 0.72f : 0.16f;
        for (int s = 0; s < kSignSlotCount; ++s) {
            const int col = s % cols;
            const int row = s / cols;
            const float u0 = (static_cast<float>(col * kSignSlotW) + 1.0f) * inv_w;
            const float v0 = (static_cast<float>(scene.sign_atlas_y0 + row * kSignSlotH) + 1.0f) * inv_h;
            const float uw = static_cast<float>(kSignSlotW - 2) * inv_w;
            const float vh = static_cast<float>(kSignSlotH - 2) * inv_h;
            const Vec4 rect{u0, v0, uw, vh};
            scene.materials.push_back(GpuMaterial{
                .albedo_type = {1.0f, 1.0f, 1.0f, static_cast<float>(MaterialType::Coat)},
                .params = {rough, ior, emis, 3.0f},
                .tex_rect = rect,
                .emissive_rect = rect,
            });
        }
    }
    scene.materials_dirty = true;
    return true;
}

size_t assign_street_sign_instances(std::span<GpuInstance> instances,
                                    int cantilever_root,
                                    int pole_root,
                                    int sign_mat_base,
                                    const RoadLabelIndex& roads,
                                    StreetSignCache& cache,
                                    std::vector<SignSlotJob>& out_dirty_slots) {
    out_dirty_slots.clear();
    if (sign_mat_base < 0 || (cantilever_root < 0 && pole_root < 0) || !roads.loaded()) return 0u;
    ++cache.tick;

    // Slot 0 is always reserved as fallback ("臺北市 / Taipei City").
    if (!cache.slots[0].valid) {
        cache.slots[0] = StreetSignCache::Slot{UINT32_MAX, true, cache.tick, true};
        out_dirty_slots.push_back(SignSlotJob{0, UINT32_MAX, true});
    } else {
        cache.slots[0].last_used = cache.tick;
    }

    auto acquire_slot = [&](uint32_t nid, bool is_cantilever) -> int {
        if (nid == UINT32_MAX) return 0;
        int empty_i = -1;
        int lru_i = 1;
        uint64_t lru_t = UINT64_MAX;
        for (int i = 1; i < kSignSlotCount; ++i) {
            auto& sl = cache.slots[static_cast<size_t>(i)];
            if (sl.valid && sl.name_idx == nid && sl.is_cantilever == is_cantilever) {
                sl.last_used = cache.tick;
                return i;
            }
            if (!sl.valid && empty_i < 0) empty_i = i;
            if (sl.valid && sl.last_used < lru_t) {
                lru_t = sl.last_used;
                lru_i = i;
            }
        }
        const int chosen = (empty_i >= 0) ? empty_i : lru_i;
        cache.slots[static_cast<size_t>(chosen)] = StreetSignCache::Slot{nid, is_cantilever, cache.tick, true};
        out_dirty_slots.push_back(SignSlotJob{chosen, nid, is_cantilever});
        return chosen;
    };

    size_t assigned = 0u;
    for (auto& inst : instances) {
        const int root = static_cast<int>(inst.rot_blas.z + 0.5f);
        const bool is_cant = (cantilever_root >= 0 && root == cantilever_root);
        const bool is_pole = (!is_cant && pole_root >= 0 && root == pole_root);
        if (!is_cant && !is_pole) continue;

        const float cy = inst.rot_blas.x;
        const float sy = inst.rot_blas.y;
        const float off_z = is_cant ? 0.032f : 0.0062f;
        const float wx = inst.pos_scale.x - off_z * sy;
        const float wz = inst.pos_scale.z - off_z * cy;
        const uint32_t nid = roads.find_road_for_sign(wx, wz, -sy, -cy, is_cant);
        const int slot = acquire_slot(nid, is_cant);
        inst.rot_blas.w = static_cast<float>(sign_mat_base + (is_cant ? slot : (kSignSlotCount + slot)));
        ++assigned;
    }
    return assigned;
}

#ifndef __wasm__
namespace {

void fill_sign_base_rgba(uint8_t* dst, int w, int h, bool is_cantilever) noexcept {
    // Emerald green (#006B46) with crisp rounded white inner border
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            uint8_t r = 0u, g = 107u, b = 70u;
            const int dx = std::min(x, w - 1 - x);
            const int dy = std::min(y, h - 1 - y);
            const bool in_border_x = (dx >= 3 && dx <= 5);
            const bool in_border_y = (dy >= 3 && dy <= 5);
            const bool inside_box = (dx >= 3 && dy >= 3);
            if (inside_box && (in_border_x || in_border_y)) {
                r = 246u; g = 248u; b = 247u;
            }
            const size_t o = (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4u;
            dst[o + 0u] = r; dst[o + 1u] = g; dst[o + 2u] = b; dst[o + 3u] = 255u;
        }
    }
    if (is_cantilever) {
        // Subtle left & right white chevron direction arrows
        const int cy = h / 2;
        for (int dy = -10; dy <= 10; ++dy) {
            const int y = cy + dy;
            if (y < 7 || y >= h - 7) continue;
            const int len = 10 - std::abs(dy);
            for (int k = 0; k < len; ++k) {
                const int lx = 19 - k;
                const int rx = w - 20 + k;
                if (lx >= 7) {
                    const size_t o = (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(lx)) * 4u;
                    dst[o + 0u] = 240u; dst[o + 1u] = 247u; dst[o + 2u] = 244u;
                }
                if (rx < w - 7) {
                    const size_t o = (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(rx)) * 4u;
                    dst[o + 0u] = 240u; dst[o + 1u] = 247u; dst[o + 2u] = 244u;
                }
            }
        }
    }
}

#ifdef _WIN32
std::wstring utf8_to_wide(std::string_view s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

void draw_sign_tile_gdi(uint8_t* dst, const std::string& zh_utf8, const std::string& en_ascii, bool is_cantilever) {
    constexpr int W = kSignSlotW;
    constexpr int H = kSignSlotH;
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = W;
    bmi.bmiHeader.biHeight = -H; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HDC hdc = CreateCompatibleDC(nullptr);
    void* bits = nullptr;
    HBITMAP bmp = hdc ? CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (!hdc || !bmp || !bits) {
        if (bmp) DeleteObject(bmp);
        if (hdc) DeleteDC(hdc);
        fill_sign_base_rgba(dst, W, H, is_cantilever);
        return;
    }
    HGDIOBJ old_bmp = SelectObject(hdc, bmp);

    // Emerald green background (#006B46)
    RECT rc{0, 0, W, H};
    HBRUSH bg_br = CreateSolidBrush(RGB(0, 107, 70));
    FillRect(hdc, &rc, bg_br);
    DeleteObject(bg_br);

    // Rounded white inner border
    HPEN bpen = CreatePen(PS_SOLID, 3, RGB(246, 248, 247));
    HGDIOBJ old_pen = SelectObject(hdc, bpen);
    HGDIOBJ old_br = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    RoundRect(hdc, 4, 4, W - 4, H - 4, 8, 8);
    SelectObject(hdc, old_br);
    SelectObject(hdc, old_pen);
    DeleteObject(bpen);

    if (is_cantilever) {
        HBRUSH arr_br = CreateSolidBrush(RGB(240, 247, 244));
        HPEN arr_pen = CreatePen(PS_NULL, 0, RGB(240, 247, 244));
        old_br = SelectObject(hdc, arr_br);
        old_pen = SelectObject(hdc, arr_pen);
        const POINT left_tri[3] = {{10, 32}, {21, 22}, {21, 42}};
        const POINT right_tri[3] = {{W - 10, 32}, {W - 21, 22}, {W - 21, 42}};
        Polygon(hdc, left_tri, 3);
        Polygon(hdc, right_tri, 3);
        SelectObject(hdc, old_br);
        SelectObject(hdc, old_pen);
        DeleteObject(arr_br);
        DeleteObject(arr_pen);
    }

    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, RGB(255, 255, 255));
    const int max_tw = is_cantilever ? (W - 54) : (W - 24);

    const std::wstring zh_w = utf8_to_wide(zh_utf8);
    const std::wstring en_w = utf8_to_wide(en_ascii);

    auto draw_fitted_line = [&](const std::wstring& text, const wchar_t* face, int weight,
                                int start_h, int min_h, int center_y) {
        if (text.empty()) return;
        HFONT fnt = nullptr;
        SIZE sz{};
        for (int fh = start_h; fh >= min_h; fh -= 2) {
            fnt = CreateFontW(-fh, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                              DEFAULT_PITCH | FF_SWISS, face);
            if (!fnt) continue;
            HGDIOBJ of = SelectObject(hdc, fnt);
            GetTextExtentPoint32W(hdc, text.c_str(), static_cast<int>(text.size()), &sz);
            if (sz.cx <= max_tw || fh <= min_h) {
                const int tx = (W - sz.cx) / 2;
                const int ty = center_y - sz.cy / 2;
                TextOutW(hdc, tx, ty, text.c_str(), static_cast<int>(text.size()));
                SelectObject(hdc, of);
                DeleteObject(fnt);
                return;
            }
            SelectObject(hdc, of);
            DeleteObject(fnt);
        }
    };

    if (!zh_w.empty() && !en_w.empty()) {
        draw_fitted_line(zh_w, L"Microsoft JhengHei", FW_BOLD, 28, 16, 23);
        draw_fitted_line(en_w, L"Segoe UI", FW_SEMIBOLD, 15, 10, 47);
    } else if (!zh_w.empty()) {
        draw_fitted_line(zh_w, L"Microsoft JhengHei", FW_BOLD, 30, 16, 32);
    } else {
        draw_fitted_line(en_w, L"Segoe UI", FW_BOLD, 20, 11, 32);
    }

    const auto* src = static_cast<const uint8_t*>(bits);
    for (int i = 0; i < W * H; ++i) {
        dst[i * 4 + 0] = src[i * 4 + 2]; // R <- B
        dst[i * 4 + 1] = src[i * 4 + 1]; // G
        dst[i * 4 + 2] = src[i * 4 + 0]; // B <- R
        dst[i * 4 + 3] = 255u;
    }
    SelectObject(hdc, old_bmp);
    DeleteObject(bmp);
    DeleteDC(hdc);
}
#else
void draw_text_8x8_centered(uint8_t* dst, int w, int h, std::string_view text, int cy, int max_w, int max_px) noexcept {
    if (text.empty()) return;
    const int n = static_cast<int>(text.size());
    int scale = std::max(1, max_px / 8);
    while (scale > 1 && n * 8 * scale > max_w) --scale;
    const int cw = 8 * scale;
    const int total_w = n * cw;
    const int x0 = (w - total_w) / 2;
    const int y0 = cy - (8 * scale) / 2;
    for (int i = 0; i < n; ++i) {
        const int idx = static_cast<int>(text[static_cast<size_t>(i)]) - 32;
        if (idx <= 0 || idx >= static_cast<int>(kFont8x8.size())) continue;
        for (int gy = 0; gy < 8; ++gy) {
            const uint8_t row = kFont8x8[static_cast<size_t>(idx)][static_cast<size_t>(gy)];
            for (int gx = 0; gx < 8; ++gx) {
                if (((row >> (7 - gx)) & 1u) == 0u) continue;
                for (int sy = 0; sy < scale; ++sy) {
                    const int py = y0 + gy * scale + sy;
                    if (py < 6 || py >= h - 6) continue;
                    for (int sx = 0; sx < scale; ++sx) {
                        const int px = x0 + i * cw + gx * scale + sx;
                        if (px < 6 || px >= w - 6) continue;
                        const size_t o = (static_cast<size_t>(py) * static_cast<size_t>(w) + static_cast<size_t>(px)) * 4u;
                        dst[o + 0u] = 255u; dst[o + 1u] = 255u; dst[o + 2u] = 255u; dst[o + 3u] = 255u;
                    }
                }
            }
        }
    }
}
#endif

} // namespace

void rasterize_street_sign_slots(Scene& scene,
                                 const RoadLabelIndex& roads,
                                 const std::vector<SignSlotJob>& jobs) {
    if (jobs.empty() || scene.sign_atlas_y0 < 0 || scene.atlas_width < kSignSlotW) return;
    const int cols = scene.atlas_width / kSignSlotW;
    if (cols <= 0) return;
    const auto& names = roads.names();
    std::array<uint8_t, static_cast<size_t>(kSignSlotW) * static_cast<size_t>(kSignSlotH) * 4u> tile{};

    for (const auto& j : jobs) {
        if (j.slot < 0 || j.slot >= kSignSlotCount) continue;
        std::string zh = "臺北市";
        std::string en = "Taipei City";
        if (j.name_idx != UINT32_MAX && j.name_idx < names.size()) {
            const auto& rn = names[j.name_idx];
            zh = is_all_ascii_sv(rn.primary) ? std::string{} : rn.primary;
            en = abbreviate_taipei_road_en(pick_ascii_road_label(rn));
        }
#ifdef _WIN32
        draw_sign_tile_gdi(tile.data(), zh, en, j.is_cantilever);
#else
        fill_sign_base_rgba(tile.data(), kSignSlotW, kSignSlotH, j.is_cantilever);
        const int max_w = j.is_cantilever ? (kSignSlotW - 56) : (kSignSlotW - 22);
        const std::string line = en.empty() ? std::string("Taipei City") : en;
        draw_text_8x8_centered(tile.data(), kSignSlotW, kSignSlotH, line, kSignSlotH / 2, max_w, 16);
#endif
        const int col = j.slot % cols;
        const int row = j.slot / cols;
        const int dst_x = col * kSignSlotW;
        const int dst_y = scene.sign_atlas_y0 + row * kSignSlotH;
        for (int y = 0; y < kSignSlotH; ++y) {
            const size_t srow = static_cast<size_t>(y) * static_cast<size_t>(kSignSlotW) * 4u;
            const size_t drow = (static_cast<size_t>(dst_y + y) * static_cast<size_t>(scene.atlas_width) +
                                 static_cast<size_t>(dst_x)) * 4u;
            std::copy_n(tile.data() + srow, static_cast<size_t>(kSignSlotW) * 4u, scene.atlas_rgba.data() + drow);
        }
    }
    scene.atlas_dirty = true;
}

bool update_scene_street_signs(Scene& scene,
                               const RoadLabelIndex& roads,
                               StreetSignCache& cache) {
    if (!roads.loaded()) return false;
    if (scene.sign_cantilever_blas_idx < 0 && scene.sign_pole_blas_idx < 0) return false;
    if (!ensure_street_sign_atlas(scene)) return false;
    std::vector<SignSlotJob> dirty;
    const size_t n = assign_street_sign_instances(
        scene.instances,
        scene.sign_cantilever_blas_root,
        scene.sign_pole_blas_root,
        scene.sign_mat_base,
        roads,
        cache,
        dirty);
    if (!dirty.empty()) {
        rasterize_street_sign_slots(scene, roads, dirty);
    }
    return n > 0u;
}
#endif

void RoadLabelIndex::query_tile_road_highlight(uint32_t name_idx,
                                               float wx0, float wz0, float wx1, float wz1,
                                               int tex_res,
                                               std::vector<ScreenSegment>& out,
                                               float& out_half_width_px) const {
    out.clear();
    out_half_width_px = 4.0f;
    if (name_idx >= lines_by_name_.size() || tex_res < 32 || wx1 <= wx0 || wz1 <= wz0) return;
    const auto& polys = lines_by_name_[name_idx];
    if (polys.empty()) return;

    const float span_x = wx1 - wx0;
    const float span_z = wz1 - wz0;
    const float m_per_px = (span_x * 100.0f) / static_cast<float>(tex_res);

    // Estimate road half-width in meters from its highest hw_class anchor
    uint8_t max_hw = 1u;
    for (const auto& a : anchors_) {
        if (a.name_idx == name_idx && a.hw_class > max_hw) max_hw = a.hw_class;
    }
    const float half_m = (max_hw >= 4u) ? 11.0f : ((max_hw >= 2u) ? 7.5f : 4.5f);
    out_half_width_px = std::max(2.5f, half_m / m_per_px);

    const float inv_sx = static_cast<float>(tex_res) / span_x;
    const float inv_sz = static_cast<float>(tex_res) / span_z;
    constexpr float kPad = 0.5f;
    for (const auto& poly : polys) {
        const size_t npts = poly.xz.size() / 2u;
        for (size_t k = 0u; k + 1u < npts; ++k) {
            const float ax = poly.xz[k * 2u], az = poly.xz[k * 2u + 1u];
            const float bx = poly.xz[(k + 1u) * 2u], bz = poly.xz[(k + 1u) * 2u + 1u];
            if (std::max(ax, bx) < wx0 - kPad || std::min(ax, bx) > wx1 + kPad ||
                std::max(az, bz) < wz0 - kPad || std::min(az, bz) > wz1 + kPad) continue;
            out.push_back(ScreenSegment{
                (ax - wx0) * inv_sx, (az - wz0) * inv_sz,
                (bx - wx0) * inv_sx, (bz - wz0) * inv_sz,
            });
        }
    }
}

#if !defined(RT_NAV_NO_UI) && !defined(__wasm__)
static void draw_compass_dial(UiContext& ui, float cx, float cy, float radius, float heading_deg) {
    constexpr int kSegs = 20;
    // Filled dial disc
    for (int i = 0; i < kSegs; ++i) {
        const float a0 = (static_cast<float>(i) / static_cast<float>(kSegs)) * kTwoPi;
        const float a1 = (static_cast<float>(i + 1) / static_cast<float>(kSegs)) * kTwoPi;
        ui_draw_tri(ui, cx, cy,
                    cx + std::cos(a0) * radius, cy + std::sin(a0) * radius,
                    cx + std::cos(a1) * radius, cy + std::sin(a1) * radius,
                    0.07f, 0.10f, 0.16f, 0.90f);
    }
    // Outer ring
    for (int i = 0; i < kSegs; ++i) {
        const float a0 = (static_cast<float>(i) / static_cast<float>(kSegs)) * kTwoPi;
        const float a1 = (static_cast<float>(i + 1) / static_cast<float>(kSegs)) * kTwoPi;
        ui_draw_line(ui,
                     cx + std::cos(a0) * radius, cy + std::sin(a0) * radius,
                     cx + std::cos(a1) * radius, cy + std::sin(a1) * radius,
                     1.4f, 0.58f, 0.68f, 0.80f, 0.78f);
    }
    // E / S / W cardinal ticks
    ui_draw_line(ui, cx + radius - 4.0f, cy, cx + radius - 1.0f, cy, 1.5f, 0.65f, 0.73f, 0.84f, 0.85f);
    ui_draw_line(ui, cx - radius + 1.0f, cy, cx - radius + 4.0f, cy, 1.5f, 0.65f, 0.73f, 0.84f, 0.85f);
    ui_draw_line(ui, cx, cy + radius - 4.0f, cx, cy + radius - 1.0f, 1.5f, 0.65f, 0.73f, 0.84f, 0.85f);
    // Crisp N marker at top
    ui_draw_text(ui, "N", cx - 3.6f, cy - radius + 3.0f, 0.90f, 0.97f, 0.44f, 0.44f, 1.0f);

    // Rotating needle (0 deg = North / straight up)
    const float rad = heading_deg * static_cast<float>(kPiD) / 180.0f;
    const float fx = std::sin(rad);
    const float fy = -std::cos(rad);
    const float rx = std::cos(rad);
    const float ry = std::sin(rad);
    const float tip_len = radius - 8.5f;
    const float tail_len = radius - 10.0f;
    const float half_w = 3.8f;

    // Red North arrow
    ui_draw_tri(ui,
                cx + fx * tip_len, cy + fy * tip_len,
                cx + rx * half_w, cy + ry * half_w,
                cx - rx * half_w, cy - ry * half_w,
                0.97f, 0.44f, 0.44f, 1.0f);
    // Light slate South tail
    ui_draw_tri(ui,
                cx - fx * tail_len, cy - fy * tail_len,
                cx - rx * half_w, cy - ry * half_w,
                cx + rx * half_w, cy + ry * half_w,
                0.80f, 0.84f, 0.89f, 0.92f);
    // Center pivot
    ui_draw_rect(ui, cx - 1.8f, cy - 1.8f, 3.6f, 3.6f, 0.97f, 0.98f, 1.0f, 1.0f);
}
#endif

namespace {

[[nodiscard]] inline uint32_t read_u32_le(const uint8_t* p) noexcept {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

[[nodiscard]] inline float read_f32_le(const uint8_t* p) noexcept {
    float v = 0.0f;
    std::memcpy(&v, p, sizeof(float));
    return v;
}

[[nodiscard]] inline char lower_ascii_ch(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

[[nodiscard]] bool icontains(std::string_view hay, std::string_view needle) noexcept {
    if (needle.empty()) return true;
    if (needle.size() > hay.size()) return false;
    for (size_t i = 0u; i + needle.size() <= hay.size(); ++i) {
        bool match = true;
        for (size_t j = 0u; j < needle.size(); ++j) {
            if (lower_ascii_ch(hay[i + j]) != lower_ascii_ch(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

} // namespace

void PlaceIndex::clear() {
    entries_.clear();
    pool_.clear();
    grid_.clear();
}

std::string_view PlaceIndex::pool_str(uint32_t off) const noexcept {
    if (off == 0u || off >= pool_.size()) return {};
    const char* s = reinterpret_cast<const char*>(pool_.data() + off);
    const size_t max_n = pool_.size() - off;
    const void* nul = std::memchr(s, 0, max_n);
    const size_t len = nul ? static_cast<size_t>(static_cast<const char*>(nul) - s) : max_n;
    return std::string_view(s, len);
}

std::string_view PlaceIndex::addr_of(uint32_t id) const noexcept {
    return (id < entries_.size()) ? pool_str(entries_[id].addr_off) : std::string_view{};
}

std::string_view PlaceIndex::store_of(uint32_t id) const noexcept {
    return (id < entries_.size()) ? pool_str(entries_[id].store_off) : std::string_view{};
}

std::string_view PlaceIndex::ascii_of(uint32_t id) const noexcept {
    return (id < entries_.size()) ? pool_str(entries_[id].ascii_off) : std::string_view{};
}

bool PlaceIndex::center_of(uint32_t id, float& out_x, float& out_z, float& out_radius) const noexcept {
    if (id >= entries_.size()) return false;
    const auto& e = entries_[id];
    out_x = 0.5f * (e.x0 + e.x1);
    out_z = 0.5f * (e.z0 + e.z1);
    out_radius = std::max(0.08f, 0.5f * std::hypot(e.x1 - e.x0, e.z1 - e.z0));
    return true;
}

bool PlaceIndex::load_from_rtpl(std::span<const uint8_t> bytes) {
    clear();
    if (bytes.size() < 16u) return false;
    if (bytes[0] != 'R' || bytes[1] != 'T' || bytes[2] != 'P' || bytes[3] != 'L') return false;
    const uint32_t version = read_u32_le(bytes.data() + 4u);
    const uint32_t count = read_u32_le(bytes.data() + 8u);
    const uint32_t flags = read_u32_le(bytes.data() + 12u);
    if (version != 1u || count == 0u || count > 2000000u) return false;

    std::vector<uint8_t> raw_buf;
    std::span<const uint8_t> payload = bytes.subspan(16u);
    if ((flags & 1u) != 0u) {
        if (!inflate_zlib(payload, raw_buf, static_cast<size_t>(count) * 28u + 65536u)) return false;
        payload = raw_buf;
    }

    const size_t rec_bytes = static_cast<size_t>(count) * 28u;
    if (payload.size() < rec_bytes + 4u) return false;
    const uint32_t pool_size = read_u32_le(payload.data() + rec_bytes);
    if (pool_size == 0u || payload.size() < rec_bytes + 4u + static_cast<size_t>(pool_size)) return false;

    entries_.reserve(count);
    for (uint32_t i = 0u; i < count; ++i) {
        const uint8_t* p = payload.data() + static_cast<size_t>(i) * 28u;
        PlaceEntry e{};
        e.x0 = read_f32_le(p + 0u);
        e.z0 = read_f32_le(p + 4u);
        e.x1 = read_f32_le(p + 8u);
        e.z1 = read_f32_le(p + 12u);
        e.addr_off = read_u32_le(p + 16u);
        e.store_off = read_u32_le(p + 20u);
        e.ascii_off = read_u32_le(p + 24u);
        if (e.addr_off >= pool_size) e.addr_off = 0u;
        if (e.store_off >= pool_size) e.store_off = 0u;
        if (e.ascii_off >= pool_size) e.ascii_off = 0u;
        entries_.push_back(e);
    }
    pool_.assign(payload.data() + rec_bytes + 4u,
                 payload.data() + rec_bytes + 4u + static_cast<size_t>(pool_size));
    pool_.back() = 0u;

    grid_.reserve(count / 2u + 16u);
    for (uint32_t i = 0u; i < count; ++i) {
        const auto& e = entries_[i];
        const int gx0 = static_cast<int>(std::floor(e.x0 / kCellSize));
        const int gx1 = static_cast<int>(std::floor(e.x1 / kCellSize));
        const int gz0 = static_cast<int>(std::floor(e.z0 / kCellSize));
        const int gz1 = static_cast<int>(std::floor(e.z1 / kCellSize));
        // Guard against oversized campus polygons flooding grid
        if ((gx1 - gx0) > 12 || (gz1 - gz0) > 12) {
            const float cx = 0.5f * (e.x0 + e.x1);
            const float cz = 0.5f * (e.z0 + e.z1);
            grid_[cell_key(static_cast<int>(std::floor(cx / kCellSize)),
                           static_cast<int>(std::floor(cz / kCellSize)))].push_back(i);
            continue;
        }
        for (int gz = gz0; gz <= gz1; ++gz) {
            for (int gx = gx0; gx <= gx1; ++gx) {
                grid_[cell_key(gx, gz)].push_back(i);
            }
        }
    }
    return true;
}

#ifndef __wasm__
bool PlaceIndex::load_from_file(const std::string& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;
    std::vector<uint8_t> buf((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    return load_from_rtpl(buf);
}

bool PlaceIndex::load_default_taipei() {
    static constexpr std::array<const char*, 4> kPaths = {{
        "assets/taipei/taipei_places.bin",
        "../assets/taipei/taipei_places.bin",
        "build/taipei/taipei_places.bin",
        "../../assets/taipei/taipei_places.bin",
    }};
    for (const char* p : kPaths) {
        if (load_from_file(p)) return true;
    }
    return false;
}
#endif

uint32_t PlaceIndex::pick_at_world_xz(float wx, float wz, float max_dist_w) const {
    if (entries_.empty()) return UINT32_MAX;
    const int gx = static_cast<int>(std::floor(wx / kCellSize));
    const int gz = static_cast<int>(std::floor(wz / kCellSize));
    const float max_d2 = max_dist_w * max_dist_w;
    uint32_t best_in_id = UINT32_MAX;
    float best_in_score = 1e30f;
    uint32_t best_out_id = UINT32_MAX;
    float best_out_d2 = max_d2 + 1e-6f;
    for (int dz = -1; dz <= 1; ++dz) {
        for (int dx = -1; dx <= 1; ++dx) {
            const auto it = grid_.find(cell_key(gx + dx, gz + dz));
            if (it == grid_.end()) continue;
            for (const uint32_t id : it->second) {
                const auto& e = entries_[id];
                const float clx = std::clamp(wx, e.x0, e.x1);
                const float clz = std::clamp(wz, e.z0, e.z1);
                const float ex = wx - clx;
                const float ez = wz - clz;
                const float d2 = ex * ex + ez * ez;
                if (d2 == 0.0f) {
                    const float area = std::max(0.0f, e.x1 - e.x0) * std::max(0.0f, e.z1 - e.z0);
                    const float cx = 0.5f * (e.x0 + e.x1);
                    const float cz = 0.5f * (e.z0 + e.z1);
                    const float cd2 = (wx - cx) * (wx - cx) + (wz - cz) * (wz - cz);
                    const float bonus = (e.store_off != 0u) ? 1e-5f : 0.0f;
                    const float score = area * 0.5f + cd2 - bonus;
                    if (score < best_in_score - 1e-7f ||
                        (std::fabs(score - best_in_score) <= 1e-7f && id < best_in_id)) {
                        best_in_score = score;
                        best_in_id = id;
                    }
                } else if (d2 <= max_d2) {
                    if (d2 < best_out_d2 - 1e-7f ||
                        (std::fabs(d2 - best_out_d2) <= 1e-7f && id < best_out_id)) {
                        best_out_d2 = d2;
                        best_out_id = id;
                    }
                }
            }
        }
    }
    return (best_in_id != UINT32_MAX) ? best_in_id : best_out_id;
}

size_t PlaceIndex::search(std::string_view query, std::vector<uint32_t>& out_ids, size_t max_results) const {
    out_ids.clear();
    if (query.empty() || entries_.empty() || max_results == 0u) return 0u;
    // Trim ASCII whitespace
    while (!query.empty() && (query.front() == ' ' || query.front() == '\t')) query.remove_prefix(1u);
    while (!query.empty() && (query.back() == ' ' || query.back() == '\t')) query.remove_suffix(1u);
    if (query.empty()) return 0u;

    for (uint32_t i = 0u; i < static_cast<uint32_t>(entries_.size()); ++i) {
        const auto& e = entries_[i];
        const bool hit = (e.store_off != 0u && icontains(pool_str(e.store_off), query)) ||
                         (e.addr_off != 0u && icontains(pool_str(e.addr_off), query)) ||
                         (e.ascii_off != 0u && icontains(pool_str(e.ascii_off), query));
        if (hit) {
            out_ids.push_back(i);
            if (out_ids.size() >= max_results) break;
        }
    }
    return out_ids.size();
}

static bool write_proc_building_obb(const ProcBuildingDesc& b, float out8[8]) noexcept {
    const Vec2& p0 = b.obb_xz[0];
    const Vec2& p1 = b.obb_xz[1];
    const Vec2& p3 = b.obb_xz[3];
    const float e0x = p1.x - p0.x, e0z = p1.y - p0.y;
    const float e1x = p3.x - p0.x, e1z = p3.y - p0.y;
    const float len0 = std::hypot(e0x, e0z);
    const float len1 = std::hypot(e1x, e1z);
    if (len0 <= 1e-4f || len1 <= 1e-4f) return false;
    out8[0] = 0.25f * (b.obb_xz[0].x + b.obb_xz[1].x + b.obb_xz[2].x + b.obb_xz[3].x);
    out8[1] = 0.25f * (b.obb_xz[0].y + b.obb_xz[1].y + b.obb_xz[2].y + b.obb_xz[3].y);
    out8[2] = std::max(0.03f, 0.5f * len0);
    out8[3] = std::max(0.03f, 0.5f * len1);
    out8[4] = e0x / len0;
    out8[5] = e0z / len0;
    out8[6] = b.y_base;
    out8[7] = b.y_top;
    return true;
}

static bool write_place_aabb_obb(const PlaceEntry& pe, float out8[8]) noexcept {
    out8[0] = 0.5f * (pe.x0 + pe.x1);
    out8[1] = 0.5f * (pe.z0 + pe.z1);
    out8[2] = std::max(0.04f, 0.5f * (pe.x1 - pe.x0));
    out8[3] = std::max(0.04f, 0.5f * (pe.z1 - pe.z0));
    out8[4] = 1.0f;
    out8[5] = 0.0f;
    out8[6] = 0.0f;
    out8[7] = 0.0f;
    return true;
}

bool get_blueprint_building_obb(const Scene* scene,
                                uint32_t obj_id,
                                float out8[8]) noexcept {
    if (!out8 || scene == nullptr || scene->blueprint == nullptr || obj_id == 0u) return false;
    const size_t bi = static_cast<size_t>(obj_id - 1u);
    if (bi >= scene->blueprint->buildings.size()) return false;
    return write_proc_building_obb(scene->blueprint->buildings[bi], out8);
}

HoverPickResult resolve_hover_pick(bool hit,
                                   bool is_ground,
                                   bool is_inst,
                                   uint32_t obj_id,
                                   float hit_x,
                                   float hit_z,
                                   float hit_t,
                                   const float* opt_obb8,
                                   const RoadLabelIndex* roads,
                                   const PlaceIndex* places) noexcept {
    HoverPickResult res{};
    if (!hit) return res;
    if (is_ground) {
        if (roads != nullptr && roads->loaded()) {
            res.road_nid = roads->pick_road_at_world_xz(hit_x, hit_z, hit_t);
        }
        return res;
    }
    if (is_inst || places == nullptr || !places->loaded()) return res;

    if (obj_id > 0u) {
        // Standalone procedural building hit: exact per-building ID highlighting.
        uint32_t pid = places->pick_at_world_xz(hit_x, hit_z, 0.06f);
        if (pid == UINT32_MAX && opt_obb8 != nullptr) {
            pid = places->pick_at_world_xz(opt_obb8[0], opt_obb8[1], 0.04f);
        }
        if (pid == UINT32_MAX) return res;
        res.place_id = pid;
        res.bld_obj_id = obj_id;
        res.bld_enabled = true;
        res.pad = 0.015f;
        if (opt_obb8 != nullptr) {
            for (int i = 0; i < 8; ++i) res.obb[i] = opt_obb8[i];
        }
        return res;
    }

    // Static non-blueprint mesh (e.g., hero landmark): strict inside-footprint pick.
    const uint32_t pid = places->pick_at_world_xz(hit_x, hit_z, 0.001f);
    if (pid == UINT32_MAX) return res;
    const PlaceEntry* pe = places->entry(pid);
    if (pe == nullptr) return res;
    res.place_id = pid;
    res.bld_obj_id = 0u;
    res.pad = 0.002f;
    res.bld_enabled = write_place_aabb_obb(*pe, res.obb);
    return res;
}

#if !defined(RT_NAV_NO_UI) && !defined(__wasm__)
static void stamp_capsule_rgba(uint8_t* rgba, int w, int h,
                               float x0, float y0, float x1, float y1,
                               float half_w, uint8_t cr, uint8_t cg, uint8_t cb, float alpha) noexcept {
    // Porter-Duff "over" blending into premultiplied RGBA8 decal buffer
    const float pad = half_w + 1.0f;
    const int min_x = std::max(0, static_cast<int>(std::floor(std::min(x0, x1) - pad)));
    const int max_x = std::min(w - 1, static_cast<int>(std::ceil(std::max(x0, x1) + pad)));
    const int min_y = std::max(0, static_cast<int>(std::floor(std::min(y0, y1) - pad)));
    const int max_y = std::min(h - 1, static_cast<int>(std::ceil(std::max(y0, y1) + pad)));
    const float dx = x1 - x0, dy = y1 - y0;
    const float l2 = dx * dx + dy * dy;
    const float inv_l2 = (l2 > 1e-6f) ? (1.0f / l2) : 0.0f;
    const float max_d2 = (half_w + 0.5f) * (half_w + 0.5f);
    for (int py = min_y; py <= max_y; ++py) {
        const float fy = static_cast<float>(py) + 0.5f;
        for (int px = min_x; px <= max_x; ++px) {
            const float fx = static_cast<float>(px) + 0.5f;
            float ex = fx - x0, ey = fy - y0;
            if (inv_l2 > 0.0f) {
                const float t = clampf((ex * dx + ey * dy) * inv_l2, 0.0f, 1.0f);
                ex = fx - (x0 + dx * t);
                ey = fy - (y0 + dy * t);
            }
            const float d2 = ex * ex + ey * ey;
            if (d2 >= max_d2) continue;
            const float sa = clampf(half_w + 0.5f - std::sqrt(d2), 0.0f, 1.0f) * alpha;
            if (sa <= 0.005f) continue;
            const size_t off = (static_cast<size_t>(py) * static_cast<size_t>(w) + static_cast<size_t>(px)) * 4u;
            const float ia = 1.0f - sa;
            rgba[off + 0u] = static_cast<uint8_t>(std::clamp(static_cast<float>(rgba[off + 0u]) * ia + static_cast<float>(cr) * sa, 0.0f, 255.0f));
            rgba[off + 1u] = static_cast<uint8_t>(std::clamp(static_cast<float>(rgba[off + 1u]) * ia + static_cast<float>(cg) * sa, 0.0f, 255.0f));
            rgba[off + 2u] = static_cast<uint8_t>(std::clamp(static_cast<float>(rgba[off + 2u]) * ia + static_cast<float>(cb) * sa, 0.0f, 255.0f));
            rgba[off + 3u] = static_cast<uint8_t>(std::clamp(static_cast<float>(rgba[off + 3u]) * ia + 255.0f * sa, 0.0f, 255.0f));
        }
    }
}

bool update_road_texture_overlay(Scene& scene,
                                 const RoadLabelIndex& roads,
                                 bool enabled,
                                 uint32_t hovered_nid) {
    struct RingCache {
        uint32_t last_gen = 0u;
        bool last_enabled = false;
        uint32_t last_hovered = UINT32_MAX;
        Vec4 last_world_rect{0.0f, 0.0f, 0.0f, 0.0f};
    };
    static constexpr std::array<int, Scene::kDetailRingCount> kDecalRes = {{1024, 768, 512}};
    static std::array<RingCache, Scene::kDetailRingCount> s_cache{};
    const bool active = enabled && (hovered_nid != UINT32_MAX);
    scene.decals_enabled = active;
    if (!active) return false; // instant off — ZERO accumulation reset & ZERO decal sampling when not hovering!

    bool any_changed = false;

    for (int r = 0; r < Scene::kDetailRingCount; ++r) {
        const auto& ring = scene.detail_rings[static_cast<size_t>(r)];
        auto& dr = scene.decal_rings[static_cast<size_t>(r)];
        auto& c = s_cache[static_cast<size_t>(r)];
        if (ring.uv_rect.z <= 0.0f || ring.world_rect.z <= ring.world_rect.x ||
            ring.world_rect.w <= ring.world_rect.y) {
            dr.world_rect = {0.0f, 0.0f, 0.0f, 0.0f};
            c.last_gen = ring.content_gen;
            c.last_enabled = false;
            c.last_hovered = UINT32_MAX;
            c.last_world_rect = {0.0f, 0.0f, 0.0f, 0.0f};
            continue;
        }
        const bool rect_changed =
            (std::fabs(ring.world_rect.x - c.last_world_rect.x) > 1e-4f) ||
            (std::fabs(ring.world_rect.y - c.last_world_rect.y) > 1e-4f) ||
            (std::fabs(ring.world_rect.z - c.last_world_rect.z) > 1e-4f) ||
            (std::fabs(ring.world_rect.w - c.last_world_rect.w) > 1e-4f);
        const bool need = (ring.content_gen != c.last_gen) ||
                          !c.last_enabled ||
                          (hovered_nid != c.last_hovered) ||
                          dr.rgba.empty() ||
                          rect_changed;
        if (!need) continue;

        const int dw = kDecalRes[static_cast<size_t>(r)];
        dr.width = dw;
        dr.height = dw;
        dr.world_rect = ring.world_rect;
        dr.rgba.assign(static_cast<size_t>(dw) * static_cast<size_t>(dw) * 4u, 0u);

        if (roads.loaded()) {
            const float wx0 = ring.world_rect.x;
            const float wz0 = ring.world_rect.y;
            const float wx1 = ring.world_rect.z;
            const float wz1 = ring.world_rect.w;
            std::vector<ScreenSegment> segs;
            float half_w_px = 4.0f;
            roads.query_tile_road_highlight(hovered_nid, wx0, wz0, wx1, wz1, dw, segs, half_w_px);
            for (const auto& s : segs) {
                stamp_capsule_rgba(dr.rgba.data(), dw, dw,
                                   s.x0, s.y0, s.x1, s.y1, half_w_px * 1.45f, 251u, 191u, 36u, 0.56f);
            }
            for (const auto& s : segs) {
                stamp_capsule_rgba(dr.rgba.data(), dw, dw,
                                   s.x0, s.y0, s.x1, s.y1, half_w_px * 0.55f, 254u, 249u, 195u, 0.86f);
            }
        }
        dr.dirty = true;
        c.last_gen = ring.content_gen;
        c.last_enabled = true;
        c.last_hovered = hovered_nid;
        c.last_world_rect = ring.world_rect;
        any_changed = true;
    }
    return any_changed;
}

void draw_nav_overlay(UiContext& ui,
                      const Scene& scene,
                      std::string_view scene_name,
                      bool is_taipei,
                      const RoadLabelIndex* roads,
                      int fb_width,
                      int fb_height,
                      float left_panel_right_x,
                      uint32_t hovered_nid,
                      const PlaceIndex* places,
                      uint32_t hovered_place_id) {
    if (fb_width <= 320 || fb_height <= 180) return;

    const Vec3 eye = scene.camera.position();
    const CameraHeading hdg = compute_camera_heading(scene.camera);
    const NavGroundSampler ground{scene.ground_rtg_decoded.get(), nullptr};
    const float gy = is_taipei ? ground.sample_y(eye.x, eye.z) : 0.0f;
    const float alt_m = std::max(0.0f, (eye.y - gy) * 100.0f);

    uint32_t near_pid = UINT32_MAX;
    if (is_taipei && places != nullptr && places->loaded() && alt_m < 90.0f) {
        near_pid = places->pick_at_world_xz(eye.x, eye.z, 0.35f);
    }

    std::string cur_line;
    if (is_taipei && roads != nullptr && roads->loaded()) {
        const auto& names = roads->names();
        const NearestRoadResult nr = roads->find_nearest(eye.x, eye.z);
        if (nr.found) {
            const std::string p_ascii = (nr.primary_name_idx < names.size())
                                            ? pick_ascii_road_label(names[nr.primary_name_idx])
                                            : normalize_ascii_punctuation(nr.primary);
            char buf[160]{};
            if (nr.has_cross) {
                const std::string c_ascii = (nr.cross_name_idx < names.size())
                                                ? pick_ascii_road_label(names[nr.cross_name_idx])
                                                : normalize_ascii_punctuation(nr.cross);
                std::snprintf(buf, sizeof(buf), "Cur: %s x %s (%.0fm)",
                              p_ascii.c_str(), c_ascii.c_str(),
                              static_cast<double>(nr.primary_dist_m));
            } else {
                std::snprintf(buf, sizeof(buf), "Cur: %s (%.0fm)",
                              p_ascii.c_str(),
                              static_cast<double>(nr.primary_dist_m));
            }
            cur_line = truncate_ascii(buf, 42u);
        } else {
            cur_line = "Cur: Taipei City";
        }
    } else {
        cur_line = truncate_ascii(scene_name, 42u);
    }

    std::string hov_loc_line;
    std::string hov_name_line;
    if (is_taipei && hovered_place_id != UINT32_MAX && places != nullptr &&
        places->loaded() && !places->ascii_of(hovered_place_id).empty()) {
        const std::string_view asc = places->ascii_of(hovered_place_id);
        const bool has_name = !places->store_of(hovered_place_id).empty();
        const size_t sep = asc.find(" | ");
        if (sep != std::string_view::npos) {
            hov_name_line = truncate_ascii("Hover Name: " + std::string(asc.substr(0u, sep)), 42u);
            hov_loc_line = truncate_ascii("Hover Loc: " + std::string(asc.substr(sep + 3u)), 42u);
        } else if (has_name) {
            hov_name_line = truncate_ascii("Hover Name: " + std::string(asc), 42u);
        } else {
            hov_loc_line = truncate_ascii("Hover Loc: " + std::string(asc), 42u);
        }
    } else if (is_taipei && roads != nullptr && roads->loaded() &&
               hovered_nid != UINT32_MAX && hovered_nid < roads->names().size()) {
        hov_loc_line = truncate_ascii(
            "Hover Loc: " + abbreviate_taipei_road_en(pick_ascii_road_label(roads->names()[hovered_nid])), 42u);
    }

    const bool show_near_line = (hov_loc_line.empty() && hov_name_line.empty() &&
                                 is_taipei && places != nullptr && near_pid != UINT32_MAX &&
                                 !places->ascii_of(near_pid).empty());
    int extra_lines = 0;
    if (!hov_loc_line.empty()) ++extra_lines;
    if (!hov_name_line.empty()) ++extra_lines;
    if (show_near_line) ++extra_lines;

    // Top-right glassmorphic HUD card geometry (road names & hover highlight live directly in shaders!)
    constexpr float kCardW = 472.0f;
    const float card_h = 78.0f + static_cast<float>(extra_lines) * 19.0f;
    const float card_x = std::max(left_panel_right_x + 12.0f, static_cast<float>(fb_width) - kCardW - 16.0f);
    constexpr float kCardY = 16.0f;

    // Top-right HUD card with vector compass dial
    ui_draw_rect(ui, card_x, kCardY, kCardW, card_h, 0.05f, 0.06f, 0.09f, 0.82f);
    ui_draw_rect(ui, card_x, kCardY, kCardW, 1.0f, 0.35f, 0.45f, 0.62f, 0.84f);
    ui_draw_rect(ui, card_x, kCardY + card_h - 1.0f, kCardW, 1.0f, 0.35f, 0.45f, 0.62f, 0.84f);
    ui_draw_rect(ui, card_x, kCardY, 1.0f, card_h, 0.35f, 0.45f, 0.62f, 0.84f);
    ui_draw_rect(ui, card_x + kCardW - 1.0f, kCardY, 1.0f, card_h, 0.35f, 0.45f, 0.62f, 0.84f);

    draw_compass_dial(ui, card_x + 34.0f, kCardY + card_h * 0.5f, 23.0f, hdg.heading_deg);

    const float tx = card_x + 68.0f;
    char line1[96]{};
    const int hdg_i = static_cast<int>(std::lround(hdg.heading_deg)) % 360;
    const int pit_i = static_cast<int>(std::lround(hdg.pitch_deg));
    std::snprintf(line1, sizeof(line1), "HDG %s %03d deg  Pitch %+d deg", hdg.cardinal, hdg_i, pit_i);
    ui_draw_text(ui, line1, tx, kCardY + 12.0f, 1.32f, 0.95f, 0.97f, 1.0f);

    char line2[128]{};
    if (is_taipei) {
        const GeoLatLon ll = world_xz_to_wgs84(eye.x, eye.z);
        std::snprintf(line2, sizeof(line2), "%.5fN %.5fE Alt %.0fm",
                      ll.lat, ll.lon, static_cast<double>(alt_m));
    } else {
        std::snprintf(line2, sizeof(line2), "Pos (%.2f, %.2f, %.2f)",
                      static_cast<double>(eye.x), static_cast<double>(eye.y), static_cast<double>(eye.z));
    }
    ui_draw_text(ui, line2, tx, kCardY + 32.0f, 1.22f, 0.82f, 0.86f, 0.92f);

    float ry = kCardY + 52.0f;
    ui_draw_text(ui, cur_line, tx, ry, 1.18f, 0.49f, 0.82f, 0.99f);
    ry += 19.0f;
    if (!hov_loc_line.empty()) {
        ui_draw_text(ui, hov_loc_line, tx, ry, 1.16f, 0.99f, 0.88f, 0.28f);
        ry += 19.0f;
    }
    if (!hov_name_line.empty()) {
        ui_draw_text(ui, hov_name_line, tx, ry, 1.16f, 0.99f, 0.83f, 0.30f);
        ry += 19.0f;
    }
    if (show_near_line) {
        const std::string near_line = truncate_ascii("Near: " + std::string(places->ascii_of(near_pid)), 42u);
        ui_draw_text(ui, near_line, tx, ry, 1.14f, 0.52f, 0.94f, 0.68f);
    }
}
#endif

} // namespace rt
