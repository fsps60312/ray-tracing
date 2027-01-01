#include "ui/nav_overlay.h"
#include "io/ground_gen.h"
#ifndef RT_NAV_NO_UI
#include "ui/ui.h"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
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

void skip_ws(const std::string& s, size_t& pos) noexcept {
    while (pos < s.size()) {
        const char ch = s[pos];
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') ++pos;
        else break;
    }
}

bool parse_json_string(const std::string& s, size_t& pos, std::string& out, bool& all_ascii) {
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
                case 'u':
                    if (pos + 4u > s.size()) return false;
                    pos += 4u;
                    all_ascii = false;
                    break;
                default: out.push_back(esc); break;
            }
        } else {
            if (ch >= 128u || ch < 32u) all_ascii = false;
            out.push_back(static_cast<char>(ch));
        }
    }
    return false;
}

bool parse_int(const std::string& s, size_t& pos, int64_t& out) noexcept {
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

#ifndef RT_NAV_NO_UI
float sample_ground_y(const Scene& scene, float x, float z) noexcept {
    if (!scene.ground_rtg_decoded) return 0.05f;
    const auto& d = *scene.ground_rtg_decoded;
    if (d.hdr.dem_nx < 2u || d.hdr.dem_nz < 2u || d.hdr.x1 <= d.hdr.x0 || d.hdr.z1 <= d.hdr.z0) {
        return 0.05f;
    }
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

std::string truncate_ascii(std::string_view s, size_t max_len) {
    if (s.size() <= max_len) return std::string(s);
    if (max_len <= 3u) return std::string(s.substr(0u, max_len));
    std::string out(s.substr(0u, max_len - 3u));
    out += "...";
    return out;
}
#endif

} // namespace

GeoLatLon world_xz_to_wgs84(float x, float z) noexcept {
    static double origin_e = 0.0;
    static double origin_n = 0.0;
    static bool origin_ready = false;
    if (!origin_ready) {
        wgs84_to_twd97(kOriginLat, kOriginLon, origin_e, origin_n);
        origin_ready = true;
    }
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

CameraHeading compute_camera_heading(const OrbitCamera& cam) noexcept {
    static constexpr std::array<const char*, 8> kCardinals = {{
        "N", "NE", "E", "SE", "S", "SW", "W", "NW"
    }};
    const Vec3 fwd = cam.forward();
    float hdg = std::fmod(std::atan2(fwd.x, -fwd.z) * 180.0f / static_cast<float>(kPiD) + 360.0f, 360.0f);
    if (hdg >= 360.0f) hdg -= 360.0f;
    const int idx = static_cast<int>(std::lround(hdg / 45.0f)) % 8;
    const float pitch = std::asin(clampf(fwd.y, -1.0f, 1.0f)) * 180.0f / static_cast<float>(kPiD);
    return CameraHeading{hdg, pitch, kCardinals[static_cast<size_t>(idx)]};
}

bool RoadLabelIndex::load_from_file(const std::string& path) {
    names_.clear();
    anchors_.clear();
    major_indices_.clear();
    grid_.clear();

    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;
    const std::string text((std::istreambuf_iterator<char>(ifs)),
                           std::istreambuf_iterator<char>());
    if (text.size() < 20u) return false;

    const size_t names_key = text.find("\"names\"");
    if (names_key == std::string::npos) return false;
    size_t pos = text.find('[', names_key);
    if (pos == std::string::npos) return false;
    ++pos;

    std::vector<int32_t> raw_to_ascii;
    raw_to_ascii.reserve(6000u);
    std::string tok;
    while (pos < text.size()) {
        skip_ws(text, pos);
        if (pos >= text.size()) return false;
        if (text[pos] == ']') { ++pos; break; }
        if (text[pos] == ',') { ++pos; continue; }
        if (text[pos] != '[') return false;
        ++pos;

        std::string chosen_ascii;
        while (pos < text.size()) {
            skip_ws(text, pos);
            if (pos >= text.size()) return false;
            if (text[pos] == ']') { ++pos; break; }
            if (text[pos] == ',') { ++pos; continue; }
            bool is_ascii = false;
            if (!parse_json_string(text, pos, tok, is_ascii)) return false;
            if (is_ascii && !tok.empty()) {
                chosen_ascii = tok;
            }
        }
        if (!chosen_ascii.empty()) {
            raw_to_ascii.push_back(static_cast<int32_t>(names_.size()));
            names_.push_back(std::move(chosen_ascii));
        } else {
            raw_to_ascii.push_back(-1);
        }
    }

    const size_t anc_key = text.find("\"anchors\"", pos);
    if (anc_key == std::string::npos) return false;
    pos = text.find('[', anc_key);
    if (pos == std::string::npos) return false;
    ++pos;

    anchors_.reserve(20000u);
    while (pos < text.size()) {
        skip_ws(text, pos);
        if (pos >= text.size() || text[pos] == ']') break;
        if (text[pos] == ',') { ++pos; continue; }
        int64_t nid = 0, hw = 0, x100 = 0, z100 = 0;
        if (!parse_int(text, pos, nid)) return false;
        skip_ws(text, pos); if (pos < text.size() && text[pos] == ',') ++pos;
        if (!parse_int(text, pos, hw)) return false;
        skip_ws(text, pos); if (pos < text.size() && text[pos] == ',') ++pos;
        if (!parse_int(text, pos, x100)) return false;
        skip_ws(text, pos); if (pos < text.size() && text[pos] == ',') ++pos;
        if (!parse_int(text, pos, z100)) return false;
        if (nid < 0 || static_cast<size_t>(nid) >= raw_to_ascii.size()) continue;
        const int32_t mapped = raw_to_ascii[static_cast<size_t>(nid)];
        if (mapped < 0) continue;

        const float x = static_cast<float>(x100) * 0.01f;
        const float z = static_cast<float>(z100) * 0.01f;
        const uint8_t hwc = static_cast<uint8_t>(std::clamp<int64_t>(hw, 0, 15));
        const uint32_t idx = static_cast<uint32_t>(anchors_.size());
        anchors_.push_back(Anchor{static_cast<uint32_t>(mapped), hwc, x, z});
        const int cx = static_cast<int>(std::floor(x / kCellSize));
        const int cz = static_cast<int>(std::floor(z / kCellSize));
        grid_[cell_key(cx, cz)].push_back(idx);
        if (hwc >= 3u) major_indices_.push_back(idx);
    }

    return !anchors_.empty();
}

bool RoadLabelIndex::load_default_taipei() {
    static constexpr std::array<const char*, 4> kCandidates = {{
        "assets/taipei/road_labels.json",
        "../assets/taipei/road_labels.json",
        "taipei/road_labels.json",
        "build/taipei/road_labels.json",
    }};
    for (const char* p : kCandidates) {
        if (load_from_file(p)) return true;
    }
    return false;
}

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
    res.found = true;
    res.primary = names_[anchors_[static_cast<size_t>(best_i)].name_idx];
    res.primary_dist_m = std::sqrt(best_d2) * 100.0f;
    if (cross_i >= 0) {
        const float cd = std::sqrt(cross_d2) * 100.0f;
        if (cd <= 130.0f) {
            res.cross = names_[anchors_[static_cast<size_t>(cross_i)].name_idx];
            res.cross_dist_m = cd;
        }
    }
    return res;
}

#ifndef RT_NAV_NO_UI
void draw_nav_overlay(UiContext& ui,
                      const Scene& scene,
                      std::string_view scene_name,
                      bool is_taipei,
                      const RoadLabelIndex* roads,
                      int fb_width,
                      int fb_height,
                      float left_panel_right_x) {
    if (fb_width <= 320 || fb_height <= 180) return;

    const Vec3 eye = scene.camera.position();
    const Vec3 fwd = scene.camera.forward();
    const Vec3 rgt = scene.camera.right();
    const Vec3 up = scene.camera.up();
    const CameraHeading hdg = compute_camera_heading(scene.camera);

    const float gy = is_taipei ? sample_ground_y(scene, eye.x, eye.z) : 0.0f;
    const float alt_m = std::max(0.0f, (eye.y - gy) * 100.0f);

    // Top-right glassmorphic HUD card
    constexpr float kCardW = 416.0f;
    constexpr float kCardH = 74.0f;
    const float card_x = std::max(left_panel_right_x + 12.0f, static_cast<float>(fb_width) - kCardW - 16.0f);
    constexpr float kCardY = 16.0f;

    ui_draw_rect(ui, card_x, kCardY, kCardW, kCardH, 0.05f, 0.06f, 0.09f, 0.80f);
    ui_draw_rect(ui, card_x, kCardY, kCardW, 1.0f, 0.35f, 0.45f, 0.62f, 0.82f);
    ui_draw_rect(ui, card_x, kCardY + kCardH - 1.0f, kCardW, 1.0f, 0.35f, 0.45f, 0.62f, 0.82f);
    ui_draw_rect(ui, card_x, kCardY, 1.0f, kCardH, 0.35f, 0.45f, 0.62f, 0.82f);
    ui_draw_rect(ui, card_x + kCardW - 1.0f, kCardY, 1.0f, kCardH, 0.35f, 0.45f, 0.62f, 0.82f);

    char line1[96]{};
    const int hdg_i = static_cast<int>(std::lround(hdg.heading_deg)) % 360;
    const int pit_i = static_cast<int>(std::lround(hdg.pitch_deg));
    std::snprintf(line1, sizeof(line1), "HDG %s %03d deg  Pitch %+d deg", hdg.cardinal, hdg_i, pit_i);
    ui_draw_text(ui, line1, card_x + 10.0f, kCardY + 10.0f, 1.35f, 0.95f, 0.97f, 1.0f);

    char line2[128]{};
    if (is_taipei) {
        const GeoLatLon ll = world_xz_to_wgs84(eye.x, eye.z);
        std::snprintf(line2, sizeof(line2), "%.5fN %.5fE Alt %.0fm",
                      ll.lat, ll.lon, static_cast<double>(alt_m));
    } else {
        std::snprintf(line2, sizeof(line2), "Pos (%.2f, %.2f, %.2f)",
                      static_cast<double>(eye.x), static_cast<double>(eye.y), static_cast<double>(eye.z));
    }
    ui_draw_text(ui, line2, card_x + 10.0f, kCardY + 30.0f, 1.25f, 0.82f, 0.86f, 0.92f);

    std::string line3;
    if (is_taipei && roads != nullptr && roads->loaded()) {
        const NearestRoadResult nr = roads->find_nearest(eye.x, eye.z);
        if (nr.found) {
            char buf[160]{};
            if (!nr.cross.empty()) {
                std::snprintf(buf, sizeof(buf), "%.*s x %.*s (%.0fm)",
                              static_cast<int>(nr.primary.size()), nr.primary.data(),
                              static_cast<int>(nr.cross.size()), nr.cross.data(),
                              static_cast<double>(nr.primary_dist_m));
            } else {
                std::snprintf(buf, sizeof(buf), "%.*s (%.0fm)",
                              static_cast<int>(nr.primary.size()), nr.primary.data(),
                              static_cast<double>(nr.primary_dist_m));
            }
            line3 = truncate_ascii(buf, 40u);
        } else {
            line3 = "Taipei City";
        }
    } else {
        line3 = truncate_ascii(scene_name, 40u);
    }
    ui_draw_text(ui, line3, card_x + 10.0f, kCardY + 50.0f, 1.22f, 0.49f, 0.82f, 0.99f);

    // 3D-projected floating road name badges (Taipei only)
    if (!is_taipei || roads == nullptr || !roads->loaded()) return;

    const uint8_t min_hw = (alt_m > 300.0f) ? 4u : ((alt_m > 80.0f) ? 3u : 0u);
    const float max_dist = (alt_m > 300.0f) ? 55.0f : ((alt_m > 80.0f) ? 24.0f : 8.5f);
    const float max_dist2 = max_dist * max_dist;
    const float tan_hfov = std::tan(deg_to_rad(scene.camera.fov_deg * 0.5f));
    const float aspect = static_cast<float>(fb_width) / static_cast<float>(fb_height);

    struct Candidate {
        uint32_t name_idx = 0u;
        float sx = 0.0f;
        float sy = 0.0f;
        float score = -1e9f;
    };
    std::unordered_map<uint32_t, Candidate> best_by_name;
    const auto& anchors = roads->anchors();
    const auto& names = roads->names();

    auto consider = [&](uint32_t idx) {
        const auto& a = anchors[idx];
        if (a.hw_class < min_hw) return;
        const float dx = a.x - eye.x;
        const float dz = a.z - eye.z;
        const float d2 = dx * dx + dz * dz;
        if (d2 > max_dist2 || d2 < 0.04f) return;
        const float wy = sample_ground_y(scene, a.x, a.z) + ((a.hw_class >= 5u) ? 0.16f : 0.06f);
        const float dy = wy - eye.y;
        const float zc = dx * fwd.x + dy * fwd.y + dz * fwd.z;
        if (zc < 0.35f) return;
        const float xc = dx * rgt.x + dy * rgt.y + dz * rgt.z;
        const float yc = dx * up.x + dy * up.y + dz * up.z;
        const float nx = xc / (zc * tan_hfov * aspect);
        const float ny = yc / (zc * tan_hfov);
        if (nx < -0.92f || nx > 0.92f || ny < -0.84f || ny > 0.80f) return;
        const float sx = (nx * 0.5f + 0.5f) * static_cast<float>(fb_width);
        const float sy = (0.5f - ny * 0.5f) * static_cast<float>(fb_height);
        if (sx < left_panel_right_x + 48.0f) return;
        if (sy < kCardY + kCardH + 28.0f && sx > card_x - 40.0f) return;
        const float score = static_cast<float>(a.hw_class) * 8.0f - std::sqrt(d2) * (alt_m > 150.0f ? 0.25f : 0.85f);
        auto it = best_by_name.find(a.name_idx);
        if (it == best_by_name.end() || score > it->second.score) {
            best_by_name[a.name_idx] = Candidate{a.name_idx, sx, sy, score};
        }
    };

    if (alt_m > 120.0f) {
        const auto& maj = roads->major_indices();
        const size_t step = (maj.size() > 4500u) ? ((maj.size() + 4499u) / 4500u) : 1u;
        for (size_t i = 0u; i < maj.size(); i += step) consider(maj[i]);
    } else {
        const int r_cells = static_cast<int>(std::ceil(max_dist / RoadLabelIndex::kCellSize));
        const int cx = static_cast<int>(std::floor(eye.x / RoadLabelIndex::kCellSize));
        const int cz = static_cast<int>(std::floor(eye.z / RoadLabelIndex::kCellSize));
        const auto& grid = roads->grid();
        for (int dz = -r_cells; dz <= r_cells; ++dz) {
            for (int dx = -r_cells; dx <= r_cells; ++dx) {
                const auto it = grid.find(RoadLabelIndex::cell_key(cx + dx, cz + dz));
                if (it == grid.end()) continue;
                for (const uint32_t idx : it->second) consider(idx);
            }
        }
    }

    std::vector<Candidate> cands;
    cands.reserve(best_by_name.size());
    for (const auto& kv : best_by_name) cands.push_back(kv.second);
    std::sort(cands.begin(), cands.end(), [](const Candidate& a, const Candidate& b) {
        return a.score > b.score;
    });

    std::vector<Candidate> placed;
    placed.reserve(10u);
    for (const auto& c : cands) {
        if (placed.size() >= 10u) break;
        bool overlap = false;
        for (const auto& p : placed) {
            if (std::fabs(c.sx - p.sx) < 165.0f && std::fabs(c.sy - p.sy) < 28.0f) {
                overlap = true;
                break;
            }
        }
        if (!overlap) placed.push_back(c);
    }

    for (const auto& p : placed) {
        const std::string label = truncate_ascii(names[p.name_idx], 26u);
        ui_draw_badge(ui, p.sx, p.sy, label, 1.15f);
    }
}
#endif

} // namespace rt
