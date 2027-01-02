#include "scene/camera_script.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#ifndef __wasm__
#include <fstream>
#endif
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

[[nodiscard]] Vec3 centripetal_catmull_rom_vec3(const Vec3& p0,
                                                const Vec3& p1,
                                                const Vec3& p2,
                                                const Vec3& p3,
                                                float u) noexcept {
    const float t0 = 0.0f;
    const float t1 = t0 + std::max(std::sqrt(length(p1 - p0)), 1e-4f);
    const float t2 = t1 + std::max(std::sqrt(length(p2 - p1)), 1e-4f);
    const float t3 = t2 + std::max(std::sqrt(length(p3 - p2)), 1e-4f);
    const float t = lerpf(t1, t2, clampf(u, 0.0f, 1.0f));
    const Vec3 a1 = p0 * ((t1 - t) / (t1 - t0)) + p1 * ((t - t0) / (t1 - t0));
    const Vec3 a2 = p1 * ((t2 - t) / (t2 - t1)) + p2 * ((t - t1) / (t2 - t1));
    const Vec3 a3 = p2 * ((t3 - t) / (t3 - t2)) + p3 * ((t - t2) / (t3 - t2));
    const Vec3 b1 = a1 * ((t2 - t) / (t2 - t0)) + a2 * ((t - t0) / (t2 - t0));
    const Vec3 b2 = a2 * ((t3 - t) / (t3 - t1)) + a3 * ((t - t1) / (t3 - t1));
    return b1 * ((t2 - t) / (t2 - t1)) + b2 * ((t - t1) / (t2 - t1));
}

[[nodiscard]] Vec3 eval_spline_vec3(const Vec3& p0,
                                    const Vec3& p1,
                                    const Vec3& p2,
                                    const Vec3& p3,
                                    float u,
                                    SplineMode mode) noexcept {
    if (mode == SplineMode::Linear) return lerp(p1, p2, u);
    if (mode == SplineMode::CentripetalCatmullRom) return centripetal_catmull_rom_vec3(p0, p1, p2, p3, u);
    return catmull_rom_vec3(p0, p1, p2, p3, u);
}

[[nodiscard]] float eval_continuous_progress(float local_t,
                                             float move_dur,
                                             float start_ease,
                                             float end_ease) noexcept {
    if (move_dur <= 1e-6f) return 1.0f;
    const float t = clampf(local_t, 0.0f, move_dur);
    float ta = std::max(0.0f, start_ease);
    float tb = std::max(0.0f, end_ease);
    if (ta + tb > move_dur) {
        const float sc = move_dur / (ta + tb);
        ta *= sc;
        tb *= sc;
    }
    const float total_int = move_dur - 0.5f * ta - 0.5f * tb;
    if (total_int <= 1e-6f) return clampf(t / move_dur, 0.0f, 1.0f);

    float dist = 0.0f;
    if (ta > 1e-6f && t < ta) {
        dist = 0.5f * t - (ta / (2.0f * kPi)) * std::sin(kPi * t / ta);
    } else if (t <= move_dur - tb) {
        dist = 0.5f * ta + (t - ta);
    } else {
        const float r = t - (move_dur - tb);
        dist = 0.5f * ta + (move_dur - ta - tb);
        if (tb > 1e-6f) {
            dist += 0.5f * r + (tb / (2.0f * kPi)) * std::sin(kPi * r / tb);
        }
    }
    return clampf(dist / total_int, 0.0f, 1.0f);
}

[[nodiscard]] Vec3 eval_run_eye(const std::vector<CameraCheckpoint>& cps,
                                const ContinuousRun& run,
                                size_t seg_idx,
                                float u,
                                SplineMode mode,
                                bool closed_loop) noexcept {
    const size_t a = run.cp_start + seg_idx;
    const size_t b = a + 1u;
    const Vec3 p1 = cps[a].eye;
    const Vec3 p2 = cps[b].eye;
    const Vec3 p0 = (a == run.cp_start)
                        ? (closed_loop ? cps[run.cp_end - 1u].eye : (p1 * 2.0f - p2))
                        : cps[a - 1u].eye;
    const Vec3 p3 = (b == run.cp_end)
                        ? (closed_loop ? cps[run.cp_start + 1u].eye : (p2 * 2.0f - p1))
                        : cps[b + 1u].eye;
    return eval_spline_vec3(p0, p1, p2, p3, u, mode);
}

