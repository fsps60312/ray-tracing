#include "scene/console_cmd.h"
#include "scene/camera_script.h"
#include "scene/scene.h"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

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

void wgs84_to_world_xz(double lat_deg, double lon_deg, float& out_x, float& out_z) noexcept {
    static double oe = 0.0, on = 0.0;
    static bool ready = false;
    if (!ready) {
        wgs84_to_twd97(kOriginLat, kOriginLon, oe, on);
        ready = true;
    }
    double e = 0.0, n = 0.0;
    wgs84_to_twd97(lat_deg, lon_deg, e, n);
    out_x = static_cast<float>((e - oe) / kMetersPerUnit);
    out_z = static_cast<float>(-(n - on) / kMetersPerUnit);
}

[[nodiscard]] bool parse_float(const std::string& s, float& out) noexcept {
    char* endp = nullptr;
    const float v = std::strtof(s.c_str(), &endp);
    if (endp == s.c_str() || *endp != '\0' || !std::isfinite(v)) return false;
    out = v;
    return true;
}

[[nodiscard]] bool parse_int(const std::string& s, int& out) noexcept {
    errno = 0;
    char* endp = nullptr;
    const long v = std::strtol(s.c_str(), &endp, 10);
    if (errno != 0 || endp == s.c_str() || *endp != '\0' || v < INT_MIN || v > INT_MAX) return false;
    out = static_cast<int>(v);
    return true;
}

[[nodiscard]] bool parse_vec3_csv(const std::string& s, Vec3& out) noexcept {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    if (std::sscanf(s.c_str(), "%f,%f,%f", &x, &y, &z) != 3) return false;
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return false;
    out = {x, y, z};
    return true;
}

[[nodiscard]] bool apply_cam_csv(const std::string& s, OrbitCamera& cam) noexcept {
    float tx = 0, ty = 0, tz = 0, yaw = 0, pitch = 0, dist = 0, fov = cam.fov_deg;
    const int n = std::sscanf(s.c_str(), "%f,%f,%f,%f,%f,%f,%f",
                              &tx, &ty, &tz, &yaw, &pitch, &dist, &fov);
    if (n != 6 && n != 7) return false;
    if (!std::isfinite(tx) || !std::isfinite(ty) || !std::isfinite(tz) ||
        !std::isfinite(yaw) || !std::isfinite(pitch) || !std::isfinite(dist) || !std::isfinite(fov)) {
        return false;
    }
    cam.target = {tx, ty, tz};
    cam.yaw = yaw;
    cam.pitch = std::clamp(pitch, -1.45f, 1.45f);
    cam.distance = std::clamp(dist, 0.02f, 500.0f);
    if (n == 7) cam.fov_deg = std::clamp(fov, 10.0f, 120.0f);
    return true;
}

[[nodiscard]] std::string to_lower_copy(std::string s) {
    for (char& ch : s) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch + ('a' - 'A'));
    }
    return s;
}

} // namespace

