#include "io/hero_loader.h"
#include "io/deflate.h"
#include "scene/bvh.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#ifndef __wasm__
#include <fstream>
#endif
#include <limits>

namespace rt {
namespace {

constexpr uint32_t kRthVersion = 1u;
constexpr uint32_t kRthFlagCompressed = 1u;
constexpr uint32_t kRthFlagU32Indices = 2u;
constexpr uint32_t kMaxRthPayloadBytes = 64u * 1024u * 1024u;
constexpr uint32_t kMaxRthVerts = 250000u;
constexpr uint32_t kMaxRthTris = 120000u;
constexpr uint32_t kMaxRthBvhNodes = 250000u;
constexpr float kUvQuantScale = 512.0f;
constexpr float kInvUvQuantScale = 1.0f / kUvQuantScale;

struct RthReader {
    std::span<const uint8_t> src;
    size_t pos = 0u;

    [[nodiscard]] bool read_raw(void* dst, size_t n) noexcept {
        if (n > src.size() - pos) return false;
        if (n > 0u) std::memcpy(dst, src.data() + pos, n);
        pos += n;
        return true;
    }

    template <typename T>
    [[nodiscard]] bool read_pod(T& out) noexcept {
        static_assert(std::is_trivially_copyable_v<T>);
        return read_raw(&out, sizeof(T));
    }
};

[[nodiscard]] bool finite_vec3(const Vec3& v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

[[nodiscard]] bool validate_local_bvh(const std::vector<GpuBvhNode>& nodes, size_t tri_count) noexcept {
    if (nodes.empty() || tri_count == 0u) return false;
    const size_t n = nodes.size();
    for (size_t i = 0u; i < n; ++i) {
        const GpuBvhNode& nd = nodes[i];
        if (!finite_vec3(nd.bmin_left.xyz()) || !finite_vec3(nd.bmax_count.xyz()) ||
            !std::isfinite(nd.bmin_left.w) || !std::isfinite(nd.bmax_count.w)) {
            return false;
        }
        const int cnt = static_cast<int>(std::lround(nd.bmax_count.w));
        const int off = static_cast<int>(std::lround(nd.bmin_left.w));
        if (cnt < 0 || off < 0) return false;
        if (cnt > 0) {
            if (static_cast<size_t>(off) + static_cast<size_t>(cnt) > tri_count) return false;
        } else {
            if (static_cast<size_t>(off) + 1u >= n) return false;
        }
    }
    return true;
}

} // namespace

bool is_valid_hero_slug(std::string_view slug) noexcept {
    if (slug.empty() || slug.size() > 48u) return false;
    for (char ch : slug) {
        const bool ok = (ch >= 'a' && ch <= 'z') ||
                        (ch >= '0' && ch <= '9') ||
                        ch == '_' || ch == '-';
        if (!ok) return false;
    }
    return true;
}

size_t HeroAsset::approx_bytes() const noexcept {
    size_t total = sizeof(HeroAsset);
    for (const auto& lod : lods) {
        total += lod.triangles.size() * sizeof(GpuTriangle);
        total += lod.bvh_nodes.size() * sizeof(GpuBvhNode);
    }
    return total;
}

void HeroStreamCache::set_max_bytes(size_t max_bytes) {
#ifndef __wasm__
    std::lock_guard<std::mutex> lk(mtx_);
#endif
    max_bytes_ = std::max<size_t>(max_bytes, 64u * 1024u);
    evict_to_budget_locked(0u);
}

size_t HeroStreamCache::max_bytes() const noexcept {
#ifndef __wasm__
    std::lock_guard<std::mutex> lk(mtx_);
#endif
    return max_bytes_;
}

size_t HeroStreamCache::used_bytes() const noexcept {
#ifndef __wasm__
    std::lock_guard<std::mutex> lk(mtx_);
#endif
    return used_bytes_;
}

size_t HeroStreamCache::count() const noexcept {
#ifndef __wasm__
    std::lock_guard<std::mutex> lk(mtx_);
#endif
    return entries_.size();
}

void HeroStreamCache::clear() {
#ifndef __wasm__
    std::lock_guard<std::mutex> lk(mtx_);
#endif
    entries_.clear();
    used_bytes_ = 0u;
}

bool HeroStreamCache::contains(uint32_t hero_id) const {
#ifndef __wasm__
    std::lock_guard<std::mutex> lk(mtx_);
#endif
    return entries_.find(hero_id) != entries_.end();
}

void HeroStreamCache::evict_to_budget_locked(size_t incoming_bytes) {
    while (!entries_.empty() && used_bytes_ + incoming_bytes > max_bytes_) {
        auto victim = entries_.begin();
        for (auto it = entries_.begin(); it != entries_.end(); ++it) {
            if (it->second.last_tick < victim->second.last_tick) {
                victim = it;
            }
        }
        used_bytes_ -= std::min(used_bytes_, victim->second.bytes);
        entries_.erase(victim);
    }
}

void HeroStreamCache::insert(uint32_t hero_id, HeroAsset&& asset) {
    if (hero_id == 0u || asset.lods.empty()) return;
#ifndef __wasm__
    std::lock_guard<std::mutex> lk(mtx_);
#endif
    const size_t sz = asset.approx_bytes();
    if (sz > max_bytes_) return; // Hard cap: never breach 16/48 MB LRU ceiling with an oversized asset
    if (const auto it = entries_.find(hero_id); it != entries_.end()) {
        used_bytes_ -= std::min(used_bytes_, it->second.bytes);
        entries_.erase(it);
    }
    evict_to_budget_locked(sz);
    ++tick_;
    used_bytes_ += sz;
    entries_.emplace(hero_id, Entry{std::move(asset), sz, tick_});
}

bool HeroStreamCache::copy_lod_blas(uint32_t hero_id,
                                    float dist_world,
                                    float lod0_dist,
                                    float lod1_dist,
                                    Scene::BlasMesh& out_mesh) {
#ifndef __wasm__
    std::lock_guard<std::mutex> lk(mtx_);
#endif
    const auto it = entries_.find(hero_id);
    if (it == entries_.end() || it->second.asset.lods.empty()) return false;
    if (dist_world > lod1_dist) return false;
    it->second.last_tick = ++tick_;
    const auto& lods = it->second.asset.lods;
    const size_t pick = (dist_world <= lod0_dist || lods.size() == 1u) ? 0u : 1u;
    const HeroMeshLod& src = lods[pick];
    if (src.triangles.empty() || src.bvh_nodes.empty()) return false;
    out_mesh.triangles = src.triangles;
    out_mesh.prebuilt_bvh = src.bvh_nodes;
    out_mesh.bmin = src.bmin;
    out_mesh.bmax = src.bmax;
    return true;
}

std::optional<HeroAsset> load_rth_bytes(std::span<const uint8_t> bytes,
                                        uint32_t expected_hero_id,
                                        uint32_t stamp_obj_id,
                                        std::string* out_error) {
    if (bytes.size() < sizeof(RthHeader)) {
        if (out_error) *out_error = "RTH1 buffer too small for header";
        return std::nullopt;
    }
    RthHeader hdr{};
    std::memcpy(&hdr, bytes.data(), sizeof(RthHeader));
    if (std::memcmp(hdr.magic, "RTH1", 4) != 0 || hdr.version != kRthVersion) {
        if (out_error) *out_error = "Invalid RTH1 magic or version";
        return std::nullopt;
    }
    if (hdr.hero_id == 0u || hdr.hero_id > kMaxHeroId) {
        if (out_error) *out_error = "Invalid RTH1 hero_id";
        return std::nullopt;
    }
    if (expected_hero_id != 0u && hdr.hero_id != expected_hero_id) {
        if (out_error) *out_error = "RTH1 hero_id mismatch";
        return std::nullopt;
    }
    if (hdr.lod_count == 0u || hdr.lod_count > 2u) {
        if (out_error) *out_error = "Invalid RTH1 lod_count (expected 1 or 2)";
        return std::nullopt;
    }
    const Vec3 bmin{hdr.bmin[0], hdr.bmin[1], hdr.bmin[2]};
    const Vec3 bmax{hdr.bmax[0], hdr.bmax[1], hdr.bmax[2]};
    if (!finite_vec3(bmin) || !finite_vec3(bmax) ||
        bmax.x < bmin.x || bmax.y < bmin.y || bmax.z < bmin.z) {
        if (out_error) *out_error = "Invalid RTH1 bounding box";
        return std::nullopt;
    }
    if (hdr.payload_raw_size == 0u || hdr.payload_raw_size > kMaxRthPayloadBytes) {
        if (out_error) *out_error = "Invalid RTH1 payload_raw_size";
        return std::nullopt;
    }

    const std::span<const uint8_t> body = bytes.subspan(sizeof(RthHeader));
    std::vector<uint8_t> inflated;
    std::span<const uint8_t> payload;
    if ((hdr.flags & kRthFlagCompressed) != 0u) {
        if (!inflate_zlib(body, inflated, static_cast<size_t>(hdr.payload_raw_size))) {
            if (out_error) *out_error = "Failed to inflate RTH1 zlib payload";
            return std::nullopt;
        }
        payload = inflated;
    } else {
        if (body.size() < hdr.payload_raw_size) {
            if (out_error) *out_error = "Truncated RTH1 raw payload";
            return std::nullopt;
        }
        payload = body.subspan(0u, hdr.payload_raw_size);
    }

    const bool use_u32 = (hdr.flags & kRthFlagU32Indices) != 0u;
    const Vec3 ext = bmax - bmin;
    const Vec3 qscale{ext.x / 65535.0f, ext.y / 65535.0f, ext.z / 65535.0f};
    const uint32_t eff_obj_id = (stamp_obj_id != 0u) ? stamp_obj_id : (kHeroObjIdBase + hdr.hero_id);
    const float obj_id_f = static_cast<float>(eff_obj_id);

    HeroAsset asset{};
    asset.hero_id = hdr.hero_id;
    asset.bmin = bmin;
    asset.bmax = bmax;
    asset.lods.reserve(hdr.lod_count);

    RthReader r{payload, 0u};
    for (uint32_t li = 0u; li < hdr.lod_count; ++li) {
        RthLodHdr lh{};
        if (!r.read_pod(lh)) {
            if (out_error) *out_error = "Truncated RTH1 LOD header";
            return std::nullopt;
        }
        if (lh.vert_count == 0u || lh.vert_count > kMaxRthVerts ||
            lh.tri_count == 0u || lh.tri_count > kMaxRthTris ||
            lh.bvh_count > kMaxRthBvhNodes) {
            if (out_error) *out_error = "RTH1 LOD counts out of bounds";
            return std::nullopt;
        }

        std::vector<RthVertex> verts(lh.vert_count);
        if (!r.read_raw(verts.data(), static_cast<size_t>(lh.vert_count) * sizeof(RthVertex))) {
            if (out_error) *out_error = "Truncated RTH1 vertices";
            return std::nullopt;
        }

        std::vector<Vec3> pos(lh.vert_count);
        std::vector<Vec3> nrm(lh.vert_count);
        std::vector<Vec2> uv(lh.vert_count);
        for (uint32_t vi = 0u; vi < lh.vert_count; ++vi) {
            const RthVertex& rv = verts[vi];
            pos[vi] = Vec3{
                bmin.x + static_cast<float>(rv.px) * qscale.x,
                bmin.y + static_cast<float>(rv.py) * qscale.y,
                bmin.z + static_cast<float>(rv.pz) * qscale.z,
            };
            const Vec3 rn{static_cast<float>(rv.nx), static_cast<float>(rv.ny), static_cast<float>(rv.nz)};
            // Preserve zero sentinel so missing OBJ normals fall back to exact geometric face normals below.
            nrm[vi] = (length_sq(rn) > 1e-4f) ? normalize(rn) : Vec3{0.0f, 0.0f, 0.0f};
            uv[vi] = Vec2{static_cast<float>(rv.u) * kInvUvQuantScale, static_cast<float>(rv.v) * kInvUvQuantScale};
        }

        HeroMeshLod lod{};
        lod.bmin = bmin;
        lod.bmax = bmax;
        lod.triangles.resize(lh.tri_count);

        for (uint32_t ti = 0u; ti < lh.tri_count; ++ti) {
            uint32_t i0 = 0u, i1 = 0u, i2 = 0u;
            int32_t mat_idx = 0;
            if (use_u32) {
                RthTri32 t32{};
                if (!r.read_pod(t32)) {
                    if (out_error) *out_error = "Truncated RTH1 u32 triangles";
                    return std::nullopt;
                }
                i0 = t32.i0; i1 = t32.i1; i2 = t32.i2; mat_idx = t32.mat_idx;
            } else {
                RthTri16 t16{};
                if (!r.read_pod(t16)) {
                    if (out_error) *out_error = "Truncated RTH1 u16 triangles";
                    return std::nullopt;
                }
                i0 = t16.i0; i1 = t16.i1; i2 = t16.i2; mat_idx = t16.mat_idx;
            }
            if (i0 >= lh.vert_count || i1 >= lh.vert_count || i2 >= lh.vert_count || mat_idx < 0) {
                if (out_error) *out_error = "RTH1 triangle index or material out of bounds";
                return std::nullopt;
            }
            const Vec3 v0 = pos[i0];
            const Vec3 e1 = pos[i1] - v0;
            const Vec3 e2 = pos[i2] - v0;
            Vec3 fn = cross(e1, e2);
            fn = (length_sq(fn) > 1e-12f) ? normalize(fn) : Vec3{0.0f, 1.0f, 0.0f};
            const Vec3 n0 = (length_sq(nrm[i0]) > 1e-4f) ? nrm[i0] : fn;
            const Vec3 n1 = (length_sq(nrm[i1]) > 1e-4f) ? nrm[i1] : fn;
            const Vec3 n2 = (length_sq(nrm[i2]) > 1e-4f) ? nrm[i2] : fn;

            GpuTriangle gt{};
            gt.v0_u0 = Vec4(v0, uv[i0].x);
            gt.e1_v0 = Vec4(e1, uv[i0].y);
            gt.e2_u1 = Vec4(e2, uv[i1].x);
            gt.n0_v1 = Vec4(n0, uv[i1].y);
            gt.n1_u2 = Vec4(n1, uv[i2].x);
            gt.n2_v2 = Vec4(n2, uv[i2].y);
            gt.mat_pad = Vec4(static_cast<float>(mat_idx), obj_id_f, 0.0f, 0.0f);
            lod.triangles[ti] = gt;
        }

        if (lh.bvh_count > 0u) {
            lod.bvh_nodes.resize(lh.bvh_count);
            if (!r.read_raw(static_cast<void*>(lod.bvh_nodes.data()),
                            static_cast<size_t>(lh.bvh_count) * sizeof(GpuBvhNode))) {
                if (out_error) *out_error = "Truncated RTH1 prebuilt BVH";
                return std::nullopt;
            }
            if (!validate_local_bvh(lod.bvh_nodes, lod.triangles.size())) {
                if (out_error) *out_error = "Corrupt RTH1 prebuilt BVH";
                return std::nullopt;
            }
        } else {
            build_bvh(lod.triangles, lod.bvh_nodes);
        }

        asset.lods.push_back(std::move(lod));
    }

    return asset;
}

#ifndef __wasm__
std::optional<HeroAsset> load_rth_file(const std::filesystem::path& path,
                                       uint32_t expected_hero_id,
                                       uint32_t stamp_obj_id,
                                       std::string* out_error) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        if (out_error) *out_error = "Failed to open RTH1 file: " + path.string();
        return std::nullopt;
    }
    const std::streamsize sz = in.tellg();
    if (sz <= 0 || sz > static_cast<std::streamsize>(kMaxRthPayloadBytes)) {
        if (out_error) *out_error = "Invalid RTH1 file size: " + path.string();
        return std::nullopt;
    }
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    if (!in.read(reinterpret_cast<char*>(buf.data()), sz)) {
        if (out_error) *out_error = "Failed reading RTH1 file: " + path.string();
        return std::nullopt;
    }
    return load_rth_bytes(buf, expected_hero_id, stamp_obj_id, out_error);
}