[[nodiscard]] Vec3 eval_run_target(const std::vector<CameraCheckpoint>& cps,
                                   const ContinuousRun& run,
                                   size_t seg_idx,
                                   float u,
                                   SplineMode mode,
                                   bool closed_loop) noexcept {
    const size_t a = run.cp_start + seg_idx;
    const size_t b = a + 1u;
    const Vec3 p1 = cps[a].target;
    const Vec3 p2 = cps[b].target;
    Vec3 p0 = p1 * 2.0f - p2;
    if (a > run.cp_start && cps[a - 1u].has_target) {
        p0 = cps[a - 1u].target;
    } else if (a == run.cp_start && closed_loop && cps[run.cp_end - 1u].has_target) {
        p0 = cps[run.cp_end - 1u].target;
    }
    Vec3 p3 = p2 * 2.0f - p1;
    if (b < run.cp_end && cps[b + 1u].has_target) {
        p3 = cps[b + 1u].target;
    } else if (b == run.cp_end && closed_loop && cps[run.cp_start + 1u].has_target) {
        p3 = cps[run.cp_start + 1u].target;
    }
    return eval_spline_vec3(p0, p1, p2, p3, u, mode);
}

[[nodiscard]] OrbitCamera orbit_from_look_at(const Vec3& eye, const Vec3& target, float fov) noexcept;

[[nodiscard]] CameraSample sample_from_checkpoint(const CameraCheckpoint& cp,
                                                  const Vec3& target,
                                                  bool is_cut) noexcept {
    CameraSample s{};
    s.camera = orbit_from_look_at(cp.eye, target, cp.fov);
    s.has_lighting = cp.has_lighting;
    s.sun = cp.sun;
    s.sky = cp.sky;
    s.sun_direct = cp.sun_direct;
    s.haze = cp.haze;
    s.exposure = cp.exposure;
    s.is_cut = is_cut;
    return s;
}

[[nodiscard]] Vec3 sample_run_eye_at_arc_s(const ContinuousRun& run, float target_s) noexcept {
    const auto& smp = run.samples;
    if (smp.empty()) return Vec3{};
    if (smp.size() == 1u) return smp.front().eye;
    if (target_s <= 0.0f) return smp.front().eye;
    if (target_s > run.total_s) {
        Vec3 dir{0.0f, 0.0f, -1.0f};
        for (size_t i = smp.size() - 1u; i >= 1u; --i) {
            const Vec3 d = smp[i].eye - smp[i - 1u].eye;
            if (length_sq(d) > 1e-8f) {
                dir = normalize(d);
                break;
            }
        }
        return smp.back().eye + dir * (target_s - run.total_s);
    }
    size_t lo = 0u;
    size_t hi = smp.size() - 1u;
    while (lo + 1u < hi) {
        const size_t mid = lo + (hi - lo) / 2u;
        if (smp[mid].s < target_s) lo = mid;
        else hi = mid;
    }
    const float span = smp[hi].s - smp[lo].s;
    const float alpha = (span > 1e-6f) ? clampf((target_s - smp[lo].s) / span, 0.0f, 1.0f) : 0.0f;
    return lerp(smp[lo].eye, smp[hi].eye, alpha);
}

[[nodiscard]] bool is_run_closed_loop(const CameraScript& sc, const ContinuousRun& run) noexcept {
    if (!sc.loop || sc.runs.size() != 1u || (run.cp_end - run.cp_start) < 2u) return false;
    return length(sc.checkpoints[run.cp_start].eye - sc.checkpoints[run.cp_end].eye) < 1e-3f;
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
    if (is_checkpoint_path) {
        if (checkpoints.empty()) return 0.0f;
        if (runs.empty()) return checkpoints.front().hold;
        return runs.back().t_end + checkpoints[runs.back().cp_end].hold;
    }
    if (keyframes.empty()) return 0.0f;
    return keyframes.back().t_depart;
}