ConsoleCommandResult execute_console_command(std::string_view raw_cmd,
                                             ConsoleCommandContext& ctx) {
    ConsoleCommandResult res{};
    if (!ctx.scene) {
        res.message = "No active scene";
        return res;
    }
    Scene& scene = *ctx.scene;
    std::string trimmed(raw_cmd);
    while (!trimmed.empty() && (trimmed.front() == ' ' || trimmed.front() == '\t' || trimmed.front() == '\r' || trimmed.front() == '\n')) {
        trimmed.erase(trimmed.begin());
    }
    while (!trimmed.empty() && (trimmed.back() == ' ' || trimmed.back() == '\t' || trimmed.back() == '\r' || trimmed.back() == '\n')) {
        trimmed.pop_back();
    }
    if (trimmed.empty()) {
        res.message = "Empty command";
        return res;
    }

    std::istringstream iss(trimmed);
    std::vector<std::string> toks;
    std::string tok;
    while (iss >> tok) toks.push_back(std::move(tok));
    if (toks.empty()) {
        res.message = "Empty command";
        return res;
    }

    const std::string verb = to_lower_copy(toks[0]);

    if (verb == "help" || verb == "?") {
        res.ok = true;
        res.message = "Cmds: view <id> | views | motion <id> | motions | --cam ... | tp x [y] z | gps lat lon | fov | speed | bounces | sky | exp | haze | sun | drive | overlay | reset";
        return res;
    }
    if (verb == "views") {
        res.ok = true;
        if (!ctx.official_views || ctx.official_views->empty()) {
            res.message = "No official views loaded";
            return res;
        }
        std::string msg = "Official views (" + std::to_string(ctx.official_views->size()) + "): ";
        const size_t n = std::min<size_t>(5u, ctx.official_views->size());
        for (size_t i = 0; i < n; ++i) {
            if (i > 0) msg += ", ";
            msg += (*ctx.official_views)[i].id;
        }
        if (ctx.official_views->size() > n) msg += "...";
        res.message = std::move(msg);
        return res;
    }
    if (verb == "motions" || verb == "tours") {
        res.ok = true;
        if (!ctx.official_motions || ctx.official_motions->empty()) {
            res.message = "No official motions loaded";
            return res;
        }
        std::string msg = "Official motions (" + std::to_string(ctx.official_motions->size()) + "): ";
        for (size_t i = 0; i < ctx.official_motions->size(); ++i) {
            if (i > 0) msg += ", ";
            msg += (*ctx.official_motions)[i].id;
        }
        res.message = std::move(msg);
        return res;
    }
    const auto find_view_index = [&](std::string_view q) -> int {
        if (!ctx.official_views) return -1;
        const std::string ql = to_lower_copy(std::string(q));
        for (size_t i = 0; i < ctx.official_views->size(); ++i) {
            if (to_lower_copy((*ctx.official_views)[i].id) == ql) return static_cast<int>(i);
        }
        return -1;
    };
    const auto find_motion_index = [&](std::string_view q) -> int {
        if (!ctx.official_motions) return -1;
        std::string ql = to_lower_copy(std::string(q));
        if (ql.size() > 5u && ql.substr(ql.size() - 5u) == ".json") ql.resize(ql.size() - 5u);
        for (size_t i = 0; i < ctx.official_motions->size(); ++i) {
            const auto& m = (*ctx.official_motions)[i];
            std::string fl = to_lower_copy(m.file);
            if (fl.size() > 5u && fl.substr(fl.size() - 5u) == ".json") fl.resize(fl.size() - 5u);
            if (to_lower_copy(m.id) == ql || fl == ql) return static_cast<int>(i);
        }
        return -1;
    };
    if (verb == "view" && toks.size() == 2u) {
        const int idx = find_view_index(toks[1]);
        if (idx < 0) {
            res.message = "Unknown official view: " + toks[1];
            return res;
        }
        res.ok = true;
        res.jump_view_index = idx;
        res.message = "Jumping to angle: " + (*ctx.official_views)[static_cast<size_t>(idx)].title;
        return res;
    }
    if ((verb == "motion" || verb == "tour") && toks.size() == 2u) {
        const int idx = find_motion_index(toks[1]);
        if (idx < 0) {
            res.message = "Unknown official motion: " + toks[1];
            return res;
        }
        res.ok = true;
        res.play_motion_index = idx;
        res.message = "Playing motion: " + (*ctx.official_motions)[static_cast<size_t>(idx)].title;
        return res;
    }
    if (verb == "drive") {
        res.ok = true;
        res.toggle_drive = true;
        res.message = "Toggled Drive Mode";
        return res;
    }
    if (verb == "overlay" || verb == "hud") {
        res.ok = true;
        res.toggle_overlay = true;
        res.message = "Toggled Nav Overlay";
        return res;
    }
    if (verb == "reset") {
        res.ok = true;
        res.reset_cam = true;
        res.camera_changed = true;
        res.message = "Reset camera";
        return res;
    }

    // CLI command / flag line (e.g., pasted Switch Camera Cmd from docs/GALLERY.md)
    bool has_cli_flags = false;
    for (const auto& t : toks) {
        if (t == "--cam" || t == "--sun" || t == "--sky" || t == "--sun-direct" ||
            t == "--haze" || t == "--exposure" || t == "--bounces") {
            has_cli_flags = true;
            break;
        }
    }
    if (has_cli_flags) {
        bool any_applied = false;
        for (size_t i = 0u; i < toks.size(); ++i) {
            const std::string& flag = toks[i];
            if (flag == "--cam" && i + 1u < toks.size()) {
                if (!apply_cam_csv(toks[++i], scene.camera)) {
                    res.message = "Invalid --cam (expected tx,ty,tz,yaw,pitch,dist[,fov])";
                    return res;
                }
                res.camera_changed = true;
                any_applied = true;
            } else if (flag == "--sun" && i + 1u < toks.size()) {
                Vec3 sv{};
                if (!parse_vec3_csv(toks[++i], sv) || length_sq(sv) <= 1e-8f) {
                    res.message = "Invalid --sun (expected sx,sy,sz)";
                    return res;
                }
                scene.sun_dir = normalize(sv);
                res.lighting_changed = true;
                any_applied = true;
            } else if (flag == "--sky" && i + 1u < toks.size()) {
                float v = 0.0f;
                if (!parse_float(toks[++i], v)) { res.message = "Invalid --sky"; return res; }
                scene.sky_intensity = std::clamp(v, 0.0f, 5.0f);
                res.lighting_changed = true;
                any_applied = true;
            } else if (flag == "--sun-direct" && i + 1u < toks.size()) {
                float v = 0.0f;
                if (!parse_float(toks[++i], v)) { res.message = "Invalid --sun-direct"; return res; }
                scene.sun_direct = std::clamp(v, 0.0f, 20.0f);
                res.lighting_changed = true;
                any_applied = true;
            } else if (flag == "--haze" && i + 1u < toks.size()) {
                float v = 0.0f;
                if (!parse_float(toks[++i], v)) { res.message = "Invalid --haze"; return res; }
                scene.haze_density = std::max(0.0f, v);
                res.lighting_changed = true;
                any_applied = true;
            } else if (flag == "--exposure" && i + 1u < toks.size()) {
                float v = 0.0f;
                if (!parse_float(toks[++i], v)) { res.message = "Invalid --exposure"; return res; }
                if (ctx.exposure) *ctx.exposure = std::clamp(v, 0.05f, 10.0f);
                res.lighting_changed = true;
                any_applied = true;
            } else if (flag == "--bounces" && i + 1u < toks.size()) {
                int b = 0;
                if (!parse_int(toks[++i], b)) { res.message = "Invalid --bounces"; return res; }
                if (ctx.max_bounces) *ctx.max_bounces = std::clamp(b, 1, 12);
                res.lighting_changed = true;
                any_applied = true;
            }
        }
        if (any_applied) {
            res.ok = true;
            res.message = "Applied CLI camera/lighting command";
            return res;
        }
    }

    // Bare 6- or 7-float CSV camera
    if (toks.size() == 1u && apply_cam_csv(toks[0], scene.camera)) {
        res.ok = true;
        res.camera_changed = true;
        res.message = "Jumped to CSV camera";
        return res;
    }

    if (verb == "tp" && (toks.size() == 3u || toks.size() == 4u)) {
        float x = 0.0f, y = scene.camera.target.y, z = 0.0f;
        const bool ok_xy = (toks.size() == 4u)
            ? (parse_float(toks[1], x) && parse_float(toks[2], y) && parse_float(toks[3], z))
            : (parse_float(toks[1], x) && parse_float(toks[2], z));
        if (!ok_xy) {
            res.message = "Usage: tp <x> [y] <z>";
            return res;
        }
        scene.camera.target = {x, y, z};
        res.ok = true;
        res.camera_changed = true;
        char buf[96];
        std::snprintf(buf, sizeof(buf), "TP (%.2f, %.2f, %.2f)", x, y, z);
        res.message = buf;
        return res;
    }

    if (verb == "gps" && (toks.size() == 3u || toks.size() == 4u)) {
        float lat = 0.0f, lon = 0.0f, alt_m = scene.camera.target.y * 100.0f;
        const bool ok_g = parse_float(toks[1], lat) && parse_float(toks[2], lon) &&
                          (toks.size() < 4u || parse_float(toks[3], alt_m));
        if (!ok_g) {
            res.message = "Usage: gps <lat> <lon> [alt_m]";
            return res;
        }
        float wx = 0.0f, wz = 0.0f;
        wgs84_to_world_xz(static_cast<double>(lat), static_cast<double>(lon), wx, wz);
        scene.camera.target = {wx, alt_m * 0.01f, wz};
        res.ok = true;
        res.camera_changed = true;
        char buf[112];
        std::snprintf(buf, sizeof(buf), "GPS %.5f,%.5f -> (%.2f, %.2f, %.2f)", lat, lon, wx, alt_m * 0.01f, wz);
        res.message = buf;
        return res;
    }

    if (verb == "fov" && toks.size() == 2u) {
        float v = 0.0f;
        if (!parse_float(toks[1], v)) { res.message = "Usage: fov <deg>"; return res; }
        scene.camera.fov_deg = std::clamp(v, 10.0f, 120.0f);
        res.ok = true;
        res.camera_changed = true;
        res.message = "Updated FOV";
        return res;
    }
    if (verb == "speed" && toks.size() == 2u) {
        float v = 0.0f;
        if (!parse_float(toks[1], v)) { res.message = "Usage: speed <val>"; return res; }
        if (ctx.script_playing && ctx.script_speed) {
            *ctx.script_speed = std::clamp(v, 0.0625f, 16.0f);
            res.ok = true;
            res.message = "Updated motion speed";
            return res;
        }
        if (ctx.move_speed) *ctx.move_speed = std::clamp(v, 0.05f, 50.0f);
        res.ok = true;
        res.message = "Updated move speed";
        return res;
    }
    if (verb == "bounces" && toks.size() == 2u) {
        int b = 0;
        if (!parse_int(toks[1], b)) { res.message = "Usage: bounces <1..12>"; return res; }
        if (ctx.max_bounces) *ctx.max_bounces = std::clamp(b, 1, 12);
        res.ok = true;
        res.lighting_changed = true;
        res.message = "Updated max bounces";
        return res;
    }
    if (verb == "sky" && toks.size() == 2u) {
        float v = 0.0f;
        if (!parse_float(toks[1], v)) { res.message = "Usage: sky <val>"; return res; }
        scene.sky_intensity = std::clamp(v, 0.0f, 5.0f);
        res.ok = true;
        res.lighting_changed = true;
        res.message = "Updated sky intensity";
        return res;
    }
    if ((verb == "exposure" || verb == "exp") && toks.size() == 2u) {
        float v = 0.0f;
        if (!parse_float(toks[1], v)) { res.message = "Usage: exposure <val>"; return res; }
        if (ctx.exposure) *ctx.exposure = std::clamp(v, 0.05f, 10.0f);
        res.ok = true;
        res.lighting_changed = true;
        res.message = "Updated exposure";
        return res;
    }
    if (verb == "haze" && toks.size() == 2u) {
        float v = 0.0f;
        if (!parse_float(toks[1], v)) { res.message = "Usage: haze <val>"; return res; }
        scene.haze_density = std::max(0.0f, v);
        res.ok = true;
        res.lighting_changed = true;
        res.message = "Updated haze";
        return res;
    }
    if (verb == "sun_direct" && toks.size() == 2u) {
        float v = 0.0f;
        if (!parse_float(toks[1], v)) { res.message = "Usage: sun_direct <val>"; return res; }
        scene.sun_direct = std::clamp(v, 0.0f, 20.0f);
        res.ok = true;
        res.lighting_changed = true;
        res.message = "Updated sun_direct";
        return res;
    }
    if (verb == "sun" && (toks.size() == 2u || toks.size() == 4u)) {
        Vec3 sv{};
        const bool ok_s = (toks.size() == 2u)
            ? parse_vec3_csv(toks[1], sv)
            : (parse_float(toks[1], sv.x) && parse_float(toks[2], sv.y) && parse_float(toks[3], sv.z));
        if (!ok_s || length_sq(sv) <= 1e-8f) {
            res.message = "Usage: sun <x> <y> <z> (or x,y,z)";
            return res;
        }
        scene.sun_dir = normalize(sv);
        res.ok = true;
        res.lighting_changed = true;
        res.message = "Updated sun direction";
        return res;
    }

    // Bare official view ID (e.g. `taipei_tunnel_interior` or `taipei_street_view`)
    if (toks.size() == 1u) {
        if (const int vidx = find_view_index(toks[0]); vidx >= 0) {
            res.ok = true;
            res.jump_view_index = vidx;
            res.message = "Jumping to angle: " + (*ctx.official_views)[static_cast<size_t>(vidx)].title;
            return res;
        }
    }

    res.message = "Unknown cmd (try 'help')";
    return res;
}

} // namespace rt
