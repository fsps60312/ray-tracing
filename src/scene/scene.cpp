#include "scene/scene.h"
#include "io/ground_gen.h"
#include "io/proc_mesh.h"
#include "io/scene_loader.h"
#include "scene/bvh.h"
#include "scene/preset_scenes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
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
    distance = clampf(distance * std::exp(-delta * 0.12f), 0.2f, 500.0f);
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
    dirty = true;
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
}

void Scene::rebuild_acceleration(bool consume_staging) {
    // 2. Build static BVH over world-space triangles
    build_bvh(triangles, bvh_nodes);

    // 3. Build local BLAS BVHs for unique instanced meshes & append after static BVH
    instances.clear();
    tlas_root = -1;
    if (!pending_instances.empty() && !blas_meshes.empty()) {
        std::vector<int> blas_roots(blas_meshes.size(), -1);
        for (size_t bi = 0; bi < blas_meshes.size(); ++bi) {
            auto& bm = blas_meshes[bi];
            if (bm.triangles.empty()) continue;
            std::vector<GpuBvhNode> local_nodes;
            build_bvh(bm.triangles, local_nodes);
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

        // 4. Build TLAS over all GpuInstances (world AABBs transformed by pos + scale * Ry)
        std::vector<InstanceBounds> inst_bounds;
        instances.reserve(pending_instances.size());
        inst_bounds.reserve(pending_instances.size());
        for (const auto& pi : pending_instances) {
            if (pi.blas_index < 0 || static_cast<size_t>(pi.blas_index) >= blas_roots.size()) continue;
            const int root = blas_roots[static_cast<size_t>(pi.blas_index)];
            if (root < 0) continue;
            const float rad = deg_to_rad(pi.rot_y_deg);
            const float cy = std::cos(rad);
            const float sy = std::sin(rad);
            const float sc = pi.scale;
            instances.push_back(GpuInstance{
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
            inst_bounds.push_back(InstanceBounds{wmin, wmax});
        }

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
    dirty = true;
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
    lod_center_xz = {eye.x, eye.z};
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

bool Scene::update_ground_detail(int detail_res) {
    if (ground_mat_index < 0 || ground_rtg_bytes.size() < sizeof(RtgHeader)) {
        if (detail_mat_index != -1) {
            detail_mat_index = -1;
            detail_uv_rect = {0.0f, 0.0f, 0.0f, 0.0f};
            detail_dirty = true;
            return true;
        }
        return false;
    }

    RtgHeader hdr{};
    std::memcpy(&hdr, ground_rtg_bytes.data(), sizeof(RtgHeader));
    if (std::memcmp(hdr.magic, "RTG1", 4) != 0 || hdr.x1 <= hdr.x0 || hdr.z1 <= hdr.z0) {
        return false;
    }

    const Vec3 eye = camera.position();
    if (camera.distance >= 12.0f && eye.y >= 1.5f) {
        if (detail_mat_index != -1) {
            detail_mat_index = -1;
            detail_uv_rect = {0.0f, 0.0f, 0.0f, 0.0f};
            detail_dirty = true;
            return true;
        }
        return false;
    }

    const Vec3 fwd = camera.forward();
    const float fxz_len = std::hypot(fwd.x, fwd.z);
    const float step_fwd = std::min(0.85f, camera.distance);
    float focus_x = eye.x + ((fxz_len > 1e-4f) ? (fwd.x / fxz_len) * step_fwd : 0.0f);
    float focus_z = eye.z + ((fxz_len > 1e-4f) ? (fwd.z / fxz_len) * step_fwd : 0.0f);

    const float half_win = 1.2f; // 240 m x 240 m local detail patch
    const float win_span = half_win * 2.0f;
    focus_x = clampf(focus_x, hdr.x0 + half_win, hdr.x1 - half_win);
    focus_z = clampf(focus_z, hdr.z0 + half_win, hdr.z1 - half_win);

    if (detail_mat_index == ground_mat_index && detail_uv_rect.z > 0.0f) {
        if (std::hypot(focus_x - detail_center_xz.x, focus_z - detail_center_xz.y) < 0.60f) {
            return false;
        }
    }

    const float wx0 = focus_x - half_win;
    const float wx1 = wx0 + win_span;
    const float wz0 = focus_z - half_win;
    const float wz1 = wz0 + win_span;

    std::string err;
    auto img = rasterize_rtg_region(ground_rtg_bytes, std::clamp(detail_res, 512, 2048), wx0, wx1, wz0, wz1, &err);
    if (!img) {
        std::fprintf(stderr, "[scene] WARN: detail rasterize failed (%s)\n", err.c_str());
        return false;
    }

    // Exact match to terrain.obj non-wrapping UV mapping: u=0.001+0.998*fx, wrapped.y=0.001+0.998*fz
    const float inv_sx = 1.0f / (hdr.x1 - hdr.x0);
    const float inv_sz = 1.0f / (hdr.z1 - hdr.z0);
    detail_uv_rect = {
        0.001f + 0.998f * ((wx0 - hdr.x0) * inv_sx),
        0.001f + 0.998f * ((wz0 - hdr.z0) * inv_sz),
        0.998f * (win_span * inv_sx),
        0.998f * (win_span * inv_sz),
    };
    detail_width = img->width;
    detail_height = img->height;
    detail_rgba = std::move(img->pixels);
    detail_mat_index = ground_mat_index;
    detail_center_xz = {focus_x, focus_z};
    detail_dirty = true;
    return true;
}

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
    if (auto s = load_scene_from_file("assets/scenes/taipei_city.scene", &err)) {
        return std::move(*s);
    }
    std::fprintf(stderr, "[scene] WARN: taipei_city fallback (%s)\n", err.c_str());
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

} // namespace rt