CameraSample CameraScript::evaluate(float time_sec) const noexcept {
    if (is_checkpoint_path) {
        if (checkpoints.empty()) return CameraSample{};
        if (runs.empty() || checkpoints.size() == 1u) {
            const auto& cp = checkpoints.front();
            const Vec3 tgt = cp.has_target ? cp.target : (cp.eye + Vec3(0.0f, 0.0f, -1.0f) * cp.look_ahead + cp.look_offset);
            return sample_from_checkpoint(cp, tgt, false);
        }

        const float total_dur = duration();
        float t = time_sec;
        if (total_dur <= 1e-6f) {
            const auto& last_run = runs.back();
            const auto& last_cp = checkpoints[last_run.cp_end];
            const Vec3 tgt = last_cp.has_target
                                 ? last_cp.target
                                 : (sample_run_eye_at_arc_s(last_run, last_run.total_s + last_cp.look_ahead) + last_cp.look_offset);
            return sample_from_checkpoint(last_cp, tgt, false);
        }
        if (loop) {
            t = std::fmod(t, total_dur);
            if (t < 0.0f) t += total_dur;
        } else {
            t = clampf(t, 0.0f, total_dur);
        }

        const auto eval_run_at = [&](const ContinuousRun& run, float local_t, bool arrived_cut) -> CameraSample {
            const float move_dur = run.t_end - run.t_start;
            const float progress = eval_continuous_progress(local_t, move_dur, run.start_ease, run.end_ease);
            const float target_w_s = progress * run.total_w_s;
            const auto& smp = run.samples;

            size_t seg_idx = 0u;
            float u = 0.0f;
            float cur_s = 0.0f;
            if (smp.size() >= 2u) {
                size_t lo = 0u;
                size_t hi = smp.size() - 1u;
                while (lo + 1u < hi) {
                    const size_t mid = lo + (hi - lo) / 2u;
                    if (smp[mid].w_s < target_w_s) lo = mid;
                    else hi = mid;
                }
                const float span = smp[hi].w_s - smp[lo].w_s;
                const float alpha = (span > 1e-6f) ? clampf((target_w_s - smp[lo].w_s) / span, 0.0f, 1.0f) : 0.0f;
                cur_s = lerpf(smp[lo].s, smp[hi].s, alpha);
                if (smp[lo].seg_idx == smp[hi].seg_idx) {
                    seg_idx = smp[lo].seg_idx;
                    u = lerpf(smp[lo].u, smp[hi].u, alpha);
                } else {
                    seg_idx = smp[hi].seg_idx;
                    u = lerpf(0.0f, smp[hi].u, alpha);
                }
            }

            const bool closed = is_run_closed_loop(*this, run);
            const Vec3 eye = eval_run_eye(checkpoints, run, seg_idx, u, interpolation, closed);
            const auto& cpa = checkpoints[run.cp_start + seg_idx];
            const auto& cpb = checkpoints[run.cp_start + seg_idx + 1u];
            const float fov = clampf(lerpf(cpa.fov, cpb.fov, u), 10.0f, 120.0f);
            const float look_ahead = std::max(0.1f, lerpf(cpa.look_ahead, cpb.look_ahead, u));
            const Vec3 look_off = lerp(cpa.look_offset, cpb.look_offset, u);
            const Vec3 auto_target = sample_run_eye_at_arc_s(run, cur_s + look_ahead) + look_off;

            Vec3 target = auto_target;
            if (cpa.has_target && cpb.has_target) {
                target = eval_run_target(checkpoints, run, seg_idx, u, interpolation, closed);
            } else if (cpa.has_target || cpb.has_target) {
                const float sm = u * u * (3.0f - 2.0f * u);
                target = cpa.has_target ? lerp(cpa.target, auto_target, sm)
                                        : lerp(auto_target, cpb.target, sm);
            }

            CameraSample out{};
            out.camera = orbit_from_look_at(eye, target, fov);
            if (cpa.has_lighting || cpb.has_lighting) {
                const auto& la = cpa.has_lighting ? cpa : cpb;
                const auto& lb = cpb.has_lighting ? cpb : cpa;
                out.has_lighting = true;
                const Vec3 blended_sun = lerp(la.sun, lb.sun, u);
                out.sun = (length_sq(blended_sun) > 1e-8f) ? normalize(blended_sun) : la.sun;
                out.sky = std::max(0.0f, lerpf(la.sky, lb.sky, u));
                out.sun_direct = std::max(0.0f, lerpf(la.sun_direct, lb.sun_direct, u));
                out.haze = std::max(0.0f, lerpf(la.haze, lb.haze, u));
                out.exposure = std::max(0.05f, lerpf(la.exposure, lb.exposure, u));
            }
            out.is_cut = arrived_cut;
            return out;
        };

        for (size_t ri = 0u; ri < runs.size(); ++ri) {
            const auto& run = runs[ri];
            if (t < run.t_start) {
                const bool is_cut_here = (ri > 0u && checkpoints[run.cp_start].cut && t >= run.t_start - checkpoints[run.cp_start].hold - 1e-5f);
                return eval_run_at(run, 0.0f, is_cut_here);
            }
            if (t <= run.t_end) {
                const bool is_cut_start = (ri > 0u && checkpoints[run.cp_start].cut && t <= run.t_start + 1e-4f);
                return eval_run_at(run, t - run.t_start, is_cut_start);
            }
            const float end_hold = checkpoints[run.cp_end].hold;
            if (t <= run.t_end + end_hold) {
                return eval_run_at(run, run.t_end - run.t_start, false);
            }
        }
        const auto& last_run = runs.back();
        return eval_run_at(last_run, last_run.t_end - last_run.t_start, false);
    }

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

            const bool use_spline = (interpolation != SplineMode::Linear);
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
                    out.camera.target = eval_spline_vec3(p0.target, a.target, b.target, p3.target, u, interpolation);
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
                const Vec3 eye = eval_spline_vec3(p0.eye, a.eye, b.eye, p3.eye, u, interpolation);
                const Vec3 tgt = eval_spline_vec3(p0.target, a.target, b.target, p3.target, u, interpolation);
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
    const bool has_interp = read_string_field(root, "interpolation", interp_str);
    if (has_interp) {
        if (interp_str == "linear") script.interpolation = SplineMode::Linear;
        else if (interp_str == "centripetal_catmull_rom") script.interpolation = SplineMode::CentripetalCatmullRom;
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

    // Continuous multi-checkpoint arc-length path schema ("checkpoints").
    if (const JsonValue* cps_val = root.find("checkpoints"); cps_val != nullptr) {
        if (!cps_val->is_array() || cps_val->arr_val.empty()) {
            if (out_error) *out_error = "Camera script 'checkpoints' must be a non-empty array";
            return std::nullopt;
        }
        script.is_checkpoint_path = true;
        if (!has_interp) {
            script.interpolation = SplineMode::CentripetalCatmullRom;
        }
        read_float_field(root, "duration", script.path_duration);
        read_float_field(root, "speed", script.path_speed);
        read_float_field(root, "start_ease", script.start_ease);
        read_float_field(root, "end_ease", script.end_ease);
        read_float_field(root, "look_ahead", script.default_look_ahead);
        script.default_look_ahead = std::max(0.1f, script.default_look_ahead);
        float default_fov = 45.0f;
        read_float_field(root, "fov", default_fov);
        default_fov = clampf(default_fov, 10.0f, 120.0f);
        float y_off = -0.05f;
        if (read_float_field(root, "target_y_offset", y_off)) {
            script.default_look_offset = Vec3(0.0f, y_off, 0.0f);
        }
        if (const JsonValue* lo_v = root.find("look_offset"); lo_v) {
            (void)read_vec3(*lo_v, script.default_look_offset);
        }

        bool any_lighting = false;
        Vec3 prev_sun{-0.460179f, 0.664703f, 0.562441f};
        float prev_sky = 1.0f;
        float prev_sun_direct = 0.0f;
        float prev_haze = 0.0f;
        float prev_exposure = 1.0f;

        script.checkpoints.reserve(cps_val->arr_val.size());
        for (size_t idx = 0u; idx < cps_val->arr_val.size(); ++idx) {
            const JsonValue& cv = cps_val->arr_val[idx];
            if (!cv.is_object()) {
                if (out_error) *out_error = "Checkpoint " + std::to_string(idx) + " must be an object";
                return std::nullopt;
            }
            CameraCheckpoint cp{};
            read_string_field(cv, "label", cp.label);
            const JsonValue* eye_v = cv.find("eye");
            if (!eye_v) eye_v = cv.find("pos");
            if (!eye_v || !read_vec3(*eye_v, cp.eye)) {
                if (out_error) *out_error = "Checkpoint " + std::to_string(idx) + " requires eye (or pos) [x,y,z]";
                return std::nullopt;
            }
            if (const JsonValue* tgt_v = cv.find("target"); tgt_v && read_vec3(*tgt_v, cp.target)) {
                cp.has_target = true;
            }
            cp.look_offset = script.default_look_offset;
            if (const JsonValue* lo_v = cv.find("look_offset"); lo_v) {
                (void)read_vec3(*lo_v, cp.look_offset);
            }
            cp.look_ahead = script.default_look_ahead;
            read_float_field(cv, "look_ahead", cp.look_ahead);
            cp.look_ahead = std::max(0.1f, cp.look_ahead);
            cp.fov = default_fov;
            read_float_field(cv, "fov", cp.fov);
            cp.fov = clampf(cp.fov, 10.0f, 120.0f);
            read_float_field(cv, "speed_scale", cp.speed_scale);
            cp.speed_scale = std::max(0.05f, cp.speed_scale);
            read_float_field(cv, "hold", cp.hold);
            cp.hold = std::max(0.0f, cp.hold);
            read_bool_field(cv, "cut", cp.cut);

            bool cp_lit = false;
            LightingPreset combined{};
            std::string lighting_name;
            if (read_string_field(cv, "lighting", lighting_name)) {
                auto it = presets.find(lighting_name);
                if (it == presets.end()) {
                    if (out_error) *out_error = "Checkpoint " + std::to_string(idx) + " references unknown lighting preset '" + lighting_name + "'";
                    return std::nullopt;
                }
                combined = it->second;
                cp_lit = true;
            }
            LightingPreset overrides{};
            parse_lighting_fields(cv, overrides);
            if (overrides.has_sun) { combined.has_sun = true; combined.sun = overrides.sun; cp_lit = true; }
            if (overrides.has_sky) { combined.has_sky = true; combined.sky = overrides.sky; cp_lit = true; }
            if (overrides.has_sun_direct) { combined.has_sun_direct = true; combined.sun_direct = overrides.sun_direct; cp_lit = true; }
            if (overrides.has_haze) { combined.has_haze = true; combined.haze = overrides.haze; cp_lit = true; }
            if (overrides.has_exposure) { combined.has_exposure = true; combined.exposure = overrides.exposure; cp_lit = true; }

            if (cp_lit || any_lighting) {
                any_lighting = true;
                cp.has_lighting = true;
                cp.sun = combined.has_sun ? combined.sun : prev_sun;
                cp.sky = combined.has_sky ? combined.sky : prev_sky;
                cp.sun_direct = combined.has_sun_direct ? combined.sun_direct : prev_sun_direct;
                cp.haze = combined.has_haze ? combined.haze : prev_haze;
                cp.exposure = combined.has_exposure ? combined.exposure : prev_exposure;
                prev_sun = cp.sun;
                prev_sky = cp.sky;
                prev_sun_direct = cp.sun_direct;
                prev_haze = cp.haze;
                prev_exposure = cp.exposure;
            }

            script.checkpoints.push_back(std::move(cp));
        }

        if (any_lighting) {
            size_t first_lit = 0u;
            while (first_lit < script.checkpoints.size() && !script.checkpoints[first_lit].has_lighting) {
                ++first_lit;
            }
            if (first_lit < script.checkpoints.size()) {
                const CameraCheckpoint& ref = script.checkpoints[first_lit];
                for (size_t i = 0u; i < first_lit; ++i) {
                    script.checkpoints[i].has_lighting = true;
                    script.checkpoints[i].sun = ref.sun;
                    script.checkpoints[i].sky = ref.sky;
                    script.checkpoints[i].sun_direct = ref.sun_direct;
                    script.checkpoints[i].haze = ref.haze;
                    script.checkpoints[i].exposure = ref.exposure;
                }
            }
        }

        // Partition into continuous runs, splitting only on explicit cut or non-zero hold.
        const size_t ncp = script.checkpoints.size();
        auto push_run = [&](size_t s_idx, size_t e_idx) {
            ContinuousRun run{};
            run.cp_start = s_idx;
            run.cp_end = e_idx;
            script.runs.push_back(std::move(run));
        };
        if (ncp >= 2u) {
            size_t r_start = 0u;
            for (size_t i = 1u; i < ncp; ++i) {
                if (script.checkpoints[i].cut) {
                    if (i - 1u > r_start) {
                        push_run(r_start, i - 1u);
                    }
                    r_start = i;
                } else if (script.checkpoints[i].hold > 0.0f && i + 1u < ncp) {
                    push_run(r_start, i);
                    r_start = i;
                }
            }
            if (ncp - 1u > r_start) {
                push_run(r_start, ncp - 1u);
            }
        }

        // Build arc-length & speed-weighted tables (32 subdivisions per segment).
        constexpr int kStepsPerSeg = 32;
        float sum_w_s = 0.0f;
        for (auto& run : script.runs) {
            const bool closed = is_run_closed_loop(script, run);
            const size_t nseg = run.cp_end - run.cp_start;
            run.samples.reserve(nseg * static_cast<size_t>(kStepsPerSeg) + 1u);
            float acc_s = 0.0f;
            float acc_ws = 0.0f;
            Vec3 prev_eye = script.checkpoints[run.cp_start].eye;
            run.samples.push_back(PathArcSample{0.0f, 0.0f, 0u, 0.0f, prev_eye});
            for (size_t seg = 0u; seg < nseg; ++seg) {
                const float sa = script.checkpoints[run.cp_start + seg].speed_scale;
                const float sb = script.checkpoints[run.cp_start + seg + 1u].speed_scale;
                for (int k = 1; k <= kStepsPerSeg; ++k) {
                    const float u = static_cast<float>(k) / static_cast<float>(kStepsPerSeg);
                    const float u_mid = (static_cast<float>(k) - 0.5f) / static_cast<float>(kStepsPerSeg);
                    const Vec3 cur_eye = eval_run_eye(script.checkpoints, run, seg, u, script.interpolation, closed);
                    const float ds = length(cur_eye - prev_eye);
                    const float v_loc = std::max(0.05f, lerpf(sa, sb, u_mid));
                    acc_s += ds;
                    acc_ws += ds / v_loc;
                    run.samples.push_back(PathArcSample{acc_s, acc_ws, seg, u, cur_eye});
                    prev_eye = cur_eye;
                }
            }
            run.total_s = std::max(acc_s, 1e-5f);
            run.total_w_s = std::max(acc_ws, 1e-5f);
            run.start_ease = std::max(0.0f, script.start_ease);
            run.end_ease = std::max(0.0f, script.end_ease);
            sum_w_s += run.total_w_s;
        }

        // Solve timing for each continuous run.
        float total_holds = 0.0f;
        for (const auto& cp : script.checkpoints) total_holds += cp.hold;
        const float move_budget = (script.path_duration > 0.0f)
                                      ? std::max(0.01f, script.path_duration - total_holds)
                                      : 0.0f;
        const float cruise_spd = (script.path_speed > 0.0f) ? script.path_speed : 1.0f;
        float t_cursor = script.checkpoints.front().hold;
        for (size_t ri = 0u; ri < script.runs.size(); ++ri) {
            auto& run = script.runs[ri];
            if (ri > 0u && script.checkpoints[run.cp_start].cut) {
                t_cursor += script.checkpoints[run.cp_start].hold;
            }
            const float run_dur = (move_budget > 0.0f && sum_w_s > 1e-6f)
                                      ? (move_budget * (run.total_w_s / sum_w_s))
                                      : (run.total_w_s / cruise_spd + 0.5f * (run.start_ease + run.end_ease));
            run.t_start = t_cursor;
            run.t_end = t_cursor + std::max(0.01f, run_dur);
            t_cursor = run.t_end + script.checkpoints[run.cp_end].hold;
        }

        if (script.width <= 0) script.width = 800;
        if (script.height <= 0) script.height = 450;
        if (script.spp <= 0) script.spp = 32;
        if (script.bounces <= 0) script.bounces = 6;
        if (script.ground_res <= 0) script.ground_res = 2048;
        if (script.tri_budget < 2000) script.tri_budget = 1850000;
        return script;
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

#ifndef __wasm__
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
#endif

namespace {

std::string json_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 4u);
    for (char ch : s) {
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(ch) < 0x20u) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(static_cast<unsigned char>(ch)));
                    out += buf;
                } else {
                    out += ch;
                }
                break;
        }
    }
    return out;
}

} // namespace

