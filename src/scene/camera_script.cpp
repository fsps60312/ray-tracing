#include "scene/camera_script.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rt {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr int kMaxJsonDepth = 64;

struct JsonValue {
    enum class Type : uint8_t { Null, Bool, Number, String, Array, Object };

    Type type = Type::Null;
    bool bool_val = false;
    double num_val = 0.0;
    std::string str_val;
    std::vector<JsonValue> arr_val;
    std::vector<std::pair<std::string, JsonValue>> obj_val;

    [[nodiscard]] bool is_object() const noexcept { return type == Type::Object; }
    [[nodiscard]] bool is_array() const noexcept { return type == Type::Array; }
    [[nodiscard]] bool is_number() const noexcept { return type == Type::Number; }
    [[nodiscard]] bool is_string() const noexcept { return type == Type::String; }
    [[nodiscard]] bool is_bool() const noexcept { return type == Type::Bool; }

    [[nodiscard]] const JsonValue* find(std::string_view key) const noexcept {
        if (!is_object()) return nullptr;
        for (const auto& kv : obj_val) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }
};

class JsonParser {
public:
    explicit JsonParser(std::string_view input) noexcept : text_(input) {}

    [[nodiscard]] bool parse(JsonValue& out, std::string& err) {
        skip_ws();
        if (!parse_value(out, 0, err)) return false;
        skip_ws();
        if (pos_ != text_.size()) {
            err = make_error("Unexpected trailing characters after JSON root");
            return false;
        }
        return true;
    }

private:
    std::string_view text_;
    size_t pos_ = 0;

    [[nodiscard]] std::string make_error(std::string_view msg) const {
        return "JSON offset " + std::to_string(pos_) + ": " + std::string(msg);
    }

