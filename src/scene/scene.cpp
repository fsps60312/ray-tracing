#include "scene/scene.h"
#include "io/ground_gen.h"
#include "io/hero_loader.h"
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

void OrbitCamera::look_angles(float d_yaw, float d_pitch) noexcept {
    const Vec3 eye = position();
    yaw += d_yaw;
    pitch = clampf(pitch + d_pitch, -1.45f, 1.45f);
    const float cp = std::cos(pitch);
    const Vec3 offset(
        std::sin(yaw) * cp * distance,
        std::sin(pitch) * distance,
        std::cos(yaw) * cp * distance
    );
    target = eye - offset;
}

void OrbitCamera::orbit_angles(float d_yaw, float d_pitch) noexcept {
    yaw += d_yaw;
    pitch = clampf(pitch + d_pitch, -1.45f, 1.45f);
}

void OrbitCamera::look(float dx, float dy) noexcept {
    constexpr float kSensitivity = 0.0065f;
    look_angles(-dx * kSensitivity, dy * kSensitivity);
}

void OrbitCamera::orbit(float dx, float dy) noexcept {
    constexpr float kSensitivity = 0.0065f;
    orbit_angles(-dx * kSensitivity, dy * kSensitivity);
}

float OrbitCamera::rad_per_pixel(int viewport_height) const noexcept {
    // Screen-center pinhole derivative: 1 pixel subtends 2 * tan(fov / 2) / H radians.
    const float h = static_cast<float>(std::max(1, viewport_height));
    return (2.0f * std::tan(deg_to_rad(fov_deg) * 0.5f)) / h;
}

void OrbitCamera::touch_look(float dx, float dy, int viewport_height) noexcept {
    // Inverted grab-the-scene drag: dragging finger right/down slides the scene right/down 1:1 with FOV.
    const float rpp = rad_per_pixel(viewport_height);
    const float cos_p = std::max(std::cos(pitch), 0.25f);
    look_angles((dx * rpp) / cos_p, -dy * rpp);
}