std::string serialize_camera_snapshot_json(const Scene& scene,
                                           float exposure,
                                           int max_bounces,
                                           std::string_view name,
                                           std::string_view preset,
                                           std::string_view scene_file,
                                           std::string_view fallback_scene_file) {
    const Vec3 sun = (length_sq(scene.sun_dir) > 1e-8f)
                         ? normalize(scene.sun_dir)
                         : Vec3{-0.460179f, 0.664703f, 0.562441f};
    const int ground_res = std::max(256, scene.ground_tex_res);
    const int tri_budget = std::max(2000, scene.tri_budget);
    const int bounces = std::clamp(max_bounces, 1, 12);
    const std::string esc_name = json_escape(name);

    std::string out;
    out.reserve(768u);
    out += "{\n";
    out += "  \"version\": 1,\n";
    out += "  \"name\": \"" + esc_name + "\",\n";
    if (!preset.empty()) {
        out += "  \"preset\": \"" + json_escape(preset) + "\",\n";
    }
    if (!scene_file.empty()) {
        out += "  \"scene_file\": \"" + json_escape(scene_file) + "\",\n";
    }
    if (!fallback_scene_file.empty()) {
        out += "  \"fallback_scene_file\": \"" + json_escape(fallback_scene_file) + "\",\n";
    }

    char buf[1024];
    std::snprintf(buf, sizeof(buf),
                  "  \"fps\": 24,\n"
                  "  \"width\": 1280,\n"
                  "  \"height\": 720,\n"
                  "  \"spp\": 64,\n"
                  "  \"bounces\": %d,\n"
                  "  \"ground_res\": %d,\n"
                  "  \"tri_budget\": %d,\n"
                  "  \"loop\": false,\n"
                  "  \"interpolation\": \"catmull_rom\",\n"
                  "  \"keyframes\": [\n"
                  "    {\n"
                  "      \"t\": 0.0,\n"
                  "      \"hold\": 0.0,\n"
                  "      \"sun\": [%.6f, %.6f, %.6f],\n"
                  "      \"sky\": %.4f,\n"
                  "      \"sun_direct\": %.4f,\n"
                  "      \"haze\": %.6f,\n"
                  "      \"exposure\": %.4f,\n"
                  "      \"camera\": {\n"
                  "        \"mode\": \"orbit\",\n"
                  "        \"target\": [%.6f, %.6f, %.6f],\n"
                  "        \"yaw\": %.6f,\n"
                  "        \"pitch\": %.6f,\n"
                  "        \"distance\": %.6f,\n"
                  "        \"fov\": %.3f\n"
                  "      }\n"
                  "    }\n"
                  "  ]\n"
                  "}\n",
                  bounces, ground_res, tri_budget,
                  static_cast<double>(sun.x), static_cast<double>(sun.y), static_cast<double>(sun.z),
                  static_cast<double>(scene.sky_intensity),
                  static_cast<double>(scene.sun_direct),
                  static_cast<double>(scene.haze_density),
                  static_cast<double>(exposure),
                  static_cast<double>(scene.camera.target.x),
                  static_cast<double>(scene.camera.target.y),
                  static_cast<double>(scene.camera.target.z),
                  static_cast<double>(scene.camera.yaw),
                  static_cast<double>(scene.camera.pitch),
                  static_cast<double>(scene.camera.distance),
                  static_cast<double>(scene.camera.fov_deg));
    out += buf;
    return out;
}