    void skip_ws() noexcept {
        while (pos_ < text_.size()) {
            const unsigned char c = static_cast<unsigned char>(text_[pos_]);
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool consume(char expected) noexcept {
        if (pos_ < text_.size() && text_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool consume_literal(std::string_view lit) noexcept {
        if (text_.substr(pos_, lit.size()) == lit) {
            pos_ += lit.size();
            return true;
        }
        return false;
    }

    static void append_utf8(std::string& out, uint32_t cp) {
        if (cp <= 0x7Fu) {
            out.push_back(static_cast<char>(cp));
        } else if (cp <= 0x7FFu) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0xFFFFu) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0x10FFFFu) {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }

    bool parse_hex4(uint32_t& out) noexcept {
        if (pos_ + 4u > text_.size()) return false;
        uint32_t val = 0;
        for (size_t i = 0; i < 4u; ++i) {
            const char ch = text_[pos_ + i];
            val <<= 4;
            if (ch >= '0' && ch <= '9') val |= static_cast<uint32_t>(ch - '0');
            else if (ch >= 'a' && ch <= 'f') val |= static_cast<uint32_t>(10 + ch - 'a');
            else if (ch >= 'A' && ch <= 'F') val |= static_cast<uint32_t>(10 + ch - 'A');
            else return false;
        }
        pos_ += 4u;
        out = val;
        return true;
    }

    bool parse_string(std::string& out, std::string& err) {
        if (!consume('"')) {
            err = make_error("Expected '\"'");
            return false;
        }
        out.clear();
        while (pos_ < text_.size()) {
            const char ch = text_[pos_++];
            if (ch == '"') return true;
            if (static_cast<unsigned char>(ch) < 0x20u) {
                err = make_error("Unescaped control character in string");
                return false;
            }
            if (ch == '\\') {
                if (pos_ >= text_.size()) {
                    err = make_error("Unterminated escape sequence");
                    return false;
                }
                const char esc = text_[pos_++];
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
                        uint32_t cp = 0;
                        if (!parse_hex4(cp)) {
                            err = make_error("Invalid \\uXXXX escape");
                            return false;
                        }
                        if (cp >= 0xD800u && cp <= 0xDBFFu) {
                            if (pos_ + 2u <= text_.size() && text_[pos_] == '\\' && text_[pos_ + 1u] == 'u') {
                                pos_ += 2u;
                                uint32_t lo = 0;
                                if (!parse_hex4(lo) || lo < 0xDC00u || lo > 0xDFFFu) {
                                    err = make_error("Invalid UTF-16 low surrogate");
                                    return false;
                                }
                                cp = 0x10000u + (((cp - 0xD800u) << 10) | (lo - 0xDC00u));
                            } else {
                                err = make_error("Missing UTF-16 low surrogate");
                                return false;
                            }
                        }
                        append_utf8(out, cp);
                        break;
                    }
                    default:
                        err = make_error("Invalid escape character");
                        return false;
                }
            } else {
                out.push_back(ch);
            }
        }
        err = make_error("Unterminated string literal");
        return false;
    }

    bool parse_number(double& out, std::string& err) {
        const size_t start = pos_;
        if (pos_ < text_.size() && text_[pos_] == '-') ++pos_;
        if (pos_ >= text_.size()) {
            err = make_error("Invalid number");
            return false;
        }
        if (text_[pos_] == '0') {
            ++pos_;
        } else if (std::isdigit(static_cast<unsigned char>(text_[pos_]))) {
            while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) ++pos_;
        } else {
            err = make_error("Invalid number");
            return false;
        }
        if (pos_ < text_.size() && text_[pos_] == '.') {
            ++pos_;
            if (pos_ >= text_.size() || !std::isdigit(static_cast<unsigned char>(text_[pos_]))) {
                err = make_error("Expected digits after decimal point");
                return false;
            }
            while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) ++pos_;
        }
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) ++pos_;
            if (pos_ >= text_.size() || !std::isdigit(static_cast<unsigned char>(text_[pos_]))) {
                err = make_error("Expected digits in exponent");
                return false;
            }
            while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) ++pos_;
        }
        const std::string tok(text_.substr(start, pos_ - start));
        char* end_ptr = nullptr;
        const double val = std::strtod(tok.c_str(), &end_ptr);
        if (!end_ptr || end_ptr != tok.c_str() + tok.size() || !std::isfinite(val)) {
            err = make_error("Number out of range or invalid");
            return false;
        }
        out = val;
        return true;
    }

    bool parse_array(JsonValue& out, int depth, std::string& err) {
        if (!consume('[')) {
            err = make_error("Expected '['");
            return false;
        }
        out.type = JsonValue::Type::Array;
        out.arr_val.clear();
        skip_ws();
        if (consume(']')) return true;
        while (true) {
            skip_ws();
            JsonValue elem;
            if (!parse_value(elem, depth + 1, err)) return false;
            out.arr_val.push_back(std::move(elem));
            skip_ws();
            if (consume(']')) return true;
            if (!consume(',')) {
                err = make_error("Expected ',' or ']' in array");
                return false;
            }
        }
    }

    bool parse_object(JsonValue& out, int depth, std::string& err) {
        if (!consume('{')) {
            err = make_error("Expected '{'");
            return false;
        }
        out.type = JsonValue::Type::Object;
        out.obj_val.clear();
        skip_ws();
        if (consume('}')) return true;
        while (true) {
            skip_ws();
            std::string key;
            if (!parse_string(key, err)) return false;
            skip_ws();
            if (!consume(':')) {
                err = make_error("Expected ':' after object key");
                return false;
            }
            skip_ws();
            JsonValue val;
            if (!parse_value(val, depth + 1, err)) return false;
            out.obj_val.emplace_back(std::move(key), std::move(val));
            skip_ws();
            if (consume('}')) return true;
            if (!consume(',')) {
                err = make_error("Expected ',' or '}' in object");
                return false;
            }
        }
    }

    bool parse_value(JsonValue& out, int depth, std::string& err) {
        if (depth > kMaxJsonDepth) {
            err = make_error("Maximum JSON nesting depth exceeded");
            return false;
        }
        skip_ws();
        if (pos_ >= text_.size()) {
            err = make_error("Unexpected end of JSON input");
            return false;
        }
        const char ch = text_[pos_];
        if (ch == '{') return parse_object(out, depth, err);
        if (ch == '[') return parse_array(out, depth, err);
        if (ch == '"') {
            out.type = JsonValue::Type::String;
            return parse_string(out.str_val, err);
        }
        if (ch == 't') {
            if (!consume_literal("true")) { err = make_error("Invalid literal"); return false; }
            out.type = JsonValue::Type::Bool;
            out.bool_val = true;
            return true;
        }
        if (ch == 'f') {
            if (!consume_literal("false")) { err = make_error("Invalid literal"); return false; }
            out.type = JsonValue::Type::Bool;
            out.bool_val = false;
            return true;
        }
        if (ch == 'n') {
            if (!consume_literal("null")) { err = make_error("Invalid literal"); return false; }
            out.type = JsonValue::Type::Null;
            return true;
        }
        if (ch == '-' || std::isdigit(static_cast<unsigned char>(ch))) {
            out.type = JsonValue::Type::Number;
            return parse_number(out.num_val, err);
        }
        err = make_error("Unexpected character");
        return false;
    }
};

