#include "io/rtb_loader.h"
#include "io/deflate.h"
#include "io/ground_gen.h"
#include "io/png_loader.h"

#include <algorithm>

#include <cmath>
#include <cstdint>
#include <cstring>
#ifndef __wasm__
#include <fstream>
#endif
#include <limits>
#include <unordered_map>
#include <vector>

namespace rt {
namespace {

constexpr uint32_t kRtbVersion = 3u;
constexpr uint32_t kRtbHeaderV2Size = 112u;
constexpr uint32_t kRtbFlagCompressed = 1u;

struct VertKey {
    int32_t px, py, pz;
    int16_t nx, ny, nz;
    int32_t u, v;

    bool operator==(const VertKey& o) const noexcept {
        return px == o.px && py == o.py && pz == o.pz &&
               nx == o.nx && ny == o.ny && nz == o.nz &&
               u == o.u && v == o.v;
    }
};

struct VertKeyHash {
    size_t operator()(const VertKey& k) const noexcept {
        uint64_t h = 14695981039346656037ull;
        auto mix = [&](uint64_t x) {
            h ^= x;
            h *= 1099511628211ull;
        };
        mix(static_cast<uint32_t>(k.px));
        mix(static_cast<uint32_t>(k.py));
        mix(static_cast<uint32_t>(k.pz));
        mix((static_cast<uint64_t>(static_cast<uint16_t>(k.nx)) << 32) |
            (static_cast<uint64_t>(static_cast<uint16_t>(k.ny)) << 16) |
            static_cast<uint64_t>(static_cast<uint16_t>(k.nz)));
        mix(static_cast<uint32_t>(k.u));
        mix(static_cast<uint32_t>(k.v));
        return static_cast<size_t>(h);
    }
};

[[nodiscard]] bool checked_mul_add(size_t count, size_t elem_size, size_t& acc) noexcept {
    if (count > 0u && elem_size > (std::numeric_limits<size_t>::max() / count)) return false;
    const size_t bytes = count * elem_size;
    if (bytes > (std::numeric_limits<size_t>::max() - acc)) return false;
    acc += bytes;
    return true;
}

#ifndef __wasm__
[[nodiscard]] int32_t quant_i32(float v, float scale) noexcept {
    const double d = static_cast<double>(v) * static_cast<double>(scale);
    if (!std::isfinite(d)) return 0;
    if (d >= static_cast<double>(std::numeric_limits<int32_t>::max())) return std::numeric_limits<int32_t>::max();
    if (d <= static_cast<double>(std::numeric_limits<int32_t>::min())) return std::numeric_limits<int32_t>::min();
    return static_cast<int32_t>(std::llround(d));
}

[[nodiscard]] int16_t quant_i16(float v, float scale) noexcept {
    const double d = static_cast<double>(v) * static_cast<double>(scale);
    if (!std::isfinite(d)) return 0;
    if (d >= 32767.0) return 32767;
    if (d <= -32768.0) return -32768;
    return static_cast<int16_t>(std::llround(d));
}
#endif

} // namespace

std::optional<Scene> load_rtb_bytes(std::span<const uint8_t> bytes, std::string* out_error, int ground_res) {
    if (bytes.size() < kRtbHeaderV2Size) {
        if (out_error) *out_error = "RTB file too small for header";
        return std::nullopt;
    }

    RtbHeader hdr{};
    std::memcpy(&hdr, bytes.data(), kRtbHeaderV2Size);
    if (std::memcmp(hdr.magic, "RTB1", 4) != 0) {
        if (out_error) *out_error = "Invalid RTB magic (expected RTB1)";
        return std::nullopt;
    }
    if (hdr.version != 2u && hdr.version != kRtbVersion) {
        if (out_error) *out_error = "Unsupported RTB version";
        return std::nullopt;
    }
    size_t pos = kRtbHeaderV2Size;
    if (hdr.version >= 3u) {
        if (bytes.size() < sizeof(RtbHeader)) {
            if (out_error) *out_error = "RTB v3 file too small for header";
            return std::nullopt;
        }
        std::memcpy(&hdr, bytes.data(), sizeof(RtbHeader));
        pos = sizeof(RtbHeader);
    } else {
        hdr.instance_count = 0u;
        hdr.tlas_root = -1;
    }

    const bool compressed = (hdr.flags & kRtbFlagCompressed) != 0u;

    Scene scene;
    scene.dirty = true;
    scene.atlas_dirty = true;
    scene.camera.target = {hdr.cam_target[0], hdr.cam_target[1], hdr.cam_target[2]};
    scene.camera.yaw = hdr.cam_yaw;
    scene.camera.pitch = hdr.cam_pitch;
    scene.camera.distance = hdr.cam_distance;
    scene.camera.fov_deg = hdr.cam_fov;
    scene.sky_intensity = hdr.sky_intensity;
    scene.metal_roughness = hdr.metal_roughness;
    scene.sun_dir = {hdr.sun_dir[0], hdr.sun_dir[1], hdr.sun_dir[2]};
    if (length_sq(scene.sun_dir) > 1e-8f) {
        scene.sun_dir = normalize(scene.sun_dir);
    }
    scene.haze_density = hdr.haze_density;
    scene.sun_direct = hdr.sun_direct;

    // 1. Atlas section
    if (compressed) {
        if (hdr.atlas_png_size > bytes.size() - pos) {
            if (out_error) *out_error = "Truncated RTB PNG atlas";
            return std::nullopt;
        }
        if (hdr.atlas_png_size > 0u) {
            const auto png_span = bytes.subspan(pos, hdr.atlas_png_size);
            auto img = decode_png_rgba(png_span);
            if (!img) {
                if (out_error) *out_error = "Failed to decode embedded RTB PNG atlas";
                return std::nullopt;
            }
            scene.atlas_width = img->width;
            scene.atlas_height = img->height;
            scene.atlas_rgba = std::move(img->pixels);
        } else {
            scene.atlas_width = 1;
            scene.atlas_height = 1;
            scene.atlas_rgba = {255u, 255u, 255u, 255u};
        }
        pos += hdr.atlas_png_size;
    } else {
        size_t atlas_bytes = 0u;
        if (hdr.atlas_width > 0u && hdr.atlas_height > 0u) {
            if (!checked_mul_add(static_cast<size_t>(hdr.atlas_width) * static_cast<size_t>(hdr.atlas_height),
                                 4u, atlas_bytes) ||
                atlas_bytes > bytes.size() - pos) {
                if (out_error) *out_error = "Truncated RTB raw RGBA8 atlas";
                return std::nullopt;
            }
            scene.atlas_width = static_cast<int>(hdr.atlas_width);
            scene.atlas_height = static_cast<int>(hdr.atlas_height);
            scene.atlas_rgba.assign(bytes.data() + pos, bytes.data() + pos + atlas_bytes);
            pos += atlas_bytes;
        } else {
            scene.atlas_width = 1;
            scene.atlas_height = 1;
            scene.atlas_rgba = {255u, 255u, 255u, 255u};
        }
    }

    // 1b. Optional embedded RTG1 vector ground map
    std::vector<uint8_t> rtg_raw;
    if (hdr.ground_rtg_size > 0u) {
        if (hdr.ground_rtg_size > bytes.size() - pos) {
            if (out_error) *out_error = "Truncated RTB embedded RTG1 ground map";
            return std::nullopt;
        }
        rtg_raw.assign(bytes.data() + pos, bytes.data() + pos + hdr.ground_rtg_size);
        pos += hdr.ground_rtg_size;
    }

    // 2. Payload section
    size_t expected_payload = 0u;
    const bool size_ok =
        checked_mul_add(hdr.sphere_count, sizeof(GpuSphere), expected_payload) &&
        checked_mul_add(hdr.material_count, sizeof(GpuMaterial), expected_payload) &&
        checked_mul_add(hdr.vertex_count, sizeof(RtbVertex), expected_payload) &&
        checked_mul_add(hdr.triangle_count, sizeof(RtbTriIdx), expected_payload) &&
        checked_mul_add(hdr.bvh_node_count, sizeof(GpuBvhNode), expected_payload) &&
        checked_mul_add(hdr.instance_count, sizeof(GpuInstance), expected_payload);
    if (!size_ok || expected_payload != hdr.payload_raw_size) {
        if (out_error) *out_error = "RTB payload size mismatch";
        return std::nullopt;
    }

    std::vector<uint8_t> inflated;
    std::span<const uint8_t> payload;
    if (compressed) {
        if (!inflate_zlib(bytes.subspan(pos), inflated, expected_payload) ||
            inflated.size() != expected_payload) {
            if (out_error) *out_error = "Failed to inflate RTB zlib payload";
            return std::nullopt;
        }
        payload = inflated;
    } else {
        if (bytes.size() - pos < expected_payload) {
            if (out_error) *out_error = "Truncated RTB raw payload";
            return std::nullopt;
        }
        payload = bytes.subspan(pos, expected_payload);
    }

    size_t off = 0u;
    scene.spheres.resize(hdr.sphere_count);
    if (hdr.sphere_count > 0u) {
        const size_t n = static_cast<size_t>(hdr.sphere_count) * sizeof(GpuSphere);
        std::memcpy(scene.spheres.data(), payload.data() + off, n);
        off += n;
    }

    scene.materials.resize(hdr.material_count);
    if (hdr.material_count > 0u) {
        const size_t n = static_cast<size_t>(hdr.material_count) * sizeof(GpuMaterial);
        std::memcpy(scene.materials.data(), payload.data() + off, n);
        off += n;
    }

    std::vector<RtbVertex> verts(hdr.vertex_count);
    if (hdr.vertex_count > 0u) {
        const size_t n = static_cast<size_t>(hdr.vertex_count) * sizeof(RtbVertex);
        std::memcpy(verts.data(), payload.data() + off, n);
        off += n;
    }

    std::vector<RtbTriIdx> idxs(hdr.triangle_count);
    if (hdr.triangle_count > 0u) {
        const size_t n = static_cast<size_t>(hdr.triangle_count) * sizeof(RtbTriIdx);
        std::memcpy(idxs.data(), payload.data() + off, n);
        off += n;
    }

    scene.bvh_nodes.resize(hdr.bvh_node_count);
    if (hdr.bvh_node_count > 0u) {
        const size_t n = static_cast<size_t>(hdr.bvh_node_count) * sizeof(GpuBvhNode);
        std::memcpy(scene.bvh_nodes.data(), payload.data() + off, n);
        off += n;
    }

    scene.instances.resize(hdr.instance_count);
    if (hdr.instance_count > 0u) {
        const size_t n = static_cast<size_t>(hdr.instance_count) * sizeof(GpuInstance);
        std::memcpy(scene.instances.data(), payload.data() + off, n);
        off += n;
    }
    scene.tlas_root = hdr.tlas_root;

    // Reconstruct unindexed GpuTriangle array in exact SAH BVH leaf order
    scene.triangles.resize(hdr.triangle_count);
    for (uint32_t ti = 0u; ti < hdr.triangle_count; ++ti) {
        const RtbTriIdx& idx = idxs[ti];
        if (idx.i0 >= hdr.vertex_count || idx.i1 >= hdr.vertex_count || idx.i2 >= hdr.vertex_count) {
            if (out_error) *out_error = "RTB triangle vertex index out of bounds";
            return std::nullopt;
        }
        const RtbVertex& a = verts[idx.i0];
        const RtbVertex& b = verts[idx.i1];
        const RtbVertex& c = verts[idx.i2];
        const Vec3 p0{a.px, a.py, a.pz};
        const Vec3 e1{b.px - a.px, b.py - a.py, b.pz - a.pz};
        const Vec3 e2{c.px - a.px, c.py - a.py, c.pz - a.pz};
        scene.triangles[ti] = GpuTriangle{
            .v0_u0 = Vec4(p0, a.u),
            .e1_v0 = Vec4(e1, a.v),
            .e2_u1 = Vec4(e2, b.u),
            .n0_v1 = Vec4(a.nx, a.ny, a.nz, b.v),
            .n1_u2 = Vec4(b.nx, b.ny, b.nz, c.u),
            .n2_v2 = Vec4(c.nx, c.ny, c.nz, c.v),
            .mat_pad = Vec4(static_cast<float>(idx.mat_idx), 0.0f, 0.0f, 0.0f),
        };
    }

    // 3. On-the-fly RTG1 ground rasterization & atlas compositing
    if (!rtg_raw.empty()) {
        std::string rerr;
        auto ground_img = rasterize_rtg_bytes(rtg_raw, ground_res, &rerr);
        if (!ground_img) {
            if (out_error) *out_error = "Failed to rasterize embedded RTG1 ground map: " + rerr;
            return std::nullopt;
        }
        const int gw = ground_img->width;
        const int gh = ground_img->height;
        const int sw = scene.atlas_width;
        const int sh = scene.atlas_height;
        const int cw = std::max(gw + 2, sw);
        const int ch = gh + sh + 4;
        const int small_y0 = gh + 3;

        std::vector<uint8_t> combined(static_cast<size_t>(cw) * static_cast<size_t>(ch) * 4u, 255u);
        for (int y = 0; y < gh; ++y) {
            const size_t src_row = static_cast<size_t>(y) * static_cast<size_t>(gw) * 4u;
            const size_t dst_row = (static_cast<size_t>(y + 1) * static_cast<size_t>(cw) + 1u) * 4u;
            std::memcpy(combined.data() + dst_row, ground_img->pixels.data() + src_row,
                        static_cast<size_t>(gw) * 4u);
        }
        if (sw > 0 && sh > 0) {
            for (int y = 0; y < sh; ++y) {
                const size_t src_row = static_cast<size_t>(y) * static_cast<size_t>(sw) * 4u;
                const size_t dst_row = static_cast<size_t>(small_y0 + y) * static_cast<size_t>(cw) * 4u;
                std::memcpy(combined.data() + dst_row, scene.atlas_rgba.data() + src_row,
                            static_cast<size_t>(sw) * 4u);
            }
        }

        const float inv_cw = 1.0f / static_cast<float>(cw);
        const float inv_ch = 1.0f / static_cast<float>(ch);
        for (size_t m = 0u; m < scene.materials.size(); ++m) {
            auto& mat = scene.materials[m];
            int flags = static_cast<int>(mat.params.w + 0.5f);
            if (static_cast<uint32_t>(m) == hdr.ground_mat_index) {
                mat.tex_rect = Vec4(1.5f * inv_cw, 1.5f * inv_ch,
                                    static_cast<float>(std::max(gw - 1, 1)) * inv_cw,
                                    static_cast<float>(std::max(gh - 1, 1)) * inv_ch);
                flags |= 1;
                mat.params.w = static_cast<float>(flags);
            } else {
                if ((flags & 1) != 0) {
                    const float ox = mat.tex_rect.x * static_cast<float>(sw);
                    const float oy = mat.tex_rect.y * static_cast<float>(sh);
                    const float ow = mat.tex_rect.z * static_cast<float>(sw);
                    const float oh = mat.tex_rect.w * static_cast<float>(sh);
                    mat.tex_rect = Vec4(ox * inv_cw, (static_cast<float>(small_y0) + oy) * inv_ch,
                                        ow * inv_cw, oh * inv_ch);
                }
                if ((flags & 2) != 0) {
                    const float ox = mat.emissive_rect.x * static_cast<float>(sw);
                    const float oy = mat.emissive_rect.y * static_cast<float>(sh);
                    const float ow = mat.emissive_rect.z * static_cast<float>(sw);
                    const float oh = mat.emissive_rect.w * static_cast<float>(sh);
                    mat.emissive_rect = Vec4(ox * inv_cw, (static_cast<float>(small_y0) + oy) * inv_ch,
                                             ow * inv_cw, oh * inv_ch);
                }
            }
        }
        scene.atlas_width = cw;
        scene.atlas_height = ch;
        scene.atlas_rgba = std::move(combined);
        scene.ground_rtg_bytes = std::move(rtg_raw);
        scene.ground_mat_index = static_cast<int>(hdr.ground_mat_index);
        scene.ground_tex_res = std::clamp(ground_res, 256, 4096);
    }

    // BVH and texture atlas are prebuilt; do NOT call scene.finalize().
    scene.material_tex_index.assign(hdr.material_count, -1);
    scene.material_emissive_tex_index.assign(hdr.material_count, -1);
    return scene;
}

#ifndef __wasm__
std::optional<Scene> load_rtb_file(const std::filesystem::path& path, std::string* out_error, int ground_res) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        if (out_error) *out_error = "Failed to open RTB file: " + path.string();
        return std::nullopt;
    }
    const std::streamsize sz = in.tellg();
    if (sz < static_cast<std::streamsize>(sizeof(RtbHeader))) {
        if (out_error) *out_error = "RTB file too small: " + path.string();
        return std::nullopt;
    }
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    if (!in.read(reinterpret_cast<char*>(buf.data()), sz)) {
        if (out_error) *out_error = "Failed to read RTB file: " + path.string();
        return std::nullopt;
    }
    return load_rtb_bytes(buf, out_error, ground_res);
}