#ifndef __wasm__
bool write_camera_snapshot_json(const std::string& path,
                                const Scene& scene,
                                float exposure,
                                int max_bounces,
                                std::string_view name,
                                std::string_view preset,
                                std::string_view scene_file,
                                std::string_view fallback_scene_file,
                                std::string* out_error) {
    const std::string json = serialize_camera_snapshot_json(
        scene, exposure, max_bounces, name, preset, scene_file, fallback_scene_file);
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        if (out_error) *out_error = "Failed to open output file: " + path;
        return false;
    }
    ofs.write(json.data(), static_cast<std::streamsize>(json.size()));
    if (!ofs) {
        if (out_error) *out_error = "Failed to write output file: " + path;
        return false;
    }
    return true;
}

bool parse_camera_views_json(std::string_view json_text,
                             std::string_view default_preset,
                             std::vector<OfficialCameraView>& out_views,
                             std::string* out_error) {
    out_views.clear();
    JsonValue root;
    std::string err;
    JsonParser parser(json_text);
    if (!parser.parse(root, err)) {
        if (out_error) *out_error = err;
        return false;
    }
    if (!root.is_object()) {
        if (out_error) *out_error = "Views catalog root must be a JSON object";
        return false;
    }

    LightingPreset default_lp{};
    int default_bounces = 0;
    if (const JsonValue* defs = root.find("defaults"); defs && defs->is_object()) {
        parse_lighting_fields(*defs, default_lp);
        (void)read_int_field(*defs, "bounces", default_bounces);
    }

    std::map<std::string, LightingPreset> presets_map;
    if (const JsonValue* lps = root.find("lighting_presets"); lps && lps->is_object()) {
        for (const auto& kv : lps->obj_val) {
            if (!kv.second.is_object()) continue;
            LightingPreset lp{};
            parse_lighting_fields(kv.second, lp);
            presets_map.emplace(kv.first, lp);
        }
    }

    const JsonValue* views_arr = root.find("views");
    if (!views_arr || !views_arr->is_array()) {
        if (out_error) *out_error = "Views catalog missing 'views' array";
        return false;
    }

    out_views.reserve(views_arr->arr_val.size());
    std::map<std::string, bool> seen_ids;
    for (const auto& item : views_arr->arr_val) {
        if (!item.is_object()) continue;
        std::string id;
        if (!read_string_field(item, "id", id) || id.empty()) continue;
        std::string id_lc = id;
        for (char& ch : id_lc) {
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch + ('a' - 'A'));
        }
        if (seen_ids.contains(id_lc)) {
            if (out_error) *out_error = "Duplicate official view id: " + id;
            out_views.clear();
            return false;
        }
        seen_ids.emplace(std::move(id_lc), true);
        const JsonValue* cam_obj = item.find("camera");
        if (!cam_obj || !cam_obj->is_object()) continue;

        OfficialCameraView view{};
        view.id = std::move(id);
        if (!read_string_field(item, "title", view.title) || view.title.empty()) {
            view.title = view.id;
        }
        if (!read_string_field(item, "preset", view.preset) || view.preset.empty()) {
            view.preset = std::string(default_preset);
        }

        std::string mode_str;
        (void)read_string_field(*cam_obj, "mode", mode_str);
        if (!mode_str.empty() && mode_str != "orbit" && mode_str != "look_at") {
            if (out_error) *out_error = "Unsupported camera.mode '" + mode_str + "' for view: " + view.id;
            out_views.clear();
            return false;
        }
        float fov = 45.0f;
        (void)read_float_field(*cam_obj, "fov", fov);
        fov = clampf(fov, 10.0f, 120.0f);

        if (mode_str == "look_at") {
            Vec3 eye{};
            Vec3 tgt{};
            const JsonValue* eye_v = cam_obj->find("eye");
            const JsonValue* tgt_v = cam_obj->find("target");
            if (!eye_v || !tgt_v || !read_vec3(*eye_v, eye) || !read_vec3(*tgt_v, tgt)) continue;
            view.camera = orbit_from_look_at(eye, tgt, fov);
        } else {
            Vec3 tgt{};
            const JsonValue* tgt_v = cam_obj->find("target");
            if (!tgt_v || !read_vec3(*tgt_v, tgt)) continue;
            float yaw = 0.0f;
            float pitch = 0.0f;
            float dist = 6.0f;
            (void)read_float_field(*cam_obj, "yaw", yaw);
            (void)read_float_field(*cam_obj, "pitch", pitch);
            (void)read_float_field(*cam_obj, "distance", dist);
            view.camera.target = tgt;
            view.camera.yaw = yaw;
            view.camera.pitch = clampf(pitch, -1.45f, 1.45f);
            view.camera.distance = std::max(0.05f, dist);
            view.camera.fov_deg = fov;
        }

        LightingPreset eff = default_lp;
        std::string lp_name;
        if (read_string_field(item, "lighting", lp_name)) {
            if (const auto it = presets_map.find(lp_name); it != presets_map.end()) {
                const LightingPreset& named = it->second;
                if (named.has_sun) { eff.has_sun = true; eff.sun = named.sun; }
                if (named.has_sky) { eff.has_sky = true; eff.sky = named.sky; }
                if (named.has_sun_direct) { eff.has_sun_direct = true; eff.sun_direct = named.sun_direct; }
                if (named.has_haze) { eff.has_haze = true; eff.haze = named.haze; }
                if (named.has_exposure) { eff.has_exposure = true; eff.exposure = named.exposure; }
            }
        }
        parse_lighting_fields(item, eff);
        if (eff.has_sun || eff.has_sky || eff.has_sun_direct || eff.has_haze || eff.has_exposure) {
            view.has_lighting = true;
            view.has_sun = eff.has_sun;
            view.sun = eff.sun;
            view.has_sky = eff.has_sky;
            view.sky = eff.sky;
            view.has_sun_direct = eff.has_sun_direct;
            view.sun_direct = eff.sun_direct;
            view.has_haze = eff.has_haze;
            view.haze = eff.haze;
            view.has_exposure = eff.has_exposure;
            view.exposure = eff.exposure;
        }
        view.bounces = default_bounces;
        (void)read_int_field(item, "bounces", view.bounces);
        out_views.push_back(std::move(view));
    }
    return !out_views.empty();
}