struct LightingPreset {
    bool has_sun = false;
    Vec3 sun{-0.460179f, 0.664703f, 0.562441f};
    bool has_sky = false;
    float sky = 1.0f;
    bool has_sun_direct = false;
    float sun_direct = 0.0f;
    bool has_haze = false;
    float haze = 0.0f;
    bool has_exposure = false;
    float exposure = 1.0f;
};

[[nodiscard]] bool read_vec3(const JsonValue& v, Vec3& out) noexcept {
    if (!v.is_array() || v.arr_val.size() < 3u) return false;
    if (!v.arr_val[0].is_number() || !v.arr_val[1].is_number() || !v.arr_val[2].is_number()) return false;
    out = Vec3(static_cast<float>(v.arr_val[0].num_val),
               static_cast<float>(v.arr_val[1].num_val),
               static_cast<float>(v.arr_val[2].num_val));
    return true;
}

bool read_float_field(const JsonValue& obj, std::string_view key, float& out) noexcept {
    const JsonValue* v = obj.find(key);
    if (!v || !v->is_number()) return false;
    out = static_cast<float>(v->num_val);
    return true;
}

bool read_int_field(const JsonValue& obj, std::string_view key, int& out) noexcept {
    const JsonValue* v = obj.find(key);
    if (!v || !v->is_number()) return false;
    out = static_cast<int>(std::llround(v->num_val));
    return true;
}

bool read_bool_field(const JsonValue& obj, std::string_view key, bool& out) noexcept {
    const JsonValue* v = obj.find(key);
    if (!v || !v->is_bool()) return false;
    out = v->bool_val;
    return true;
}

bool read_string_field(const JsonValue& obj, std::string_view key, std::string& out) {
    const JsonValue* v = obj.find(key);
    if (!v || !v->is_string()) return false;
    out = v->str_val;
    return true;
}

[[nodiscard]] EaseMode parse_ease(std::string_view s) noexcept {
    if (s == "linear") return EaseMode::Linear;
    if (s == "smoothstep" || s == "ease_in_out") return EaseMode::Smoothstep;
    if (s == "smootherstep") return EaseMode::Smootherstep;
    if (s == "ease_in") return EaseMode::EaseIn;
    if (s == "ease_out") return EaseMode::EaseOut;
    if (s == "cut") return EaseMode::Cut;
    return EaseMode::Smootherstep;
}