void OrbitCamera::touch_orbit(float dx, float dy, int viewport_height) noexcept {
    const float rpp = rad_per_pixel(viewport_height);
    const float cos_p = std::max(std::cos(pitch), 0.25f);
    orbit_angles((dx * rpp) / cos_p, -dy * rpp);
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

void OrbitCamera::pan_screen(float dx, float dy, float ref_distance, int viewport_height) noexcept {
    // Translates the plane at `ref_distance` 1:1 under screen-space pixels (FOV & viewport-height normalized).
    const float scale = ref_distance * rad_per_pixel(viewport_height);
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

void OrbitCamera::dolly_free(float pinch_px, float move_scale, int viewport_height) noexcept {
    // Linear, symmetric forward/backward translation independent of hidden orbit `distance`.
    const float h = static_cast<float>(std::max(1, viewport_height));
    target += forward() * ((pinch_px / h) * move_scale);
}

void OrbitCamera::move_target(float forward_amt, float right_amt, float up_amt) noexcept {
    target += forward() * forward_amt + right() * right_amt + up() * up_amt;
}

WorldPos OrbitCamera::world_target(TileCoord origin) const noexcept {
    return WorldPos::make_normalized(origin, target);
}

WorldPos OrbitCamera::world_position(TileCoord origin) const noexcept {
    return WorldPos::make_normalized(origin, position());
}

GpuCamera OrbitCamera::compute_gpu_camera(float aspect) const noexcept {
    return GpuCamera{
        .origin_fov = Vec4(position(), fov_deg),
        .forward_aspect = Vec4(forward(), aspect),
        .right_pad = Vec4(right(), 0.0f),
        .up_pad = Vec4(up(), 0.0f),
    };
}

bool Scene::rebase_floating_origin() noexcept {
    const WorldPos wt = camera.world_target(origin_tile);
    if (wt.tile == origin_tile) return false;
    const TileCoord delta = wt.tile - origin_tile;
    const float shift_x = static_cast<float>(delta.tx) * kWorldTileSizeWorld;
    const float shift_z = static_cast<float>(delta.tz) * kWorldTileSizeWorld;
    origin_tile = wt.tile;
    camera.target = wt.local;
    if (std::fabs(lod_center_xz.x) < 1e8f) {
        lod_center_xz.x -= shift_x;
        lod_center_xz.y -= shift_z;
    }
    if (std::fabs(lod_eye_pos.x) < 1e8f) {
        lod_eye_pos.x -= shift_x;
        lod_eye_pos.z -= shift_z;
    }
    for (auto& ring : detail_rings) {
        if (std::fabs(ring.center_xz.x) < 1e8f) {
            ring.center_xz.x -= shift_x;
            ring.center_xz.y -= shift_z;
        }
        if (ring.uv_rect.z > 0.0f) {
            ring.world_rect.x -= shift_x;
            ring.world_rect.y -= shift_z;
            ring.world_rect.z -= shift_x;
            ring.world_rect.w -= shift_z;
        }
    }
    for (auto& d : decal_rings) {
        if (d.world_rect.z > d.world_rect.x) {
            d.world_rect.x -= shift_x;
            d.world_rect.y -= shift_z;
            d.world_rect.z -= shift_x;
            d.world_rect.w -= shift_z;
        }
    }
    if (hover_bld_enabled) {
        hover_bld_box.x -= shift_x;
        hover_bld_box.y -= shift_z;
    }
    return true;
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
        // Preserve mirror-polished metals (e.g., convex safety mirror chrome <= 0.02)
        if (mat_id == std::to_underlying(MaterialType::Metal) && m.params.x > 0.02f) {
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

void Scene::prebuild_blas_bvhs(std::vector<BlasMesh>& meshes) {
    for (auto& bm : meshes) {
        if (!bm.triangles.empty() && bm.prebuilt_bvh.empty()) {
            build_bvh(bm.triangles, bm.prebuilt_bvh);
        }
    }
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
        // Why: All tracers (CPU, GLSL, WGSL, raycast_primary) treat bvh_nodes[0] as the static BVH root
        //      whenever tlas_root > 0. For pure-TLAS scenes (e.g., tiled worlds without static macro triangles),
        //      reserve bvh_nodes[0] as an empty inverted-AABB sentinel so BLAS #0 is never ghost-traced at (0,0,0).
        if (bvh_nodes.empty()) {
            bvh_nodes.push_back(GpuBvhNode{
                .bmin_left = Vec4(1e30f, 1e30f, 1e30f, 0.0f),
                .bmax_count = Vec4(-1e30f, -1e30f, -1e30f, 0.0f),
            });
        }
        const size_t nblas = blas_meshes.size();
        std::vector<std::vector<GpuBvhNode>> blas_node_lists(nblas);
        // Only build local BVHs for BLAS meshes lacking a prebuilt cache (e.g. dynamic pillars/stations).
        std::vector<size_t> to_build;
        to_build.reserve(nblas);
        for (size_t bi = 0u; bi < nblas; ++bi) {
            if (!blas_meshes[bi].triangles.empty() && blas_meshes[bi].prebuilt_bvh.empty()) {
                to_build.push_back(bi);
            }
        }
#ifndef __wasm__
        if (to_build.size() > 1u) {
            unsigned int nth = std::thread::hardware_concurrency();
            if (nth == 0u) nth = 4u;
            const size_t workers = std::min<size_t>(nth, to_build.size());
            std::atomic<size_t> next_k{0u};
            auto build_worker = [&]() {
                while (true) {
                    const size_t k = next_k.fetch_add(1u, std::memory_order_relaxed);
                    if (k >= to_build.size()) break;
                    const size_t bi = to_build[k];
                    build_bvh(blas_meshes[bi].triangles, blas_node_lists[bi]);
                }
            };
            std::vector<std::thread> ths;
            ths.reserve(workers - 1u);
            for (size_t wi = 1u; wi < workers; ++wi) ths.emplace_back(build_worker);
            build_worker();
            for (auto& th : ths) th.join();
        } else if (to_build.size() == 1u) {
            const size_t bi = to_build[0];
            build_bvh(blas_meshes[bi].triangles, blas_node_lists[bi]);
        }
#else
        for (size_t bi : to_build) {
            build_bvh(blas_meshes[bi].triangles, blas_node_lists[bi]);
        }
#endif

        std::vector<int> blas_roots(nblas, -1);
        for (size_t bi = 0u; bi < nblas; ++bi) {
            const auto& bm = blas_meshes[bi];
            const auto& local_nodes = bm.prebuilt_bvh.empty() ? blas_node_lists[bi] : bm.prebuilt_bvh;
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

SceneRayHit Scene::raycast_primary(const Vec3& ro, const Vec3& rd,
                                   float max_t, float min_t) const noexcept {
    SceneRayHit res{};
    float best_t = max_t;
    int best_sphere = -1;
    int best_tri = -1;
    bool best_is_inst = false;
    int best_mat_ov = -1;
    float best_cy = 1.0f;
    float best_sy = 0.0f;

    for (size_t i = 0u; i < spheres.size(); ++i) {
        const Vec3 center = spheres[i].center_radius.xyz();
        const float radius = spheres[i].center_radius.w;
        const Vec3 oc = ro - center;
        const float b = dot(oc, rd);
        const float c = dot(oc, oc) - radius * radius;
        const float disc = b * b - c;
        if (disc > 0.0f) {
            const float sqrt_d = std::sqrt(disc);
            float t = -b - sqrt_d;
            if (t < min_t) t = -b + sqrt_d;
            if (t >= min_t && t < best_t) {
                best_t = t;
                best_sphere = static_cast<int>(i);
                best_tri = -1;
            }
        }
    }

    const bool use_split = triangles.empty() && !tri_geom_cache.empty() &&
                           tri_shade_cache.size() == tri_geom_cache.size();
    const size_t ntris = use_split ? tri_geom_cache.size() : triangles.size();
    const bool has_static = !bvh_nodes.empty() && tlas_root != 0 && ntris > 0u &&
                            (bvh_nodes[0].bmin_left.x <= bvh_nodes[0].bmax_count.x);
    const bool has_tlas = tlas_root >= 0 &&
                          static_cast<size_t>(tlas_root) < bvh_nodes.size() &&
                          !instances.empty() && ntris > 0u;

    if (has_static || has_tlas) {
        auto make_inv = [](const Vec3& d) noexcept -> Vec3 {
            return Vec3{
                std::fabs(d.x) > 1e-8f ? 1.0f / d.x : (d.x >= 0.0f ? 1e30f : -1e30f),
                std::fabs(d.y) > 1e-8f ? 1.0f / d.y : (d.y >= 0.0f ? 1e30f : -1e30f),
                std::fabs(d.z) > 1e-8f ? 1.0f / d.z : (d.z >= 0.0f ? 1e30f : -1e30f),
            };
        };
        auto hit_aabb_t = [](const Vec3& bmin, const Vec3& bmax,
                             const Vec3& rro, const Vec3& inv_d, float tmax) noexcept -> float {
            const float tx0 = (bmin.x - rro.x) * inv_d.x;
            const float tx1 = (bmax.x - rro.x) * inv_d.x;
            float tmin = std::max(0.0f, std::min(tx0, tx1));
            float thit = std::min(tmax, std::max(tx0, tx1));
            const float ty0 = (bmin.y - rro.y) * inv_d.y;
            const float ty1 = (bmax.y - rro.y) * inv_d.y;
            tmin = std::max(tmin, std::min(ty0, ty1));
            thit = std::min(thit, std::max(ty0, ty1));
            const float tz0 = (bmin.z - rro.z) * inv_d.z;
            const float tz1 = (bmax.z - rro.z) * inv_d.z;
            tmin = std::max(tmin, std::min(tz0, tz1));
            thit = std::min(thit, std::max(tz0, tz1));
            return (thit >= tmin) ? tmin : 1e30f;
        };
        auto fetch_geom = [&](int ti, Vec3& v0, Vec3& e1, Vec3& e2) noexcept {
            if (use_split) {
                const GpuTriGeom& g = tri_geom_cache[static_cast<size_t>(ti)];
                v0 = g.v0_u0.xyz();
                e1 = g.e1_v0.xyz();
                e2 = g.e2_u1.xyz();
            } else {
                const GpuTriangle& t = triangles[static_cast<size_t>(ti)];
                v0 = t.v0_u0.xyz();
                e1 = t.e1_v0.xyz();
                e2 = t.e2_u1.xyz();
            }
        };

        struct StackEntry { int node; float t_min; };
        std::array<StackEntry, 64> stack{};
        const Vec3 inv_rd = make_inv(rd);
        const auto* nodes = bvh_nodes.data();

        if (has_static) {
            int sp = 0;
            const float root_t = hit_aabb_t(nodes[0].bmin_left.xyz(), nodes[0].bmax_count.xyz(), ro, inv_rd, best_t);
            if (root_t < best_t) stack[static_cast<size_t>(sp++)] = {0, root_t};
            while (sp > 0) {
                const StackEntry cur = stack[static_cast<size_t>(--sp)];
                if (cur.t_min >= best_t) continue;
                const GpuBvhNode& node = nodes[static_cast<size_t>(cur.node)];
                const int count = static_cast<int>(node.bmax_count.w + 0.5f);
                const int offset = static_cast<int>(node.bmin_left.w + 0.5f);
                if (count > 0) {
                    for (int k = 0; k < count; ++k) {
                        const int ti = offset + k;
                        if (ti < 0 || static_cast<size_t>(ti) >= ntris) continue;
                        Vec3 v0{}, e1{}, e2{};
                        fetch_geom(ti, v0, e1, e2);
                        const Vec3 pvec = cross(rd, e2);
                        const float det = dot(e1, pvec);
                        if (std::fabs(det) < 1e-7f) continue;
                        const float inv_det = 1.0f / det;
                        const Vec3 tvec = ro - v0;
                        const float u = dot(tvec, pvec) * inv_det;
                        if (u < 0.0f || u > 1.0f) continue;
                        const Vec3 qvec = cross(tvec, e1);
                        const float v = dot(rd, qvec) * inv_det;
                        if (v < 0.0f || u + v > 1.0f) continue;
                        const float t = dot(e2, qvec) * inv_det;
                        if (t >= min_t && t < best_t) {
                            best_t = t;
                            best_tri = ti;
                            best_is_inst = false;
                            best_mat_ov = -1;
                            best_sphere = -1;
                        }
                    }
                } else {
                    const int li = offset;
                    const int ri = offset + 1;
                    const float tl = hit_aabb_t(nodes[static_cast<size_t>(li)].bmin_left.xyz(), nodes[static_cast<size_t>(li)].bmax_count.xyz(), ro, inv_rd, best_t);
                    const float tr = hit_aabb_t(nodes[static_cast<size_t>(ri)].bmin_left.xyz(), nodes[static_cast<size_t>(ri)].bmax_count.xyz(), ro, inv_rd, best_t);
                    const bool hl = tl < best_t;
                    const bool hr = tr < best_t;
                    if (hl && hr) {
                        if (sp + 2 <= 64) {
                            if (tl < tr) { stack[static_cast<size_t>(sp++)] = {ri, tr}; stack[static_cast<size_t>(sp++)] = {li, tl}; }
                            else         { stack[static_cast<size_t>(sp++)] = {li, tl}; stack[static_cast<size_t>(sp++)] = {ri, tr}; }
                        }
                    } else if (hl) {
                        if (sp + 1 <= 64) stack[static_cast<size_t>(sp++)] = {li, tl};
                    } else if (hr) {
                        if (sp + 1 <= 64) stack[static_cast<size_t>(sp++)] = {ri, tr};
                    }
                }
            }
        }

        if (has_tlas) {
            const auto* insts = instances.data();
            int sp = 0;
            const float tlas_t = hit_aabb_t(nodes[static_cast<size_t>(tlas_root)].bmin_left.xyz(), nodes[static_cast<size_t>(tlas_root)].bmax_count.xyz(), ro, inv_rd, best_t);
            if (tlas_t < best_t) stack[static_cast<size_t>(sp++)] = {tlas_root, tlas_t};
            while (sp > 0) {
                const StackEntry cur = stack[static_cast<size_t>(--sp)];
                if (cur.t_min >= best_t) continue;
                const GpuBvhNode& node = nodes[static_cast<size_t>(cur.node)];
                const int count = static_cast<int>(node.bmax_count.w + 0.5f);
                const int offset = static_cast<int>(node.bmin_left.w + 0.5f);
                if (count > 0) {
                    for (int k = 0; k < count; ++k) {
                        const GpuInstance& inst = insts[static_cast<size_t>(offset + k)];
                        const float sc = inst.pos_scale.w;
                        const float inv_s = 1.0f / std::max(sc, 1e-5f);
                        const Vec3 d = (ro - inst.pos_scale.xyz()) * inv_s;
                        const float cy = inst.rot_blas.x;
                        const float sy = inst.rot_blas.y;
                        const Vec3 lro{d.x * cy - d.z * sy, d.y, d.x * sy + d.z * cy};
                        const Vec3 lrd{rd.x * cy - rd.z * sy, rd.y, rd.x * sy + rd.z * cy};
                        const Vec3 linv = make_inv(lrd);
                        const int blas_root = static_cast<int>(inst.rot_blas.z + 0.5f);
                        if (blas_root < 0 || static_cast<size_t>(blas_root) >= bvh_nodes.size()) continue;
                        const int mat_ov = (inst.rot_blas.w >= -0.5f) ? static_cast<int>(inst.rot_blas.w + 0.5f) : -1;
                        const int base_sp = sp;
                        float max_lt = best_t * inv_s;
                        const float blas_t = hit_aabb_t(nodes[static_cast<size_t>(blas_root)].bmin_left.xyz(), nodes[static_cast<size_t>(blas_root)].bmax_count.xyz(), lro, linv, max_lt);
                        if (blas_t < max_lt && sp < 64) stack[static_cast<size_t>(sp++)] = {blas_root, blas_t};
                        while (sp > base_sp) {
                            const StackEntry bcur = stack[static_cast<size_t>(--sp)];
                            max_lt = best_t * inv_s;
                            if (bcur.t_min >= max_lt) continue;
                            const GpuBvhNode& bnode = nodes[static_cast<size_t>(bcur.node)];
                            const int bc = static_cast<int>(bnode.bmax_count.w + 0.5f);
                            const int bo = static_cast<int>(bnode.bmin_left.w + 0.5f);
                            if (bc > 0) {
                                for (int m = 0; m < bc; ++m) {
                                    const int ti = bo + m;
                                    if (ti < 0 || static_cast<size_t>(ti) >= ntris) continue;
                                    Vec3 v0{}, e1{}, e2{};
                                    fetch_geom(ti, v0, e1, e2);
                                    const Vec3 pvec = cross(lrd, e2);
                                    const float det = dot(e1, pvec);
                                    if (std::fabs(det) < 1e-7f) continue;
                                    const float inv_det = 1.0f / det;
                                    const Vec3 tvec = lro - v0;
                                    const float u = dot(tvec, pvec) * inv_det;
                                    if (u < 0.0f || u > 1.0f) continue;
                                    const Vec3 qvec = cross(tvec, e1);
                                    const float v = dot(lrd, qvec) * inv_det;
                                    if (v < 0.0f || u + v > 1.0f) continue;
                                    const float t = dot(e2, qvec) * inv_det * sc;
                                    if (t >= min_t && t < best_t) {
                                        best_t = t;
                                        best_tri = ti;
                                        best_is_inst = true;
                                        best_mat_ov = mat_ov;
                                        best_cy = cy;
                                        best_sy = sy;
                                        best_sphere = -1;
                                    }
                                }
                            } else {
                                max_lt = best_t * inv_s;
                                const float tl = hit_aabb_t(nodes[static_cast<size_t>(bo)].bmin_left.xyz(), nodes[static_cast<size_t>(bo)].bmax_count.xyz(), lro, linv, max_lt);
                                const float tr = hit_aabb_t(nodes[static_cast<size_t>(bo + 1)].bmin_left.xyz(), nodes[static_cast<size_t>(bo + 1)].bmax_count.xyz(), lro, linv, max_lt);
                                const bool hl = tl < max_lt;
                                const bool hr = tr < max_lt;
                                if (hl && hr) {
                                    if (sp + 2 <= 64) {
                                        if (tl < tr) { stack[static_cast<size_t>(sp++)] = {bo + 1, tr}; stack[static_cast<size_t>(sp++)] = {bo, tl}; }
                                        else         { stack[static_cast<size_t>(sp++)] = {bo, tl}; stack[static_cast<size_t>(sp++)] = {bo + 1, tr}; }
                                    }
                                } else if (hl) {
                                    if (sp + 1 <= 64) stack[static_cast<size_t>(sp++)] = {bo, tl};
                                } else if (hr) {
                                    if (sp + 1 <= 64) stack[static_cast<size_t>(sp++)] = {bo + 1, tr};
                                }
                            }
                        }
                    }
                } else {
                    const int li = offset;
                    const int ri = offset + 1;
                    const float tl = hit_aabb_t(nodes[static_cast<size_t>(li)].bmin_left.xyz(), nodes[static_cast<size_t>(li)].bmax_count.xyz(), ro, inv_rd, best_t);
                    const float tr = hit_aabb_t(nodes[static_cast<size_t>(ri)].bmin_left.xyz(), nodes[static_cast<size_t>(ri)].bmax_count.xyz(), ro, inv_rd, best_t);
                    const bool hl = tl < best_t;
                    const bool hr = tr < best_t;
                    if (hl && hr) {
                        if (sp + 2 <= 64) {
                            if (tl < tr) { stack[static_cast<size_t>(sp++)] = {ri, tr}; stack[static_cast<size_t>(sp++)] = {li, tl}; }
                            else         { stack[static_cast<size_t>(sp++)] = {li, tl}; stack[static_cast<size_t>(sp++)] = {ri, tr}; }
                        }
                    } else if (hl) {
                        if (sp + 1 <= 64) stack[static_cast<size_t>(sp++)] = {li, tl};
                    } else if (hr) {
                        if (sp + 1 <= 64) stack[static_cast<size_t>(sp++)] = {ri, tr};
                    }
                }
            }
        }
    }

    if (best_tri >= 0) {
        Vec3 v0{}, e1{}, e2{};
        const bool use_split_n = triangles.empty() && !tri_geom_cache.empty() &&
                                 tri_shade_cache.size() == tri_geom_cache.size();
        if (use_split_n) {
            const GpuTriGeom& g = tri_geom_cache[static_cast<size_t>(best_tri)];
            v0 = g.v0_u0.xyz();
            e1 = g.e1_v0.xyz();
            e2 = g.e2_u1.xyz();
        } else {
            const GpuTriangle& t = triangles[static_cast<size_t>(best_tri)];
            v0 = t.v0_u0.xyz();
            e1 = t.e1_v0.xyz();
            e2 = t.e2_u1.xyz();
        }
        (void)v0;
        Vec3 n = normalize(cross(e1, e2));
        if (best_is_inst) {
            n = normalize(Vec3{n.x * best_cy + n.z * best_sy, n.y, -n.x * best_sy + n.z * best_cy});
        }
        if (length_sq(n) < 1e-6f) n = Vec3{0.0f, 1.0f, 0.0f};
        if (dot(n, rd) > 0.0f) n = -n;
        const Vec4 mat_p = use_split_n ? tri_shade_cache[static_cast<size_t>(best_tri)].mat_pad
                                       : triangles[static_cast<size_t>(best_tri)].mat_pad;
        res.hit = true;
        res.is_tri = true;
        res.is_inst = best_is_inst;
        res.t = best_t;
        res.pos = ro + rd * best_t;
        res.normal = n;
        res.mat_idx = (best_is_inst && best_mat_ov >= 0) ? best_mat_ov : static_cast<int>(mat_p.x + 0.5f);
        // Generic instanced props MUST report obj_id=0; instanced world-tile BLASes (slots 1..25)
        // and hero BLASes (slot 30) carry packed obj_ids >= kTileObjIdBase.
        const uint32_t raw_oid = (mat_p.y > 0.5f) ? static_cast<uint32_t>(mat_p.y + 0.5f) : 0u;
        res.obj_id = (!best_is_inst || is_instanced_building_or_hero_obj_id(raw_oid)) ? raw_oid : 0u;
    } else if (best_sphere >= 0) {
        const Vec3 hit_p = ro + rd * best_t;
        Vec3 n = normalize(hit_p - spheres[static_cast<size_t>(best_sphere)].center_radius.xyz());
        if (dot(n, rd) > 0.0f) n = -n;
        res.hit = true;
        res.is_tri = false;
        res.t = best_t;
        res.pos = hit_p;
        res.normal = n;
        res.mat_idx = best_sphere;
    }
    return res;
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

std::vector<GroundDetailRequest> Scene::plan_ground_detail_updates(bool draft_only, int max_res) const {
    std::vector<GroundDetailRequest> out;
    auto any_ring_active = [&]() {
        for (const auto& ring : detail_rings) {
            if (ring.uv_rect.z > 0.0f) return true;
        }
        return false;
    };

    if (ground_mat_index < 0) {
        if (detail_mat_index != -1 || any_ring_active()) {
            out.push_back(GroundDetailRequest{.tier = kDetailRingCount, .resolution = 0});
        }
        return out;
    }

    RtgHeader hdr{};
    if (ground_rtg_decoded) {
        hdr = ground_rtg_decoded->hdr;
    } else if (ground_rtg_bytes.size() >= sizeof(RtgHeader)) {
        std::memcpy(&hdr, ground_rtg_bytes.data(), sizeof(RtgHeader));
    } else {
        return out;
    }
    if (std::memcmp(hdr.magic, "RTG1", 4) != 0 || hdr.x1 <= hdr.x0 || hdr.z1 <= hdr.z0) {
        return out;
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
            out.push_back(GroundDetailRequest{.tier = kDetailRingCount, .resolution = 0});
        }
        return out;
    }

    // First deactivate any ring finer than the current altitude allows.
    for (int r = 0; r < kDetailRingCount; ++r) {
        if (alt >= specs[static_cast<size_t>(r)].max_alt &&
            detail_rings[static_cast<size_t>(r)].uv_rect.z > 0.0f) {
            out.push_back(GroundDetailRequest{.tier = r, .resolution = 0});
        }
    }

    // Prioritize largest stale/missing active ring first (T2 -> T1 -> T0) so fast camera movement
    // keeps broad surrounding ground detail fresh instead of starving T2/T1 behind T0 rebuilds.
    const float span_x = hdr.x1 - hdr.x0;
    const float span_z = hdr.z1 - hdr.z0;
    const float inv_sx = 1.0f / span_x;
    const float inv_sz = 1.0f / span_z;
    for (int r = kDetailRingCount - 1; r >= 0; --r) {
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
        out.push_back(GroundDetailRequest{
            .tier = r,
            .resolution = target_res,
            .half_win = half_w,
            .focus_x = focus_x,
            .focus_z = focus_z,
            .uv_rect = uv_rect,
        });
    }

    return out;
}

std::optional<GroundDetailRequest> Scene::plan_ground_detail_update(bool draft_only, int max_res) const {
    auto reqs = plan_ground_detail_updates(draft_only, max_res);
    if (reqs.empty()) return std::nullopt;
    return reqs.front();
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