bool write_rtb_raw(const std::filesystem::path& path, const Scene& scene, std::string* out_error) {
    std::unordered_map<VertKey, uint32_t, VertKeyHash> vmap;
    vmap.reserve(scene.triangles.size() * 2u);
    std::vector<RtbVertex> verts;
    verts.reserve(scene.triangles.size() * 2u);
    std::vector<RtbTriIdx> idxs;
    idxs.reserve(scene.triangles.size());

    auto intern = [&](const Vec3& p, const Vec3& n, float u, float v) -> uint32_t {
        const VertKey key{
            quant_i32(p.x, 1000.0f), quant_i32(p.y, 1000.0f), quant_i32(p.z, 1000.0f),
            quant_i16(n.x, 10000.0f), quant_i16(n.y, 10000.0f), quant_i16(n.z, 10000.0f),
            quant_i32(u, 10000.0f), quant_i32(v, 10000.0f),
        };
        if (const auto it = vmap.find(key); it != vmap.end()) return it->second;
        const auto id = static_cast<uint32_t>(verts.size());
        verts.push_back(RtbVertex{p.x, p.y, p.z, n.x, n.y, n.z, u, v});
        vmap.emplace(key, id);
        return id;
    };

    for (const auto& t : scene.triangles) {
        const Vec3 v0 = t.v0_u0.xyz();
        const Vec3 v1 = v0 + t.e1_v0.xyz();
        const Vec3 v2 = v0 + t.e2_u1.xyz();
        const uint32_t i0 = intern(v0, t.n0_v1.xyz(), t.v0_u0.w, t.e1_v0.w);
        const uint32_t i1 = intern(v1, t.n1_u2.xyz(), t.e2_u1.w, t.n0_v1.w);
        const uint32_t i2 = intern(v2, t.n2_v2.xyz(), t.n1_u2.w, t.n2_v2.w);
        const auto midx = static_cast<uint32_t>(std::max(0.0f, t.mat_pad.x + 0.5f));
        idxs.push_back(RtbTriIdx{i0, i1, i2, midx});
    }

    // If scene has an embedded RTG1 vector ground map, pack ONLY non-ground textures into the small atlas.
    std::vector<GpuMaterial> mats_out = scene.materials;
    int out_atlas_w = scene.atlas_width > 0 ? scene.atlas_width : 0;
    int out_atlas_h = scene.atlas_height > 0 ? scene.atlas_height : 0;
    std::vector<uint8_t> out_atlas_rgba = scene.atlas_rgba;
    const bool has_rtg = scene.ground_mat_index >= 0 && !scene.ground_rtg_bytes.empty();
    if (has_rtg) {
        int ground_tex_id = -1;
        if (static_cast<size_t>(scene.ground_mat_index) < scene.material_tex_index.size()) {
            ground_tex_id = scene.material_tex_index[static_cast<size_t>(scene.ground_mat_index)];
        }
        struct Placement { int x, y, w, h; };
        constexpr int kPad = 2;
        std::vector<size_t> keep_ids;
        int max_w = 0;
        int area = 0;
        for (size_t i = 0u; i < scene.textures.size(); ++i) {
            if (static_cast<int>(i) == ground_tex_id) continue;
            keep_ids.push_back(i);
            max_w = std::max(max_w, scene.textures[i].width + kPad);
            area += (scene.textures[i].width + kPad) * (scene.textures[i].height + kPad);
        }
        if (keep_ids.empty()) {
            out_atlas_w = 1;
            out_atlas_h = 1;
            out_atlas_rgba.assign({255u, 255u, 255u, 255u});
        } else {
            int aw = 64;
            const int need = std::max(max_w, static_cast<int>(std::sqrt(static_cast<double>(area))) + 1);
            while (aw < need && aw < 4096) aw *= 2;
            std::vector<Placement> pls(scene.textures.size(), Placement{0, 0, 0, 0});
            int cx = kPad / 2, cy = kPad / 2, sh = 0;
            for (const size_t ti : keep_ids) {
                const auto& img = scene.textures[ti];
                if (cx + img.width + kPad > aw && cx > kPad / 2) {
                    cx = kPad / 2;
                    cy += sh + kPad;
                    sh = 0;
                }
                pls[ti] = Placement{cx, cy, img.width, img.height};
                cx += img.width + kPad;
                sh = std::max(sh, img.height);
            }
            const int ah = std::max(1, cy + sh + kPad);
            out_atlas_w = aw;
            out_atlas_h = ah;
            out_atlas_rgba.assign(static_cast<size_t>(aw) * static_cast<size_t>(ah) * 4u, 255u);
            for (const size_t ti : keep_ids) {
                const auto& img = scene.textures[ti];
                const auto& pl = pls[ti];
                for (int y = 0; y < img.height; ++y) {
                    const size_t sr = static_cast<size_t>(y) * static_cast<size_t>(img.width) * 4u;
                    const size_t dr = (static_cast<size_t>(pl.y + y) * static_cast<size_t>(aw) +
                                       static_cast<size_t>(pl.x)) * 4u;
                    std::copy_n(img.pixels.data() + sr, static_cast<size_t>(img.width) * 4u,
                                out_atlas_rgba.data() + dr);
                }
            }
            const float inv_w = 1.0f / static_cast<float>(aw);
            const float inv_h = 1.0f / static_cast<float>(ah);
            for (size_t m = 0u; m < mats_out.size(); ++m) {
                int flags = 0;
                if (static_cast<int>(m) == scene.ground_mat_index) {
                    mats_out[m].tex_rect = Vec4(0.0f, 0.0f, 1.0f, 1.0f);
                    flags |= 1;
                } else if (m < scene.material_tex_index.size()) {
                    const int ti = scene.material_tex_index[m];
                    if (ti >= 0 && ti != ground_tex_id && static_cast<size_t>(ti) < pls.size()) {
                        const auto& pl = pls[static_cast<size_t>(ti)];
                        mats_out[m].tex_rect = Vec4((static_cast<float>(pl.x) + 0.5f) * inv_w,
                                                    (static_cast<float>(pl.y) + 0.5f) * inv_h,
                                                    static_cast<float>(std::max(pl.w - 1, 1)) * inv_w,
                                                    static_cast<float>(std::max(pl.h - 1, 1)) * inv_h);
                        flags |= 1;
                    }
                }
                if (m < scene.material_emissive_tex_index.size()) {
                    const int ei = scene.material_emissive_tex_index[m];
                    if (ei >= 0 && ei != ground_tex_id && static_cast<size_t>(ei) < pls.size()) {
                        const auto& pl = pls[static_cast<size_t>(ei)];
                        mats_out[m].emissive_rect = Vec4((static_cast<float>(pl.x) + 0.5f) * inv_w,
                                                         (static_cast<float>(pl.y) + 0.5f) * inv_h,
                                                         static_cast<float>(std::max(pl.w - 1, 1)) * inv_w,
                                                         static_cast<float>(std::max(pl.h - 1, 1)) * inv_h);
                        flags |= 2;
                    }
                }
                mats_out[m].params.w = static_cast<float>(flags);
            }
        }
    }

    const uint64_t payload_size =
        static_cast<uint64_t>(scene.spheres.size()) * sizeof(GpuSphere) +
        static_cast<uint64_t>(mats_out.size()) * sizeof(GpuMaterial) +
        static_cast<uint64_t>(verts.size()) * sizeof(RtbVertex) +
        static_cast<uint64_t>(idxs.size()) * sizeof(RtbTriIdx) +
        static_cast<uint64_t>(scene.bvh_nodes.size()) * sizeof(GpuBvhNode) +
        static_cast<uint64_t>(scene.instances.size()) * sizeof(GpuInstance);
    if (payload_size > std::numeric_limits<uint32_t>::max()) {
        if (out_error) *out_error = "RTB payload exceeds 4 GiB limit";
        return false;
    }

    RtbHeader hdr{};
    std::memcpy(hdr.magic, "RTB1", 4);
    hdr.version = kRtbVersion;
    hdr.flags = 0u;
    hdr.payload_raw_size = static_cast<uint32_t>(payload_size);
    hdr.cam_target[0] = scene.camera.target.x;
    hdr.cam_target[1] = scene.camera.target.y;
    hdr.cam_target[2] = scene.camera.target.z;
    hdr.cam_yaw = scene.camera.yaw;
    hdr.cam_pitch = scene.camera.pitch;
    hdr.cam_distance = scene.camera.distance;
    hdr.cam_fov = scene.camera.fov_deg;
    hdr.sky_intensity = scene.sky_intensity;
    hdr.metal_roughness = scene.metal_roughness;
    hdr.sun_dir[0] = scene.sun_dir.x;
    hdr.sun_dir[1] = scene.sun_dir.y;
    hdr.sun_dir[2] = scene.sun_dir.z;
    hdr.haze_density = scene.haze_density;
    hdr.sun_direct = scene.sun_direct;
    hdr.sphere_count = static_cast<uint32_t>(scene.spheres.size());
    hdr.material_count = static_cast<uint32_t>(mats_out.size());
    hdr.vertex_count = static_cast<uint32_t>(verts.size());
    hdr.triangle_count = static_cast<uint32_t>(idxs.size());
    hdr.bvh_node_count = static_cast<uint32_t>(scene.bvh_nodes.size());
    hdr.atlas_width = static_cast<uint32_t>(out_atlas_w);
    hdr.atlas_height = static_cast<uint32_t>(out_atlas_h);
    hdr.atlas_png_size = 0u;
    hdr.ground_rtg_size = has_rtg ? static_cast<uint32_t>(scene.ground_rtg_bytes.size()) : 0u;
    hdr.ground_mat_index = has_rtg ? static_cast<uint32_t>(scene.ground_mat_index) : 0u;
    hdr.instance_count = static_cast<uint32_t>(scene.instances.size());
    hdr.tlas_root = scene.tlas_root;

    if (const auto parent = path.parent_path(); !parent.empty()) {
        std::filesystem::create_directories(parent);
    }
    std::vector<char> io_buf(1u << 20);
    std::ofstream out;
    out.rdbuf()->pubsetbuf(io_buf.data(), static_cast<std::streamsize>(io_buf.size()));
    out.open(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        if (out_error) *out_error = "Failed to open RTB output: " + path.string();
        return false;
    }

    auto write_raw = [&](const void* ptr, size_t n) {
        if (n > 0u) out.write(reinterpret_cast<const char*>(ptr), static_cast<std::streamsize>(n));
    };
    write_raw(&hdr, sizeof(hdr));
    write_raw(out_atlas_rgba.data(),
              static_cast<size_t>(hdr.atlas_width) * static_cast<size_t>(hdr.atlas_height) * 4u);
    if (has_rtg) {
        write_raw(scene.ground_rtg_bytes.data(), scene.ground_rtg_bytes.size());
    }
    write_raw(scene.spheres.data(), scene.spheres.size() * sizeof(GpuSphere));
    write_raw(mats_out.data(), mats_out.size() * sizeof(GpuMaterial));
    write_raw(verts.data(), verts.size() * sizeof(RtbVertex));
    write_raw(idxs.data(), idxs.size() * sizeof(RtbTriIdx));
    write_raw(scene.bvh_nodes.data(), scene.bvh_nodes.size() * sizeof(GpuBvhNode));
    write_raw(scene.instances.data(), scene.instances.size() * sizeof(GpuInstance));

    if (!out.good()) {
        if (out_error) *out_error = "Failed writing RTB output: " + path.string();
        return false;
    }
    return true;
}
#endif

} // namespace rt