[[nodiscard]] float apply_ease(float u, EaseMode mode) noexcept {
    u = clampf(u, 0.0f, 1.0f);
    switch (mode) {
        case EaseMode::Linear: return u;
        case EaseMode::Smoothstep: return u * u * (3.0f - 2.0f * u);
        case EaseMode::Smootherstep: return u * u * u * (u * (u * 6.0f - 15.0f) + 10.0f);
        case EaseMode::EaseIn: return u * u * u;
        case EaseMode::EaseOut: {
            const float inv = 1.0f - u;
            return 1.0f - inv * inv * inv;
        }
        case EaseMode::Cut: return (u >= 1.0f) ? 1.0f : 0.0f;
    }
    return u;
}

[[nodiscard]] float wrap_pi(float angle) noexcept {
    while (angle > kPi) angle -= kTwoPi;
    while (angle < -kPi) angle += kTwoPi;
    return angle;
}

[[nodiscard]] float catmull_rom_scalar(float p0, float p1, float p2, float p3, float t) noexcept {
    const float t2 = t * t;
    const float t3 = t2 * t;
    return 0.5f * ((2.0f * p1) +
                   (-p0 + p2) * t +
                   (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
                   (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
}

[[nodiscard]] Vec3 catmull_rom_vec3(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& p3, float t) noexcept {
    return Vec3(
        catmull_rom_scalar(p0.x, p1.x, p2.x, p3.x, t),
        catmull_rom_scalar(p0.y, p1.y, p2.y, p3.y, t),
        catmull_rom_scalar(p0.z, p1.z, p2.z, p3.z, t));
}

[[nodiscard]] OrbitCamera orbit_from_look_at(const Vec3& eye, const Vec3& target, float fov) noexcept {
    OrbitCamera cam{};
    cam.target = target;
    const Vec3 diff = eye - target;
    const float dist = std::max(0.05f, length(diff));
    cam.distance = dist;
    cam.yaw = std::atan2(diff.x, diff.z);
    cam.pitch = std::asin(clampf(diff.y / dist, -0.9999f, 0.9999f));
    cam.fov_deg = clampf(fov, 10.0f, 120.0f);
    return cam;
}

[[nodiscard]] Vec3 eye_from_orbit(const Vec3& target, float yaw, float pitch, float distance) noexcept {
    const float cp = std::cos(pitch);
    return target + Vec3(
        std::sin(yaw) * cp * distance,
        std::sin(pitch) * distance,
        std::cos(yaw) * cp * distance);
}

void parse_lighting_fields(const JsonValue& obj, LightingPreset& lp) noexcept {
    Vec3 sun{};
    if (const JsonValue* sv = obj.find("sun"); sv && read_vec3(*sv, sun) && length_sq(sun) > 1e-8f) {
        lp.has_sun = true;
        lp.sun = normalize(sun);
    }
    if (read_float_field(obj, "sky", lp.sky)) lp.has_sky = true;
    if (read_float_field(obj, "sun_direct", lp.sun_direct)) lp.has_sun_direct = true;
    if (read_float_field(obj, "haze", lp.haze)) lp.has_haze = true;
    if (read_float_field(obj, "exposure", lp.exposure)) lp.has_exposure = true;
}

[[nodiscard]] CameraSample sample_from_keyframe(const CameraKeyframe& kf, bool is_cut) noexcept {
    CameraSample s{};
    s.camera.target = kf.target;
    s.camera.yaw = kf.yaw;
    s.camera.pitch = kf.pitch;
    s.camera.distance = kf.distance;
    s.camera.fov_deg = kf.fov;
    s.has_lighting = kf.has_lighting;
    s.sun = kf.sun;
    s.sky = kf.sky;
    s.sun_direct = kf.sun_direct;
    s.haze = kf.haze;
    s.exposure = kf.exposure;
    s.is_cut = is_cut;
    return s;
}

} // namespace

float CameraScript::duration() const noexcept {
    if (keyframes.empty()) return 0.0f;
    return keyframes.back().t_depart;
}

CameraSample CameraScript::evaluate(float time_sec) const noexcept {
    if (keyframes.empty()) return CameraSample{};
    if (keyframes.size() == 1u) return sample_from_keyframe(keyframes.front(), false);

    const float total_dur = duration();
    float t = time_sec;
    if (total_dur <= 1e-6f) {
        return sample_from_keyframe(keyframes.back(), false);
    }
    if (loop) {
        t = std::fmod(t, total_dur);
        if (t < 0.0f) t += total_dur;
    } else {
        t = clampf(t, 0.0f, total_dur);
    }

    if (t <= keyframes.front().t_depart) {
        return sample_from_keyframe(keyframes.front(), false);
    }

    const size_t n = keyframes.size();
    for (size_t i = 0; i + 1u < n; ++i) {
        const CameraKeyframe& a = keyframes[i];
        const CameraKeyframe& b = keyframes[i + 1u];

        // If the following keyframe is a zero-duration cut at or before t, let the cut take precedence.
        if (i + 2u < n && keyframes[i + 2u].ease == EaseMode::Cut &&
            keyframes[i + 2u].t_arrive <= t + 1e-5f) {
            continue;
        }

        if (t <= b.t_arrive) {
            if (b.ease == EaseMode::Cut) {
                if (t < b.t_arrive - 1e-6f) {
                    return sample_from_keyframe(a, false);
                }
                return sample_from_keyframe(b, true);
            }
            const float seg_len = b.t_arrive - a.t_depart;
            if (seg_len <= 1e-6f) {
                return sample_from_keyframe(b, false);
            }
            const float raw_u = clampf((t - a.t_depart) / seg_len, 0.0f, 1.0f);
            const float u = apply_ease(raw_u, b.ease);

            const bool use_spline = (interpolation == SplineMode::CatmullRom);
            const bool a_has_hold = (a.t_depart - a.t_arrive) > 1e-4f;
            const bool b_has_hold = (b.t_depart - b.t_arrive) > 1e-4f;
            const bool isolate_prev = !use_spline || i == 0u || a.ease == EaseMode::Cut || a_has_hold;
            const bool isolate_next = !use_spline || (i + 2u >= n) || b.ease == EaseMode::Cut || b_has_hold ||
                                      (keyframes[i + 2u].ease == EaseMode::Cut);

            const CameraKeyframe& p0 = isolate_prev ? a : keyframes[i - 1u];
            const CameraKeyframe& p3 = isolate_next ? b : keyframes[i + 2u];

            CameraSample out{};
            if (a.mode == CameraKeyMode::Orbit && b.mode == CameraKeyMode::Orbit) {
                // Unwrap yaw across +/-pi along the shortest angular arc.
                const float y1 = a.yaw;
                const float y2 = y1 + wrap_pi(b.yaw - y1);
                const float y0 = isolate_prev ? y1 : (y1 + wrap_pi(p0.yaw - y1));
                const float y3 = isolate_next ? y2 : (y2 + wrap_pi(p3.yaw - y2));

                if (use_spline) {
                    out.camera.target = catmull_rom_vec3(p0.target, a.target, b.target, p3.target, u);
                    out.camera.yaw = catmull_rom_scalar(y0, y1, y2, y3, u);
                    out.camera.pitch = clampf(catmull_rom_scalar(p0.pitch, a.pitch, b.pitch, p3.pitch, u), -1.45f, 1.45f);
                    out.camera.distance = std::max(0.05f, catmull_rom_scalar(p0.distance, a.distance, b.distance, p3.distance, u));
                    out.camera.fov_deg = clampf(catmull_rom_scalar(p0.fov, a.fov, b.fov, p3.fov, u), 10.0f, 120.0f);
                } else {
                    out.camera.target = lerp(a.target, b.target, u);
                    out.camera.yaw = y1 + (y2 - y1) * u;
                    out.camera.pitch = clampf(lerpf(a.pitch, b.pitch, u), -1.45f, 1.45f);
                    out.camera.distance = std::max(0.05f, lerpf(a.distance, b.distance, u));
                    out.camera.fov_deg = clampf(lerpf(a.fov, b.fov, u), 10.0f, 120.0f);
                }
            } else {
                const Vec3 eye = use_spline
                                     ? catmull_rom_vec3(p0.eye, a.eye, b.eye, p3.eye, u)
                                     : lerp(a.eye, b.eye, u);
                const Vec3 tgt = use_spline
                                     ? catmull_rom_vec3(p0.target, a.target, b.target, p3.target, u)
                                     : lerp(a.target, b.target, u);
                const float fov = use_spline
                                      ? catmull_rom_scalar(p0.fov, a.fov, b.fov, p3.fov, u)
                                      : lerpf(a.fov, b.fov, u);
                out.camera = orbit_from_look_at(eye, tgt, fov);
            }

            if (a.has_lighting || b.has_lighting) {
                const CameraKeyframe& la = a.has_lighting ? a : b;
                const CameraKeyframe& lb = b.has_lighting ? b : a;
                out.has_lighting = true;
                const Vec3 blended_sun = lerp(la.sun, lb.sun, u);
                out.sun = (length_sq(blended_sun) > 1e-8f) ? normalize(blended_sun) : la.sun;
                out.sky = std::max(0.0f, lerpf(la.sky, lb.sky, u));
                out.sun_direct = std::max(0.0f, lerpf(la.sun_direct, lb.sun_direct, u));
                out.haze = std::max(0.0f, lerpf(la.haze, lb.haze, u));
                out.exposure = std::max(0.05f, lerpf(la.exposure, lb.exposure, u));
            }
            out.is_cut = false;
            return out;
        }

        if (t <= b.t_depart) {
            const bool arrived_by_cut = (b.ease == EaseMode::Cut && t <= b.t_arrive + 0.05f);
            return sample_from_keyframe(b, arrived_by_cut);
        }
    }

    return sample_from_keyframe(keyframes.back(), false);
}

void CameraScript::apply_to(Scene& scene, float& exposure, float time_sec) const noexcept {
    const CameraSample sample = evaluate(time_sec);
    scene.camera = sample.camera;
    if (sample.has_lighting) {
        scene.sun_dir = sample.sun;
        scene.sky_intensity = sample.sky;
        scene.sun_direct = sample.sun_direct;
        scene.haze_density = sample.haze;
        exposure = sample.exposure;
    }
}

std::optional<CameraScript> parse_camera_script_json(std::string_view json_text,
                                                     std::string* out_error) {
    JsonValue root;
    std::string err;
    JsonParser parser(json_text);
    if (!parser.parse(root, err)) {
        if (out_error) *out_error = err;
        return std::nullopt;
    }
    if (!root.is_object()) {
        if (out_error) *out_error = "Camera script root must be a JSON object";
        return std::nullopt;
    }

    CameraScript script;
    read_string_field(root, "name", script.name);
    read_string_field(root, "scene_file", script.scene_file);
    read_string_field(root, "fallback_scene_file", script.fallback_scene_file);
    read_string_field(root, "preset", script.preset);
    read_float_field(root, "fps", script.fps);
    if (script.fps <= 0.0f) script.fps = 24.0f;
    read_int_field(root, "width", script.width);
    read_int_field(root, "height", script.height);
    read_int_field(root, "spp", script.spp);
    read_int_field(root, "bounces", script.bounces);
    read_int_field(root, "ground_res", script.ground_res);
    read_int_field(root, "tri_budget", script.tri_budget);
    read_bool_field(root, "loop", script.loop);

    std::string interp_str;
    if (read_string_field(root, "interpolation", interp_str)) {
        if (interp_str == "linear") script.interpolation = SplineMode::Linear;
        else script.interpolation = SplineMode::CatmullRom;
    }

    std::map<std::string, LightingPreset> presets;
    if (const JsonValue* lp_obj = root.find("lighting_presets"); lp_obj && lp_obj->is_object()) {
        for (const auto& kv : lp_obj->obj_val) {
            if (!kv.second.is_object()) continue;
            LightingPreset lp{};
            parse_lighting_fields(kv.second, lp);
            presets.emplace(kv.first, lp);
        }
    }

    const JsonValue* kfs_val = root.find("keyframes");
    if (!kfs_val || !kfs_val->is_array() || kfs_val->arr_val.empty()) {
        if (out_error) *out_error = "Camera script requires a non-empty 'keyframes' array";
        return std::nullopt;
    }

    bool any_lighting = false;
    Vec3 prev_sun{-0.460179f, 0.664703f, 0.562441f};
    float prev_sky = 1.0f;
    float prev_sun_direct = 0.0f;
    float prev_haze = 0.0f;
    float prev_exposure = 1.0f;

    script.keyframes.reserve(kfs_val->arr_val.size());
    for (size_t idx = 0; idx < kfs_val->arr_val.size(); ++idx) {
        const JsonValue& kv = kfs_val->arr_val[idx];
        if (!kv.is_object()) {
            if (out_error) *out_error = "Keyframe " + std::to_string(idx) + " must be an object";
            return std::nullopt;
        }

        CameraKeyframe kf{};
        if (idx == 0u) {
            float explicit_t = 0.0f;
            kf.t_arrive = read_float_field(kv, "t", explicit_t) ? std::max(0.0f, explicit_t) : 0.0f;
        } else {
            const float prev_depart = script.keyframes.back().t_depart;
            float explicit_t = 0.0f;
            float dur = 0.0f;
            if (read_float_field(kv, "t", explicit_t)) {
                kf.t_arrive = std::max(prev_depart, explicit_t);
            } else if (read_float_field(kv, "duration", dur)) {
                kf.t_arrive = prev_depart + std::max(0.0f, dur);
            } else {
                kf.t_arrive = prev_depart + 1.0f;
            }
        }
        float hold = 0.0f;
        if (read_float_field(kv, "hold", hold)) hold = std::max(0.0f, hold);
        kf.t_depart = kf.t_arrive + hold;

        bool cut_flag = false;
        std::string ease_str;
        if (read_bool_field(kv, "cut", cut_flag) && cut_flag) {
            kf.ease = EaseMode::Cut;
        } else if (read_string_field(kv, "ease", ease_str)) {
            kf.ease = parse_ease(ease_str);
        }

        const JsonValue* cam_obj = kv.find("camera");
        if (!cam_obj || !cam_obj->is_object()) {
            if (out_error) *out_error = "Keyframe " + std::to_string(idx) + " missing 'camera' object";
            return std::nullopt;
        }
        std::string mode_str;
        read_string_field(*cam_obj, "mode", mode_str);
        read_float_field(*cam_obj, "fov", kf.fov);
        kf.fov = clampf(kf.fov, 10.0f, 120.0f);

        if (mode_str == "look_at") {
            kf.mode = CameraKeyMode::LookAt;
            const JsonValue* eye_v = cam_obj->find("eye");
            const JsonValue* tgt_v = cam_obj->find("target");
            if (!eye_v || !read_vec3(*eye_v, kf.eye) || !tgt_v || !read_vec3(*tgt_v, kf.target)) {
                if (out_error) *out_error = "Keyframe " + std::to_string(idx) + " look_at requires eye and target [x,y,z]";
                return std::nullopt;
            }
            const OrbitCamera oc = orbit_from_look_at(kf.eye, kf.target, kf.fov);
            kf.yaw = oc.yaw;
            kf.pitch = oc.pitch;
            kf.distance = oc.distance;
        } else {
            kf.mode = CameraKeyMode::Orbit;
            const JsonValue* tgt_v = cam_obj->find("target");
            if (!tgt_v || !read_vec3(*tgt_v, kf.target)) {
                if (out_error) *out_error = "Keyframe " + std::to_string(idx) + " orbit requires target [x,y,z]";
                return std::nullopt;
            }
            read_float_field(*cam_obj, "yaw", kf.yaw);
            read_float_field(*cam_obj, "pitch", kf.pitch);
            kf.pitch = clampf(kf.pitch, -1.45f, 1.45f);
            read_float_field(*cam_obj, "distance", kf.distance);
            kf.distance = std::max(0.05f, kf.distance);
            kf.eye = eye_from_orbit(kf.target, kf.yaw, kf.pitch, kf.distance);
        }

        // Resolve optional lighting preset + direct overrides on this keyframe.
        bool kf_lit = false;
        LightingPreset combined{};
        std::string lighting_name;
        if (read_string_field(kv, "lighting", lighting_name)) {
            auto it = presets.find(lighting_name);
            if (it == presets.end()) {
                if (out_error) *out_error = "Keyframe " + std::to_string(idx) + " references unknown lighting preset '" + lighting_name + "'";
                return std::nullopt;
            }
            combined = it->second;
            kf_lit = true;
        }
        LightingPreset overrides{};
        parse_lighting_fields(kv, overrides);
        if (overrides.has_sun) { combined.has_sun = true; combined.sun = overrides.sun; kf_lit = true; }
        if (overrides.has_sky) { combined.has_sky = true; combined.sky = overrides.sky; kf_lit = true; }
        if (overrides.has_sun_direct) { combined.has_sun_direct = true; combined.sun_direct = overrides.sun_direct; kf_lit = true; }
        if (overrides.has_haze) { combined.has_haze = true; combined.haze = overrides.haze; kf_lit = true; }
        if (overrides.has_exposure) { combined.has_exposure = true; combined.exposure = overrides.exposure; kf_lit = true; }

        if (kf_lit || any_lighting) {
            any_lighting = true;
            kf.has_lighting = true;
            kf.sun = combined.has_sun ? combined.sun : prev_sun;
            kf.sky = combined.has_sky ? combined.sky : prev_sky;
            kf.sun_direct = combined.has_sun_direct ? combined.sun_direct : prev_sun_direct;
            kf.haze = combined.has_haze ? combined.haze : prev_haze;
            kf.exposure = combined.has_exposure ? combined.exposure : prev_exposure;
            prev_sun = kf.sun;
            prev_sky = kf.sky;
            prev_sun_direct = kf.sun_direct;
            prev_haze = kf.haze;
            prev_exposure = kf.exposure;
        }

        script.keyframes.push_back(std::move(kf));
    }

    // Back-fill lighting onto earlier keyframes if only later keyframes specified lighting.
    if (any_lighting) {
        size_t first_lit = 0;
        while (first_lit < script.keyframes.size() && !script.keyframes[first_lit].has_lighting) {
            ++first_lit;
        }
        if (first_lit < script.keyframes.size()) {
            const CameraKeyframe& ref = script.keyframes[first_lit];
            for (size_t i = 0; i < first_lit; ++i) {
                script.keyframes[i].has_lighting = true;
                script.keyframes[i].sun = ref.sun;
                script.keyframes[i].sky = ref.sky;
                script.keyframes[i].sun_direct = ref.sun_direct;
                script.keyframes[i].haze = ref.haze;
                script.keyframes[i].exposure = ref.exposure;
            }
        }
    }

    if (script.width <= 0) script.width = 800;
    if (script.height <= 0) script.height = 450;
    if (script.spp <= 0) script.spp = 32;
    if (script.bounces <= 0) script.bounces = 6;
    if (script.ground_res <= 0) script.ground_res = 2048;
    if (script.tri_budget < 2000) script.tri_budget = 1850000;
    return script;
}

std::optional<CameraScript> load_camera_script_file(const std::string& path,
                                                    std::string* out_error) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        if (out_error) *out_error = "Failed to open camera script: " + path;
        return std::nullopt;
    }
    const std::string text((std::istreambuf_iterator<char>(ifs)),
                           std::istreambuf_iterator<char>());
    return parse_camera_script_json(text, out_error);
}

} // namespace rt
