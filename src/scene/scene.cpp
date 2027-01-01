#include "scene/scene.h"
#include "io/ground_gen.h"
#include "io/proc_mesh.h"
#ifndef __wasm__
#include "io/scene_loader.h"
#include "platform/log.h"
#endif
#include "scene/bvh.h"
#ifndef __wasm__
#include "scene/preset_scenes.h"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#ifndef __wasm__
#include <filesystem>
#include <thread>
#endif
#include <utility>

namespace rt {

void OrbitCamera::reset() noexcept {
    target = {0.0f, 0.85f, 0.0f};
    yaw = 0.35f;
    pitch = 0.22f;
    distance = 6.2f;
    fov_deg = 45.0f;
}

void OrbitCamera::look(float dx, float dy) noexcept {
    constexpr float kSensitivity = 0.0065f;
    const Vec3 eye = position();
    yaw -= dx * kSensitivity;
    pitch = clampf(pitch + dy * kSensitivity, -1.45f, 1.45f);
    const float cp = std::cos(pitch);
    const Vec3 offset(
        std::sin(yaw) * cp * distance,
        std::sin(pitch) * distance,
        std::cos(yaw) * cp * distance
    );
    target = eye - offset;
}

void OrbitCamera::orbit(float dx, float dy) noexcept {
    constexpr float kSensitivity = 0.0065f;
    yaw -= dx * kSensitivity;
    pitch = clampf(pitch + dy * kSensitivity, -1.45f, 1.45f);
}

Vec3 OrbitCamera::forward() const noexcept {
    return normalize(target - position());
}

Vec3 OrbitCamera::right() const noexcept {
    const Vec3 f = forward();
    constexpr Vec3 world_up(0.0f, 1.0f, 0.0f);
    return normalize(cross(f, world_up));
}

Vec3 OrbitCamera::up() const noexcept {
    return normalize(cross(right(), forward()));
}

Vec3 OrbitCamera::position() const noexcept {
    const float cp = std::cos(pitch);
    const Vec3 offset(
        std::sin(yaw) * cp * distance,
        std::sin(pitch) * distance,
        std::cos(yaw) * cp * distance
    );
    return target + offset;
}

void OrbitCamera::pan(float dx, float dy) noexcept {
    const float scale = distance * 0.0018f;
    target += right() * (-dx * scale);
    target += up() * (dy * scale);
}

void OrbitCamera::zoom(float delta) noexcept {
    constexpr float kMinDist = 0.2f;
    constexpr float kMaxDist = 500.0f;
    const float next_dist = distance * std::exp(-delta * 0.12f);
    if (delta > 0.0f && next_dist < kMinDist) {
        const float excess = (distance > kMinDist)
            ? std::max(0.0f, -std::log(std::max(next_dist / kMinDist, 0.05f)))
            : (delta * 0.12f);
        distance = kMinDist;
        target += forward() * (kMinDist * excess);
    } else {
        distance = clampf(next_dist, kMinDist, kMaxDist);
    }
}

void OrbitCamera::move_target(float forward_amt, float right_amt, float up_amt) noexcept {
    target += forward() * forward_amt + right() * right_amt + up() * up_amt;
}

GpuCamera OrbitCamera::compute_gpu_camera(float aspect) const noexcept {
    return GpuCamera{
        .origin_fov = Vec4(position(), fov_deg),
        .forward_aspect = Vec4(forward(), aspect),
        .right_pad = Vec4(right(), 0.0f),
        .up_pad = Vec4(up(), 0.0f),
    };
}

void Scene::sync_material_params() noexcept {
    for (auto& s : spheres) {
        const auto mat_id = static_cast<uint32_t>(s.albedo_type.w + 0.5f);
        if (mat_id == std::to_underlying(MaterialType::Metal)) {
            s.params.x = metal_roughness;
        }
    }
    for (auto& m : materials) {
        const auto mat_id = static_cast<uint32_t>(m.albedo_type.w + 0.5f);
        if (mat_id == std::to_underlying(MaterialType::Metal)) {
            m.params.x = metal_roughness;
        }
    }
    materials_dirty = true;
}

void Scene::pack_texture_atlas() {
    // 1. Shelf-pack textures into a single RGBA8 atlas with 0.5-texel UV insets
    if (textures.empty()) {
        atlas_width = 1;
        atlas_height = 1;
        atlas_rgba = {255u, 255u, 255u, 255u};
    } else {
        struct Placement { int x, y, w, h; };
        constexpr int kPad = 2;
        int max_w = 0;
        int total_area = 0;
        for (const auto& img : textures) {
            max_w = std::max(max_w, img.width + kPad);
            total_area += (img.width + kPad) * (img.height + kPad);
        }
        int atlas_w = std::max(max_w, 64);
        int target_w = 1;
        while (target_w < std::max(atlas_w, static_cast<int>(std::sqrt(static_cast<double>(total_area))) + 1)) {
            target_w *= 2;
        }
        atlas_w = std::min(target_w, 4096);

        std::vector<Placement> placements(textures.size());
        int cur_x = kPad / 2;
        int cur_y = kPad / 2;
        int shelf_h = 0;
        for (size_t i = 0; i < textures.size(); ++i) {
            const auto& img = textures[i];
            if (cur_x + img.width + kPad > atlas_w && cur_x > kPad / 2) {
                cur_x = kPad / 2;
                cur_y += shelf_h + kPad;
                shelf_h = 0;
            }
            placements[i] = Placement{cur_x, cur_y, img.width, img.height};
            cur_x += img.width + kPad;
            shelf_h = std::max(shelf_h, img.height);
        }
        const int atlas_h = std::max(1, cur_y + shelf_h + kPad);

        atlas_width = atlas_w;
        atlas_height = atlas_h;
        atlas_rgba.assign(static_cast<size_t>(atlas_w) * static_cast<size_t>(atlas_h) * 4u, 255u);

        for (size_t i = 0; i < textures.size(); ++i) {
            const auto& img = textures[i];
            const auto& pl = placements[i];
            for (int y = 0; y < img.height; ++y) {
                const size_t src_row = static_cast<size_t>(y) * static_cast<size_t>(img.width) * 4u;
                const size_t dst_row = (static_cast<size_t>(pl.y + y) * static_cast<size_t>(atlas_w) +
                                        static_cast<size_t>(pl.x)) * 4u;
                std::copy_n(img.pixels.data() + src_row,
                            static_cast<size_t>(img.width) * 4u,
                            atlas_rgba.data() + dst_row);
            }
        }

        const float inv_w = 1.0f / static_cast<float>(atlas_w);
        const float inv_h = 1.0f / static_cast<float>(atlas_h);
        for (size_t m = 0; m < materials.size(); ++m) {
            int flags = 0;
            if (m < material_tex_index.size()) {
                const int ti = material_tex_index[m];
                if (ti >= 0 && static_cast<size_t>(ti) < placements.size()) {
                    const auto& pl = placements[static_cast<size_t>(ti)];
                    const float u0 = (static_cast<float>(pl.x) + 0.5f) * inv_w;
                    const float v0 = (static_cast<float>(pl.y) + 0.5f) * inv_h;
                    const float uw = (static_cast<float>(std::max(pl.w - 1, 1))) * inv_w;
                    const float vh = (static_cast<float>(std::max(pl.h - 1, 1))) * inv_h;
                    materials[m].tex_rect = Vec4(u0, v0, uw, vh);
                    flags |= 1;
                }
            }
            if (m < material_emissive_tex_index.size()) {
                const int ei = material_emissive_tex_index[m];
                if (ei >= 0 && static_cast<size_t>(ei) < placements.size()) {
                    const auto& pl = placements[static_cast<size_t>(ei)];
                    const float u0 = (static_cast<float>(pl.x) + 0.5f) * inv_w;
                    const float v0 = (static_cast<float>(pl.y) + 0.5f) * inv_h;
                    const float uw = (static_cast<float>(std::max(pl.w - 1, 1))) * inv_w;
                    const float vh = (static_cast<float>(std::max(pl.h - 1, 1))) * inv_h;
                    materials[m].emissive_rect = Vec4(u0, v0, uw, vh);
                    flags |= 2;
                }
            }
            materials[m].params.w = static_cast<float>(flags);
        }
    }
    atlas_dirty = true;
}

void Scene::rebuild_acceleration(bool consume_staging) {
    // 2. Build static BVH over world-space triangles
    build_bvh(triangles, bvh_nodes);

    // 3. Build local BLAS BVHs for unique instanced meshes in parallel & append after static BVH
    instances.clear();
    tlas_root = -1;
    sign_cantilever_blas_root = -1;
    sign_pole_blas_root = -1;
    if (!pending_instances.empty() && !blas_meshes.empty()) {
        const size_t nblas = blas_meshes.size();
        std::vector<std::vector<GpuBvhNode>> blas_node_lists(nblas);
#ifndef __wasm__
        if (nblas > 1u) {
            unsigned int nth = std::thread::hardware_concurrency();
            if (nth == 0u) nth = 4u;
            const size_t workers = std::min<size_t>(nth, nblas);
            std::atomic<size_t> next_bi{0u};
            auto build_worker = [&]() {
                while (true) {
                    const size_t bi = next_bi.fetch_add(1u, std::memory_order_relaxed);
                    if (bi >= nblas) break;
                    if (!blas_meshes[bi].triangles.empty()) {
                        build_bvh(blas_meshes[bi].triangles, blas_node_lists[bi]);
                    }
                }
            };
            std::vector<std::thread> ths;
            ths.reserve(workers - 1u);
            for (size_t wi = 1u; wi < workers; ++wi) ths.emplace_back(build_worker);
            build_worker();
            for (auto& th : ths) th.join();
        } else if (!blas_meshes[0].triangles.empty()) {
            build_bvh(blas_meshes[0].triangles, blas_node_lists[0]);
        }
#else
        for (size_t bi = 0u; bi < nblas; ++bi) {
            if (!blas_meshes[bi].triangles.empty()) {
                build_bvh(blas_meshes[bi].triangles, blas_node_lists[bi]);
            }
        }
#endif

        std::vector<int> blas_roots(nblas, -1);
        for (size_t bi = 0u; bi < nblas; ++bi) {
            const auto& bm = blas_meshes[bi];
            const auto& local_nodes = blas_node_lists[bi];
            if (bm.triangles.empty() || local_nodes.empty()) continue;
            const size_t tri_off = triangles.size();
            const size_t node_off = bvh_nodes.size();
            triangles.insert(triangles.end(), bm.triangles.begin(), bm.triangles.end());
            bvh_nodes.reserve(node_off + local_nodes.size());
            for (auto node : local_nodes) {
                const int cnt = static_cast<int>(node.bmax_count.w + 0.5f);
                if (cnt > 0) {
                    node.bmin_left.w += static_cast<float>(tri_off);
                } else {
                    node.bmin_left.w += static_cast<float>(node_off);
                }
                bvh_nodes.push_back(node);
            }
            blas_roots[bi] = static_cast<int>(node_off);
        }
        if (sign_cantilever_blas_idx >= 0 &&
            static_cast<size_t>(sign_cantilever_blas_idx) < blas_roots.size()) {
            sign_cantilever_blas_root = blas_roots[static_cast<size_t>(sign_cantilever_blas_idx)];
        }
        if (sign_pole_blas_idx >= 0 &&
            static_cast<size_t>(sign_pole_blas_idx) < blas_roots.size()) {
            sign_pole_blas_root = blas_roots[static_cast<size_t>(sign_pole_blas_idx)];
        }

        // 4. Build TLAS over all GpuInstances (parallel world AABB transform for large scenes)
        const size_t ninst = pending_instances.size();
        std::vector<InstanceBounds> inst_bounds;
        instances.reserve(ninst);
        inst_bounds.reserve(ninst);

        auto build_inst_range = [&](size_t b0, size_t b1,
                                    std::vector<GpuInstance>& out_i,
                                    std::vector<InstanceBounds>& out_b) {
            out_i.reserve(b1 - b0);
            out_b.reserve(b1 - b0);
            for (size_t idx = b0; idx < b1; ++idx) {
                const auto& pi = pending_instances[idx];
                if (pi.blas_index < 0 || static_cast<size_t>(pi.blas_index) >= blas_roots.size()) continue;
                const int root = blas_roots[static_cast<size_t>(pi.blas_index)];
                if (root < 0) continue;
                const float rad = deg_to_rad(pi.rot_y_deg);
                const float cy = std::cos(rad);
                const float sy = std::sin(rad);
                const float sc = pi.scale;
                out_i.push_back(GpuInstance{
                    .pos_scale = Vec4(pi.pos, sc),
                    .rot_blas = Vec4(cy, sy, static_cast<float>(root), static_cast<float>(pi.mat_override)),
                });
                const auto& bm = blas_meshes[static_cast<size_t>(pi.blas_index)];
                Vec3 wmin{1e30f, 1e30f, 1e30f};
                Vec3 wmax{-1e30f, -1e30f, -1e30f};
                const float xs[2] = {bm.bmin.x, bm.bmax.x};
                const float ys[2] = {bm.bmin.y, bm.bmax.y};
                const float zs[2] = {bm.bmin.z, bm.bmax.z};
                for (int ix = 0; ix < 2; ++ix) {
                    for (int iy = 0; iy < 2; ++iy) {
                        for (int iz = 0; iz < 2; ++iz) {
                            const float lx = xs[ix] * sc;
                            const float ly = ys[iy] * sc;
                            const float lz = zs[iz] * sc;
                            const Vec3 wp{
                                pi.pos.x + lx * cy + lz * sy,
                                pi.pos.y + ly,
                                pi.pos.z - lx * sy + lz * cy,
                            };
                            wmin.x = std::min(wmin.x, wp.x);
                            wmin.y = std::min(wmin.y, wp.y);
                            wmin.z = std::min(wmin.z, wp.z);
                            wmax.x = std::max(wmax.x, wp.x);
                            wmax.y = std::max(wmax.y, wp.y);
                            wmax.z = std::max(wmax.z, wp.z);
                        }
                    }
                }
                out_b.push_back(InstanceBounds{wmin, wmax});
            }
        };

#ifndef __wasm__
        if (ninst >= 1024u) {
            unsigned int nth = std::thread::hardware_concurrency();
            if (nth == 0u) nth = 4u;
            const size_t workers = std::min<size_t>(nth, std::max<size_t>(1u, ninst / 512u));
            std::vector<std::vector<GpuInstance>> ib(workers);
            std::vector<std::vector<InstanceBounds>> bb(workers);
            const size_t chunk = (ninst + workers - 1u) / workers;
            std::vector<std::thread> ths;
            ths.reserve(workers - 1u);
            for (size_t wi = 1u; wi < workers; ++wi) {
                const size_t b0 = wi * chunk;
                const size_t b1 = std::min(ninst, b0 + chunk);
                ths.emplace_back([&, wi, b0, b1]() { build_inst_range(b0, b1, ib[wi], bb[wi]); });
            }
            build_inst_range(0u, std::min(ninst, chunk), ib[0], bb[0]);
            for (auto& th : ths) th.join();
            for (size_t wi = 0u; wi < workers; ++wi) {
                instances.insert(instances.end(), ib[wi].begin(), ib[wi].end());
                inst_bounds.insert(inst_bounds.end(), bb[wi].begin(), bb[wi].end());
            }
        } else {
            build_inst_range(0u, ninst, instances, inst_bounds);
        }
#else
        build_inst_range(0u, ninst, instances, inst_bounds);
#endif

        if (!instances.empty()) {
            std::vector<GpuBvhNode> tlas_nodes;
            build_tlas_bvh(instances, inst_bounds, tlas_nodes);
            tlas_root = static_cast<int>(bvh_nodes.size());
            bvh_nodes.reserve(bvh_nodes.size() + tlas_nodes.size());
            for (auto node : tlas_nodes) {
                const int cnt = static_cast<int>(node.bmax_count.w + 0.5f);
                if (cnt == 0) {
                    // Only internal node children are offset; leaf indices directly address instances[]
                    node.bmin_left.w += static_cast<float>(tlas_root);
                }
                bvh_nodes.push_back(node);
            }
        }
    }
    if (consume_staging) {
        blas_meshes.clear();
        blas_meshes.shrink_to_fit();
        pending_instances.clear();
        pending_instances.shrink_to_fit();
    }
    tri_geom_cache.clear();
    tri_shade_cache.clear();
    materials_dirty = true;
}

void Scene::detect_sign_blases() noexcept {
    sign_cantilever_blas_idx = -1;
    sign_pole_blas_idx = -1;
    if (!blueprint) return;
    const auto& meshes = blueprint->base_blas_meshes;
    for (size_t bi = 0u; bi < meshes.size(); ++bi) {
        const auto& bm = meshes[bi];
        if (bm.triangles.size() != 4u) continue;
        const float dx = bm.bmax.x - bm.bmin.x;
        const float dz = bm.bmax.z - bm.bmin.z;
        if (dx >= 0.003f) continue;
        if (bm.bmin.y > 0.042f && bm.bmax.y < 0.062f && dz > 0.012f) {
            sign_cantilever_blas_idx = static_cast<int>(bi);
        } else if (bm.bmin.y > 0.024f && bm.bmax.y < 0.040f && dz > 0.006f) {
            sign_pole_blas_idx = static_cast<int>(bi);
        }
    }
}

void Scene::finalize() {
    pack_texture_atlas();
    if (blueprint) {
        rebuild_adaptive_lod(tri_budget);
    } else {
        rebuild_acceleration(true);
    }
}

bool Scene::rebuild_adaptive_lod(int budget) {
    if (!blueprint) return false;
    if (budget > 0) tri_budget = budget;
    rebuild_scene_from_blueprint(*this, tri_budget);
    const Vec3 eye = camera.position();
    const Vec3 fwd = camera.forward();
    const float fl = std::hypot(fwd.x, fwd.z);
    lod_center_xz = {eye.x, eye.z};
    lod_eye_pos = eye;
    lod_fwd_xz = (fl > 1e-4f) ? Vec2{fwd.x / fl, fwd.z / fl} : Vec2{0.0f, -1.0f};
    return true;
}

bool Scene::update_adaptive_lod(float move_threshold) {
    if (!blueprint) return false;
    const Vec3 eye = camera.position();
    const float dx = eye.x - lod_center_xz.x;
    const float dz = eye.z - lod_center_xz.y;
    if (dx * dx + dz * dz < move_threshold * move_threshold) {
        return false;
    }
    return rebuild_adaptive_lod(tri_budget);
}

std::shared_ptr<const RtgDecoded> Scene::ensure_rtg_decoded() {
    if (!ground_rtg_decoded && ground_rtg_bytes.size() >= sizeof(RtgHeader)) {
        ground_rtg_decoded = decode_rtg_bytes(ground_rtg_bytes);
    }
    return ground_rtg_decoded;
}

std::optional<GroundDetailRequest> Scene::plan_ground_detail_update(bool draft_only, int max_res) const {
    auto any_ring_active = [&]() {
        for (const auto& ring : detail_rings) {
            if (ring.uv_rect.z > 0.0f) return true;
        }
        return false;
    };

    if (ground_mat_index < 0) {
        if (detail_mat_index != -1 || any_ring_active()) {
            return GroundDetailRequest{.tier = kDetailRingCount, .resolution = 0};
        }
        return std::nullopt;
    }

    RtgHeader hdr{};
    if (ground_rtg_decoded) {
        hdr = ground_rtg_decoded->hdr;
    } else if (ground_rtg_bytes.size() >= sizeof(RtgHeader)) {
        std::memcpy(&hdr, ground_rtg_bytes.data(), sizeof(RtgHeader));
    } else {
        return std::nullopt;
    }
    if (std::memcmp(hdr.magic, "RTG1", 4) != 0 || hdr.x1 <= hdr.x0 || hdr.z1 <= hdr.z0) {
        return std::nullopt;
    }

    const Vec3 eye = camera.position();
    float ground_y = 0.0f;
    if (ground_rtg_decoded && ground_rtg_decoded->hdr.dem_nx >= 2u && ground_rtg_decoded->hdr.dem_nz >= 2u) {
        const auto& d = *ground_rtg_decoded;
        const int dnx = static_cast<int>(d.hdr.dem_nx);
        const int dnz = static_cast<int>(d.hdr.dem_nz);
        const float fx = clampf((eye.x - hdr.x0) / (hdr.x1 - hdr.x0), 0.0f, 1.0f) * static_cast<float>(dnx - 1);
        const float fz = clampf((eye.z - hdr.z0) / (hdr.z1 - hdr.z0), 0.0f, 1.0f) * static_cast<float>(dnz - 1);
        const int i0 = std::clamp(static_cast<int>(std::floor(fx)), 0, dnx - 2);
        const int j0 = std::clamp(static_cast<int>(std::floor(fz)), 0, dnz - 2);
        const float tx = fx - static_cast<float>(i0);
        const float tz = fz - static_cast<float>(j0);
        const float h00 = static_cast<float>(d.dem_dm[static_cast<size_t>(j0 * dnx + i0)]) * 0.001f;
        const float h10 = static_cast<float>(d.dem_dm[static_cast<size_t>(j0 * dnx + i0 + 1)]) * 0.001f;
        const float h01 = static_cast<float>(d.dem_dm[static_cast<size_t>((j0 + 1) * dnx + i0)]) * 0.001f;
        const float h11 = static_cast<float>(d.dem_dm[static_cast<size_t>((j0 + 1) * dnx + i0 + 1)]) * 0.001f;
        ground_y = (h00 * (1.0f - tx) + h10 * tx) * (1.0f - tz) + (h01 * (1.0f - tx) + h11 * tx) * tz;
    }
    const float alt = std::max(0.0f, eye.y - ground_y);

    // 3 concentric Ground-Detail clipmap rings centered on camera eye XZ (rotating never invalidates!)
    struct RingSpec {
        float max_alt;
        float half_win;
        int draft_res;
        int fine_res;
        float move_thresh;
    };
    const std::array<RingSpec, kDetailRingCount> specs{{
        {0.80f,  1.5f, 512, std::min(max_res, 2048), 0.60f}, // Ring 0: Street (150 m radius)
        {3.50f,  6.0f, 512, std::min(max_res, 1536), 2.20f}, // Ring 1: Boulevard (600 m radius)
        {12.0f, 22.0f, 512, std::min(max_res, 1024), 7.50f}, // Ring 2: District (2.2 km radius)
    }};

    if (alt >= specs.back().max_alt) {
        if (detail_mat_index != -1 || any_ring_active()) {
            return GroundDetailRequest{.tier = kDetailRingCount, .resolution = 0};
        }
        return std::nullopt;
    }

    // First deactivate any ring finer than the current altitude allows.
    for (int r = 0; r < kDetailRingCount; ++r) {
        if (alt >= specs[static_cast<size_t>(r)].max_alt &&
            detail_rings[static_cast<size_t>(r)].uv_rect.z > 0.0f) {
            return GroundDetailRequest{.tier = r, .resolution = 0};
        }
    }

    // Then update the finest stale/missing active ring.
    const float span_x = hdr.x1 - hdr.x0;
    const float span_z = hdr.z1 - hdr.z0;
    const float inv_sx = 1.0f / span_x;
    const float inv_sz = 1.0f / span_z;
    for (int r = 0; r < kDetailRingCount; ++r) {
        const auto& sp = specs[static_cast<size_t>(r)];
        if (alt >= sp.max_alt) continue;
        const auto& ring = detail_rings[static_cast<size_t>(r)];
        const int target_res = std::clamp(draft_only ? sp.draft_res : sp.fine_res, 512, 2048);
        const float half_w = std::min(sp.half_win, 0.5f * std::min(span_x, span_z));
        const float win_span = half_w * 2.0f;
        const float focus_x = (win_span >= span_x) ? (0.5f * (hdr.x0 + hdr.x1))
                                                   : clampf(eye.x, hdr.x0 + half_w, hdr.x1 - half_w);
        const float focus_z = (win_span >= span_z) ? (0.5f * (hdr.z0 + hdr.z1))
                                                   : clampf(eye.z, hdr.z0 + half_w, hdr.z1 - half_w);

        if (detail_mat_index == ground_mat_index &&
            ring.uv_rect.z > 0.0f &&
            ring.res_current >= target_res &&
            std::hypot(focus_x - ring.center_xz.x, focus_z - ring.center_xz.y) < sp.move_thresh) {
            continue;
        }

        const float wx0 = focus_x - half_w;
        const float wz0 = focus_z - half_w;
        const Vec4 uv_rect{
            0.001f + 0.998f * ((wx0 - hdr.x0) * inv_sx),
            0.001f + 0.998f * ((wz0 - hdr.z0) * inv_sz),
            0.998f * (win_span * inv_sx),
            0.998f * (win_span * inv_sz),
        };
        return GroundDetailRequest{
            .tier = r,
            .resolution = target_res,
            .half_win = half_w,
            .focus_x = focus_x,
            .focus_z = focus_z,
            .uv_rect = uv_rect,
        };
    }

    return std::nullopt;
}

void Scene::apply_ground_detail(const GroundDetailRequest& req, ImageRgba8&& img) {
    if (req.tier >= kDetailRingCount) {
        for (auto& ring : detail_rings) {
            ring.uv_rect = {0.0f, 0.0f, 0.0f, 0.0f};
            ring.world_rect = {0.0f, 0.0f, 0.0f, 0.0f};
            ring.res_current = 0;
            ++ring.content_gen;
            ring.dirty = true;
        }
    } else if (req.tier >= 0 && req.resolution <= 0) {
        auto& ring = detail_rings[static_cast<size_t>(req.tier)];
        ring.uv_rect = {0.0f, 0.0f, 0.0f, 0.0f};
        ring.world_rect = {0.0f, 0.0f, 0.0f, 0.0f};
        ring.res_current = 0;
        ++ring.content_gen;
        ring.dirty = true;
    } else if (req.tier >= 0) {
        auto& ring = detail_rings[static_cast<size_t>(req.tier)];
        ring.uv_rect = req.uv_rect;
        ring.world_rect = {
            req.focus_x - req.half_win,
            req.focus_z - req.half_win,
            req.focus_x + req.half_win,
            req.focus_z + req.half_win,
        };
        ring.width = img.width;
        ring.height = img.height;
        ring.rgba = std::move(img.pixels);
        ring.res_current = req.resolution;
        ring.center_xz = {req.focus_x, req.focus_z};
        ++ring.content_gen;
        ring.dirty = true;
    }

    // Recompute summary fields pointing at the finest active ring.
    detail_mat_index = -1;
    detail_lod_tier = kDetailRingCount;
    detail_res_current = 0;
    for (int r = 0; r < kDetailRingCount; ++r) {
        const auto& ring = detail_rings[static_cast<size_t>(r)];
        if (ring.uv_rect.z > 0.0f) {
            detail_mat_index = ground_mat_index;
            detail_lod_tier = r;
            detail_res_current = ring.res_current;
            break;
        }
    }
}

bool Scene::update_ground_detail(int detail_res) {
    auto decoded = ensure_rtg_decoded();
    bool changed = false;
    for (int iter = 0; iter < kDetailRingCount * 2; ++iter) {
        auto req = plan_ground_detail_update(false, detail_res);
        if (!req) break;
        if (req->tier >= kDetailRingCount || req->resolution <= 0) {
            apply_ground_detail(*req, ImageRgba8{});
            changed = true;
            continue;
        }
        if (!decoded) break;
        std::string err;
        auto img = rasterize_rtg_decoded(*decoded, req->resolution,
                                         req->focus_x - req->half_win, req->focus_x + req->half_win,
                                         req->focus_z - req->half_win, req->focus_z + req->half_win,
                                         &err);
        if (!img) {
            std::fprintf(stderr, "[scene] WARN: detail rasterize R%d failed (%s)\n", req->tier, err.c_str());
            break;
        }
        apply_ground_detail(*req, std::move(*img));
        changed = true;
    }
    return changed;
}

#ifndef __wasm__
Scene create_default_scene() {
    auto s = load_scene_from_text(presets::kShowcaseSceneText);
    return s ? std::move(*s) : Scene{};
}

Scene create_cornell_orbs_scene() {
    auto s = load_scene_from_text(presets::kCornellOrbsSceneText);
    return s ? std::move(*s) : Scene{};
}

Scene create_crystal_shrine_scene() {
    std::string err;
    if (auto s = load_scene_from_file("assets/scenes/crystal_shrine.scene", &err)) {
        return std::move(*s);
    }
    std::fprintf(stderr, "[scene] WARN: crystal_shrine fallback (%s)\n", err.c_str());
    return create_default_scene();
}

Scene create_taipei_city_scene() {
    std::string err;
    std::error_code ec;
    static constexpr const char* kRtpCandidates[] = {
        "build/taipei/taipei_city.rtp",
        "assets/taipei/taipei_city.rtp",
        "taipei/taipei_city.rtp",
        "../build/taipei/taipei_city.rtp",
        "../assets/taipei/taipei_city.rtp",
    };
    for (const char* cand : kRtpCandidates) {
        if (std::filesystem::exists(cand, ec)) {
            if (auto s = load_scene_from_file(cand, &err)) {
                rt::log_fmt(rt::LogLevel::Info, "scene",
                            "Loaded Taipei blueprint '%s' (blueprint=%d)",
                            cand, s->blueprint ? 1 : 0);
                return std::move(*s);
            }
            rt::log_fmt(rt::LogLevel::Warn, "scene",
                        "Failed to load '%s' (%s), trying next candidate",
                        cand, err.c_str());
            err.clear();
        }
    }
    if (auto s = load_scene_from_file("assets/scenes/taipei_city.scene", &err)) {
        rt::log_info("scene", "Loaded Taipei showcase manifest 'assets/scenes/taipei_city.scene'");
        return std::move(*s);
    }
    rt::log_fmt(rt::LogLevel::Warn, "scene", "taipei_city fallback (%s)", err.c_str());
    return create_default_scene();
}

static constexpr std::array<ScenePreset, 4> kScenePresets = {{
    {"showcase", "Studio Spheres",
     "Open sky hero study with brushed gold metal, dielectric glass, terracotta diffuse, and dual emissive accents.",
     &create_default_scene},
    {"cornell_orbs", "Prism Atrium",
     "Crimson and emerald enclosed atrium demonstrating diffuse color bleed, central glass refraction, and chrome/gold reflections.",
     &create_cornell_orbs_scene},
    {"crystal_shrine", "Crystal Shrine",
     "Portable OBJ/MTL/PNG scene: veined marble floor, walnut plinth, smooth-shaded gold torus, faceted crystal gem, and arch light.",
     &create_crystal_shrine_scene},
    {"taipei_city", "Taipei City",
     "Open-data 3D model of all 12 Taipei City districts, basin & mountain terrain, Tamsui/Keelung/Xindian rivers, and skyline landmarks.",
     &create_taipei_city_scene},
}};

std::span<const ScenePreset> get_scene_presets() noexcept {
    return kScenePresets;
}

std::optional<Scene> create_scene_by_id(std::string_view id) {
    for (const auto& preset : kScenePresets) {
        if (preset.id == id) {
            return preset.build();
        }
    }
    return std::nullopt;
}
#endif

} // namespace rt