bool load_camera_views_file(const std::string& path,
                            std::string_view default_preset,
                            std::vector<OfficialCameraView>& out_views,
                            std::string* out_error) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        if (out_error) *out_error = "Failed to open camera views file: " + path;
        return false;
    }
    const std::string text((std::istreambuf_iterator<char>(ifs)),
                           std::istreambuf_iterator<char>());
    return parse_camera_views_json(text, default_preset, out_views, out_error);
}

bool parse_official_motions_json(std::string_view json_text,
                                 std::vector<OfficialCameraMotion>& out_motions,
                                 std::string* out_error) {
    out_motions.clear();
    JsonValue root;
    std::string err;
    JsonParser parser(json_text);
    if (!parser.parse(root, err)) {
        if (out_error) *out_error = err;
        return false;
    }
    if (!root.is_object()) {
        if (out_error) *out_error = "Official motions root must be a JSON object";
        return false;
    }
    const JsonValue* arr = root.find("motions");
    if (!arr || !arr->is_array()) {
        if (out_error) *out_error = "Official motions manifest missing 'motions' array";
        return false;
    }
    out_motions.reserve(arr->arr_val.size());
    std::map<std::string, bool> seen_ids;
    for (const auto& item : arr->arr_val) {
        if (!item.is_object()) continue;
        OfficialCameraMotion m{};
        if (!read_string_field(item, "id", m.id) || m.id.empty()) continue;
        if (!read_string_field(item, "file", m.file) || m.file.empty()) continue;
        if (m.file.find("..") != std::string::npos ||
            m.file.find('/') != std::string::npos ||
            m.file.find('\\') != std::string::npos) {
            if (out_error) *out_error = "Unsafe path in official motion file: " + m.file;
            out_motions.clear();
            return false;
        }
        std::string id_lc = m.id;
        for (char& ch : id_lc) {
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch + ('a' - 'A'));
        }
        if (seen_ids.contains(id_lc)) {
            if (out_error) *out_error = "Duplicate official motion id: " + m.id;
            out_motions.clear();
            return false;
        }
        seen_ids.emplace(std::move(id_lc), true);
        if (!read_string_field(item, "title", m.title) || m.title.empty()) m.title = m.id;
        (void)read_string_field(item, "preset", m.preset);
        out_motions.push_back(std::move(m));
    }
    return !out_motions.empty();
}

bool load_official_motions_file(const std::string& path,
                                std::vector<OfficialCameraMotion>& out_motions,
                                std::string* out_error) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        if (out_error) *out_error = "Failed to open official motions file: " + path;
        return false;
    }
    const std::string text((std::istreambuf_iterator<char>(ifs)),
                           std::istreambuf_iterator<char>());
    return parse_official_motions_json(text, out_motions, out_error);
}
#endif

} // namespace rt