bool write_rth_raw(const std::filesystem::path& path,
                   const HeroAsset& asset,
                   std::string* out_error) {
    if (asset.hero_id == 0u || asset.hero_id > kMaxHeroId || asset.lods.empty() || asset.lods.size() > 2u) {
        if (out_error) *out_error = "Invalid HeroAsset for write_rth_raw";
        return false;
    }
    Vec3 bmin{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    Vec3 bmax{-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};
    for (const auto& lod : asset.lods) {
        for (const auto& t : lod.triangles) {
            const Vec3 v0 = t.v0_u0.xyz();
            const Vec3 v1 = v0 + t.e1_v0.xyz();
            const Vec3 v2 = v0 + t.e2_u1.xyz();
            for (const Vec3& p : {v0, v1, v2}) {
                bmin.x = std::min(bmin.x, p.x); bmin.y = std::min(bmin.y, p.y); bmin.z = std::min(bmin.z, p.z);
                bmax.x = std::max(bmax.x, p.x); bmax.y = std::max(bmax.y, p.y); bmax.z = std::max(bmax.z, p.z);
            }
        }
    }
    if (bmin.x > bmax.x) {
        bmin = {0.0f, 0.0f, 0.0f};
        bmax = {1.0f, 1.0f, 1.0f};
    }
    const Vec3 ext{
        std::max(1e-5f, bmax.x - bmin.x),
        std::max(1e-5f, bmax.y - bmin.y),
        std::max(1e-5f, bmax.z - bmin.z),
    };
    const auto qpos = [&](const Vec3& p, const Vec3& n, const Vec2& uv) -> RthVertex {
        auto q16 = [](float v) -> uint16_t {
            return static_cast<uint16_t>(std::clamp(std::lround(clampf(v, 0.0f, 1.0f) * 65535.0f), 0l, 65535l));
        };
        auto q8 = [](float v) -> int8_t {
            return static_cast<int8_t>(std::clamp(std::lround(clampf(v, -1.0f, 1.0f) * 127.0f), -127l, 127l));
        };
        auto quv = [](float v) -> int16_t {
            return static_cast<int16_t>(std::clamp(std::lround(v * kUvQuantScale), -32767l, 32767l));
        };
        return RthVertex{
            q16((p.x - bmin.x) / ext.x),
            q16((p.y - bmin.y) / ext.y),
            q16((p.z - bmin.z) / ext.z),
            0u,
            q8(n.x), q8(n.y), q8(n.z), 0,
            quv(uv.x), quv(uv.y),
        };
    };

    bool need_u32 = false;
    for (const auto& lod : asset.lods) {
        if (lod.triangles.size() * 3u > 65535u) need_u32 = true;
    }

    std::vector<uint8_t> payload;
    auto push_raw = [&](const void* p, size_t n) {
        const auto* b = static_cast<const uint8_t*>(p);
        payload.insert(payload.end(), b, b + n);
    };

    for (const auto& lod : asset.lods) {
        const uint32_t tc = static_cast<uint32_t>(lod.triangles.size());
        const uint32_t vc = tc * 3u;
        const uint32_t bc = static_cast<uint32_t>(lod.bvh_nodes.size());
        const RthLodHdr lh{vc, tc, bc, 0u};
        push_raw(&lh, sizeof(lh));
        for (const auto& t : lod.triangles) {
            const Vec3 v0 = t.v0_u0.xyz();
            const Vec3 v1 = v0 + t.e1_v0.xyz();
            const Vec3 v2 = v0 + t.e2_u1.xyz();
            const RthVertex rv0 = qpos(v0, t.n0_v1.xyz(), {t.v0_u0.w, t.e1_v0.w});
            const RthVertex rv1 = qpos(v1, t.n1_u2.xyz(), {t.e2_u1.w, t.n0_v1.w});
            const RthVertex rv2 = qpos(v2, t.n2_v2.xyz(), {t.n1_u2.w, t.n2_v2.w});
            push_raw(&rv0, sizeof(rv0));
            push_raw(&rv1, sizeof(rv1));
            push_raw(&rv2, sizeof(rv2));
        }
        for (uint32_t ti = 0u; ti < tc; ++ti) {
            const int32_t mid = std::max(0, static_cast<int32_t>(std::lround(lod.triangles[ti].mat_pad.x)));
            if (need_u32) {
                const RthTri32 tr{ti * 3u, ti * 3u + 1u, ti * 3u + 2u, mid};
                push_raw(&tr, sizeof(tr));
            } else {
                const RthTri16 tr{
                    static_cast<uint16_t>(ti * 3u),
                    static_cast<uint16_t>(ti * 3u + 1u),
                    static_cast<uint16_t>(ti * 3u + 2u),
                    static_cast<int16_t>(std::clamp(mid, 0, 32767)),
                };
                push_raw(&tr, sizeof(tr));
            }
        }
        if (bc > 0u) {
            push_raw(lod.bvh_nodes.data(), static_cast<size_t>(bc) * sizeof(GpuBvhNode));
        }
    }

    RthHeader hdr{};
    std::memcpy(hdr.magic, "RTH1", 4);
    hdr.version = kRthVersion;
    hdr.flags = need_u32 ? kRthFlagU32Indices : 0u;
    hdr.hero_id = asset.hero_id;
    hdr.lod_count = static_cast<uint32_t>(asset.lods.size());
    hdr.bmin[0] = bmin.x; hdr.bmin[1] = bmin.y; hdr.bmin[2] = bmin.z;
    hdr.bmax[0] = bmax.x; hdr.bmax[1] = bmax.y; hdr.bmax[2] = bmax.z;
    hdr.payload_raw_size = static_cast<uint32_t>(payload.size());

    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        if (out_error) *out_error = "Failed to open RTH1 output: " + path.string();
        return false;
    }
    out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    if (!payload.empty()) {
        out.write(reinterpret_cast<const char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
    }
    if (!out) {
        if (out_error) *out_error = "Failed writing RTH1 output: " + path.string();
        return false;
    }
    return true;
}
#endif

} // namespace rt
