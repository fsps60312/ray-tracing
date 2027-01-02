#include "io/ground_gen.h"
#include "io/hero_loader.h"
#include "io/obj_parse.h"
#include "io/png_loader.h"
#include "io/proc_mesh.h"
#include "io/rtb_loader.h"
#include "io/rtp_loader.h"
#include "io/scene_loader.h"
#include "io/world_tile.h"
#include "math/math.h"
#include "physics/rigid_body_3d.h"
#include "physics/scene_collider.h"
#include "physics/vehicle_3d.h"
#include "physics/vehicle_mesh.h"
#include "platform/platform.h"
#include "platform/touch_gesture.h"
#include "scene/async_updater.h"
#include "scene/camera_script.h"
#include "scene/console_cmd.h"
#include "scene/scene.h"
#include "tracer/adaptive_budget.h"
#include "tracer/tracer.h"
#include "ui/nav_overlay.h"
#include "ui/ttf_font.h"
#include "ui/font8x8.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <string>
#include <string_view>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <cstdlib>
#include <span>
#include <thread>
#include <type_traits>

static void require(bool cond, const char* msg) {
    if (!cond) {
        std::fprintf(stderr, "[FAIL] %s\n", msg);
        std::exit(1);
    }
}

int main(int argc, char** argv) {
    using namespace rt;

    bool list_only = false;
    std::string filter;
    for (int ai = 1; ai < argc; ++ai) {
        const std::string_view arg = argv[ai];
        if (arg == "--list") {
            list_only = true;
        } else if (arg == "--only" && ai + 1 < argc) {
            filter = argv[++ai];
        } else if (arg.starts_with("--only=")) {
            filter = std::string(arg.substr(7));
        } else {
            std::fprintf(stderr, "Usage: %s [--list] [--only <substr>]\n", argv[0]);
            return 2;
        }
    }
    auto to_lower = [](std::string_view sv) {
        std::string out(sv);
        for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return out;
    };
    const std::string filter_lc = to_lower(filter);
    int matched_cases = 0;
    auto run_case = [&](const char* name, auto&& fn) {
        if (list_only) {
            std::printf("  %s\n", name);
            ++matched_cases;
            return;
        }
        if (!filter_lc.empty() && to_lower(name).find(filter_lc) == std::string::npos) return;
        ++matched_cases;
        fn();
    };

    // Shared baseline scene/tracer (lazily built only when a case needing them runs).
    bool core_ready = false;
    Scene scene{};
    constexpr int kW = 64;
    constexpr int kH = 36;
    constexpr size_t kCount = static_cast<size_t>(kW) * static_cast<size_t>(kH);
    CpuTracer tracer;
    auto ensure_core_scene = [&]() {
        if (core_ready) return;
        core_ready = true;
        scene = create_default_scene();
        require(!scene.spheres.empty(), "default scene has spheres");
        tracer.resize(kW, kH);
        tracer.trace_full_frame(scene, 6);
        tracer.trace_full_frame(scene, 6);
    };

    run_case("core_scene_render", [&]() {
    // 1. Compile-time layout, math, and constexpr font atlas verification
    static_assert(std::is_trivially_copyable_v<GpuSphere>);
    static_assert(std::is_standard_layout_v<GpuSphere>);
    static_assert(sizeof(GpuSphere) == 48, "GpuSphere must be 48 bytes");
    static_assert(alignof(GpuSphere) == 16);

    static_assert(std::is_trivially_copyable_v<GpuCamera>);
    static_assert(std::is_standard_layout_v<GpuCamera>);
    static_assert(sizeof(GpuCamera) == 64, "GpuCamera must be 64 bytes");
    static_assert(alignof(GpuCamera) == 16);

    static_assert(std::is_trivially_copyable_v<GpuMaterial>);
    static_assert(std::is_standard_layout_v<GpuMaterial>);
    static_assert(sizeof(GpuMaterial) == 64, "GpuMaterial must be 64 bytes");
    static_assert(alignof(GpuMaterial) == 16);

    static_assert(std::is_trivially_copyable_v<GpuTriangle>);
    static_assert(std::is_standard_layout_v<GpuTriangle>);
    static_assert(sizeof(GpuTriangle) == 112, "GpuTriangle must be 112 bytes");
    static_assert(alignof(GpuTriangle) == 16);

    static_assert(std::is_trivially_copyable_v<GpuBvhNode>);
    static_assert(std::is_standard_layout_v<GpuBvhNode>);
    static_assert(sizeof(GpuBvhNode) == 32, "GpuBvhNode must be 32 bytes");
    static_assert(alignof(GpuBvhNode) == 16);

    static_assert(clampf(-2.0f, 0.0f, 1.0f) == 0.0f);
    static_assert(clampf(2.0f, 0.0f, 1.0f) == 1.0f);
    static_assert(dot(Vec3{1.0f, 0.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}) == 0.0f);
    static_assert(cross(Vec3{0.0f, 1.0f, 0.0f}, Vec3{0.0f, 0.0f, 1.0f}) == Vec3{1.0f, 0.0f, 0.0f});
    static_assert(reflect(Vec3{0.0f, -1.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}) == Vec3{0.0f, 1.0f, 0.0f});
    static_assert(pcg_hash(42u) != pcg_hash(43u));

    static constexpr auto kAtlas = build_font_atlas();
    static_assert(kAtlas[static_cast<size_t>((kFontAtlasSize - 1) * kFontAtlasSize + (kFontAtlasSize - 1))] == 255u);
    static_assert(kAtlas[0] == 0u);

    // 2. Build default scene and trace 2 full frames at 64x36
    ensure_core_scene();
    require(tracer.frame_index() == 2, "frame_index increments after 2 full frames");

    // 3. Verify all pixels are finite and have non-trivial luminance variance
    const std::span<const float> px = tracer.pixels();
    require(px.size() == kCount * 4u, "pixel span size matches width * height * 4");

    double sum = 0.0;
    double sum_sq = 0.0;
    for (size_t i = 0; i < kCount; ++i) {
        const float r = px[i * 4u + 0u];
        const float g = px[i * 4u + 1u];
        const float b = px[i * 4u + 2u];
        const float a = px[i * 4u + 3u];
        require(std::isfinite(r) && std::isfinite(g) && std::isfinite(b) && std::isfinite(a),
                "all output pixels are finite (no NaN/Inf)");
        const double lum = 0.2126 * static_cast<double>(r) +
                           0.7152 * static_cast<double>(g) +
                           0.0722 * static_cast<double>(b);
        sum += lum;
        sum_sq += lum * lum;
    }
    const double mean = sum / static_cast<double>(kCount);
    const double variance = (sum_sq / static_cast<double>(kCount)) - (mean * mean);
    std::printf("[test] Rendered %dx%d x2 frames: mean_lum=%.4f variance=%.4f\n", kW, kH, mean, variance);
    require(variance > 0.001, "rendered image has non-trivial brightness variance");

    // 4. Inspect center pixel (32, 18)
    const auto res = tracer.inspect_pixel(scene, 32, 18, 6, true);
    require(res.has_value(), "inspect_pixel returns a result");
    require(res->hit, "center pixel hits a sphere");
    const float nlen = length(res->normal);
    require(std::fabs(nlen - 1.0f) < 0.01f, "hit normal is unit length");
    require(is_finite_vec3(res->color), "inspected color is finite");

    });

    run_case("orbit_camera", [&]() {
    ensure_core_scene();
    // 5. Verify OrbitCamera maneuvers & InputState multi-device state
    OrbitCamera cam = scene.camera;
    const float init_dist = cam.distance;
    cam.orbit(120.0f, -45.0f);
    cam.pan(30.0f, -15.0f);
    cam.zoom(1.5f);
    cam.move_target(0.5f, -0.25f, 0.1f);
    require(cam.distance < init_dist && cam.distance >= 1.2f, "camera zoom moves closer within bounds");
    const GpuCamera gpu_cam = cam.compute_gpu_camera(16.0f / 9.0f);
    require(is_finite_vec3(gpu_cam.origin_fov.xyz()), "camera origin is finite after moves");
    require(std::fabs(length(gpu_cam.forward_aspect.xyz()) - 1.0f) < 0.01f, "camera forward is unit");
    require(std::fabs(length(gpu_cam.right_pad.xyz()) - 1.0f) < 0.01f, "camera right is unit");
    require(std::fabs(length(gpu_cam.up_pad.xyz()) - 1.0f) < 0.01f, "camera up is unit");

    InputState in{};
    in.scroll_x = 1.5f;
    in.set_key(Key::Left, true);
    in.set_key(Key::Plus, true);
    in.set_key(Key::Space, true);
    require(in.key_down(Key::Left) && in.key_pressed(Key::Plus) && in.key_pressed(Key::Space),
            "InputState tracks navigation keys");
    in.begin_frame();
    require(in.scroll_x == 0.0f && in.scroll_y == 0.0f && !in.key_pressed(Key::Space),
            "InputState::begin_frame resets per-frame scroll and pressed flags");

    });

    run_case("png_decoder", [&]() {
    // 6. Zero-dependency PNG decoder tests (valid + corrupt inputs)
    const auto marble = load_png_rgba("assets/textures/checker_marble.png");
    require(marble.has_value() && marble->width == 256 && marble->height == 256 &&
                marble->pixels.size() == 256u * 256u * 4u,
            "decode checker_marble.png 256x256 RGBA8");
    const auto wood = load_png_rgba("assets/textures/wood_plinth.png");
    require(wood.has_value() && wood->width == 256 && wood->height == 256,
            "decode wood_plinth.png 256x256 RGBA8");
    const auto showcase_png = load_png_rgba("render/current-images/showcase.png");
    require(showcase_png.has_value() && showcase_png->width == 800 && showcase_png->height == 450,
            "decode render/current-images/showcase.png 800x450 RGBA8");
    static constexpr std::array<uint8_t, 12> kBadPng = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 1};
    require(!decode_png_rgba(kBadPng).has_value(), "corrupt PNG safely returns nullopt");

    });

    run_case("scene_obj", [&]() {
    // 7. Portable .scene & standalone .obj + BVH + texture atlas tests
    const auto shrine = load_scene_from_file("assets/scenes/crystal_shrine.scene");
    require(shrine.has_value(), "load crystal_shrine.scene");
    require(!shrine->triangles.empty() && !shrine->bvh_nodes.empty() && !shrine->materials.empty(),
            "crystal_shrine has triangles, BVH nodes, and materials");
    require(shrine->atlas_width >= 256 && shrine->atlas_height >= 256,
            "crystal_shrine packed PNG textures into atlas");

    CpuTracer mesh_tracer;
    mesh_tracer.resize(64, 36);
    mesh_tracer.trace_full_frame(*shrine, 6);
    double m_sum = 0.0, m_sq = 0.0;
    for (size_t i = 0; i < kCount; ++i) {
        const float r = mesh_tracer.pixels()[i * 4u + 0u];
        const float g = mesh_tracer.pixels()[i * 4u + 1u];
        const float b = mesh_tracer.pixels()[i * 4u + 2u];
        require(std::isfinite(r) && std::isfinite(g) && std::isfinite(b),
                "crystal_shrine output pixels finite");
        const double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
        m_sum += lum;
        m_sq += lum * lum;
    }
    const double m_mean = m_sum / static_cast<double>(kCount);
    const double m_var = (m_sq / static_cast<double>(kCount)) - (m_mean * m_mean);
    std::printf("[test] crystal_shrine (%zu tri, %zu bvh, atlas %dx%d): mean=%.4f var=%.4f\n",
                shrine->triangles.size(), shrine->bvh_nodes.size(),
                shrine->atlas_width, shrine->atlas_height, m_mean, m_var);
    require(m_var > 0.001, "crystal_shrine render has non-trivial variance");

    const auto tri_hit = mesh_tracer.inspect_pixel(*shrine, 32, 18, 6, false);
    require(tri_hit.has_value() && tri_hit->hit && tri_hit->is_triangle,
            "crystal_shrine center pixel hits BVH triangle");

    const auto solo_obj = load_scene_from_file("assets/meshes/torus_knot.obj");
    require(solo_obj.has_value() && !solo_obj->triangles.empty() && !solo_obj->bvh_nodes.empty(),
            "load standalone torus_knot.obj with auto-framing");

    });

    run_case("taipei_showcase_rtb_emissive", [&]() {
    // 8. City-scale Taipei City open-data 12-district showcase (SAH BVH + atlas)
    const auto taipei = load_scene_from_file("assets/scenes/taipei_city.scene");
    require(taipei.has_value(), "load taipei_city.scene");
    require(taipei->triangles.size() > 1000u && !taipei->bvh_nodes.empty() && !taipei->materials.empty(),
            "taipei_city has >1000 triangles, SAH BVH, and materials");
    require(taipei->haze_density > 0.0f, "taipei_city enables distance aerial haze");
    require(taipei->textures.size() <= 36u, "taipei_city deduplicates textures across districts");
    bool has_coat_mat = false;
    for (const auto& m : taipei->materials) {
        if (static_cast<uint32_t>(m.albedo_type.w + 0.5f) == static_cast<uint32_t>(MaterialType::Coat)) {
            has_coat_mat = true;
            break;
        }
    }
    require(has_coat_mat, "taipei_city uses Fresnel Coat material for glass/water");
    require(taipei->sun_direct > 0.0f, "taipei_city enables direct sun NEE shadows");

    // 9. Compact RTB1 prebuilt SAH BVH binary + on-the-fly RTG1 ground synthesis verification
    const auto taipei_rtb = load_scene_from_file("assets/taipei/taipei_city.rtb");
    require(taipei_rtb.has_value(), "load taipei_city.rtb");
    require(!taipei->ground_rtg_bytes.empty() && !taipei_rtb->ground_rtg_bytes.empty(),
            "taipei_city embeds RTG1 vector ground map");
    require(taipei_rtb->triangles.size() == taipei->triangles.size(), "rtb triangle count matches .scene");
    // Exact BVH node count depends on CPU core-count slab allocation & SAH leaf bin heuristics; verify structural bounds.
    require(!taipei_rtb->bvh_nodes.empty() &&
            taipei_rtb->bvh_nodes.size() >= taipei_rtb->triangles.size() / 4u &&
            taipei_rtb->bvh_nodes.size() <= taipei_rtb->triangles.size() * 2u,
            "rtb bvh node count is structurally valid");
    require(taipei_rtb->materials.size() == taipei->materials.size(), "rtb material count matches .scene");
    require(taipei_rtb->atlas_width >= 2048 && taipei_rtb->atlas_height >= 2048,
            "rtb synthesizes 2048px ground atlas on the fly");
    require(taipei_rtb->sun_direct == taipei->sun_direct, "rtb preserves sun_direct");
    CpuTracer rtb_tracer;
    rtb_tracer.resize(32, 18);
    rtb_tracer.trace_full_frame(*taipei_rtb, 4);
    for (float v : rtb_tracer.pixels()) {
        require(std::isfinite(v), "rtb render pixels are finite");
    }
    CpuTracer city_tracer;
    city_tracer.resize(64, 36);
    city_tracer.trace_full_frame(*taipei, 4);
    double c_sum = 0.0, c_sq = 0.0;
    for (size_t i = 0; i < kCount; ++i) {
        const float r = city_tracer.pixels()[i * 4u + 0u];
        const float g = city_tracer.pixels()[i * 4u + 1u];
        const float b = city_tracer.pixels()[i * 4u + 2u];
        require(std::isfinite(r) && std::isfinite(g) && std::isfinite(b),
                "taipei_city output pixels finite");
        const double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
        c_sum += lum;
        c_sq += lum * lum;
    }
    const double c_mean = c_sum / static_cast<double>(kCount);
    const double c_var = (c_sq / static_cast<double>(kCount)) - (c_mean * c_mean);
    std::printf("[test] taipei_city (%zu tri, %zu bvh, atlas %dx%d): mean=%.4f var=%.4f\n",
                taipei->triangles.size(), taipei->bvh_nodes.size(),
                taipei->atlas_width, taipei->atlas_height, c_mean, c_var);
    require(c_var > 0.001, "taipei_city render has non-trivial variance");

    // 10. Generic PBR map_Ke emissive texture test (bit 1 of GpuMaterial.params.w)
    bool has_emissive_map = false;
    for (const auto& m : taipei->materials) {
        if ((static_cast<int>(m.params.w + 0.5f) & 2) != 0) {
            has_emissive_map = true;
            break;
        }
    }
    require(has_emissive_map, "taipei_city uses generic map_Ke emissive textures");

    });

    run_case("camera_look_jitter", [&]() {
    // 11. Eye-fixed camera look() + camera-relative move_target() + R2 sub-pixel jitter
    {
        OrbitCamera look_cam;
        look_cam.target = {1.0f, 1.5f, 2.0f};
        look_cam.yaw = 0.4f;
        look_cam.pitch = 0.2f;
        look_cam.distance = 8.0f;
        const Vec3 eye_before = look_cam.position();
        const Vec3 fwd_before = look_cam.forward();
        look_cam.look(120.0f, -60.0f);
        const Vec3 eye_after = look_cam.position();
        const Vec3 fwd_after = look_cam.forward();
        require(length(eye_after - eye_before) < 1e-4f, "camera look() keeps eye position fixed");
        require(length(fwd_after - fwd_before) > 0.05f, "camera look() rotates view direction");

        // Camera-relative movement along pitched forward/right/up basis
        look_cam.yaw = 0.6f;
        look_cam.pitch = 0.5f;
        const Vec3 cf = look_cam.forward();
        const Vec3 cr = look_cam.right();
        const Vec3 cu = look_cam.up();
        Vec3 p0 = look_cam.position();
        look_cam.move_target(2.0f, 0.0f, 0.0f);
        require(length((look_cam.position() - p0) - cf * 2.0f) < 1e-4f, "move_target forward follows camera forward");
        p0 = look_cam.position();
        look_cam.move_target(0.0f, 1.5f, 0.0f);
        require(length((look_cam.position() - p0) - cr * 1.5f) < 1e-4f, "move_target right follows camera right");
        p0 = look_cam.position();
        look_cam.move_target(0.0f, 0.0f, 1.0f);
        require(length((look_cam.position() - p0) - cu * 1.0f) < 1e-4f, "move_target up follows camera up");

        look_cam.pitch = 1.44f;
        look_cam.move_target(2.0f, -1.0f, 0.5f);
        require(std::isfinite(look_cam.target.x) && std::isfinite(look_cam.target.y) && std::isfinite(look_cam.target.z),
                "steep-pitch move_target() stays finite");
        const Vec3 pos_steep = look_cam.position();
        require(std::isfinite(pos_steep.x) && std::isfinite(pos_steep.y) && std::isfinite(pos_steep.z),
                "steep-pitch camera position stays finite");

        const Scene def_sc = create_default_scene();
        const GpuCamera gcam = def_sc.camera.compute_gpu_camera(16.0f / 9.0f);
        for (int s = 0; s < 8; ++s) {
            const Vec3 col = cpu_trace_sample(def_sc, gcam, 32, 18, 64, 36, s, 4);
            require(std::isfinite(col.x) && std::isfinite(col.y) && std::isfinite(col.z),
                    "R2 sub-pixel jitter sample is finite");
        }
    }

    });

    run_case("tlas_blas", [&]() {
    // 12. Generic 2-level TLAS/BLAS instancing + RTB v3 round-trip
    {
        static_assert(sizeof(GpuInstance) == 32);
        const std::string inst_text =
            "sky 1.0\n"
            "camera target 0 0.4 0 yaw 0.2 pitch 0.25 distance 4.8 fov 45\n"
            "instance assets/meshes/torus_knot.obj pos -0.9 0.4 0 rot 0 25 0 scale 0.7\n"
            "instance assets/meshes/torus_knot.obj pos 0.9 0.4 0 rot 0 -40 0 scale 0.7 mat emissive albedo 0.2 0.8 1.0 emission 3.0\n";
        std::string ierr;
        auto isc = load_scene_from_text(inst_text, ".", &ierr);
        require(isc.has_value(), "load instanced .scene");
        require(isc->instances.size() == 2u, "instanced scene has 2 GpuInstances");
        require(isc->tlas_root >= 0 && static_cast<size_t>(isc->tlas_root) < isc->bvh_nodes.size(),
                "instanced scene has valid tlas_root");

        CpuTracer itr;
        itr.resize(64, 36);
        itr.trace_full_frame(*isc, 4);
        double isum = 0.0, isq = 0.0;
        for (size_t i = 0; i < kCount; ++i) {
            const float r = itr.pixels()[i * 4u + 0u];
            const float g = itr.pixels()[i * 4u + 1u];
            const float b = itr.pixels()[i * 4u + 2u];
            require(std::isfinite(r) && std::isfinite(g) && std::isfinite(b), "instanced render finite");
            const double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
            isum += lum;
            isq += lum * lum;
        }
        const double imean = isum / static_cast<double>(kCount);
        const double ivar = (isq / static_cast<double>(kCount)) - (imean * imean);
        require(ivar > 0.001, "instanced scene render has non-trivial variance");

        // Hit the left torus instance directly
        auto left_hit = itr.inspect_pixel(*isc, 18, 18, 4, false);
        require(left_hit.has_value() && left_hit->hit && left_hit->is_triangle,
                "inspect_pixel hits TLAS/BLAS instanced triangle");

        // Round-trip RTB v3
        const std::filesystem::path tmp_rtb = "build/test_inst_v3.rtb";
        require(write_rtb_raw(tmp_rtb, *isc, &ierr), "write RTB v3 raw");
        auto reloaded = load_rtb_file(tmp_rtb, &ierr);
        std::filesystem::remove(tmp_rtb);
        require(reloaded.has_value(), "reload RTB v3");
        require(reloaded->instances.size() == isc->instances.size(), "RTB v3 preserves instance count");
        require(reloaded->tlas_root == isc->tlas_root, "RTB v3 preserves tlas_root");
        require(reloaded->bvh_nodes.size() == isc->bvh_nodes.size(), "RTB v3 preserves bvh node count");
        std::printf("[test] instancing TLAS/BLAS (%zu inst, tlas_root=%d, %zu tri, %zu bvh): mean=%.4f var=%.4f\n",
                    isc->instances.size(), isc->tlas_root, isc->triangles.size(), isc->bvh_nodes.size(), imean, ivar);
    }

    });

    run_case("proc_mesh", [&]() {
    // 13. On-the-fly procedural elevated geometry (sweep profiles + quantized BLAS pillars)
    {
        const std::string proc_text =
            "sky 1.0\n"
            "camera target 0 0.08 0 yaw 0.45 pitch 0.28 distance 1.4 fov 45\n"
            "mtllib assets/taipei/taipei_city.mtl\n"
            "sweep profile box_deck width 0.14 depth 0.016 wall_h 0.010 barrier_h 0.020 mat_top taipei_road_expressway mat_side taipei_bridge_deck mat_parapet taipei_curb mat_glass taipei_glass_blue mat_rail taipei_pole_metal pts -0.4,0.08,-0.25;0.0,0.09,-0.25;0.4,0.08,-0.25\n"
            "sweep profile u_guideway width 0.092 depth 0.018 wall_h 0.014 mat_top taipei_roof_concrete mat_side taipei_bridge_deck mat_parapet taipei_curb mat_rail taipei_pole_metal pts -0.4,0.11,0.0;0.0,0.11,0.05;0.4,0.11,0.0\n"
            "sweep profile skybridge width 0.040 depth 0.006 wall_h 0.012 roof_h 0.028 mat_top taipei_sidewalk mat_side taipei_pole_metal mat_glass taipei_glass_blue mat_roof taipei_modern_white mat_rail taipei_spire pts -0.3,0.06,0.22;0.3,0.06,0.22\n"
            "sweep profile wall width 0.024 top_width 0.010 depth 0.020 wall_h 0.060 mat_side taipei_bridge_deck mat_top taipei_curb pts -0.4,0.0,0.38;0.4,0.0,0.38\n"
            "sweep profile sidewalk width 0.032 depth 0.0025 wall_h 0.0015 mat_top taipei_sidewalk mat_parapet taipei_curb mat_side taipei_curb pts -0.4,0.0,0.46;0.0,0.0,0.46;0.4,0.0,0.46\n"
            "pillar style hammerhead pos -0.15 0.092 0.02 height 0.10 cap_w 0.08 rot 0 mat taipei_bridge_deck mat_trim taipei_curb\n"
            "pillar style hammerhead pos 0.15 0.092 0.02 height 0.102 cap_w 0.08 rot 0 mat taipei_bridge_deck mat_trim taipei_curb\n"
            "pillar style portal pos 0.0 0.074 -0.25 height 0.09 cap_w 0.14 rot 0 mat taipei_bridge_deck mat_trim taipei_curb\n"
            "pillar style column pos 0.0 0.054 0.22 height 0.07 cap_w 0.036 rot 0 mat taipei_pole_metal mat_trim taipei_curb\n"
            "station pos -0.2 0.0 0.05 deck_h 0.105 length 0.72 width 0.22 rot 90 mat_side taipei_bridge_deck mat_trim taipei_curb mat_glass taipei_glass_blue mat_roof taipei_modern_white mat_rail taipei_pole_metal mat_accent taipei_landmark_beacon\n"
            "station pos 0.2 0.0 -0.10 deck_h 0.105 length 0.74 width 0.22 rot 0 mat_side taipei_bridge_deck mat_trim taipei_curb mat_glass taipei_glass_blue mat_roof taipei_modern_white mat_rail taipei_pole_metal mat_accent taipei_landmark_beacon\n";
        std::string perr;
        auto psc = load_scene_from_text(proc_text, ".", &perr);
        require(psc.has_value(), "load procedural sweep+pillar+station .scene");
        require(psc->triangles.size() > 200u, "procedural sweeps+pillars+stations emit triangles");
        require(psc->instances.size() == 6u, "procedural pillars+stations emit 6 GpuInstances");
        // Two hammerheads within 0.5m bucket share one BLAS (4 instances -> 3 unique BLASes -> fewer tris than unshared)
        for (const auto& t : psc->triangles) {
            require(std::isfinite(t.n0_v1.x) && std::isfinite(t.n0_v1.y) && std::isfinite(t.n0_v1.z),
                    "procedural triangle normals are finite");
            const float nl = length(t.n0_v1.xyz());
            require(nl > 0.9f && nl < 1.1f, "procedural triangle normals are unit length");
        }
        CpuTracer ptr;
        ptr.resize(64, 36);
        ptr.trace_full_frame(*psc, 4);
        double psum = 0.0;
        for (size_t i = 0; i < kCount; ++i) {
            const float r = ptr.pixels()[i * 4u + 0u];
            const float g = ptr.pixels()[i * 4u + 1u];
            const float b = ptr.pixels()[i * 4u + 2u];
            require(std::isfinite(r) && std::isfinite(g) && std::isfinite(b), "procedural render pixels finite");
            psum += 0.2126 * r + 0.7152 * g + 0.0722 * b;
        }
        const double pmean = psum / static_cast<double>(kCount);
        require(pmean > 0.02, "procedural render mean luminance > 0.02");
        std::printf("[test] proc_mesh (%zu inst, %zu tri, %zu bvh): mean=%.4f\n",
                    psc->instances.size(), psc->triangles.size(), psc->bvh_nodes.size(), pmean);
    }

    });

    run_case("blueprint_rtp", [&]() {
    // 14. On-the-fly multi-LOD SceneBlueprint + z-fight texture fallback + adaptive budget + RTP1 round-trip
    {
        std::string bp_text =
            "sky 1.0\n"
            "camera target 0 0.05 0 yaw 0.0 pitch 0.25 distance 1.6 fov 50\n"
            "mtllib assets/taipei/taipei_city.mtl\n"
            "sweep profile sidewalk width 0.032 depth 0.0025 wall_h 0.0015 mat_top taipei_sidewalk mat_parapet taipei_curb mat_side taipei_curb pts -0.4,0.0,0.0;0.4,0.0,0.0\n"
            "sweep profile sidewalk width 0.032 depth 0.0025 wall_h 0.0015 mat_top taipei_sidewalk mat_parapet taipei_curb mat_side taipei_curb pts -0.4,0.0,12.0;0.4,0.0,12.0\n"
            "pillar style hammerhead pos 0.0 0.09 0.0 height 0.10 cap_w 0.08 rot 0 mat taipei_bridge_deck mat_trim taipei_curb\n"
            "pillar style hammerhead pos 0.0 0.09 18.0 height 0.10 cap_w 0.08 rot 0 mat taipei_bridge_deck mat_trim taipei_curb\n"
            "station pos 0.0 0.0 2.0 deck_h 0.10 length 0.72 width 0.22 rot 0 mat_side taipei_bridge_deck mat_trim taipei_curb mat_glass taipei_glass_blue mat_roof taipei_modern_white mat_rail taipei_pole_metal mat_accent taipei_landmark_roof_blue\n"
            "instance assets/props/bollard_post.obj pos 0.0 0.0 0.0\n"
            "instance assets/props/bollard_post.obj pos 0.0 0.0 25.0\n";
        for (int i = 0; i < 40; ++i) {
            const float z = static_cast<float>(i) * 1.2f - 2.0f;
            bp_text += "building y0 0.0 y1 0.35 roof flat wall taipei_commercial roof_mat taipei_roof_concrete crown pts "
                       "-0.2," + std::to_string(z) + ";0.2," + std::to_string(z) + ";0.2," + std::to_string(z + 0.3) + ";0.0," + std::to_string(z + 0.4) + ";-0.2," + std::to_string(z + 0.3) + "\n";
        }
        // View-cone LOD check: camera looks toward -Z from (0, *, +1.6); z=+30 behind must cull, z=-30 in front stays.
        bp_text += "building y0 0.0 y1 0.35 roof flat wall taipei_commercial roof_mat taipei_roof_concrete pts -0.2,30.0;0.2,30.0;0.2,30.4;-0.2,30.4\n";
        bp_text += "building y0 0.0 y1 0.35 roof flat wall taipei_commercial roof_mat taipei_roof_concrete pts -0.2,-30.0;0.2,-30.0;0.2,-29.6;-0.2,-29.6\n";
        std::string rerr;
        auto bsc = load_scene_from_text(bp_text, ".", &rerr);
        require(bsc.has_value() && bsc->blueprint != nullptr, "load procedural blueprint .scene");
        require(bsc->lod_stats.sweep_lod0 >= 1u && bsc->lod_stats.sweep_tex_only >= 1u,
                "z-fight rule renders near sidewalk in 3D and far sidewalk via texture only");
        require(bsc->lod_stats.inst_culled >= 1u, "angular-size culling drops distant tiny bollard");
        require(bsc->lod_stats.bld_culled >= 1u, "view-cone LOD culls far behind-camera buildings");

        bsc->rebuild_adaptive_lod(2000);
        const size_t tris_tight = bsc->triangles.size();
        bsc->rebuild_adaptive_lod(60000);
        const size_t tris_rich = bsc->triangles.size();
        require(tris_tight <= tris_rich, "adaptive budget reduces tris under tight budget");

        const std::filesystem::path tmp_rtp = "build/test_bp_v1.rtp";
        require(write_rtp_raw(tmp_rtp, *bsc, &rerr), "write RTP1 raw");
        auto reloaded = load_rtp_file(tmp_rtp, &rerr, 1024, 60000);
        std::filesystem::remove(tmp_rtp);
        require(reloaded.has_value() && reloaded->blueprint != nullptr, "reload RTP1");
        require(reloaded->blueprint->buildings.size() == 42u, "RTP1 preserves buildings");
        require(reloaded->blueprint->sweeps.size() == 2u, "RTP1 preserves sweeps");
        require(reloaded->blueprint->stations.size() == 1u, "RTP1 preserves stations");
        std::printf("[test] blueprint RTP1+LOD (tight=%zu rich=%zu q=%.2f bld_cull=%zu swp_tex=%zu inst_cull=%zu)\n",
                    tris_tight, tris_rich, bsc->lod_stats.quality_scale,
                    bsc->lod_stats.bld_culled, bsc->lod_stats.sweep_tex_only, bsc->lod_stats.inst_culled);
    }

    });

    run_case("clipmap_async", [&]() {
    // 15. Multi-LOD ground detail, strip-parallel RTG rasterization, & AsyncSceneUpdater worker
    {
        std::string rerr;
        auto rt_sc = load_rtb_file("assets/taipei/taipei_city.rtb", &rerr);
        require(rt_sc.has_value() && !rt_sc->ground_rtg_bytes.empty(), "taipei_city.rtb has ground_rtg_bytes");
        auto decoded = rt_sc->ensure_rtg_decoded();
        require(decoded != nullptr, "decode_rtg_bytes succeeds");

        // Place camera at street level and verify largest-ring-first ordering (T2 -> T1 -> T0)
        // so fast camera movement never drops broad ground detail behind T0 rebuilds!
        rt_sc->camera.target = {0.0f, 0.08f, 0.0f};
        rt_sc->camera.yaw = 0.0f;
        rt_sc->camera.pitch = 0.1f;
        rt_sc->camera.distance = 1.2f;
        const auto draft_batch = rt_sc->plan_ground_detail_updates(true, 2048);
        require(draft_batch.size() == 3u &&
                draft_batch[0].tier == 2 && draft_batch[1].tier == 1 && draft_batch[2].tier == 0,
                "plan_ground_detail_updates orders stale rings largest-first (T2 -> T1 -> T0)");
        const auto req_draft = rt_sc->plan_ground_detail_update(true, 2048);
        require(req_draft.has_value() && req_draft->tier == 2 && req_draft->resolution == 512,
                "street camera prioritizes largest ring (Ring 2) draft 512px first");

        auto draft_img = rasterize_rtg_decoded(*decoded, req_draft->resolution,
                                               req_draft->focus_x - req_draft->half_win,
                                               req_draft->focus_x + req_draft->half_win,
                                               req_draft->focus_z - req_draft->half_win,
                                               req_draft->focus_z + req_draft->half_win);
        require(draft_img.has_value() && draft_img->width == 512 && draft_img->height == 512,
                "strip-parallel draft 512px rasterization succeeds");
        rt_sc->apply_ground_detail(*req_draft, std::move(*draft_img));

        // Populate all 3 rings at street level via update_ground_detail(2048)
        require(rt_sc->update_ground_detail(2048), "update_ground_detail populates all 3 nested rings");
        require(rt_sc->detail_rings[0].uv_rect.z > 0.0f && rt_sc->detail_rings[0].res_current == 2048,
                "street level activates Ring 0 at 2048px");
        require(rt_sc->detail_rings[1].uv_rect.z > 0.0f && rt_sc->detail_rings[1].res_current == 1536,
                "street level simultaneously activates Ring 1 at 1536px");
        require(rt_sc->detail_rings[2].uv_rect.z > 0.0f && rt_sc->detail_rings[2].res_current == 1024,
                "street level simultaneously activates Ring 2 at 1024px");
        require(rt_sc->detail_rings[0].uv_rect.z < rt_sc->detail_rings[1].uv_rect.z &&
                rt_sc->detail_rings[1].uv_rect.z < rt_sc->detail_rings[2].uv_rect.z,
                "nested clipmap ring extents strictly increase outward");

        // Rotating camera in place must NOT invalidate ANY clipmap ring!
        rt_sc->camera.look(240.0f, 20.0f);
        require(!rt_sc->plan_ground_detail_update(true, 2048).has_value() &&
                !rt_sc->plan_ground_detail_update(false, 2048).has_value(),
                "rotating camera in place preserves all 3 clipmap rings without re-rasterization");

        // Mid-altitude camera deactivates Ring 0 while keeping Rings 1 & 2 active
        rt_sc->camera.yaw = 0.0f;
        rt_sc->camera.pitch = 0.1f;
        rt_sc->camera.target = {0.0f, 1.2f, 0.0f};
        rt_sc->camera.distance = 8.0f;
        const auto req_deact0 = rt_sc->plan_ground_detail_update(false, 2048);
        require(req_deact0.has_value() && req_deact0->tier == 0 && req_deact0->resolution == 0,
                "mid-altitude camera deactivates Ring 0");
        rt_sc->apply_ground_detail(*req_deact0, ImageRgba8{});
        require(rt_sc->detail_rings[0].uv_rect.z == 0.0f &&
                rt_sc->detail_rings[1].uv_rect.z > 0.0f &&
                rt_sc->detail_rings[2].uv_rect.z > 0.0f &&
                rt_sc->detail_lod_tier == 1,
                "mid-altitude keeps Rings 1 & 2 active");

        // High-altitude camera deactivates Ring 1 while keeping Ring 2 active
        rt_sc->camera.target = {0.0f, 6.0f, 0.0f};
        rt_sc->camera.distance = 22.0f;
        const auto req_deact1 = rt_sc->plan_ground_detail_update(false, 2048);
        require(req_deact1.has_value() && req_deact1->tier == 1 && req_deact1->resolution == 0,
                "high-altitude camera deactivates Ring 1");
        rt_sc->apply_ground_detail(*req_deact1, ImageRgba8{});
        require(rt_sc->detail_rings[1].uv_rect.z == 0.0f &&
                rt_sc->detail_rings[2].uv_rect.z > 0.0f &&
                rt_sc->detail_lod_tier == 2,
                "high-altitude keeps Ring 2 active");

        // Basin overview deactivates all rings (Tier 3 / Global)
        rt_sc->camera.target = {0.0f, 20.0f, 0.0f};
        rt_sc->camera.distance = 45.0f;
        const auto req_t3 = rt_sc->plan_ground_detail_update(false, 2048);
        require(req_t3.has_value() && req_t3->tier == 3 && req_t3->resolution == 0,
                "global overview camera disables all local detail rings (Tier 3)");
        rt_sc->apply_ground_detail(*req_t3, ImageRgba8{});
        require(rt_sc->detail_mat_index == -1 && rt_sc->detail_lod_tier == 3,
                "global overview clears detail_mat_index");

        // Flying down to street level via WASD/QE keeps orbit distance=36.0; all 3 rings activate (largest-first)!
        rt_sc->camera.target = {0.0f, 0.12f, 0.0f};
        rt_sc->camera.pitch = 0.0f;
        rt_sc->camera.distance = 36.0f;
        const auto fly_batch = rt_sc->plan_ground_detail_updates(false, 2048);
        require(fly_batch.size() == 3u &&
                fly_batch[0].tier == 2 && fly_batch[0].resolution == 1024 &&
                fly_batch[1].tier == 1 && fly_batch[1].resolution == 1536 &&
                fly_batch[2].tier == 0 && fly_batch[2].resolution == 2048,
                "street-level eye altitude plans T2 -> T1 -> T0 regardless of orbit distance");
        const auto req_fly_t0 = rt_sc->plan_ground_detail_update(false, 2048);
        require(req_fly_t0.has_value() && req_fly_t0->tier == 2 && req_fly_t0->resolution == 1024,
                "plan_ground_detail_update returns largest stale ring (T2) first on street dive");

        // Background AsyncSceneUpdater batch delivery (parallel across idle cores) + invalidation check
        AsyncSceneUpdater updater;
        updater.submit_ground_detail_batch(decoded, draft_batch);
        std::vector<int> got_tiers;
        for (int tries = 0; tries < 400 && got_tiers.size() < draft_batch.size(); ++tries) {
            while (auto gd_res = updater.poll_ground_detail()) {
                require(gd_res->img.width == 512, "AsyncSceneUpdater delivers valid 512px draft ring");
                got_tiers.push_back(gd_res->req.tier);
            }
            if (got_tiers.size() < draft_batch.size()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        }
        require(got_tiers.size() >= 1u, "AsyncSceneUpdater batch delivers at least largest ring");
        if (std::thread::hardware_concurrency() >= 4u) {
            require(got_tiers.size() == 3u, "AsyncSceneUpdater delivers all 3 rings in parallel on >=4-core CPU");
        }

        updater.submit_ground_detail_batch(decoded, draft_batch);
        updater.invalidate();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        require(!updater.poll_ground_detail().has_value(), "AsyncSceneUpdater invalidate discards stale batch results");

        // Split dirty flags check
        rt_sc->dirty = false;
        rt_sc->atlas_dirty = false;
        rt_sc->materials_dirty = false;
        rt_sc->sync_material_params();
        require(rt_sc->materials_dirty && !rt_sc->dirty && !rt_sc->atlas_dirty,
                "sync_material_params sets only materials_dirty");
        std::printf("[test] 3-ring ground detail clipmap + AsyncSceneUpdater OK (R0=2048/150m, R1=1536/600m, R2=1024/2.2km)\n");
    }

    });

    run_case("camera_script", [&]() {
    // 16. CameraScript JSON parsing, hold, shortest-angle yaw unwrap, cut isolation, and lighting interpolation
    {
        const char* kScriptJson = R"({
            "version": 1,
            "name": "Test Script",
            "fps": 24,
            "loop": false,
            "interpolation": "catmull_rom",
            "lighting_presets": {
                "day": { "sun": [0, 1, 0], "sky": 1.0, "sun_direct": 3.0, "haze": 0.001, "exposure": 1.0 },
                "dusk": { "sun": [1, 0.2, 0], "sky": 0.4, "sun_direct": 1.0, "haze": 0.002, "exposure": 1.6 }
            },
            "keyframes": [
                { "t": 0.0, "hold": 0.5, "lighting": "day",
                  "camera": { "mode": "orbit", "target": [0, 1, 0], "yaw": 3.0, "pitch": 0.2, "distance": 10.0, "fov": 45.0 } },
                { "duration": 2.0, "ease": "linear", "lighting": "dusk",
                  "camera": { "mode": "orbit", "target": [0, 1, 0], "yaw": -3.0, "pitch": 0.2, "distance": 10.0, "fov": 45.0 } },
                { "duration": 0.0, "cut": true, "hold": 0.2, "lighting": "day",
                  "camera": { "mode": "look_at", "eye": [5, 2, 5], "target": [0, 0, 0], "fov": 60.0 } }
            ]
        })";
        std::string err;
        auto sc = parse_camera_script_json(kScriptJson, &err);
        require(sc.has_value(), "parse valid CameraScript JSON");
        require(std::fabs(sc->duration() - 2.7f) < 1e-4f, "CameraScript duration matches sum of holds + durations");

        // Hold interval stability
        const CameraSample s_hold = sc->evaluate(0.25f);
        require(std::fabs(s_hold.camera.yaw - 3.0f) < 1e-4f, "CameraScript holds exact yaw during hold window");
        require(std::fabs(s_hold.sky - 1.0f) < 1e-4f, "CameraScript holds exact sky during hold window");

        // Shortest-angle yaw unwrap across +/-pi: midpoint between 3.0 and -3.0 must be near +pi (not 0)
        const CameraSample s_mid = sc->evaluate(1.5f);
        const float dist_from_pi = std::fabs(std::fabs(s_mid.camera.yaw) - 3.14159265f);
        require(dist_from_pi < 0.1f, "CameraScript unwraps yaw across +/-pi along shortest arc");
        require(std::fabs(length(s_mid.sun) - 1.0f) < 1e-4f, "CameraScript keeps interpolated sun normalized");
        require(std::fabs(s_mid.sky - 0.7f) < 1e-3f, "CameraScript interpolates sky intensity");
        require(std::fabs(s_mid.exposure - 1.3f) < 1e-3f, "CameraScript interpolates exposure");

        // Hard cut transition
        const CameraSample s_pre_cut = sc->evaluate(2.49f);
        const CameraSample s_at_cut = sc->evaluate(2.50f);
        require(!s_pre_cut.is_cut, "CameraScript before cut is not cut");
        require(s_at_cut.is_cut, "CameraScript at cut flags is_cut");
        require(length(s_at_cut.camera.position() - Vec3{5.0f, 2.0f, 5.0f}) < 1e-3f, "CameraScript cut snaps eye position");

        // Malformed JSON rejected cleanly
        std::string bad_err;
        require(!parse_camera_script_json("{bad json", &bad_err).has_value() && !bad_err.empty(),
                "CameraScript rejects malformed JSON with error");

        // Sample scripts on disk parse cleanly
        std::string f_err;
        auto sh = load_camera_script_file("assets/scenes/showcase_tour.json", &f_err);
        require(sh.has_value() && sh->keyframes.size() >= 2u, "showcase_tour.json parses cleanly");
        auto tp = load_camera_script_file("assets/scenes/taipei_tour.json", &f_err);
        require(tp.has_value() && tp->keyframes.size() >= 2u, "taipei_tour.json parses cleanly");
        auto el = load_camera_script_file("assets/scenes/taipei_elevated_route.json", &f_err);
        require(el.has_value() && el->keyframes.size() >= 8u, "taipei_elevated_route.json parses cleanly");
        std::printf("[test] CameraScript JSON + spline/yaw/cut/lighting OK (showcase=%.1fs, taipei=%.1fs, elevated=%.1fs)\n",
                    static_cast<double>(sh->duration()), static_cast<double>(tp->duration()),
                    static_cast<double>(el->duration()));

        // Round-trip camera snapshot serialization -> parse -> evaluate
        Scene snap_sc;
        snap_sc.camera.target = {-25.125f, 0.25f, -4.4f};
        snap_sc.camera.yaw = -0.35f;
        snap_sc.camera.pitch = -0.02f;
        snap_sc.camera.distance = 0.25f;
        snap_sc.camera.fov_deg = 56.0f;
        snap_sc.sun_dir = normalize(Vec3{-0.82f, 0.38f, -0.43f});
        snap_sc.sky_intensity = 0.72f;
        snap_sc.sun_direct = 3.4f;
        snap_sc.haze_density = 0.0014f;
        const std::string snap_json = serialize_camera_snapshot_json(
            snap_sc, 1.25f, 8, "Unit \"Snap\"\\Test", "taipei_city",
            "assets/taipei/taipei_city.rtp", "assets/taipei/taipei_city.rtb");
        std::string snap_err;
        auto snap_parsed = parse_camera_script_json(snap_json, &snap_err);
        require(snap_parsed.has_value(), "parse serialized camera snapshot JSON");
        require(snap_parsed->preset == "taipei_city", "snapshot preserves preset");
        require(snap_parsed->bounces == 8, "snapshot preserves bounces");
        require(snap_parsed->duration() <= 1e-5f, "snapshot duration is zero");
        const CameraSample snap_eval = snap_parsed->evaluate(0.0f);
        require(length(snap_eval.camera.target - snap_sc.camera.target) < 1e-4f, "snapshot round-trip target");
        require(std::fabs(snap_eval.camera.yaw - snap_sc.camera.yaw) < 1e-4f, "snapshot round-trip yaw");
        require(std::fabs(snap_eval.camera.pitch - snap_sc.camera.pitch) < 1e-4f, "snapshot round-trip pitch");
        require(std::fabs(snap_eval.camera.distance - snap_sc.camera.distance) < 1e-4f, "snapshot round-trip distance");
        require(std::fabs(snap_eval.camera.fov_deg - snap_sc.camera.fov_deg) < 1e-3f, "snapshot round-trip fov");
        require(length(snap_eval.sun - snap_sc.sun_dir) < 1e-4f, "snapshot round-trip sun");
        require(std::fabs(snap_eval.sky - snap_sc.sky_intensity) < 1e-3f, "snapshot round-trip sky");
        require(std::fabs(snap_eval.sun_direct - snap_sc.sun_direct) < 1e-3f, "snapshot round-trip sun_direct");
        require(std::fabs(snap_eval.haze - snap_sc.haze_density) < 1e-5f, "snapshot round-trip haze");
        require(std::fabs(snap_eval.exposure - 1.25f) < 1e-3f, "snapshot round-trip exposure");
    }

    });

    run_case("catmull_rom", [&]() {
    // 17. Adaptive centripetal Catmull-Rom smoothing on procedural sweeps
    {
        auto make_sweep_scene = [](const std::vector<Vec3>& pts, ProcSweepDesc::Profile prof) -> Scene {
            Scene sc;
            ProcSweepDesc d{};
            d.profile = prof;
            d.pts = pts;
            d.width = 0.12f;
            d.depth = 0.016f;
            d.wall_h = 0.010f;
            d.barrier_h = 0.020f;
            d.uv_v = 8.0f;
            generate_proc_sweep(sc, d);
            for (const auto& t : sc.triangles) {
                require(std::isfinite(t.v0_u0.x) && std::isfinite(t.v0_u0.y) && std::isfinite(t.v0_u0.z) &&
                        std::isfinite(t.e1_v0.x) && std::isfinite(t.e2_u1.x),
                        "smoothed sweep triangles must be finite");
            }
            return sc;
        };

        // Straight 3-segment sweep -> zero extra subdivision
        const Scene sc_straight = make_sweep_scene(
            {{0.0f, 0.2f, 0.0f}, {1.0f, 0.2f, 0.0f}, {2.0f, 0.2f, 0.0f}, {3.0f, 0.2f, 0.0f}},
            ProcSweepDesc::Profile::Sidewalk);
        require(sc_straight.triangles.size() == 18u, "straight 3-seg sidewalk emits exactly 18 tris (no extra subdiv)");

        // Curved ~25-deg bend sweep -> subdivided smoothly (> 18 tris)
        const Scene sc_curved = make_sweep_scene(
            {{0.0f, 0.2f, 0.0f}, {1.0f, 0.2f, 0.0f}, {1.9f, 0.25f, 0.45f}, {2.5f, 0.3f, 1.25f}},
            ProcSweepDesc::Profile::Sidewalk);
        require(sc_curved.triangles.size() > sc_straight.triangles.size(),
                "curved sidewalk subdivides smoothly above straight baseline");

        // Sharp 90-deg corner -> isolated cleanly (stays crisp, finite)
        const Scene sc_corner = make_sweep_scene(
            {{0.0f, 0.2f, 0.0f}, {1.0f, 0.2f, 0.0f}, {1.0f, 0.2f, 1.0f}},
            ProcSweepDesc::Profile::Sidewalk);
        require(sc_corner.triangles.size() == 12u, "sharp 90-deg corner is not rounded");

        // Curved BoxDeck LOD 1 retains smooth curve segments
        Scene sc_lod1;
        ProcSweepDesc bd{};
        bd.profile = ProcSweepDesc::Profile::BoxDeck;
        bd.pts = {{0.0f, 0.2f, 0.0f}, {1.0f, 0.2f, 0.0f}, {1.9f, 0.2f, 0.45f}, {2.5f, 0.2f, 1.25f}};
        bd.width = 0.14f;
        bd.depth = 0.016f;
        generate_proc_sweep_lod(sc_lod1, bd, 1);
        require(sc_lod1.triangles.size() > 24u, "BoxDeck LOD 1 preserves smooth curves");
        std::printf("[test] Smooth Catmull-Rom sweeps OK (straight=%zu curved=%zu corner=%zu lod1=%zu tri)\n",
                    sc_straight.triangles.size(), sc_curved.triangles.size(),
                    sc_corner.triangles.size(), sc_lod1.triangles.size());
    }

    });

    run_case("sparse_budget", [&]() {
    // 18. AdaptiveRayBudget closed-loop controller + CpuTracer sparse random-FOV interpolation
    {
        AdaptiveRayBudget budget{};
        budget.target_fps = 60.0f;
        budget.reset(1280, 720, 32768);
        const int initial = budget.current_rays;
        const int after_slow = budget.update(40.0f);
        require(after_slow < initial, "AdaptiveRayBudget reduces rays when frame time exceeds target");

        budget.reset(1280, 720, 32768);
        const int after_fast = budget.update(6.0f);
        require(after_fast > initial, "AdaptiveRayBudget increases rays when frame time is below target");

        budget.reset(1280, 720, 32768);
        const int steady = budget.update(14.7f);
        require(steady == 32768, "AdaptiveRayBudget holds steady inside hysteresis deadband");

        for (int i = 0; i < 40; ++i) (void)budget.update(500.0f);
        require(budget.current_rays >= budget.min_rays, "AdaptiveRayBudget clamps at min_rays");
        for (int i = 0; i < 40; ++i) (void)budget.update(1.0f);
        require(budget.current_rays <= budget.max_rays, "AdaptiveRayBudget clamps at max_rays");

        // Sparse random-FOV trace + Pull-Push/Shepard interpolation (2% density at 128x72)
        CpuTracer ct;
        ct.resize(128, 72);
        const Scene sc_def = create_default_scene();
        ct.trace_sparse_frame(sc_def, 4, 184, true);
        const int known1 = ct.known_pixel_count();
        require(known1 > 100 && known1 <= 184, "sparse frame tracks known pixel count");

        const auto spx = ct.pixels();
        constexpr size_t kN = 128u * 72u;
        double sum_l = 0.0, min_l = 1e9, max_l = -1e9;
        size_t nonzero_px = 0u;
        for (size_t i = 0u; i < kN; ++i) {
            const float r = spx[i * 4u + 0u];
            const float g = spx[i * 4u + 1u];
            const float b = spx[i * 4u + 2u];
            const float a = spx[i * 4u + 3u];
            require(std::isfinite(r) && std::isfinite(g) && std::isfinite(b) && a == 1.0f,
                    "sparse Pull-Push pixels must be finite and filled");
            const double lum = 0.2126 * r + 0.7152 * g + 0.0722 * b;
            if (lum > 0.0) ++nonzero_px;
            sum_l += lum;
            min_l = std::min(min_l, lum);
            max_l = std::max(max_l, lum);
        }
        const double mean_l = sum_l / static_cast<double>(kN);
        const double nonzero_frac = static_cast<double>(nonzero_px) / static_cast<double>(kN);
        require(min_l >= 0.0 && nonzero_frac > 0.90 && mean_l > 0.15 && max_l > mean_l + 0.1,
                "sparse Pull-Push reconstruction fills all holes with realistic luminance");

        ct.trace_sparse_frame(sc_def, 4, 512, false);
        require(ct.known_pixel_count() > known1, "accumulating sparse frames adds new known pixels");
        ct.trace_sparse_frame(sc_def, 4, 184, true);
        require(ct.known_pixel_count() <= 184, "clear_accum resets known pixel count");
        std::printf("[test] Adaptive sparse Pull-Push OK (known1=%d mean=%.3f min=%.3f max=%.3f)\n",
                    known1, mean_l, min_l, max_l);
    }

    });

    run_case("checkpoints", [&]() {
    // 19. Continuous multi-checkpoint arc-length camera paths (centripetal Catmull-Rom + cruise ease)
    {
        std::string err;
        // Unequal segment lengths (1.0 vs 5.0 units), zero start/end ease -> strictly constant cruise speed.
        const std::string cp_json = R"({
            "version": 1,
            "name": "Unequal Cruise Test",
            "duration": 6.0,
            "start_ease": 0.0,
            "end_ease": 0.0,
            "loop": false,
            "checkpoints": [
                {"eye": [0.0, 1.0, 0.0]},
                {"eye": [1.0, 1.0, 0.0]},
                {"eye": [6.0, 1.0, 0.0]}
            ]
        })";
        const auto sc_eq = rt::parse_camera_script_json(cp_json, &err);
        require(sc_eq.has_value(), "parse unequal continuous checkpoints JSON");
        require(sc_eq->is_checkpoint_path && sc_eq->runs.size() == 1u, "single unbroken run");
        require(std::fabs(sc_eq->duration() - 6.0f) < 1e-4f, "checkpoint path duration matches");

        auto speed_at = [&](const rt::CameraScript& sc, float t, float h = 0.01f) {
            const auto p0 = sc.evaluate(t - h).camera.position();
            const auto p1 = sc.evaluate(t + h).camera.position();
            return rt::length(p1 - p0) / (2.0f * h);
        };
        const float v_q1 = speed_at(*sc_eq, 1.5f);
        const float v_cp = speed_at(*sc_eq, 1.0f); // right across intermediate checkpoint!
        const float v_q3 = speed_at(*sc_eq, 4.5f);
        require(std::fabs(v_q1 - 1.0f) < 0.05f && std::fabs(v_q3 - 1.0f) < 0.05f,
                "constant arc-length cruise speed across unequal segments");
        require(std::fabs(v_q1 - v_q3) / v_q1 < 0.05f && v_cp > 0.85f * v_q1,
                "no stop/hitch across intermediate checkpoint");

        // Start/end cosine ease ramps smoothly from near-zero to cruise and back.
        const std::string ease_json = R"({
            "version": 1,
            "duration": 8.0,
            "start_ease": 1.5,
            "end_ease": 1.5,
            "loop": false,
            "checkpoints": [
                {"eye": [0.0, 0.0, 0.0]},
                {"eye": [2.0, 0.0, 0.0]},
                {"eye": [2.0, 0.0, -4.0]}
            ]
        })";
        const auto sc_ease = rt::parse_camera_script_json(ease_json, &err);
        require(sc_ease.has_value(), "parse eased 90-deg continuous checkpoints JSON");
        const float v_start = speed_at(*sc_ease, 0.05f, 0.02f);
        const float v_mid = speed_at(*sc_ease, 4.0f, 0.02f);
        const float v_end = speed_at(*sc_ease, 7.95f, 0.02f);
        require(v_start < 0.15f * v_mid && v_end < 0.15f * v_mid && v_mid > 0.5f,
                "start/end ease accelerates smoothly into constant cruise");

        // Validate official full end-to-end Wenhu Line (BR01..BR24) continuous showcase script.
        const auto sc_wenhu = rt::load_camera_script_file("assets/scenes/taipei_wenhu_line.json", &err);
        require(sc_wenhu.has_value(), "load assets/scenes/taipei_wenhu_line.json");
        require(sc_wenhu->is_checkpoint_path && sc_wenhu->runs.size() == 1u &&
                sc_wenhu->checkpoints.size() >= 40u,
                "wenhu line is a single unbroken 40+-checkpoint run");
        require(std::fabs(sc_wenhu->duration() - 36.0f) < 1e-4f, "wenhu line duration is 36.0s");
        bool all_finite = true;
        float min_cruise_v = 1e9f;
        float max_cruise_v = 0.0f;
        for (int k = 0; k <= 200; ++k) {
            const float t = (sc_wenhu->duration() * static_cast<float>(k)) / 200.0f;
            const auto smp = sc_wenhu->evaluate(t);
            const auto pos = smp.camera.position();
            if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z) ||
                !std::isfinite(smp.camera.yaw) || !std::isfinite(smp.camera.pitch)) {
                all_finite = false;
                break;
            }
            if (t >= 1.5f && t <= 34.0f) {
                const float v = speed_at(*sc_wenhu, t, 0.02f);
                min_cruise_v = std::min(min_cruise_v, v);
                max_cruise_v = std::max(max_cruise_v, v);
            }
        }
        require(all_finite && min_cruise_v > 0.8f && max_cruise_v >= 2.2f * min_cruise_v,
                "wenhu line samples are finite with continuous non-zero cruise velocity and ATO curve slowdown");
        std::printf("[test] Continuous checkpoints OK (v_q1=%.3f v_cp=%.3f v_q3=%.3f wenhu_cps=%zu wenhu_min_v=%.2f wenhu_max_v=%.2f u/s)\n",
                    static_cast<double>(v_q1), static_cast<double>(v_cp),
                    static_cast<double>(v_q3), sc_wenhu->checkpoints.size(),
                    static_cast<double>(min_cruise_v), static_cast<double>(max_cruise_v));
    }

    });

    run_case("nav_overlay", [&]() {
    // 20. Navigation overlay: TWD97->WGS84 inverse, heading cardinals & Taipei road label spatial index
    {
        const auto orig = rt::world_xz_to_wgs84(0.0f, 0.0f);
        require(std::fabs(orig.lat - 25.0478) < 1e-4 && std::fabs(orig.lon - 121.5170) < 1e-4,
                "Taipei Main Station origin round-trips to (25.0478, 121.5170)");

        rt::OrbitCamera hc{};
        hc.target = {0.0f, 0.0f, -1.0f};
        hc.yaw = 0.0f; hc.pitch = 0.0f; hc.distance = 1.0f;
        require(std::string_view(rt::compute_camera_heading(hc).cardinal) == "N", "heading N");
        hc.target = {1.0f, 0.0f, 0.0f}; hc.yaw = -rt::kPi * 0.5f;
        require(std::string_view(rt::compute_camera_heading(hc).cardinal) == "E", "heading E");
        hc.target = {0.0f, 0.0f, 1.0f}; hc.yaw = rt::kPi;
        require(std::string_view(rt::compute_camera_heading(hc).cardinal) == "S", "heading S");
        hc.target = {-1.0f, 0.0f, 0.0f}; hc.yaw = rt::kPi * 0.5f;
        require(std::string_view(rt::compute_camera_heading(hc).cardinal) == "W", "heading W");

        rt::RoadLabelIndex rli;
        require(rli.load_from_file("assets/taipei/road_labels.json"), "load assets/taipei/road_labels.json");
        require(rli.name_count() > 2000u && rli.anchor_count() > 10000u, "road label index populated");
        require(rli.line_count() > 5000u, "road label highlight polylines populated");
        bool tangents_ok = true;
        for (size_t i = 0u; i < rli.anchor_count(); i += 97u) {
            const auto& a = rli.anchors()[i];
            if (std::fabs(std::hypot(a.tx, a.tz) - 1.0f) >= 0.06f) {
                tangents_ok = false;
                break;
            }
        }
        require(tangents_ok, "road label anchor tangents are unit length");
        const auto nr = rli.find_nearest(16.1f, 11.4f);
        require(nr.found && !nr.primary.empty() && nr.primary_dist_m < 150.0f, "nearest road near Daan found");
        require(!rli.lines_for_name(nr.primary_name_idx).empty(), "nearest road has highlight polyline");

        // Test live world-space road highlight decal query & world-XZ road picking
        std::vector<rt::ScreenSegment> thl;
        float half_w_px = 0.0f;
        rli.query_tile_road_highlight(nr.primary_name_idx, 14.6f, 9.9f, 17.6f, 12.9f, 2048, thl, half_w_px);
        require(!thl.empty() && half_w_px >= 2.5f, "tile road highlight populated");
        const uint32_t picked = rli.pick_road_at_world_xz(16.1f, 11.4f, 0.8f);
        require(picked != UINT32_MAX, "world-XZ road pick hits road near Daan");

        std::printf("[test] Nav overlay OK (names=%zu anchors=%zu lines=%zu thl=%zu picked=%u near='%.*s' %.0fm)\n",
                    rli.name_count(), rli.anchor_count(), rli.line_count(),
                    thl.size(), picked,
                    static_cast<int>(nr.primary.size()), nr.primary.data(),
                    static_cast<double>(nr.primary_dist_m));

        // Test road abbreviation & dynamic 3D street-name sign atlas/resolver
        require(rt::abbreviate_taipei_road_en("Section 2, Fuxing South Road") == "Sec. 2, Fuxing S. Rd.",
                "abbreviate_taipei_road_en Section/South/Road");
        require(rt::abbreviate_taipei_road_en("Chang\xE2\x80\x99" "an West Road") == "Chang'an W. Rd.",
                "abbreviate_taipei_road_en normalizes curly apostrophe");
        const uint32_t nid_par = rli.find_road_for_sign(16.1f, 11.4f, 1.0f, 0.0f, true);
        const uint32_t nid_perp = rli.find_road_for_sign(16.1f, 11.4f, 1.0f, 0.0f, false);
        require(nid_par != UINT32_MAX && nid_perp != UINT32_MAX, "find_road_for_sign resolves roads");

        rt::Scene sign_sc;
        sign_sc.atlas_width = 512;
        sign_sc.atlas_height = 64;
        sign_sc.atlas_rgba.assign(512u * 64u * 4u, 128u);
        sign_sc.materials.push_back(rt::GpuMaterial{
            .albedo_type = {1.0f, 1.0f, 1.0f, 0.0f},
            .params = {0.5f, 1.5f, 0.0f, 1.0f},
            .tex_rect = {0.0f, 0.0f, 1.0f, 1.0f},
            .emissive_rect = {0.0f, 0.0f, 1.0f, 1.0f},
        });
        sign_sc.sign_cantilever_blas_idx = 0;
        sign_sc.sign_pole_blas_idx = 1;
        sign_sc.sign_cantilever_blas_root = 10;
        sign_sc.sign_pole_blas_root = 20;
        const int old_h = sign_sc.atlas_height;
        require(rt::ensure_street_sign_atlas(sign_sc), "ensure_street_sign_atlas expands atlas");
        require(sign_sc.sign_atlas_y0 == old_h && sign_sc.atlas_height > old_h, "sign band appended below atlas");
        require(sign_sc.materials.size() == 1u + static_cast<size_t>(rt::kSignSlotCount) * 2u, "128 sign materials added");
        require(std::fabs(sign_sc.materials[0].tex_rect.w - static_cast<float>(old_h) / static_cast<float>(sign_sc.atlas_height)) < 1e-4f,
                "existing atlas material V-rect rescaled");
        sign_sc.instances.push_back(rt::GpuInstance{{16.1f, 0.0f, 11.4f, 1.0f}, {1.0f, 0.0f, 10.0f, -1.0f}});
        sign_sc.instances.push_back(rt::GpuInstance{{16.1f, 0.0f, 11.4f, 1.0f}, {0.0f, 1.0f, 20.0f, -1.0f}});
        rt::StreetSignCache scache;
        require(rt::update_scene_street_signs(sign_sc, rli, scache), "update_scene_street_signs assigns instances");
        const int ov0 = static_cast<int>(sign_sc.instances[0].rot_blas.w + 0.5f);
        const int ov1 = static_cast<int>(sign_sc.instances[1].rot_blas.w + 0.5f);
        require(ov0 >= sign_sc.sign_mat_base && ov0 < sign_sc.sign_mat_base + rt::kSignSlotCount,
                "cantilever sign uses LED backlit slot material");
        require(ov1 >= sign_sc.sign_mat_base + rt::kSignSlotCount && ov1 < sign_sc.sign_mat_base + rt::kSignSlotCount * 2,
                "pole sign uses reflective slot material");
        std::printf("[test] Dynamic 3D street signs OK (atlas=%dx%d base_mat=%d cant_ov=%d pole_ov=%d)\n",
                    sign_sc.atlas_width, sign_sc.atlas_height, sign_sc.sign_mat_base, ov0, ov1);

        // Test exact 3D BVH+TLAS primary-ray road occlusion picking (both interleaved & split triangle buffers)
        auto make_tri = [](const rt::Vec3& a, const rt::Vec3& b, const rt::Vec3& c, int mat_idx) {
            const rt::Vec3 e1 = b - a;
            const rt::Vec3 e2 = c - a;
            const rt::Vec3 n = rt::normalize(rt::cross(e1, e2));
            return rt::GpuTriangle{
                {a.x, a.y, a.z, 0.0f},
                {e1.x, e1.y, e1.z, 0.0f},
                {e2.x, e2.y, e2.z, 0.0f},
                {n.x, n.y, n.z, 0.0f},
                {n.x, n.y, n.z, 0.0f},
                {n.x, n.y, n.z, 0.0f},
                {static_cast<float>(mat_idx), 0.0f, 0.0f, 0.0f},
            };
        };
        // Straight-down hit onto ground near known anchor vs occluded center under slab
        rt::Vec3 road_pt{16.1f, 0.0f, 11.4f};
        for (const auto& a : rli.anchors()) {
            if (a.name_idx == nr.primary_name_idx) { road_pt = {a.x, 0.0f, a.z}; break; }
        }
        rt::Scene occ2;
        occ2.ground_mat_index = 0;
        occ2.triangles.push_back(make_tri({road_pt.x - 2.0f, 0.0f, road_pt.z + 2.0f},
                                          {road_pt.x + 2.0f, 0.0f, road_pt.z + 2.0f},
                                          {road_pt.x + 2.0f, 0.0f, road_pt.z - 2.0f}, 0));
        occ2.triangles.push_back(make_tri({road_pt.x - 2.0f, 0.0f, road_pt.z + 2.0f},
                                          {road_pt.x + 2.0f, 0.0f, road_pt.z - 2.0f},
                                          {road_pt.x - 2.0f, 0.0f, road_pt.z - 2.0f}, 0));
        // Slab covering ONLY the right half (x >= road_pt.x) so left ray is unobstructed and center/right is blocked
        occ2.triangles.push_back(make_tri({road_pt.x, 0.5f, road_pt.z + 1.0f},
                                          {road_pt.x + 1.0f, 0.5f, road_pt.z + 1.0f},
                                          {road_pt.x + 1.0f, 0.5f, road_pt.z - 1.0f}, 1));
        occ2.triangles.push_back(make_tri({road_pt.x, 0.5f, road_pt.z + 1.0f},
                                          {road_pt.x + 1.0f, 0.5f, road_pt.z - 1.0f},
                                          {road_pt.x, 0.5f, road_pt.z - 1.0f}, 1));
        occ2.rebuild_acceleration(true);

        const auto h_unocc = occ2.raycast_primary({road_pt.x - 0.01f, 2.0f, road_pt.z}, {0.0f, -1.0f, 0.0f});
        const auto h_occ = occ2.raycast_primary({road_pt.x + 0.01f, 2.0f, road_pt.z}, {0.0f, -1.0f, 0.0f});
        require(h_unocc.hit && h_unocc.is_tri && h_unocc.mat_idx == 0, "unobstructed ray hits road ground");
        require(h_occ.hit && h_occ.is_tri && h_occ.mat_idx == 1, "obstructed ray hits occluding building");
        const auto hp_unocc = rt::resolve_hover_pick(
            rt::HoverPickInput{
                .hit = h_unocc.hit,
                .is_ground = (h_unocc.mat_idx == 0),
                .is_inst = h_unocc.is_inst,
                .obj_id = h_unocc.obj_id,
                .hit_x = h_unocc.pos.x,
                .hit_z = h_unocc.pos.z,
                .hit_t = h_unocc.t,
            },
            &rli, nullptr);
        const auto hp_occ = rt::resolve_hover_pick(
            rt::HoverPickInput{
                .hit = h_occ.hit,
                .is_ground = (h_occ.mat_idx == 0),
                .is_inst = h_occ.is_inst,
                .obj_id = h_occ.obj_id,
                .hit_x = h_occ.pos.x,
                .hit_z = h_occ.pos.z,
                .hit_t = h_occ.t,
            },
            &rli, nullptr);
        require(hp_unocc.road_nid != UINT32_MAX, "unobstructed pick returns road");
        require(hp_occ.road_nid == UINT32_MAX, "obstructed pick returns UINT32_MAX");

        // Verify Wasm split tri_geom_cache + tri_shade_cache path (triangles cleared)
        occ2.tri_geom_cache.resize(occ2.triangles.size());
        occ2.tri_shade_cache.resize(occ2.triangles.size());
        for (size_t i = 0u; i < occ2.triangles.size(); ++i) {
            const auto& t = occ2.triangles[i];
            occ2.tri_geom_cache[i] = {t.v0_u0, t.e1_v0, t.e2_u1};
            occ2.tri_shade_cache[i] = {t.n0_v1, t.n1_u2, t.n2_v2, t.mat_pad};
        }
        occ2.triangles.clear();
        const auto hs_unocc = occ2.raycast_primary({road_pt.x - 0.01f, 2.0f, road_pt.z}, {0.0f, -1.0f, 0.0f});
        const auto hs_occ = occ2.raycast_primary({road_pt.x + 0.01f, 2.0f, road_pt.z}, {0.0f, -1.0f, 0.0f});
        require(hs_unocc.hit && hs_unocc.mat_idx == 0 && hs_occ.hit && hs_occ.mat_idx == 1,
                "split tri_geom_cache/tri_shade_cache raycast matches interleaved");
        std::printf("[test] Road occlusion pick OK (interleaved + split BVH verified)\n");
    }

    // Test 23: Double-precision 6-DOF 3D car physics, suspension, Pacejka tires, wall collision & dynamic mini-BVH
    {
        // 23a. RigidBody3D free-fall accuracy + gyroscopic integration stability
        rt::RigidBody3D rb;
        rb.SetMassAndInertia(10.0, {2.0, 5.0, 4.0});
        rb.position = {0.0, 10.0, 0.0};
        rb.angular_velocity = {2.0, 5.0, -1.5};
        constexpr double g = 9.80665;
        constexpr double dt = 1.0 / 240.0;
        for (int i = 0; i < 120; ++i) {
            rb.ResetForces();
            rb.IntegrateVelocity(dt, {0.0, -g, 0.0}, 0.0, 0.0);
            rb.IntegratePosition(dt);
        }
        const double expected_y = 10.0 - 0.5 * g * 0.5 * 0.5;
        require(std::fabs(rb.position.y - expected_y) < 0.02, "RigidBody3D free-fall matches analytic parabola");
        require(std::isfinite(rb.orientation.w) && std::isfinite(rb.angular_velocity.y), "RigidBody3D gyro finite");

        // 23b. Build flat asphalt ground plane + vertical front wall in Scene
        auto make_p_tri = [](rt::Vec3 a, rt::Vec3 b, rt::Vec3 c, int mat) {
            const rt::Vec3 e1 = b - a;
            const rt::Vec3 e2 = c - a;
            const rt::Vec3 n = rt::normalize(rt::cross(e1, e2));
            return rt::GpuTriangle{
                {a.x, a.y, a.z, 0.0f}, {e1.x, e1.y, e1.z, 0.0f}, {e2.x, e2.y, e2.z, 0.0f},
                {n.x, n.y, n.z, 0.0f}, {n.x, n.y, n.z, 0.0f}, {n.x, n.y, n.z, 0.0f},
                {static_cast<float>(mat), 0.0f, 0.0f, 0.0f},
            };
        };
        rt::Scene phys_sc;
        rt::GpuMaterial gmat{};
        gmat.albedo_type = {0.35f, 0.37f, 0.40f, 0.0f};
        phys_sc.materials.push_back(gmat);
        phys_sc.triangles.push_back(make_p_tri({-350.0f, 0.0f, 350.0f}, {350.0f, 0.0f, 350.0f}, {350.0f, 0.0f, -350.0f}, 0));
        phys_sc.triangles.push_back(make_p_tri({-350.0f, 0.0f, 350.0f}, {350.0f, 0.0f, -350.0f}, {-350.0f, 0.0f, -350.0f}, 0));
        // Wall at z = -260 m (far enough for 0-100 & 100-0 benchmarks before wall test)
        phys_sc.triangles.push_back(make_p_tri({-30.0f, 0.0f, -260.0f}, {30.0f, 0.0f, -260.0f}, {30.0f, 10.0f, -260.0f}, 0));
        phys_sc.triangles.push_back(make_p_tri({-30.0f, 0.0f, -260.0f}, {30.0f, 10.0f, -260.0f}, {-30.0f, 10.0f, -260.0f}, 0));
        phys_sc.rebuild_acceleration(true);

        const rt::SceneCollider3D collider(&phys_sc, 1.0, nullptr);
        rt::Vehicle3D car;
        car.spawn_on_ground(collider, 0.0, 0.0, 0.0);
        require(car.grounded_count() == 4, "all 4 wheels grounded at rest");
        double sum_fz = 0.0;
        double front_fz = 0.0;
        for (size_t wi = 0u; wi < 4u; ++wi) {
            sum_fz += car.wheels()[wi].normal_load;
            if (wi < 2u) front_fz += car.wheels()[wi].normal_load;
        }
        const double mg = car.spec().mass * g;
        const double front_pct = (sum_fz > 0.0) ? (100.0 * front_fz / sum_fz) : 0.0;
        require(std::fabs(sum_fz - mg) / mg < 0.03, "static equilibrium sum(Fz) ~= m*g");
        require(front_pct >= 50.0 && front_pct <= 54.0, "static weight bias ~52% front / 48% rear");
        require(std::fabs(car.pitch_deg()) < 0.6 && std::fabs(car.roll_deg()) < 0.6, "settled car is level");
        require(std::fabs(car.body().velocity.y) < 0.05, "settled car vertical velocity near zero");

        // 23c. Real-life sport sedan 0-100 km/h acceleration + 100-0 km/h ABS braking distance
        rt::VehicleInput gas{1.0, 0.0, 0.0, false};
        double t_0_100 = -1.0;
        for (int i = 1; i <= 600; ++i) {
            car.step(1.0 / 60.0, gas, collider);
            if (t_0_100 < 0.0 && car.speed_ms() * 3.6 >= 100.0) {
                t_0_100 = static_cast<double>(i) / 60.0;
                break;
            }
        }
        require(t_0_100 >= 4.8 && t_0_100 <= 7.5, "0-100 km/h realistic for 255hp AWD sport sedan (4.8-7.5s)");
        require(car.gear() >= 2, "6-speed auto shifts up >= gear 2");

        const double brk_z0 = car.body().position.z;
        rt::VehicleInput brk{0.0, 1.0, 0.0, false};
        double min_pitch = 0.0;
        for (int i = 0; i < 360; ++i) {
            car.step(1.0 / 60.0, brk, collider);
            min_pitch = std::min(min_pitch, car.pitch_deg());
            if (std::fabs(car.speed_ms()) * 3.6 < 2.0) break;
        }
        const double dist_100_0 = std::fabs(car.body().position.z - brk_z0);
        require(std::fabs(car.speed_ms()) * 3.6 < 2.0, "hard ABS brake brings car to near stop");
        require(dist_100_0 >= 28.0 && dist_100_0 <= 46.0, "100-0 km/h ABS stopping distance realistic (28-46m)");
        require(min_pitch < -0.3, "hard braking induces nose dive");

        // 23d. Ackermann steering yaw + realistic body roll (~50 km/h cornering)
        car.spawn_on_ground(collider, 0.0, 0.0, 0.0);
        for (int i = 0; i < 120; ++i) car.step(1.0 / 60.0, gas, collider); // build speed (~50 km/h)
        const double yaw0 = car.yaw_rad();
        double max_roll = 0.0;
        rt::VehicleInput turn{0.30, 0.0, 0.85, false};
        for (int i = 0; i < 90; ++i) {
            car.step(1.0 / 60.0, turn, collider);
            max_roll = std::max(max_roll, std::fabs(car.roll_deg()));
        }
        require(std::fabs(car.yaw_rad() - yaw0) > 0.25, "steering rotates car heading cleanly");
        require(max_roll > 0.4 && max_roll < 8.0, "cornering induces realistic sport-sedan body roll");

        // 23e. 3D wall collision prevents tunneling through z = -260 m
        car.spawn_on_ground(collider, 0.0, -248.0, 0.0);
        for (int i = 0; i < 180; ++i) car.step(1.0 / 60.0, gas, collider);
        require(std::isfinite(car.body().position.z) && car.body().position.z > -260.5,
                "car stops/bounces at vertical wall without tunneling");

        // 23f. Dynamic vehicle mesh + mini-BVH + CpuTracer rendering hit check
        car.spawn_on_ground(collider, 0.0, 0.0, 0.0);
        rt::build_dynamic_vehicle_mesh(car, 1.0,
                                       phys_sc.dyn_tri_geom, phys_sc.dyn_tri_shade,
                                       phys_sc.dyn_bvh_nodes, phys_sc.dyn_materials);
        require(phys_sc.dyn_tri_geom.size() > 300u && phys_sc.dyn_bvh_nodes.size() > 100u &&
                    phys_sc.dyn_materials.size() == 8u,
                "procedural sports sedan mesh + mini-BVH valid");
        phys_sc.camera.target = {0.0f, 0.8f, 0.0f};
        phys_sc.camera.yaw = 0.6f;
        phys_sc.camera.pitch = 0.25f;
        phys_sc.camera.distance = 6.0f;
        phys_sc.camera.fov_deg = 48.0f;
        rt::CpuTracer phys_tracer;
        phys_tracer.resize(64, 36);
        phys_tracer.trace_step(phys_sc, 2, 16);
        const auto car_insp = phys_tracer.inspect_pixel(phys_sc, 32, 18, 2, true);
        require(car_insp.has_value() && car_insp->hit && car_insp->is_triangle,
                "CpuTracer hits dynamic car mesh");

        // 23g. Automatic reverse engagement, rev limiter, reverse -> forward, and gear 2+ -> stop -> reverse
        car.spawn_on_ground(collider, 0.0, 0.0, 0.0);
        require(car.gear() == 1 && std::fabs(car.speed_ms()) < 0.1,
                "car spawns stationary in gear 1");
        for (int i = 0; i < 120; ++i) car.step(1.0 / 60.0, brk, collider);
        const double rev_2s_kmh = car.speed_ms() * 3.6;
        const double rev_2s_z = car.body().position.z;
        require(car.gear() == -1, "holding brake/reverse from stop engages reverse gear");
        require(rev_2s_kmh < -20.0, "reverse accelerates past -20 km/h within 2s");
        require(rev_2s_z > 5.0, "car moves backward along +Z while reversing");
        require(car.throttle_applied() > 0.9 && car.brake_applied() < 0.05,
                "reverse telemetry maps S/Down to throttle with brake lights off");

        for (int i = 0; i < 240; ++i) car.step(1.0 / 60.0, brk, collider);
        const double rev_max_kmh = car.speed_ms() * 3.6;
        require(rev_max_kmh > -75.0 && rev_max_kmh < -40.0,
                "reverse top speed is realistically limited by rev limiter");

        for (int i = 0; i < 240; ++i) car.step(1.0 / 60.0, gas, collider);
        require(car.gear() >= 1 && car.speed_ms() * 3.6 > 15.0,
                "holding gas while reversing brakes smoothly, shifts to forward gear, and accelerates");

        // Accelerate to >60 km/h (gear >= 2), then brake continuously to a stop and straight into reverse
        for (int i = 0; i < 240 && car.speed_ms() * 3.6 < 65.0; ++i) car.step(1.0 / 60.0, gas, collider);
        for (int i = 0; i < 270; ++i) car.step(1.0 / 60.0, brk, collider);
        require(car.gear() == -1 && car.speed_ms() * 3.6 < -10.0,
                "continuous brake from gear 2+ stops and transitions directly into reverse");

        // 23h. Flip car upright in place from upside-down orientation
        car.body().position = {12.0, 1.0, -25.0};
        car.body().orientation = rt::Quatd::FromAxisAngle({0.0, 0.0, 1.0}, 3.141592653589793);
        car.flip_upright(collider);
        require(std::fabs(car.body().position.x - 12.0) < 0.01 &&
                std::fabs(car.body().position.z + 25.0) < 0.01,
                "flip_upright preserves horizontal X/Z position");
        require(car.body().orientation.Up().y > 0.99 &&
                std::fabs(car.roll_deg()) < 1.0 &&
                std::fabs(car.pitch_deg()) < 1.0,
                "flip_upright restores level upright orientation");
        rt::VehicleInput hb_idle{0.0, 0.0, 0.0, true};
        for (int i = 0; i < 30; ++i) car.step(1.0 / 60.0, hb_idle, collider);
        require(car.grounded_count() == 4, "flipped car lands cleanly on all 4 wheels");

        std::printf("[test] Vehicle 3D physics OK (front=%.1f%% 0-100=%.2fs 100-0=%.1fm dive=%.2fdeg roll=%.2fdeg rev2s=%.1fkm/h revMax=%.1fkm/h tris=%zu bvh=%zu)\n",
                    front_pct, t_0_100, dist_100_0, min_pitch, max_roll, rev_2s_kmh, rev_max_kmh,
                    phys_sc.dyn_tri_geom.size(), phys_sc.dyn_bvh_nodes.size());
    }

    });

    run_case("places_rtpl", [&]() {
    // 24. Official Taipei addresses + store/church/parking PlaceIndex (RTPL v1)
    {
        rt::PlaceIndex places;
        if (places.load_default_taipei()) {
            require(places.count() > 50000u, "taipei_places.bin has >50k mapped buildings/POIs");
            std::vector<uint32_t> hits;
            require(places.search("信義路五段7號", hits, 4u) > 0u ||
                    places.search("7-Eleven", hits, 4u) > 0u,
                    "PlaceIndex search finds Taipei 101 address or 7-Eleven");
            require(!places.addr_of(hits[0]).empty() || !places.store_of(hits[0]).empty(),
                    "matched PlaceIndex record has non-empty addr or store");
            float cx = 0.0f, cz = 0.0f, cr = 0.0f;
            require(places.center_of(hits[0], cx, cz, cr) && cr > 0.0f, "PlaceIndex center_of valid");
            const uint32_t picked = places.pick_at_world_xz(cx, cz, 0.25f);
            require(picked != UINT32_MAX, "PlaceIndex pick_at_world_xz hits searched record");
            // Verify Taipei 101 hero landmark lookup via live resolve_hover_pick()
            std::vector<uint32_t> lm_hits;
            require(places.search("Taipei 101", lm_hits, 4u) > 0u,
                    "PlaceIndex search finds Taipei 101 hero landmark");
            float lcx = 0.0f, lcz = 0.0f, lcr = 0.0f;
            require(places.center_of(lm_hits[0], lcx, lcz, lcr), "Taipei 101 center valid");
            const auto lm_hp = rt::resolve_hover_pick(
                rt::HoverPickInput{.hit = true, .hit_x = lcx, .hit_z = lcz, .hit_t = 1.0f}, nullptr, &places);
            require(lm_hp.bld_enabled && lm_hp.bld_obj_id == 0u && lm_hp.obb[2] > 0.0f && lm_hp.obb[3] > 0.0f &&
                        std::fabs(std::hypot(lm_hp.obb[4], lm_hp.obb[5]) - 1.0f) < 1e-4f &&
                        lm_hp.obb[7] <= lm_hp.obb[6],
                    "resolve_hover_pick landmark AABB fallback valid");
            // Determinism: exact-inside pick beats closer-outside store bonus & returns identical id across calls
            const uint32_t pick_a = places.pick_at_world_xz(cx, cz, 0.25f);
            const uint32_t pick_b = places.pick_at_world_xz(cx, cz, 0.25f);
            require(pick_a == pick_b && pick_a != UINT32_MAX, "PlaceIndex pick deterministic");
            std::printf("[test] PlaceIndex RTPL OK (count=%zu sample='%.*s' store='%.*s' lm='%.*s')\n",
                        places.count(),
                        static_cast<int>(places.addr_of(hits[0]).size()), places.addr_of(hits[0]).data(),
                        static_cast<int>(places.store_of(hits[0]).size()), places.store_of(hits[0]).data(),
                        static_cast<int>(places.store_of(lm_hits[0]).size()), places.store_of(lm_hits[0]).data());
        } else {
            std::printf("[test] PlaceIndex skipped (taipei_places.bin not present)\n");
        }
    }

    });

    run_case("obj_id_hover", [&]() {
    // 25. Exact per-building obj_id stamping, raycast isolation from instanced props, and O(1) OBB lookup
    {
        auto make_bld = [](float x0, float x1, float z0, float z1, float y_top) {
            rt::ProcBuildingDesc b{};
            b.y_base = 0.0f;
            b.y_top = y_top;
            b.wall_mat = 0;
            b.roof_mat = 0;
            b.flags = 1u;
            b.poly_xz = {{x0, z0}, {x1, z0}, {x1, z1}, {x0, z1}};
            rt::compute_building_obb_and_center(b);
            return b;
        };
        const rt::ProcBuildingDesc b1 = make_bld(-0.20f, 0.20f, -0.20f, 0.20f, 0.40f);
        for (int lod = 0; lod <= 2; ++lod) {
            std::vector<rt::GpuTriangle> tris;
            rt::generate_proc_building(tris, b1, lod, 42u);
            require(!tris.empty(), "generate_proc_building emits triangles");
            for (const auto& t : tris) {
                require(static_cast<uint32_t>(t.mat_pad.y + 0.5f) == 42u,
                        "generate_proc_building stamps obj_id at all LODs");
            }
        }

        rt::Scene sc;
        sc.materials.resize(1);
        sc.materials[0].albedo_type = {0.7f, 0.7f, 0.7f, 0.0f};
        sc.blueprint = std::make_shared<rt::SceneBlueprint>();
        sc.blueprint->buildings.push_back(b1);
        sc.blueprint->buildings.push_back(make_bld(0.24f, 0.64f, -0.20f, 0.20f, 0.35f));

        // Place an instanced prop (e.g. shrub/planter) directly in front of building 1 at z = 0.28
        rt::Scene::BlasMesh prop{};
        const rt::Vec3 p0{-0.08f, 0.0f, -0.05f}, p1{0.08f, 0.0f, -0.05f}, p2{0.08f, 0.16f, -0.05f}, p3{-0.08f, 0.16f, -0.05f};
        const rt::Vec3 e1a = p1 - p0, e2a = p2 - p0, na = rt::normalize(rt::cross(e1a, e2a));
        const rt::Vec3 e1b = p2 - p0, e2b = p3 - p0, nb = rt::normalize(rt::cross(e1b, e2b));
        prop.triangles.push_back({{p0.x, p0.y, p0.z, 0.0f}, {e1a.x, e1a.y, e1a.z, 0.0f}, {e2a.x, e2a.y, e2a.z, 0.0f},
                                  {na.x, na.y, na.z, 0.0f}, {na.x, na.y, na.z, 0.0f}, {na.x, na.y, na.z, 0.0f},
                                  {0.0f, 99.0f, 0.0f, 0.0f}}); // even if BLAS mat_pad.y were nonzero, instanced MUST report obj_id=0
        prop.triangles.push_back({{p0.x, p0.y, p0.z, 0.0f}, {e1b.x, e1b.y, e1b.z, 0.0f}, {e2b.x, e2b.y, e2b.z, 0.0f},
                                  {nb.x, nb.y, nb.z, 0.0f}, {nb.x, nb.y, nb.z, 0.0f}, {nb.x, nb.y, nb.z, 0.0f},
                                  {0.0f, 99.0f, 0.0f, 0.0f}});
        prop.bmin = {-0.08f, 0.0f, -0.06f};
        prop.bmax = {0.08f, 0.16f, 0.06f};
        sc.blueprint->base_blas_meshes.push_back(prop);
        sc.blueprint->prop_instances.push_back({0, {0.0f, 0.0f, 0.28f}, 1.0f, 0.0f, -1});

        sc.camera.target = {0.0f, 0.15f, 0.0f};
        sc.camera.yaw = 0.0f;
        sc.camera.pitch = 0.0f;
        sc.camera.distance = 2.0f;
        sc.rebuild_adaptive_lod(200000);

        auto verify_ray_ids = [&](const char* mode) {
            const auto h_b1 = sc.raycast_primary({0.0f, 0.30f, 1.0f}, {0.0f, 0.0f, -1.0f});
            require(h_b1.hit && h_b1.is_tri && !h_b1.is_inst && h_b1.obj_id == 1u, mode);
            const auto h_b2 = sc.raycast_primary({0.44f, 0.20f, 1.0f}, {0.0f, 0.0f, -1.0f});
            require(h_b2.hit && h_b2.is_tri && !h_b2.is_inst && h_b2.obj_id == 2u, mode);
            const auto h_prop = sc.raycast_primary({0.0f, 0.08f, 1.0f}, {0.0f, 0.0f, -1.0f});
            require(h_prop.hit && h_prop.is_tri && h_prop.is_inst && h_prop.obj_id == 0u, mode);
        };
        verify_ray_ids("interleaved raycast obj_id isolation");

        sc.tri_geom_cache.resize(sc.triangles.size());
        sc.tri_shade_cache.resize(sc.triangles.size());
        for (size_t i = 0u; i < sc.triangles.size(); ++i) {
            const auto& t = sc.triangles[i];
            sc.tri_geom_cache[i] = {t.v0_u0, t.e1_v0, t.e2_u1};
            sc.tri_shade_cache[i] = {t.n0_v1, t.n1_u2, t.n2_v2, t.mat_pad};
        }
        sc.triangles.clear();
        verify_ray_ids("split tri_geom_cache/tri_shade_cache raycast obj_id isolation");

        rt::BuildingObb obb8{};
        require(!rt::get_blueprint_building_obb(&sc, 0u, obb8), "obj_id 0 returns false");
        require(!rt::get_blueprint_building_obb(&sc, 99u, obb8), "out-of-range obj_id returns false");
        require(rt::get_blueprint_building_obb(&sc, 2u, obb8) &&
                    std::fabs(obb8[0] - 0.44f) < 1e-3f &&
                    std::fabs(obb8[1] - 0.0f) < 1e-3f &&
                    std::fabs(obb8[7] - 0.35f) < 1e-3f,
                "get_blueprint_building_obb returns exact OBB for obj_id 2");

        // Verify SSOT resolve_hover_pick() across all 4 cases (miss, ground, prop, building, landmark)
        rt::RoadLabelIndex mock_roads;
        rt::PlaceIndex places;
        if (places.load_default_taipei()) {
            std::vector<uint32_t> lm_hits;
            require(places.search("Taipei 101", lm_hits, 2u) > 0u, "find Taipei 101 for resolve_hover_pick");
            float lcx = 0.0f, lcz = 0.0f, lcr = 0.0f;
            require(places.center_of(lm_hits[0], lcx, lcz, lcr), "Taipei 101 center valid");

            const auto r_miss = rt::resolve_hover_pick(
                rt::HoverPickInput{.hit = false, .hit_x = lcx, .hit_z = lcz, .hit_t = 1.0f}, &mock_roads, &places);
            require(!r_miss.bld_enabled && r_miss.place_id == UINT32_MAX && r_miss.road_nid == UINT32_MAX,
                    "resolve_hover_pick miss clears all");

            const auto r_inst = rt::resolve_hover_pick(
                rt::HoverPickInput{.hit = true, .is_inst = true, .hit_x = lcx, .hit_z = lcz, .hit_t = 1.0f}, &mock_roads, &places);
            require(!r_inst.bld_enabled && r_inst.place_id == UINT32_MAX,
                    "resolve_hover_pick ignores instanced props");

            const auto r_gnd = rt::resolve_hover_pick(
                rt::HoverPickInput{.hit = true, .is_ground = true, .hit_x = lcx, .hit_z = lcz, .hit_t = 1.0f}, &mock_roads, &places);
            require(!r_gnd.bld_enabled && r_gnd.place_id == UINT32_MAX,
                    "resolve_hover_pick ground never highlights building");

            const rt::BuildingObb mock_obb{lcx, lcz, 0.2f, 0.2f, 1.0f, 0.0f, 0.0f, 0.5f};
            const auto r_bld = rt::resolve_hover_pick(
                rt::HoverPickInput{.hit = true, .obj_id = 77u, .hit_x = lcx, .hit_z = lcz, .hit_t = 1.0f, .opt_obb = &mock_obb},
                &mock_roads, &places);
            require(r_bld.bld_enabled && r_bld.bld_obj_id == 77u && r_bld.place_id != UINT32_MAX &&
                        std::fabs(r_bld.pad - 0.015f) < 1e-5f,
                    "resolve_hover_pick standalone building uses exact obj_id");

            const auto r_lm = rt::resolve_hover_pick(
                rt::HoverPickInput{.hit = true, .hit_x = lcx, .hit_z = lcz, .hit_t = 1.0f}, &mock_roads, &places);
            require(r_lm.bld_enabled && r_lm.bld_obj_id == 0u && r_lm.place_id != UINT32_MAX &&
                        std::fabs(r_lm.pad - 0.002f) < 1e-5f,
                    "resolve_hover_pick static landmark uses tight fallback");
        }
        std::printf("[test] Building obj_id isolation, O(1) OBB lookup & resolve_hover_pick OK\n");
    }

    });

    run_case("ttf_cjk", [&]() {
    // 26. Embedded Traditional Chinese TrueType parser & rasterizer + cross-platform street signs
    {
        const rt::TtfFont& cjk = rt::TtfFont::shared_cjk();
        require(cjk.loaded(), "embedded CJK TrueType font loads cleanly");
        require(cjk.upem() == 256u, "embedded CJK font UPEM is 256");

        const char* samples[] = {"A", "1", "臺", "北", "忠", "孝", "東", "路", "站", "·"};
        for (const char* s : samples) {
            size_t pos = 0u;
            const uint32_t cp = rt::decode_utf8(s, pos);
            require(cjk.lookup_glyph(cp) != 0u, "CJK cmap resolves sample glyph");
            rt::TtfFont::GlyphBitmap bmp;
            require(cjk.rasterize_glyph(cp, 24.0f, bmp) && bmp.w > 0 && bmp.h > 0,
                    "CJK rasterizer produces non-empty bitmap");
            int nonzero = 0;
            for (const uint8_t a : bmp.alpha) {
                if (a > 16u) ++nonzero;
            }
            require(nonzero >= (cp >= 0x4E00u ? 30 : 4), "CJK glyph bitmap has visible alpha coverage");
        }

        // Verify pure-Chinese road label blits bright white pixels onto emerald green sign tile
        std::array<uint8_t, 256u * 64u * 4u> tile{};
        for (size_t i = 0u; i < 256u * 64u; ++i) {
            tile[i * 4u + 0u] = 0u;
            tile[i * 4u + 1u] = 107u;
            tile[i * 4u + 2u] = 70u;
            tile[i * 4u + 3u] = 255u;
        }
        cjk.blit_text_rgba(
            TtfBlitTarget{.rgba = tile, .width = 256, .height = 64},
            "忠孝東路四段",
            TtfBlitStyle{.x = 32.0f, .baseline_y = 36.0f, .pixel_height = 24.0f, .r = 255u, .g = 255u, .b = 255u, .a = 255u});
        int white_px = 0;
        for (size_t i = 0u; i < 256u * 64u; ++i) {
            if (tile[i * 4u + 0u] > 180u && tile[i * 4u + 1u] > 180u && tile[i * 4u + 2u] > 180u) ++white_px;
        }
        require(white_px > 200, "Traditional Chinese text blits cleanly onto street-sign tile");
        const std::string trunc = cjk.truncate_utf8_width("台北捷運北投機廠行政大樓訓練中心", 14.0f, 96.0f);
        require(trunc.size() >= 3u && trunc.substr(trunc.size() - 3u) == "...", "UTF-8 truncation appends ellipsis safely");
        std::printf("[test] Embedded CJK TrueType parser & rasterizer OK (white_px=%d)\n", white_px);
    }

    });

    run_case("concave", [&]() {
    // 27. Concave building 2.5D LOD0 primitives (AtriumHole, ParkingPortal, Arcade1F, Colonnade2F, BalconyGrid, ThroughVoid) + RTP1 "CONC" round-trip
    {
        // 40 m x 40 m x 20 m CCW building centered at origin (world units: 0.40 x 0.40 x 0.20)
        // Edge 0: (-0.2,-0.2)->(-0.2,+0.2) west  | Edge 1: (-0.2,+0.2)->(+0.2,+0.2) south
        // Edge 2: (+0.2,+0.2)->(+0.2,-0.2) east  | Edge 3: (+0.2,-0.2)->(-0.2,-0.2) north
        // Check CCW in +Y-up XZ: signed_area = -0.16 < 0 -> outward normals point W/S/E/N.
        ProcBuildingDesc cb{};
        cb.poly_xz = {{-0.20f, -0.20f}, {-0.20f, 0.20f}, {0.20f, 0.20f}, {0.20f, -0.20f}};
        cb.y_base = 0.0f;
        cb.y_top = 0.20f;
        cb.uv_u = 0.20f;
        cb.uv_v = 0.20f;
        cb.wall_mat = 0;
        cb.roof_mat = 0;
        compute_building_obb_and_center(cb);

        // C. AtriumHole (12m x 8m open-sky inner courtyard CW on north half so south-side ThroughVoid passes cleanly)
        cb.holes.push_back(BuildingHoleDesc{
            .poly_xz = {{-0.06f, -0.15f}, {0.06f, -0.15f}, {0.06f, -0.07f}, {-0.06f, -0.07f}},
            .y_floor_rel = 0.0f,
            .flags = 2u, // rim parapet
        });
        // B. Arcade1F on south edge (edge 1, y=[0, 0.04], depth=0.04) + Colonnade2F on east edge (edge 2, y=[0.04, 0.08], depth=0.04)
        cb.recesses.push_back(BuildingRecessDesc{
            .edge_index = 1u, .kind = RecessKind::Arcade1F, .flags = 0u,
            .u0_frac = 0.1f, .u1_frac = 0.9f, .y0_rel = 0.0f, .y1_rel = 0.04f, .depth = 0.04f,
        });
        cb.recesses.push_back(BuildingRecessDesc{
            .edge_index = 2u, .kind = RecessKind::Colonnade2F, .flags = 0u,
            .u0_frac = 0.1f, .u1_frac = 0.9f, .y0_rel = 0.04f, .y1_rel = 0.08f, .depth = 0.04f,
        });
        // A. ParkingPortal on west edge (edge 0, y=[0, 0.032], depth=0.05) + BalconyGrid on north edge (edge 3, y=[0.09, 0.18], depth=0.025)
        cb.recesses.push_back(BuildingRecessDesc{
            .edge_index = 0u, .kind = RecessKind::ParkingPortal, .flags = 0u,
            .u0_frac = 0.3f, .u1_frac = 0.7f, .y0_rel = 0.0f, .y1_rel = 0.032f, .depth = 0.05f,
        });
        cb.recesses.push_back(BuildingRecessDesc{
            .edge_index = 3u, .kind = RecessKind::BalconyGrid, .flags = 0u,
            .u0_frac = 0.25f, .u1_frac = 0.75f, .y0_rel = 0.09f, .y1_rel = 0.18f, .depth = 0.025f,
        });
        // D. ThroughVoid wind-hole connecting west (edge 0) and east (edge 2) across z=[-0.04, +0.04] at y=[0.11, 0.16]
        cb.through_voids.push_back(BuildingThroughVoidDesc{
            .edge_a = 0u, .edge_b = 2u, .flags = 0u,
            .u0_a = 0.40f, .u1_a = 0.60f, .u0_b = 0.40f, .u1_b = 0.60f,
            .y0_rel = 0.11f, .y1_rel = 0.16f,
        });

        Scene cs{};
        cs.materials.push_back(GpuMaterial{
            .albedo_type = Vec4(0.7f, 0.7f, 0.7f, 0.0f),
            .params = Vec4(0.9f, 1.5f, 0.0f, 0.0f),
            .tex_rect = Vec4(0.0f, 0.0f, 1.0f, 1.0f),
            .emissive_rect = Vec4(0.0f, 0.0f, 0.0f, 0.0f),
        });
        cs.material_tex_index.push_back(-1);
        cs.material_emissive_tex_index.push_back(-1);
        auto bp = std::make_shared<SceneBlueprint>();
        bp->buildings.push_back(cb);
        cs.blueprint = bp;
        cs.camera.target = {0.0f, 0.10f, 0.0f};
        cs.camera.distance = 0.8f;
        cs.camera.yaw = 0.0f;
        cs.camera.pitch = 0.2f;
        cs.rebuild_adaptive_lod(200000);
        require(!cs.triangles.empty() && cs.lod_stats.bld_lod0 == 1u, "Concave building builds at LOD0");

        // AtriumHole: straight vertical ray down center (0, 0.5, -0.11) misses roof!
        const SceneRayHit h_hole = cs.raycast_primary({0.0f, 0.50f, -0.11f}, {0.0f, -1.0f, 0.0f});
        require(!h_hole.hit, "AtriumHole roof is truly open to the sky at center");
        // AtriumHole: horizontal ray from inside courtyard hits inward east wall (x=+0.06) with obj_id == 1
        const SceneRayHit h_cw = cs.raycast_primary({0.0f, 0.10f, -0.11f}, {1.0f, 0.0f, 0.0f});
        require(h_cw.hit && h_cw.obj_id == 1u && h_cw.pos.x > 0.05f && h_cw.pos.x < 0.07f,
                "AtriumHole inward wall hit with parent obj_id");
        // Arcade1F: ray into south arcade between perimeter columns (x=0.0 is col ci=3 of 7)
        // clears outer wall (z=0.20) and hits recessed inner wall (z=0.16)
        const SceneRayHit h_arc = cs.raycast_primary({0.026f, 0.02f, 0.40f}, {0.0f, 0.0f, -1.0f});
        require(h_arc.hit && h_arc.obj_id == 1u && h_arc.pos.z < 0.175f,
                "Arcade1F ray clears outer wall and hits recessed inner wall");
        // Verify perimeter arcade column itself exists at dead center x=0.0, z~0.20
        const SceneRayHit h_arc_col = cs.raycast_primary({0.0f, 0.02f, 0.40f}, {0.0f, 0.0f, -1.0f});
        require(h_arc_col.hit && h_arc_col.obj_id == 1u && h_arc_col.pos.z > 0.195f,
                "Arcade1F center perimeter column blocks ray at outer line");
        // ParkingPortal: ray into west parking portal clears outer wall (x=-0.20) and hits recessed interior (x~-0.15)
        const SceneRayHit h_pk = cs.raycast_primary({-0.40f, 0.02f, 0.0f}, {1.0f, 0.0f, 0.0f});
        require(h_pk.hit && h_pk.obj_id == 1u && h_pk.pos.x > -0.17f,
                "ParkingPortal ray enters recessed ramp cavity");
        // ThroughVoid: horizontal ray through wind-hole at y=0.135, z=0 misses building completely!
        const SceneRayHit h_void = cs.raycast_primary({-0.40f, 0.135f, 0.0f}, {1.0f, 0.0f, 0.0f});
        require(!h_void.hit, "ThroughVoid wind-hole ray passes straight through building");
        // Above wind-hole (y=0.185) hits solid facade at x=-0.20
        const SceneRayHit h_solid = cs.raycast_primary({-0.40f, 0.185f, 0.0f}, {1.0f, 0.0f, 0.0f});
        require(h_solid.hit && h_solid.obj_id == 1u && h_solid.pos.x < -0.19f,
                "Solid facade above ThroughVoid blocks ray");

        // BalconyGrid slab fascia seals the 28 cm horizontal seam between bay 0 and bay 1 (y=[0.1172, 0.1200] at z=-0.20)
        const SceneRayHit h_bal_slab = cs.raycast_primary({0.0f, 0.1186f, -0.40f}, {0.0f, 0.0f, 1.0f});
        require(h_bal_slab.hit && h_bal_slab.obj_id == 1u && h_bal_slab.pos.z < -0.195f,
                "BalconyGrid slab fascia seals seam between floors");

        // LOD2 collapses cleanly to solid OBB (roof covers center)
        std::vector<GpuTriangle> lod2_tris;
        generate_proc_building(lod2_tris, cb, 2, 1u);
        require(lod2_tris.size() <= 16u, "LOD2 collapses concave building to compact solid OBB");

        // Concave LOD0 distance tiers: d=0.5*q expands all (hole+recesses+void), d=1.4*q collapses BalconyGrid only, d=2.5*q collapses all concave to solid LOD0 polygon
        {
            const float q_ref = cs.lod_stats.quality_scale;
            const std::vector<float> dist_mults = {0.5f, 1.4f, 2.5f};
            std::vector<size_t> tri_counts;
            for (const float dm : dist_mults) {
                Scene sc_lod{};
                sc_lod.materials = cs.materials;
                sc_lod.material_tex_index = cs.material_tex_index;
                sc_lod.material_emissive_tex_index = cs.material_emissive_tex_index;
                sc_lod.blueprint = bp;
                sc_lod.camera.target = {0.0f, 0.1f, -dm * q_ref};
                sc_lod.camera.distance = 0.01f;
                sc_lod.camera.pitch = 0.0f;
                sc_lod.camera.yaw = 0.0f;
                sc_lod.rebuild_adaptive_lod(200000);
                tri_counts.push_back(sc_lod.triangles.size());
                if (dm == 1.4f) {
                    const SceneRayHit h_hole_lod = sc_lod.raycast_primary({0.0f, 0.50f, -0.11f}, {0.0f, -1.0f, 0.0f});
                    require(!h_hole_lod.hit, "Concave hole stays open at d=1.4*q");
                    const SceneRayHit h_bal_lod = sc_lod.raycast_primary({0.0f, 0.105f, -0.40f}, {0.0f, 0.0f, 1.0f});
                    require(h_bal_lod.hit && std::fabs(h_bal_lod.pos.z + 0.20f) < 1e-3f,
                            "BalconyGrid collapses to flat outer wall at d=1.4*q");
                } else if (dm == 2.5f) {
                    const SceneRayHit h_roof_lod = sc_lod.raycast_primary({0.0f, 0.50f, -0.11f}, {0.0f, -1.0f, 0.0f});
                    require(h_roof_lod.hit && std::fabs(h_roof_lod.pos.y - 0.20f) < 1e-3f,
                            "All concave modifiers collapse to solid LOD0 roof at d=2.5*q");
                }
            }
            require(tri_counts[0] > tri_counts[1] && tri_counts[1] > tri_counts[2],
                    "Concave LOD0 distance tiers strictly reduce triangle count (0.5*q > 1.4*q > 2.5*q)");
        }

        // RTP1 "CONC" trailing chunk round-trip
        const std::filesystem::path tmp_rtp = std::filesystem::temp_directory_path() / "rt_test_concave.rtp";
        std::string rtp_err;
        require(write_rtp_raw(tmp_rtp, cs, &rtp_err), "write_rtp_raw with CONC chunk succeeds");
        const auto rt_loaded = load_rtp_file(tmp_rtp, &rtp_err, 256, 200000, false);
        require(rt_loaded.has_value() && rt_loaded->blueprint && rt_loaded->blueprint->buildings.size() == 1u,
                "load_rtp_file reads CONC chunk");
        // Verify corrupt RecessKind byte (>= RecessKind::Count) is rejected instead of silently clamped
        {
            std::ifstream fin(tmp_rtp, std::ios::binary);
            std::vector<uint8_t> raw((std::istreambuf_iterator<char>(fin)), std::istreambuf_iterator<char>());
            bool mutated = false;
            for (size_t i = 0u; i + 16u + 20u + 32u + 8u < raw.size(); ++i) {
                if (raw[i] == 'C' && raw[i + 1u] == 'O' && raw[i + 2u] == 'N' && raw[i + 3u] == 'C') {
                    // DiskConcHdr(16) + DiskHoleHdr(20) + 4*Vec2(32) + offsetof(DiskRecess::kind)=6
                    raw[i + 16u + 20u + 32u + 6u] = 99u;
                    mutated = true;
                    break;
                }
            }
            require(mutated, "Located CONC chunk for corrupt-enum test");
            const auto bad = load_rtp_bytes(raw, &rtp_err, 256, 200000, false);
            require(!bad.has_value(), "load_rtp_bytes rejects corrupt CONC RecessKind >= Count");
        }
        std::filesystem::remove(tmp_rtp);
        const auto& rb = rt_loaded->blueprint->buildings[0];
        require(rb.holes.size() == 1u && rb.holes[0].poly_xz.size() == 4u && (rb.holes[0].flags & 2u) != 0u,
                "CONC hole round-trip matches");
        require(rb.recesses.size() == 4u && rb.recesses[0].kind == RecessKind::Arcade1F &&
                rb.recesses[1].kind == RecessKind::Colonnade2F &&
                rb.recesses[2].kind == RecessKind::ParkingPortal &&
                rb.recesses[3].kind == RecessKind::BalconyGrid,
                "CONC recesses round-trip match");
        require(rb.through_voids.size() == 1u && rb.through_voids[0].edge_a == 0u && rb.through_voids[0].edge_b == 2u,
                "CONC through_void round-trip matches");
        std::printf("[test] Concave 2.5D building primitives + RTP1 CONC round-trip OK (tris=%zu)\n", cs.triangles.size());
    }

    });

    run_case("console_cmd", [&]() {
    // 28. Live console / hack-command parser (CLI flags, tp, gps, tweaks, help, errors)
    {
        auto near = [](float a, float b, float eps) noexcept { return std::fabs(a - b) <= eps; };
        Scene sc{};
        float exp_v = 1.0f;
        float spd_v = 3.5f;
        float mspd_v = 1.0f;
        int bnc_v = 6;
        ConsoleCommandContext ctx{
            .scene = &sc,
            .exposure = &exp_v,
            .move_speed = &spd_v,
            .script_speed = &mspd_v,
            .script_playing = false,
            .max_bounces = &bnc_v,
        };
        const auto r_cli = execute_console_command(
            "./build/raytracer assets/taipei/taipei_city.rtp --cam 60.2658,0.0909,-17.9243,0.2955,-0.1147,0.2359,56.0 --sun 0.68,0.56,0.47 --sky 1.1 --sun-direct 1.35 --haze 0.0007 --exposure 1.25 --bounces 4",
            ctx);
        require(r_cli.ok && r_cli.camera_changed && r_cli.lighting_changed, "Console CLI paste succeeds");
        require(near(sc.camera.target.x, 60.2658f, 1e-3f) && near(sc.camera.fov_deg, 56.0f, 1e-2f) &&
                near(sc.sky_intensity, 1.1f, 1e-3f) && near(sc.sun_direct, 1.35f, 1e-3f) &&
                near(exp_v, 1.25f, 1e-3f) && bnc_v == 4, "Console CLI applies all camera/lighting overrides");
        const auto r_tp3 = execute_console_command("tp 10.5 0.25 -4.5", ctx);
        require(r_tp3.ok && r_tp3.camera_changed && near(sc.camera.target.x, 10.5f, 1e-3f) &&
                near(sc.camera.target.y, 0.25f, 1e-3f) && near(sc.camera.target.z, -4.5f, 1e-3f), "Console tp x y z");
        const auto r_tp2 = execute_console_command("tp 12.0 -5.0", ctx);
        require(r_tp2.ok && near(sc.camera.target.x, 12.0f, 1e-3f) && near(sc.camera.target.y, 0.25f, 1e-3f) &&
                near(sc.camera.target.z, -5.0f, 1e-3f), "Console tp x z keeps y");
        const auto r_gps = execute_console_command("gps 25.0478 121.5170 50", ctx);
        require(r_gps.ok && near(sc.camera.target.x, 0.0f, 0.02f) && near(sc.camera.target.y, 0.5f, 1e-3f) &&
                near(sc.camera.target.z, 0.0f, 0.02f), "Console gps maps Taipei Main Station origin");
        require(execute_console_command("fov 60", ctx).ok && near(sc.camera.fov_deg, 60.0f, 1e-3f), "Console fov");
        require(execute_console_command("speed 8.5", ctx).ok && near(spd_v, 8.5f, 1e-3f) && near(mspd_v, 1.0f, 1e-3f),
                "Console speed adjusts move_speed when no motion is playing");
        ctx.script_playing = true;
        require(execute_console_command("speed 2.5", ctx).ok && near(mspd_v, 2.5f, 1e-3f) && near(spd_v, 8.5f, 1e-3f),
                "Console speed adjusts script_speed without altering move_speed while motion is playing");
        ctx.script_playing = false;
        require(execute_console_command("bounces 3", ctx).ok && bnc_v == 3, "Console bounces");
        require(execute_console_command("exp 1.4", ctx).ok && near(exp_v, 1.4f, 1e-3f), "Console exp");
        require(execute_console_command("sun 0,1,0", ctx).ok && near(sc.sun_dir.y, 1.0f, 1e-3f), "Console sun");
        require(execute_console_command("help", ctx).ok, "Console help");
        require(!execute_console_command("bogus_cmd_xyz", ctx).ok, "Console rejects unknown command");
        std::printf("[test] Live console command executor OK\n");
    }

    });

    run_case("tunnels", [&]() {
    // 29. Underground vehicular tunnels (TunnelTube + UnderpassTrough + 2D DEM portal cutout + RTP1 TCUT round-trip)
    {
        Scene ts{};
        ts.materials.resize(4u);
        ts.materials[0].albedo_type = {0.45f, 0.48f, 0.42f, 0.0f}; // terrain
        ts.materials[1].albedo_type = {0.20f, 0.21f, 0.22f, 0.0f}; // road asphalt
        ts.materials[2].albedo_type = {0.75f, 0.75f, 0.72f, 0.0f}; // concrete wall/ceiling
        ts.materials[3].albedo_type = {1.0f, 0.85f, 0.50f, 3.0f};  // overhead LED strip (Emissive)
        ts.materials[3].params = {0.0f, 1.0f, 2.8f, 0.0f};
        ts.material_tex_index.assign(4u, -1);
        ts.material_emissive_tex_index.assign(4u, -1);
        ts.ground_mat_index = 0;

        // Build a minimal uncompressed 4x4 flat RTG1 DEM at y = 0.100 (100 dm) covering [-2, +2] x [-2, +2]
        RtgHeader rh{};
        std::memcpy(rh.magic, "RTG1", 4);
        rh.version = 1u;
        rh.flags = 0u;
        rh.payload_raw_size = 4u * 4u * 2u;
        rh.x0 = -2.0f; rh.x1 = 2.0f; rh.z0 = -2.0f; rh.z1 = 2.0f;
        rh.dem_nx = 4u; rh.dem_nz = 4u;
        ts.ground_rtg_bytes.resize(sizeof(RtgHeader) + rh.payload_raw_size);
        std::memcpy(ts.ground_rtg_bytes.data(), &rh, sizeof(RtgHeader));
        for (size_t i = 0u; i < 16u; ++i) {
            const uint16_t dm = 100u;
            std::memcpy(ts.ground_rtg_bytes.data() + sizeof(RtgHeader) + i * 2u, &dm, 2u);
        }

        auto bp = std::make_shared<SceneBlueprint>();
        bp->terrain_dem = ProcTerrainDemDesc{.enabled = true, .nx = 16, .nz = 16, .ground_mat = 0};
        bp->terrain_cutouts.push_back(TerrainCutoutDesc{
            .cx = 0.0f, .cz = 0.0f, .ux = 0.0f, .uz = 1.0f,
            .hl = 0.25f, .hw = 0.06f, .y_floor = 0.044f, .flags = 1u,
        });

        ProcSweepDesc trough{};
        trough.profile = ProcSweepDesc::Profile::UnderpassTrough;
        trough.width = 0.12f;
        trough.depth = 0.056f;
        trough.wall_h = 0.009f;
        trough.mat_top = 1; trough.mat_side = 2; trough.mat_parapet = 2;
        trough.pts = {{0.0f, 0.101f, -0.25f}, {0.0f, 0.072f, 0.0f}, {0.0f, 0.044f, 0.25f}};
        compute_sweep_bounds(trough);
        bp->sweeps.push_back(trough);

        ProcSweepDesc tube{};
        tube.profile = ProcSweepDesc::Profile::TunnelTube;
        tube.width = 0.12f;
        tube.roof_h = 0.046f;
        tube.mat_top = 1; tube.mat_side = 2; tube.mat_roof = 2; tube.mat_parapet = 2; tube.mat_glass = 3;
        tube.pts = {{0.0f, 0.044f, 0.25f}, {0.0f, 0.044f, 0.85f}};
        compute_sweep_bounds(tube);
        bp->sweeps.push_back(tube);

        ts.blueprint = bp;
        ts.camera.target = {0.0f, 0.08f, 0.0f};
        ts.camera.distance = 0.15f;
        ts.camera.pitch = 0.1f;
        ts.camera.yaw = 0.0f;
        ts.rebuild_adaptive_lod(200000);

        // Ray down inside the DEM portal cutout passes cleanly through terrain and hits depressed trough asphalt floor
        const SceneRayHit h_in = ts.raycast_primary({0.0f, 0.50f, 0.0f}, {0.0f, -1.0f, 0.0f});
        require(h_in.hit && h_in.mat_idx == 1 && h_in.pos.y < 0.085f,
                "DEM portal cutout opens cleanly down to UnderpassTrough asphalt floor");

        // Ray down outside the cutout still hits uncut flat terrain DEM at y = 0.100
        const SceneRayHit h_out = ts.raycast_primary({0.45f, 0.50f, 0.0f}, {0.0f, -1.0f, 0.0f});
        require(h_out.hit && h_out.mat_idx == 0 && std::fabs(h_out.pos.y - 0.100f) < 0.002f,
                "Uncut DEM terrain stays solid outside portal cutout");

        // Inside TunnelTube: downward ray hits asphalt floor (y=0.044); upward ray hits emissive ceiling strip (mat=3)
        const SceneRayHit h_floor = ts.raycast_primary({0.0f, 0.065f, 0.55f}, {0.0f, -1.0f, 0.0f});
        require(h_floor.hit && h_floor.mat_idx == 1 && std::fabs(h_floor.pos.y - 0.044f) < 0.002f,
                "TunnelTube floor hit at y=0.044");
        const SceneRayHit h_light = ts.raycast_primary({0.0f, 0.065f, 0.55f}, {0.0f, 1.0f, 0.0f});
        require(h_light.hit && h_light.mat_idx == 3 && std::fabs(h_light.pos.y - 0.0888f) < 0.003f,
                "TunnelTube overhead emissive light strip hit inside barrel");

        // RTP1 "TCUT" trailing chunk round-trip + profile 5/6 preservation
        const std::filesystem::path tmp_rtp = std::filesystem::temp_directory_path() / "rt_test_tunnels.rtp";
        std::string rtp_err;
        require(write_rtp_raw(tmp_rtp, ts, &rtp_err), "write_rtp_raw with TCUT chunk succeeds");
        const auto rt_loaded = load_rtp_file(tmp_rtp, &rtp_err, 256, 200000, false);
        std::filesystem::remove(tmp_rtp);
        require(rt_loaded.has_value() && rt_loaded->blueprint &&
                rt_loaded->blueprint->terrain_cutouts.size() == 1u &&
                rt_loaded->blueprint->sweeps.size() == 2u &&
                rt_loaded->blueprint->sweeps[0].profile == ProcSweepDesc::Profile::UnderpassTrough &&
                rt_loaded->blueprint->sweeps[1].profile == ProcSweepDesc::Profile::TunnelTube,
                "RTP1 TCUT cutout + TunnelTube/UnderpassTrough round-trip matches");

        // Distant camera culls TunnelTube cleanly (LOD gating)
        Scene far_sc{};
        far_sc.materials = ts.materials;
        far_sc.material_tex_index = ts.material_tex_index;
        far_sc.material_emissive_tex_index = ts.material_emissive_tex_index;
        far_sc.ground_mat_index = 0;
        far_sc.ground_rtg_bytes = ts.ground_rtg_bytes;
        far_sc.blueprint = bp;
        far_sc.camera.target = {0.0f, 0.2f, 20.0f};
        far_sc.camera.distance = 0.1f;
        far_sc.rebuild_adaptive_lod(200000);
        const SceneRayHit h_far_tun = far_sc.raycast_primary({0.0f, 0.065f, 0.55f}, {0.0f, -1.0f, 0.0f});
        require(!h_far_tun.hit, "TunnelTube is LOD-culled when far from camera");
        std::printf("[test] Underground tunnels + 2D DEM portal cutouts + RTP1 TCUT round-trip OK (tris=%zu)\n",
                    ts.triangles.size());
    }

    });

    run_case("official_catalog", [&]() {
        // 30. Official Camera Angles (taipei_views.json) & Motions (official_motions.json) SSOT + console commands
        std::vector<OfficialCameraView> views;
        std::string verr;
        require(load_camera_views_file("assets/scenes/taipei_views.json", "taipei_city", views, &verr),
                "load_camera_views_file loads assets/scenes/taipei_views.json");
        require(views.size() >= 45u, "taipei_views.json contains at least 45 official angles");
        for (const auto& v : views) {
            require(!v.id.empty() && !v.title.empty(), "official view has id & title");
            require(std::isfinite(v.camera.target.x) && std::isfinite(v.camera.target.y) && std::isfinite(v.camera.target.z),
                    "official view camera target is finite");
            require(std::isfinite(v.camera.distance) && v.camera.distance >= 0.05f,
                    "official view camera distance is valid");
            require(v.has_lighting && std::isfinite(v.sky) && std::isfinite(v.exposure),
                    "official view resolves lighting preset");
        }

        std::vector<OfficialCameraMotion> motions;
        std::string merr;
        require(load_official_motions_file("assets/scenes/official_motions.json", motions, &merr),
                "load_official_motions_file loads assets/scenes/official_motions.json");
        require(motions.size() >= 5u, "official_motions.json contains at least 5 official motions");
        for (const auto& m : motions) {
            std::string serr;
            const auto sc = load_camera_script_file("assets/scenes/" + m.file, &serr);
            require(sc.has_value(), "official motion script parses cleanly");
            require(sc->duration() > 0.5f, "official motion script has positive duration");
            const CameraSample s0 = sc->evaluate(0.0f);
            require(std::isfinite(s0.camera.target.x) && std::isfinite(s0.camera.distance),
                    "official motion evaluates cleanly at t=0");
        }

        Scene cmd_sc = get_scene_presets()[0].build();
        float cmd_exp = 1.0f;
        float cmd_spd = 3.5f;
        int cmd_bnc = 6;
        ConsoleCommandContext cctx{
            .scene = &cmd_sc,
            .exposure = &cmd_exp,
            .move_speed = &cmd_spd,
            .max_bounces = &cmd_bnc,
            .official_views = &views,
            .official_motions = &motions,
        };
        const ConsoleCommandResult r_views = execute_console_command("views", cctx);
        require(r_views.ok && r_views.message.find("Official views") != std::string::npos, "console 'views' lists official views");
        const ConsoleCommandResult r_motions = execute_console_command("motions", cctx);
        require(r_motions.ok && r_motions.message.find("taipei_wenhu_line") != std::string::npos, "console 'motions' lists official motions");
        const ConsoleCommandResult r_v1 = execute_console_command("view taipei_tunnel_interior", cctx);
        require(r_v1.ok && r_v1.jump_view_index >= 0 && views[static_cast<size_t>(r_v1.jump_view_index)].id == "taipei_tunnel_interior",
                "console 'view taipei_tunnel_interior' resolves official angle");
        const ConsoleCommandResult r_v2 = execute_console_command("taipei_street_view", cctx);
        require(r_v2.ok && r_v2.jump_view_index >= 0 && views[static_cast<size_t>(r_v2.jump_view_index)].id == "taipei_street_view",
                "console bare view id resolves official angle");
        const ConsoleCommandResult r_m1 = execute_console_command("motion taipei_wenhu_line", cctx);
        require(r_m1.ok && r_m1.play_motion_index >= 0 && motions[static_cast<size_t>(r_m1.play_motion_index)].id == "taipei_wenhu_line",
                "console 'motion taipei_wenhu_line' resolves official motion");
        const ConsoleCommandResult r_bad_v = execute_console_command("view nonexistent_angle", cctx);
        require(!r_bad_v.ok && r_bad_v.jump_view_index < 0, "console rejects unknown official view");
        const ConsoleCommandResult r_bad_m = execute_console_command("motion nonexistent_tour", cctx);
        require(!r_bad_m.ok && r_bad_m.play_motion_index < 0, "console rejects unknown official motion");

        // Negative parser guards: duplicate IDs, unknown camera.mode, and motion path traversal
        std::vector<OfficialCameraView> bad_views;
        std::string neg_err;
        require(!parse_camera_views_json(
                    R"({"views":[{"id":"dup","camera":{"mode":"orbit","target":[0,0,0],"distance":5}},{"id":"DUP","camera":{"mode":"orbit","target":[0,0,0],"distance":5}}]})",
                    "taipei_city", bad_views, &neg_err),
                "parse_camera_views_json rejects duplicate view ids");
        require(!parse_camera_views_json(
                    R"({"views":[{"id":"bad_mode","camera":{"mode":"flycam","target":[0,0,0],"distance":5}}]})",
                    "taipei_city", bad_views, &neg_err),
                "parse_camera_views_json rejects unknown camera.mode");
        std::vector<OfficialCameraMotion> bad_motions;
        require(!parse_official_motions_json(
                    R"({"motions":[{"id":"esc","title":"Bad","file":"../secret.json"}]})",
                    bad_motions, &neg_err),
                "parse_official_motions_json rejects path traversal");
        require(!parse_official_motions_json(
                    R"({"motions":[{"id":"a","title":"A","file":"a.json"},{"id":"A","title":"A2","file":"b.json"}]})",
                    bad_motions, &neg_err),
                "parse_official_motions_json rejects duplicate motion ids");
        std::printf("[test] Official camera catalog OK (%zu angles, %zu motions)\n", views.size(), motions.size());
    });

    run_case("bvh_parallel_async", [&]() {
        // 31. Parallel build_bvh (Phase 1-4 >= 65536 tris), BlasMesh::prebuilt_bvh reuse,
        //     decoded-only DEM terrain fast-path, and 2-thread AsyncSceneUpdater invalidate/lifecycle.
        Scene big{};
        GpuMaterial m_big{};
        m_big.albedo_type = {0.7f, 0.7f, 0.7f, 0.0f};
        big.materials.push_back(m_big);
        constexpr int kGrid = 200; // 200x200x2 = 80,000 triangles (> 65536 parallel top-tree threshold)
        big.triangles.reserve(static_cast<size_t>(kGrid * kGrid * 2));
        for (int gz = 0; gz < kGrid; ++gz) {
            for (int gx = 0; gx < kGrid; ++gx) {
                const float x0 = static_cast<float>(gx) * 0.1f;
                const float z0 = static_cast<float>(gz) * 0.1f;
                const float x1 = x0 + 0.09f;
                const float z1 = z0 + 0.09f;
                const float y = 0.02f * std::sin(x0) * std::cos(z0);
                GpuTriangle t0{};
                t0.v0_u0 = {x0, y, z0, 0.0f};
                t0.e1_v0 = {x1 - x0, 0.0f, 0.0f, 0.0f};
                t0.e2_u1 = {x1 - x0, 0.0f, z1 - z0, 1.0f};
                t0.n0_v1 = {0.0f, 1.0f, 0.0f, 0.0f};
                t0.n1_u2 = {0.0f, 1.0f, 0.0f, 1.0f};
                t0.n2_v2 = {0.0f, 1.0f, 0.0f, 1.0f};
                t0.mat_pad = {0.0f, 0.0f, 0.0f, 0.0f};
                GpuTriangle t1 = t0;
                t1.e1_v0 = {x1 - x0, 0.0f, z1 - z0, 0.0f};
                t1.e2_u1 = {0.0f, 0.0f, z1 - z0, 0.0f};
                big.triangles.push_back(t0);
                big.triangles.push_back(t1);
            }
        }
        big.rebuild_acceleration(false);
        require(big.triangles.size() == 80000u && !big.bvh_nodes.empty(),
                "parallel build_bvh builds non-empty BVH over 80k tris");
        // Verify raycast hits across multiple grid cells
        for (int s = 5; s < kGrid; s += 37) {
            const float rx = static_cast<float>(s) * 0.1f + 0.045f;
            const float rz = static_cast<float>(s) * 0.1f + 0.045f;
            const SceneRayHit h = big.raycast_primary({rx, 2.0f, rz}, {0.0f, -1.0f, 0.0f});
            require(h.hit && h.is_tri && std::fabs(h.pos.x - rx) < 1e-3f && std::fabs(h.pos.z - rz) < 1e-3f,
                    "parallel build_bvh raycast hit matches grid cell");
        }

        // Verify Scene::prebuild_blas_bvhs + reuse + decoded-only DEM fast-path + 2-thread AsyncSceneUpdater
        auto bp = std::make_shared<SceneBlueprint>();
        Scene::BlasMesh bm{};
        bm.bmin = {0.0f, 0.0f, 0.0f};
        bm.bmax = {1.0f, 1.0f, 1.0f};
        GpuTriangle bt{};
        bt.v0_u0 = {0.0f, 0.0f, 0.0f, 0.0f};
        bt.e1_v0 = {1.0f, 0.0f, 0.0f, 0.0f};
        bt.e2_u1 = {0.0f, 1.0f, 0.0f, 0.0f};
        bt.n0_v1 = {0.0f, 0.0f, 1.0f, 0.0f};
        bt.n1_u2 = {0.0f, 0.0f, 1.0f, 0.0f};
        bt.n2_v2 = {0.0f, 0.0f, 1.0f, 0.0f};
        bm.triangles.push_back(bt);
        bp->base_blas_meshes.push_back(std::move(bm));
        Scene::prebuild_blas_bvhs(bp->base_blas_meshes);
        require(!bp->base_blas_meshes[0].prebuilt_bvh.empty(), "prebuild_blas_bvhs populates cached BVH");
        bp->prop_instances.push_back(Scene::PendingInstance{.blas_index = 0, .pos = {0.0f, 0.0f, 0.0f}, .scale = 1.0f});
        bp->terrain_dem = ProcTerrainDemDesc{.enabled = true, .nx = 16, .nz = 16, .ground_mat = 0};

        auto dec = std::make_shared<RtgDecoded>();
        std::memcpy(dec->hdr.magic, "RTG1", 4);
        dec->hdr.x0 = -10.0f; dec->hdr.z0 = -10.0f; dec->hdr.x1 = 10.0f; dec->hdr.z1 = 10.0f;
        dec->hdr.dem_nx = 4u; dec->hdr.dem_nz = 4u;
        dec->dem_dm.assign(16u, 500u); // flat y = 0.5

        Scene sc_dec{};
        GpuMaterial m_dec{};
        m_dec.albedo_type = {0.5f, 0.5f, 0.5f, 0.0f};
        sc_dec.materials.push_back(m_dec);
        sc_dec.blueprint = bp;
        sc_dec.ground_mat_index = 0;
        sc_dec.ground_rtg_decoded = dec; // intentionally empty ground_rtg_bytes!
        sc_dec.rebuild_adaptive_lod(200000);
        const SceneRayHit h_dem = sc_dec.raycast_primary({0.0f, 3.0f, 0.0f}, {0.0f, -1.0f, 0.0f});
        require(h_dem.hit && std::fabs(h_dem.pos.y - 0.5f) < 1e-2f,
                "generate_proc_terrain_dem uses ground_rtg_decoded fast-path when ground_rtg_bytes is empty");

        AsyncSceneUpdater updater;
        updater.submit_adaptive_lod(AdaptiveLodRequest{
            .blueprint = bp,
            .hero_cache = nullptr,
            .camera = sc_dec.camera,
            .tri_budget = 200000,
            .ground_mat_index = 0,
            .rtg_decoded = dec,
            .rtg_bytes = {},
        });
        // Immediate invalidate must never livelock lod_busy()
        updater.invalidate();
        updater.submit_adaptive_lod(AdaptiveLodRequest{
            .blueprint = bp,
            .hero_cache = nullptr,
            .camera = sc_dec.camera,
            .tri_budget = 200000,
            .ground_mat_index = 0,
            .rtg_decoded = dec,
            .rtg_bytes = {},
        });
        std::optional<AdaptiveLodResult> got;
        for (int tries = 0; tries < 500 && !got; ++tries) {
            got = updater.poll_adaptive_lod();
            if (!got) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        require(got.has_value() && !got->triangles.empty() && !got->bvh_nodes.empty() &&
                got->tri_geom.size() == got->triangles.size() &&
                got->tri_shade.size() == got->triangles.size(),
                "2-thread AsyncSceneUpdater completes LOD + parallel tri split after invalidate");
        std::printf("[test] Parallel BVH (80k tris), prebuilt BLAS, decoded DEM & 2-thread AsyncSceneUpdater OK\n");
    });

    run_case("hero_streaming", [&]() {
        // 32. On-Demand Hero Building Streaming (RTH1, HeroStreamCache LRU, RTP1 "HERO" chunk,
        //     obj_id hover-picking parity, AsyncSceneUpdater hero load, and C++23 parse_obj_text SSOT).
        require(is_valid_hero_slug("taipei_101"), "valid hero slug accepted");
        require(!is_valid_hero_slug("../evil"), "path traversal hero slug rejected");
        require(!is_valid_hero_slug("Taipei101"), "uppercase hero slug rejected");
        require(!is_valid_hero_slug(""), "empty hero slug rejected");

        // Verify pure C++23 parse_obj_text SSOT on real exported hero .obj
        {
            std::ifstream fobj("assets/taipei/heroes/models/taipei_101.obj", std::ios::binary);
            require(static_cast<bool>(fobj), "assets/taipei/heroes/models/taipei_101.obj exists");
            const std::string txt((std::istreambuf_iterator<char>(fobj)), std::istreambuf_iterator<char>());
            const ParsedObjText parsed = parse_obj_text(txt);
            require(parsed.tris.size() >= 100u && parsed.has_bounds && parsed.bmax.y > 4.0f,
                    "parse_obj_text SSOT parses taipei_101.obj with valid height & triangles");
            require(!parsed.mtl_libs.empty() && parsed.mtl_names.size() >= 3u,
                    "parse_obj_text SSOT preserves mtllib and material slots");
        }

        // Verify real Python-packed compressed RTH1 asset loads cleanly into HeroAsset
        std::string rerr;
        auto real_hero = load_rth_file("assets/taipei/heroes/taipei_101.rth", 1u, kHeroObjIdBase + 1u, &rerr);
        require(real_hero.has_value(), "load_rth_file decodes Python-packed compressed taipei_101.rth");
        require(real_hero->hero_id == 1u && real_hero->lods.size() == 1u &&
                !real_hero->lods[0].triangles.empty() && !real_hero->lods[0].bvh_nodes.empty(),
                "decoded taipei_101.rth builds valid LOD0 triangles & local BLAS BVH");
        require(static_cast<uint32_t>(std::lround(real_hero->lods[0].triangles[0].mat_pad.y)) == kHeroObjIdBase + 1u,
                "load_rth_file stamps kHeroObjIdBase + hero_id into mat_pad.y");

        // Negative guards: truncated header, bad magic, mismatched expected_hero_id
        {
            const std::array<uint8_t, 12> tiny{};
            require(!load_rth_bytes(tiny, 0u, 0u, &rerr).has_value(), "load_rth_bytes rejects truncated header");
            std::vector<uint8_t> bad_magic(sizeof(RthHeader) + 16u, 0u);
            std::memcpy(bad_magic.data(), "BAD!", 4);
            require(!load_rth_bytes(bad_magic, 0u, 0u, &rerr).has_value(), "load_rth_bytes rejects bad magic");
            require(!load_rth_file("assets/taipei/heroes/taipei_101.rth", 99u, 0u, &rerr).has_value(),
                    "load_rth_file rejects expected_hero_id mismatch");
        }

        // Verify write_rth_raw + load_rth_bytes round-trip & HeroStreamCache LRU eviction
        const std::filesystem::path tmp_rth = "/tmp/rt_test_hero_7.rth";
        HeroAsset synth{};
        synth.hero_id = 7u;
        synth.bmin = {-0.5f, 0.0f, -0.5f};
        synth.bmax = {0.5f, 2.0f, 0.5f};
        HeroMeshLod lod0{};
        lod0.bmin = synth.bmin;
        lod0.bmax = synth.bmax;
        // Single horizontal roof quad at y=2.0 (2 tris) so downward ray hits y=2.0 when LOD0 is resident
        auto make_tri = [](Vec3 a, Vec3 b, Vec3 c) {
            GpuTriangle t{};
            t.v0_u0 = {a.x, a.y, a.z, 0.0f};
            t.e1_v0 = {b.x - a.x, b.y - a.y, b.z - a.z, 0.0f};
            t.e2_u1 = {c.x - a.x, c.y - a.y, c.z - a.z, 1.0f};
            t.n0_v1 = {0.0f, 1.0f, 0.0f, 0.0f};
            t.n1_u2 = {0.0f, 1.0f, 0.0f, 1.0f};
            t.n2_v2 = {0.0f, 1.0f, 0.0f, 1.0f};
            t.mat_pad = {0.0f, 0.0f, 0.0f, 0.0f};
            return t;
        };
        lod0.triangles.push_back(make_tri({-0.5f, 2.0f, -0.5f}, {0.5f, 2.0f, -0.5f}, {0.5f, 2.0f, 0.5f}));
        lod0.triangles.push_back(make_tri({-0.5f, 2.0f, -0.5f}, {0.5f, 2.0f, 0.5f}, {-0.5f, 2.0f, 0.5f}));
        synth.lods.push_back(std::move(lod0));
        require(write_rth_raw(tmp_rth, synth, &rerr), "write_rth_raw writes synthetic hero RTH1");
        auto reloaded_hero = load_rth_file(tmp_rth, 7u, kHeroObjIdBase + 7u, &rerr);
        require(reloaded_hero.has_value() && reloaded_hero->lods[0].triangles.size() == 2u,
                "load_rth_file round-trips write_rth_raw");

        // Tight LRU eviction check (64 KB cap with two >40 KB synthetic assets -> only newest survives)
        {
            HeroStreamCache lru(64u * 1024u);
            auto mk_big = [&](uint32_t hid) {
                HeroAsset a{};
                a.hero_id = hid;
                HeroMeshLod l{};
                l.triangles.resize(400u); // 400 * 112 B = 44.8 KB
                a.lods.push_back(std::move(l));
                return a;
            };
            lru.insert(10u, mk_big(10u));
            require(lru.contains(10u) && lru.count() == 1u, "LRU holds first 45 KB hero");
            lru.insert(11u, mk_big(11u));
            require(!lru.contains(10u) && lru.contains(11u) && lru.count() == 1u && lru.used_bytes() <= lru.max_bytes(),
                    "LRU evicts oldest hero when exceeding 64 KB cap");
        }

        // Verify RTP1 "HERO" trailing chunk round-trip + LOD2 proxy -> streamed LOD0 hot-swap + obj_id hover picking
        Scene hs{};
        GpuMaterial hm{};
        hm.albedo_type = {0.8f, 0.8f, 0.8f, 0.0f};
        hs.materials.push_back(hm);
        auto hbp = std::make_shared<SceneBlueprint>();
        // Resident LOD2 proxy is a low horizontal quad at y = 0.5
        Scene::BlasMesh proxy{};
        proxy.bmin = {-0.5f, 0.0f, -0.5f};
        proxy.bmax = {0.5f, 0.5f, 0.5f};
        GpuTriangle pt0 = make_tri({-0.5f, 0.5f, -0.5f}, {0.5f, 0.5f, -0.5f}, {0.5f, 0.5f, 0.5f});
        GpuTriangle pt1 = make_tri({-0.5f, 0.5f, -0.5f}, {0.5f, 0.5f, 0.5f}, {-0.5f, 0.5f, 0.5f});
        pt0.mat_pad.y = static_cast<float>(kHeroObjIdBase + 7u);
        pt1.mat_pad.y = static_cast<float>(kHeroObjIdBase + 7u);
        proxy.triangles = {pt0, pt1};
        hbp->base_blas_meshes.push_back(std::move(proxy));
        Scene::prebuild_blas_bvhs(hbp->base_blas_meshes);

        HeroBuildingDesc hd{};
        hd.hero_id = 7u;
        hd.slug = "test_hero_7";
        hd.pos = {2.0f, 0.0f, 3.0f};
        hd.scale = 1.0f;
        hd.rot_y_deg = 0.0f;
        hd.lod0_dist = 8.0f;
        hd.lod1_dist = 18.0f;
        hd.lod2_blas_index = 0;
        hd.obb_xz[0] = {1.5f, 2.5f};
        hd.obb_xz[1] = {2.5f, 2.5f};
        hd.obb_xz[2] = {2.5f, 3.5f};
        hd.obb_xz[3] = {1.5f, 3.5f};
        hd.y_base = 0.0f;
        hd.y_top = 2.0f;
        hbp->heroes.push_back(hd);
        hs.blueprint = hbp;
        hs.hero_cache = std::make_shared<HeroStreamCache>();
        hs.camera.target = {2.0f, 0.5f, 3.0f};
        hs.camera.distance = 3.0f;
        hs.rebuild_adaptive_lod(200000);

        const std::filesystem::path tmp_rtp = "/tmp/rt_test_hero_scene.rtp";
        require(write_rtp_raw(tmp_rtp, hs, &rerr), "write_rtp_raw writes RTP1 with trailing HERO chunk");
        auto loaded_rtp = load_rtp_file(tmp_rtp, &rerr, 256, 200000, true);
        require(loaded_rtp.has_value() && loaded_rtp->blueprint && loaded_rtp->blueprint->heroes.size() == 1u,
                "load_rtp_file restores trailing HERO chunk");
        require(loaded_rtp->blueprint->heroes[0].slug == "test_hero_7" &&
                loaded_rtp->blueprint->heroes[0].hero_id == 7u,
                "restored HeroBuildingDesc matches id & slug");

        // Before streaming: downward ray at (2, 4, 3) hits LOD2 proxy at y=0.5 with exact hero obj_id
        const SceneRayHit hit_lod2 = loaded_rtp->raycast_primary({2.0f, 4.0f, 3.0f}, {0.0f, -1.0f, 0.0f});
        require(hit_lod2.hit && hit_lod2.is_inst && std::fabs(hit_lod2.pos.y - 0.5f) < 0.02f &&
                hit_lod2.obj_id == kHeroObjIdBase + 7u,
                "LOD2 hero proxy hit preserves kHeroObjIdBase + hero_id on instanced raycast");

        // Verify get_blueprint_building_obb resolves hero OBB from kHeroObjIdBase + hero_id
        BuildingObb hobb{};
        require(get_blueprint_building_obb(&(*loaded_rtp), kHeroObjIdBase + 7u, hobb) &&
                std::fabs(hobb[0] - 2.0f) < 1e-3f && std::fabs(hobb[1] - 3.0f) < 1e-3f,
                "get_blueprint_building_obb resolves streamed hero OBB");

        // Plan missing hero, stream asynchronously via AsyncSceneUpdater, and verify hot-swap to LOD0 (y=2.0)!
        require(plan_next_missing_hero(*loaded_rtp->blueprint, loaded_rtp->hero_cache.get(), loaded_rtp->camera) == 0,
                "plan_next_missing_hero selects nearby uncached hero");
        AsyncSceneUpdater hero_up;
        hero_up.submit_hero_load(7u, tmp_rth, loaded_rtp->hero_cache);
        std::optional<HeroLoadResult> hres;
        for (int tries = 0; tries < 500 && !hres; ++tries) {
            hres = hero_up.poll_hero_loaded();
            if (!hres) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        require(hres.has_value() && hres->ok && hres->hero_id == 7u && loaded_rtp->hero_cache->contains(7u),
                "AsyncSceneUpdater::submit_hero_load streams RTH1 into HeroStreamCache");
        require(plan_next_missing_hero(*loaded_rtp->blueprint, loaded_rtp->hero_cache.get(), loaded_rtp->camera) == -1,
                "plan_next_missing_hero returns -1 once hero is resident");

        loaded_rtp->rebuild_adaptive_lod(200000);
        const SceneRayHit hit_lod0 = loaded_rtp->raycast_primary({2.0f, 4.0f, 3.0f}, {0.0f, -1.0f, 0.0f});
        require(hit_lod0.hit && hit_lod0.is_inst && std::fabs(hit_lod0.pos.y - 2.0f) < 0.02f &&
                hit_lod0.obj_id == kHeroObjIdBase + 7u,
                "streamed LOD0 hero BLAS hot-swaps over LOD2 proxy with preserved obj_id");

        std::error_code ec;
        std::filesystem::remove(tmp_rth, ec);
        std::filesystem::remove(tmp_rtp, ec);
        std::printf("[test] Hero streaming (RTH1, LRU, RTP1 HERO, obj_id pick, AsyncSceneUpdater & parse_obj_text SSOT) OK\n");
    });

    run_case("ground_lod_lane_parity", [&]() {
        // 33. Ground LOD lane-count parity across T0 Fine (6.83 px/m), T0 Draft (1.71 px/m),
        //     T1 Fine (1.28 px/m), and T2 Fine (0.23 px/m) via SSOT compute_road_lane_layout().
        {
            const auto l_ow3 = compute_road_lane_layout(4u, 12.0f, 6.0f, 2u);
            require(l_ow3.center_kind == RoadCenterKind::None && l_ow3.total_lanes == 3 && l_ow3.dash_count == 2,
                    "12m one-way arterial has 3 lanes (2 dashes, no center)");
            const auto l_ow2 = compute_road_lane_layout(3u, 8.0f, 4.0f, 2u);
            require(l_ow2.center_kind == RoadCenterKind::None && l_ow2.total_lanes == 2 && l_ow2.dash_count == 1 &&
                    std::fabs(l_ow2.dash_offsets_m[0]) < 1e-4f,
                    "8m one-way arterial has 2 lanes (1 centered dash)");
            const auto l_tw4 = compute_road_lane_layout(4u, 16.0f, 8.0f, 0u);
            require(l_tw4.center_kind == RoadCenterKind::DoubleYellow && l_tw4.total_lanes == 4 && l_tw4.dash_count == 2,
                    "16m two-way arterial has 4 lanes (double yellow + 2 white dashes)");
            const auto l_tw6 = compute_road_lane_layout(5u, 22.0f, 11.0f, 4u);
            require(l_tw6.center_kind == RoadCenterKind::GreenMedian && l_tw6.total_lanes == 6 && l_tw6.dash_count == 4,
                    "22m median boulevard has 6 lanes (green median + 4 white dashes)");
        }

        // Build synthetic flat RTG1 with 3 vertical straight roads (N-S) at x = -0.60, 0.00, +0.60
        RtgDecoded dec{};
        std::memcpy(dec.hdr.magic, "RTG1", 4);
        dec.hdr.version = 1u;
        dec.hdr.x0 = -10.0f; dec.hdr.x1 = 10.0f;
        dec.hdr.z0 = -10.0f; dec.hdr.z1 = 10.0f;
        dec.hdr.dem_nx = 4u; dec.hdr.dem_nz = 4u;
        dec.dem_dm.assign(16u, 50u); // flat 5 m elevation

        auto add_vert_road = [&](float wx, uint8_t cls, uint8_t flags, float width_m) {
            const uint32_t off = static_cast<uint32_t>(dec.pts_q.size() / 2u);
            const auto qx = static_cast<uint16_t>(std::lround(((wx - dec.hdr.x0) / (dec.hdr.x1 - dec.hdr.x0)) * 65535.0f));
            const auto qz0 = static_cast<uint16_t>(std::lround(((-1.0f - dec.hdr.z0) / (dec.hdr.z1 - dec.hdr.z0)) * 65535.0f));
            const auto qz1 = static_cast<uint16_t>(std::lround(((+1.0f - dec.hdr.z0) / (dec.hdr.z1 - dec.hdr.z0)) * 65535.0f));
            dec.pts_q.push_back(qx); dec.pts_q.push_back(qz0);
            dec.pts_q.push_back(qx); dec.pts_q.push_back(qz1);
            dec.roads.push_back(RtgRoad{off, 2u, cls, flags, width_m});
        };
        add_vert_road(-0.60f, 4u, 2u, 12.0f); // Road A: 3-lane one-way
        add_vert_road( 0.00f, 4u, 0u, 16.0f); // Road B: 4-lane two-way (double yellow)
        add_vert_road(+0.60f, 5u, 4u, 22.0f); // Road C: 6-lane median boulevard
        dec.hdr.road_count = static_cast<uint32_t>(dec.roads.size());
        dec.hdr.total_points = static_cast<uint32_t>(dec.pts_q.size() / 2u);

        // Helper: scan a band of rows (spanning >= 1 dash+gap 10 m period) across [wx - inner_m, wx + inner_m]
        // and count distinct white intra-direction lane divider columns (bright neutral pixels, avoiding curbs & yellow/green center).
        auto count_white_lane_dividers = [](const ImageRgba8& img, float sub_x0, float sub_x1,
                                            float sub_z0, float sub_z1,
                                            float road_wx, float inner_half_m) -> int {
            const float px_per_wx = static_cast<float>(img.width) / (sub_x1 - sub_x0);
            const float px_per_wz = static_cast<float>(img.height) / (sub_z1 - sub_z0);
            const float ppm = px_per_wx * 0.01f;
            const int x_lo = std::max(0, static_cast<int>(std::ceil((road_wx - sub_x0) * px_per_wx - inner_half_m * ppm)));
            const int x_hi = std::min(img.width - 1, static_cast<int>(std::floor((road_wx - sub_x0) * px_per_wx + inner_half_m * ppm)));
            // Scan 20 m north of midpoint (2 full 10 m dash+gap cycles, clear of midpoint bus-stop bay)
            const int y_lo = std::max(0, static_cast<int>(std::floor((-0.45f - sub_z0) * px_per_wz)));
            const int y_hi = std::min(img.height - 1, static_cast<int>(std::ceil((-0.25f - sub_z0) * px_per_wz)));
            std::vector<uint8_t> has_white(static_cast<size_t>(std::max(0, x_hi - x_lo + 1)), 0u);
            for (int px = x_lo; px <= x_hi; ++px) {
                int white_rows = 0;
                for (int py = y_lo; py <= y_hi; ++py) {
                    const size_t o = (static_cast<size_t>(py) * static_cast<size_t>(img.width) + static_cast<size_t>(px)) * 4u;
                    const int r = img.pixels[o + 0u];
                    const int g = img.pixels[o + 1u];
                    const int b = img.pixels[o + 2u];
                    // Neutral bright white dash (distinct from yellow center r-b>60, red curb r-g>60, green median g-r>20, dark asphalt <120)
                    if (r >= 135 && g >= 135 && b >= 130 && std::abs(r - b) < 25 && std::abs(g - r) < 20) {
                        ++white_rows;
                    }
                }
                if (white_rows >= 2) has_white[static_cast<size_t>(px - x_lo)] = 1u;
            }
            int peaks = 0;
            for (size_t i = 0u; i < has_white.size(); ++i) {
                if (has_white[i] && (i == 0u || !has_white[i - 1u])) ++peaks;
            }
            return peaks;
        };

        struct LodCase { const char* name; int res; float half_win; };
        static constexpr std::array<LodCase, 3> kResolvableLods = {{
            {"T0 Fine (6.83 px/m)", 2048, 1.5f},
            {"T0 Draft (1.71 px/m)", 512, 1.5f},
            {"T1 Fine (1.28 px/m)", 1536, 6.0f},
        }};
        for (const auto& lc : kResolvableLods) {
            auto img = rasterize_rtg_decoded(dec, lc.res, -lc.half_win, lc.half_win, -lc.half_win, lc.half_win);
            require(img.has_value(), lc.name);
            // Exclude outer 0.8 m road edge/shoulder lines so only interior lane dividers are counted
            const int p_ow3 = count_white_lane_dividers(*img, -lc.half_win, lc.half_win, -lc.half_win, lc.half_win, -0.60f, 5.0f);
            const int p_tw4 = count_white_lane_dividers(*img, -lc.half_win, lc.half_win, -lc.half_win, lc.half_win,  0.00f, 7.0f);
            const int p_tw6 = count_white_lane_dividers(*img, -lc.half_win, lc.half_win, -lc.half_win, lc.half_win, +0.60f, 10.0f);
            require(p_ow3 == 2, "3-lane one-way road has identical 2 white lane dividers across T0/T1 LODs");
            require(p_tw4 == 2, "4-lane two-way road has identical 2 white lane dividers across T0/T1 LODs");
            require(p_tw6 == 4, "6-lane median boulevard has identical 4 white lane dividers across T0/T1 LODs");
        }

        // Verify coarse T2 (0.23 px/m) never injects a bogus bright center line on 3-lane one-way Road A
        {
            auto img_t2 = rasterize_rtg_decoded(dec, 1024, -22.0f, 22.0f, -22.0f, 22.0f);
            require(img_t2.has_value(), "T2 Fine (0.23 px/m) rasterizes cleanly");
            const int p_ow3_t2 = count_white_lane_dividers(*img_t2, -22.0f, 22.0f, -22.0f, 22.0f, -0.60f, 2.0f);
            require(p_ow3_t2 == 0, "Coarse T2 LOD does not draw a bogus center line on 3-lane one-way road");
            // Verify green median survives on 6-lane boulevard Road C at T2
            const float px_per_w = 1024.0f / 44.0f;
            const int cx_c = static_cast<int>(std::floor((0.60f + 22.0f) * px_per_w));
            const int cy_c = static_cast<int>(std::floor((-0.35f + 22.0f) * px_per_w));
            const size_t oc = (static_cast<size_t>(cy_c) * 1024u + static_cast<size_t>(cx_c)) * 4u;
            require(img_t2->pixels[oc + 1u] > img_t2->pixels[oc + 0u] + 10u,
                    "Coarse T2 LOD preserves green center median on 6-lane boulevard");
        }
        std::printf("[test] Ground LOD lane-count parity (T0 Fine/Draft, T1 Fine, T2 Fine) OK\n");
    });

    run_case("world_pos_floating_origin", [&]() {
        // 34. Phase 1 Large-World Floating-Origin Coordinates: (int32_t tx, tz) + local float32
        //     55-bit uniform precision (< 0.1 mm at Kenting 370 km AND at 1,000,000 km), exact
        //     integer tile rebasing, and TWD97/WGS84 island-wide round-trip accuracy.
        const WorldPos wp_pos = WorldPos::make_normalized(TileCoord{0, 0}, Vec3{35.0f, 0.25f, -31.5f});
        require(wp_pos.tile == TileCoord{2, -2} &&
                std::fabs(wp_pos.local.x - (-5.0f)) < 1e-5f &&
                std::fabs(wp_pos.local.z - 8.5f) < 1e-5f &&
                std::fabs(wp_pos.local.y - 0.25f) < 1e-5f,
                "WorldPos::make_normalized carries multi-tile positive/negative overflow cleanly");

        // Legacy Taipei world round-trip
        const Vec3 taipei_101_w{48.12f, 5.08f, 15.34f};
        const WorldPos wp_101 = WorldPos::from_legacy_world(taipei_101_w);
        const Vec3 back_101 = wp_101.to_legacy_world();
        require(length(back_101 - taipei_101_w) < 1e-4f, "from_legacy_world/to_legacy_world exact round-trip");

        // Extreme-distance precision proof: 15 cm curb step (0.0015 world units) at Kenting (~370 km, tz=+185)
        // AND at 1,000,000 km (tx=500000) stays accurate to < 0.01 mm (1e-7 world units)!
        const WorldPos kenting_a = WorldPos::make_normalized(TileCoord{-40, 185}, Vec3{3.25f, 0.10f, -4.50f});
        const WorldPos kenting_b = kenting_a.shifted(Vec3{0.0015f, 0.0015f, 0.0f});
        const Vec3 d_kenting = kenting_a.delta_to(kenting_b);
        require(std::fabs(d_kenting.x - 0.0015f) < 1e-6f && std::fabs(d_kenting.y - 0.0015f) < 1e-6f,
                "15 cm curb preserved to < 0.1 mm at Kenting (370 km south of Taipei)");

        const WorldPos deep_a = WorldPos::make_normalized(TileCoord{500000, -500000}, Vec3{1.0f, 0.0f, -2.0f});
        const WorldPos deep_b = deep_a.shifted(Vec3{0.0015f, 0.0f, 0.0f});
        const Vec3 d_deep = deep_a.delta_to(deep_b);
        require(std::fabs(d_deep.x - 0.0015f) < 1e-6f,
                "15 cm curb preserved to < 0.1 mm at 1,000,000 km (55-bit uniform precision)");

        // Island-wide WGS84 <-> WorldPos round-trip (Kaohsiung 85 Sky Tower & Kenting Lighthouse)
        const WorldPos wp_kh85 = wgs84_to_world_pos(22.61157, 120.30026, 3.48f);
        const GeoLatLon ll_kh85 = world_pos_to_wgs84(wp_kh85);
        require(std::fabs(ll_kh85.lat - 22.61157) < 1e-5 && std::fabs(ll_kh85.lon - 120.30026) < 1e-5,
                "Kaohsiung 85 Sky Tower WGS84 <-> WorldPos round-trip accurate to < 1 m");

        const WorldPos wp_kenting = wgs84_to_world_pos(21.90220, 120.85200, 0.50f);
        const GeoLatLon ll_kenting = world_pos_to_wgs84(wp_kenting);
        require(std::fabs(ll_kenting.lat - 21.90220) < 1e-5 && std::fabs(ll_kenting.lon - 120.85200) < 1e-5,
                "Eluanbi / Kenting WGS84 <-> WorldPos round-trip accurate to < 1 m");

        // Scene::rebase_floating_origin() snaps origin_tile and preserves global WorldPos of camera target & eye
        Scene fs{};
        fs.origin_tile = TileCoord{-60, 135};
        fs.camera.target = {27.3f, 0.42f, -43.8f};
        fs.camera.yaw = 0.6f;
        fs.camera.pitch = 0.25f;
        fs.camera.distance = 3.5f;
        const WorldPos before_tgt = fs.camera.world_target(fs.origin_tile);
        const WorldPos before_eye = fs.camera.world_position(fs.origin_tile);
        require(fs.rebase_floating_origin(), "Scene::rebase_floating_origin triggers when target leaves [-10, +10)");
        require(!fs.rebase_floating_origin(), "Scene::rebase_floating_origin is idempotent once normalized");
        require(std::fabs(fs.camera.target.x) <= kWorldTileHalfWorld &&
                std::fabs(fs.camera.target.z) <= kWorldTileHalfWorld,
                "Rebased camera target stays strictly inside [-10, +10) of active origin_tile");
        const WorldPos after_tgt = fs.camera.world_target(fs.origin_tile);
        const WorldPos after_eye = fs.camera.world_position(fs.origin_tile);
        require(length(before_tgt.delta_to(after_tgt)) < 1e-5f &&
                length(before_eye.delta_to(after_eye)) < 1e-5f,
                "Floating-origin rebasing preserves exact global camera target & eye position");

        std::printf("[test] Large-world (int32+float32) WorldPos, 55-bit precision & floating-origin rebasing OK\n");
    });

    run_case("world_tile_streaming_and_tlas", [&]() {
        // 35. Phase 2 Large-World Tiled Streaming ("RTW1" + "RTT1"):
        //     Packed 24-bit obj_id non-overlap, WorldTileCache LRU & slot reuse, disk round-trip,
        //     per-tile cached BLAS + 0-BLAS-rebuild intra-tile TLAS refit, and floating-origin rebase.
        for (uint32_t s = 1u; s <= kMaxActiveTileSlots; ++s) {
            const uint32_t pid = pack_tile_obj_id(s, 12345u);
            require(is_tiled_building_obj_id(pid) && !is_hero_obj_id(pid),
                    "Tiled obj_id stays strictly disjoint from hero obj_id");
            require(unpack_obj_id_slot(pid) == s && unpack_obj_id_local(pid) == 12345u,
                    "Tiled obj_id unpacks exact slot and local building ID");
            require(static_cast<uint32_t>(static_cast<float>(pid) + 0.5f) == pid,
                    "Packed tiled obj_id survives exact float32 round-trip");
        }
        require(world_tile_filename(TileCoord{-3, 17}) == "-3_17.rtt",
                "Safe integer-only tile filename formatting");

        auto make_rtg_blob = [](float x0, float x1, float z0, float z1,
                                auto height_fn_m,
                                const std::vector<std::pair<float, float>>& road_pts,
                                float road_w_m) -> std::vector<uint8_t> {
            constexpr uint32_t kN = 17u;
            RtgHeader hdr{};
            std::memcpy(hdr.magic, "RTG1", 4);
            hdr.version = 1u;
            hdr.flags = 0u;
            hdr.x0 = x0; hdr.x1 = x1; hdr.z0 = z0; hdr.z1 = z1;
            hdr.dem_nx = kN; hdr.dem_nz = kN;
            hdr.road_count = road_pts.size() >= 2u ? 1u : 0u;
            hdr.total_points = static_cast<uint32_t>(road_pts.size());
            BinWriter pw;
            for (uint32_t j = 0u; j < kN; ++j) {
                const float fz = static_cast<float>(j) / static_cast<float>(kN - 1u);
                const float wz = z0 + (z1 - z0) * fz;
                for (uint32_t i = 0u; i < kN; ++i) {
                    const float fx = static_cast<float>(i) / static_cast<float>(kN - 1u);
                    const float wx = x0 + (x1 - x0) * fx;
                    const uint16_t dm = static_cast<uint16_t>(std::clamp(std::lround(height_fn_m(wx, wz) * 10.0f), 0l, 65535l));
                    pw.write_pod(dm);
                }
            }
            if (hdr.road_count == 1u) {
                RtgRoad rd{0u, static_cast<uint16_t>(road_pts.size()), 4u, 0u, road_w_m};
                pw.write_pod(rd);
            }
            for (const auto& pt : road_pts) {
                const float fx = clampf((pt.first - x0) / (x1 - x0), 0.0f, 1.0f);
                const float fz = clampf((pt.second - z0) / (z1 - z0), 0.0f, 1.0f);
                const uint16_t qx = static_cast<uint16_t>(std::lround(fx * 65535.0f));
                const uint16_t qz = static_cast<uint16_t>(std::lround(fz * 65535.0f));
                pw.write_pod(qx);
                pw.write_pod(qz);
            }
            hdr.payload_raw_size = static_cast<uint32_t>(pw.data.size());
            BinWriter full;
            full.write_pod(hdr);
            full.write_raw(pw.data.data(), pw.data.size());
            return full.data;
        };

        auto make_rtpl_blob = [](float cx, float cz, std::string_view addr, std::string_view store) -> std::vector<uint8_t> {
            std::vector<uint8_t> pool;
            pool.push_back(0u); // offset 0 = empty string
            auto add_str = [&](std::string_view s) -> uint32_t {
                if (s.empty()) return 0u;
                const uint32_t off = static_cast<uint32_t>(pool.size());
                pool.insert(pool.end(), s.begin(), s.end());
                pool.push_back(0u);
                return off;
            };
            const uint32_t aoff = add_str(addr);
            const uint32_t soff = add_str(store);
            const uint32_t uoff = add_str(addr);
            struct DiskRtplHdr { char magic[4]; uint32_t ver, count, flags; };
            struct DiskRtplRec { float x0, z0, x1, z1; uint32_t a, s, u; };
            const uint32_t psz = static_cast<uint32_t>(pool.size());
            BinWriter full;
            full.write_pod(DiskRtplHdr{{'R', 'T', 'P', 'L'}, 1u, 1u, 0u});
            full.write_pod(DiskRtplRec{cx - 0.15f, cz - 0.15f, cx + 0.15f, cz + 0.15f, aoff, soff, uoff});
            full.write_pod(psz);
            full.write_raw(pool.data(), pool.size());
            return full.data;
        };

        // Write synthetic 2x2 tiled world to /tmp/rt_test_world_p2
        const std::filesystem::path dir = "/tmp/rt_test_world_p2";
        const std::filesystem::path tdir = dir / "tiles";
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(tdir, ec);

        WorldManifest man{};
        man.tile_size_world = kWorldTileSizeWorld;
        man.default_origin = TileCoord{0, 0};
        man.ground_mat_index = 0;
        man.atlas_width = 4;
        man.atlas_height = 4;
        man.atlas_rgba.assign(4u * 4u * 4u, 220u);
        man.defaults.cam_target[0] = 0.0f; man.defaults.cam_target[1] = 0.3f; man.defaults.cam_target[2] = 0.0f;
        man.defaults.cam_yaw = 0.4f; man.defaults.cam_pitch = 0.35f; man.defaults.cam_distance = 5.0f; man.defaults.cam_fov = 45.0f;
        man.defaults.sky_intensity = 1.0f; man.defaults.metal_roughness = 0.08f;
        man.defaults.sun_dir[0] = -0.45f; man.defaults.sun_dir[1] = 0.72f; man.defaults.sun_dir[2] = 0.52f;
        man.defaults.sun_direct = 2.0f;
        man.defaults.macro_bounds[0] = -10.0f; man.defaults.macro_bounds[1] = 30.0f;
        man.defaults.macro_bounds[2] = -10.0f; man.defaults.macro_bounds[3] = 30.0f;

        // Material 0 = textured ground, Material 1 = warm concrete wall, Material 2 = roof
        man.materials.push_back(GpuMaterial{
            .albedo_type = {1.0f, 1.0f, 1.0f, 0.0f},
            .params = {0.9f, 1.5f, 0.0f, 1.0f},
            .tex_rect = {0.0f, 0.0f, 1.0f, 1.0f},
            .emissive_rect = {0.0f, 0.0f, 0.0f, 0.0f},
        });
        man.materials.push_back(GpuMaterial{
            .albedo_type = {0.72f, 0.68f, 0.64f, 0.0f},
            .params = {0.8f, 1.5f, 0.0f, 0.0f},
            .tex_rect = {0.0f, 0.0f, 0.0f, 0.0f},
            .emissive_rect = {0.0f, 0.0f, 0.0f, 0.0f},
        });
        man.materials.push_back(GpuMaterial{
            .albedo_type = {0.42f, 0.45f, 0.50f, 0.0f},
            .params = {0.8f, 1.5f, 0.0f, 0.0f},
            .tex_rect = {0.0f, 0.0f, 0.0f, 0.0f},
            .emissive_rect = {0.0f, 0.0f, 0.0f, 0.0f},
        });

        for (int32_t tz = 0; tz <= 1; ++tz) {
            for (int32_t tx = 0; tx <= 1; ++tx) {
                WorldTileAsset tile{};
                tile.coord = {tx, tz};
                tile.blueprint = std::make_shared<SceneBlueprint>();
                ProcBuildingDesc b{};
                b.poly_xz = {{-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, 0.5f}};
                b.y_base = 0.0f;
                b.y_top = 0.8f + 0.2f * static_cast<float>(tx + tz);
                b.wall_mat = 1;
                b.roof_mat = 2;
                compute_building_obb_and_center(b);
                tile.blueprint->buildings.push_back(std::move(b));

                const float gx_off = static_cast<float>(tx) * kWorldTileSizeWorld;
                const float gz_off = static_cast<float>(tz) * kWorldTileSizeWorld;
                tile.rtg_raw_bytes = make_rtg_blob(
                    -10.0f, 10.0f, -10.0f, 10.0f,
                    [gx_off, gz_off](float lx, float lz) {
                        return 10.0f + 0.2f * (gx_off + lx) + 0.1f * (gz_off + lz);
                    },
                    {{-10.0f, 2.0f}, {10.0f, 2.0f}},
                    16.0f);
                const std::string addr = "Tile " + std::to_string(tx) + "_" + std::to_string(tz) + " No.1";
                tile.rtpl_raw_bytes = make_rtpl_blob(0.0f, 0.0f, addr, "Tower " + std::to_string(tx * 2 + tz));
                tile.roads_json = R"({"version":2,"names":[["Zhongxiao E Rd","Zhongxiao E Rd"]],"anchors":[0,4,0,200,100,0]})";

                std::string werr;
                const auto tpath = tdir / world_tile_filename(tile.coord);
                require(write_rtt_raw(tpath, tile, &werr), "write_rtt_raw succeeds");
                man.tiles[tile.coord] = RtwTileEntry{
                    tx, tz,
                    kRtwTileFlagBlue | kRtwTileFlagRtg | kRtwTileFlagRtpl | kRtwTileFlagRdnm,
                    static_cast<uint32_t>(std::filesystem::file_size(tpath, ec)),
                    1u, 0u,
                };
            }
        }

        const auto rtw_path = dir / "world.rtw";
        std::string err;
        require(write_rtw_raw(rtw_path, man, &err), "write_rtw_raw succeeds");

        auto sc_opt = load_world_scene_from_rtw_file(rtw_path, &err, 512);
        require(sc_opt.has_value(), "load_world_scene_from_rtw_file loads 2x2 tiled world cleanly");
        Scene& sc = *sc_opt;
        require(sc.world_manifest != nullptr && sc.world_tiles != nullptr, "Scene holds manifest and tile cache");
        require(sc.world_tiles->count() == 4u, "All 4 active tiles streamed into WorldTileCache");
        require(sc.tlas_root >= 0 && !sc.instances.empty(), "Tiled world builds valid TLAS over per-tile BLASes");

        // Verify raycast hits tile (0,0)'s building and returns a packed tiled obj_id + exact OBB
        const SceneRayHit hit0 = sc.raycast_primary(Vec3{0.1f, 3.0f, 0.15f}, Vec3{0.0f, -1.0f, 0.0f});
        require(hit0.hit && hit0.is_inst && is_tiled_building_obj_id(hit0.obj_id),
                "Primary raycast into tile (0,0) returns packed tiled building obj_id");
        BuildingObb obb0{};
        require(get_blueprint_building_obb(&sc, hit0.obj_id, obb0) &&
                std::fabs(obb0[0]) < 0.05f && std::fabs(obb0[1]) < 0.05f,
                "get_blueprint_building_obb resolves tiled building OBB at origin (0,0)");

        // Intra-tile move: ZERO BLAS rebuilds (TLAS-only refit!)
        sc.camera.target = {0.4f, 0.3f, -0.3f};
        const WorldAssembleStats st_intra = assemble_world_tiles_into_scene(sc, *sc.world_manifest, *sc.world_tiles);
        require(!st_intra.rebased && st_intra.blas_rebuilt == 0u && st_intra.active_tiles == 4u,
                "Intra-tile movement triggers 0 tile BLAS rebuilds (TLAS-only refit)");

        // Cross tile boundary into tile (1, 0): origin_tile rebases from (0,0) -> (1,0), building (1,0) now sits at local (0,0)!
        sc.camera.target = {20.2f, 0.3f, 0.1f};
        const WorldAssembleStats st_cross = assemble_world_tiles_into_scene(sc, *sc.world_manifest, *sc.world_tiles);
        require(st_cross.rebased && sc.origin_tile == TileCoord{1, 0},
                "Crossing +20 world units rebases Scene::origin_tile to (1,0)");
        require(std::fabs(sc.camera.target.x - 0.2f) < 1e-4f,
                "Rebased camera target stays inside [-10, +10)");
        const SceneRayHit hit1 = sc.raycast_primary(Vec3{0.0f, 3.0f, 0.0f}, Vec3{0.0f, -1.0f, 0.0f});
        require(hit1.hit && is_tiled_building_obj_id(hit1.obj_id) && hit1.obj_id != hit0.obj_id,
                "After rebasing to (1,0), ray at local (0,0) hits tile (1,0) building with distinct packed obj_id");
        BuildingObb obb1{};
        require(get_blueprint_building_obb(&sc, hit1.obj_id, obb1) &&
                std::fabs(obb1[0]) < 0.05f && std::fabs(obb1[1]) < 0.05f,
                "get_blueprint_building_obb shifts tile (1,0) building to local (0,0) after rebase");

        // Verify WorldTileCache LRU eviction & slot recycling under tight byte budget
        WorldTileCache tiny_cache(128u * 1024u);
        for (int32_t k = 0; k < 30; ++k) {
            auto a = std::make_shared<WorldTileAsset>();
            a->coord = {k, 0};
            a->rtg_raw_bytes.assign(2048u, 7u);
            require(tiny_cache.insert(a), "WorldTileCache inserts and recycles slots cleanly across 30 tiles");
        }
        require(tiny_cache.count() <= kMaxActiveTileSlots && tiny_cache.used_bytes() <= tiny_cache.max_bytes(),
                "WorldTileCache respects 25-slot and byte budget caps");

        // Negative corrupt-input guards: invalid uncompressed atlas dims & oversized material_count rejected safely
        {
            RtwHeader bad_hdr{};
            std::memcpy(bad_hdr.magic, "RTW1", 4);
            bad_hdr.version = kRtwVersion;
            bad_hdr.tile_size_world = 20.0f;
            bad_hdr.atlas_width = 99999u;
            bad_hdr.atlas_height = 99999u;
            bad_hdr.atlas_png_size = 16u;
            bad_hdr.payload_raw_size = sizeof(RtwDefaults);
            BinWriter bw;
            bw.write_pod(bad_hdr);
            bw.data.resize(bw.data.size() + 16u + sizeof(RtwDefaults), 0u);
            std::string berr;
            require(!load_rtw_bytes(bw.data, &berr).has_value(),
                    "load_rtw_bytes rejects corrupt uncompressed atlas dimensions");

            bad_hdr.atlas_width = 2u; bad_hdr.atlas_height = 2u;
            bad_hdr.material_count = 50000u; // exceeds remaining payload
            BinWriter bw2;
            bw2.write_pod(bad_hdr);
            bw2.data.resize(bw2.data.size() + 16u + sizeof(RtwDefaults), 0u);
            require(!load_rtw_bytes(bw2.data, &berr).has_value(),
                    "load_rtw_bytes rejects oversized material_count before resize");
        }

        std::filesystem::remove_all(dir, ec);
        std::printf("[test] Large-world RTW1/RTT1 streaming, cached BLAS, 0-rebuild TLAS & rebase OK\n");
    });

    run_case("multitile_rtg_stitching_and_hud", [&]() {
        // 36. Phase 3 Multi-Tile RTG1 Stitching & Tiled Nav/HUD Parity:
        //     Verifies seamless DEM elevation, unified 4-lane road rasterization across the
        //     tx=0 | tx=1 boundary (x = +10.0), NavGroundSampler::rtg_tiles, and tiled road/place queries.
        auto build_tile_rtg = [](float x0, float x1, float z0, float z1,
                                 float gx_off,
                                 const std::vector<std::pair<float, float>>& road_pts) {
            constexpr uint32_t kN = 33u;
            auto d = std::make_shared<RtgDecoded>();
            std::memcpy(d->hdr.magic, "RTG1", 4);
            d->hdr.version = 1u;
            d->hdr.x0 = x0; d->hdr.x1 = x1; d->hdr.z0 = z0; d->hdr.z1 = z1;
            d->hdr.dem_nx = kN; d->hdr.dem_nz = kN;
            d->hdr.road_count = 1u;
            d->hdr.total_points = static_cast<uint32_t>(road_pts.size());
            d->dem_dm.resize(kN * kN);
            for (uint32_t j = 0u; j < kN; ++j) {
                for (uint32_t i = 0u; i < kN; ++i) {
                    const float fx = static_cast<float>(i) / static_cast<float>(kN - 1u);
                    const float lx = x0 + (x1 - x0) * fx;
                    const float gx = gx_off + lx;
                    // Smooth ramp across the seam (gx in [-10..+30])
                    const float h_m = 20.0f + 0.5f * (gx + 10.0f);
                    d->dem_dm[j * kN + i] = static_cast<uint16_t>(std::lround(h_m * 10.0f));
                }
            }
            d->roads.push_back(RtgRoad{0u, static_cast<uint16_t>(road_pts.size()), 4u, 0u, 16.0f});
            for (const auto& pt : road_pts) {
                const float fx = clampf((pt.first - x0) / (x1 - x0), 0.0f, 1.0f);
                const float fz = clampf((pt.second - z0) / (z1 - z0), 0.0f, 1.0f);
                d->pts_q.push_back(static_cast<uint16_t>(std::lround(fx * 65535.0f)));
                d->pts_q.push_back(static_cast<uint16_t>(std::lround(fz * 65535.0f)));
            }
            return d;
        };

        auto t0 = build_tile_rtg(-10.0f, 10.0f, -10.0f, 10.0f, 0.0f, {{5.0f, 0.0f}, {10.0f, 0.0f}});
        auto t1 = build_tile_rtg(-10.0f, 10.0f, -10.0f, 10.0f, 20.0f, {{-10.0f, 0.0f}, {-5.0f, 0.0f}});
        auto mono = build_tile_rtg(-10.0f, 30.0f, -10.0f, 10.0f, 0.0f, {{5.0f, 0.0f}, {15.0f, 0.0f}});

        // Rasterize a 512x512 T0 patch straddling the tile seam x = +10.0 (x in [8.5, 11.5], z in [-1.5, 1.5])
        const std::array<RtgTileSlice, 2> slices = {{
            {t0.get(), 0.0f, 0.0f},
            {t1.get(), 20.0f, 0.0f},
        }};
        auto img_multi = rasterize_rtg_decoded_multi(slices, 512, 8.5f, 11.5f, -1.5f, 1.5f);
        auto img_mono = rasterize_rtg_decoded(*mono, 512, 8.5f, 11.5f, -1.5f, 1.5f);
        require(img_multi.has_value() && img_mono.has_value(), "Multi-tile and monolithic seam patches rasterize");

        // Compare pixel columns immediately left (px=250) and right (px=262) of the x=+10.0 seam (px=256)
        // AND compare multi-tile raster against monolithic raster across the entire seam band!
        double seam_diff_sum = 0.0;
        double mono_diff_sum = 0.0;
        size_t count = 0u;
        for (int py = 128; py < 384; ++py) {
            const size_t oL = (static_cast<size_t>(py) * 512u + 250u) * 4u;
            const size_t oR = (static_cast<size_t>(py) * 512u + 262u) * 4u;
            for (size_t c = 0u; c < 3u; ++c) {
                seam_diff_sum += std::fabs(static_cast<double>(img_multi->pixels[oL + c]) -
                                           static_cast<double>(img_multi->pixels[oR + c]));
            }
            for (int px = 220; px < 292; ++px) {
                const size_t o = (static_cast<size_t>(py) * 512u + static_cast<size_t>(px)) * 4u;
                for (size_t c = 0u; c < 3u; ++c) {
                    mono_diff_sum += std::fabs(static_cast<double>(img_multi->pixels[o + c]) -
                                               static_cast<double>(img_mono->pixels[o + c]));
                }
                ++count;
            }
        }
        const double mean_seam_jump = seam_diff_sum / (256.0 * 3.0);
        const double mean_mono_diff = mono_diff_sum / (static_cast<double>(count) * 3.0);
        require(mean_seam_jump < 6.0, "Zero visible jump across 2 km tile seam at x = +10.0");
        require(mean_mono_diff < 8.0, "Multi-tile unified RTG1 matches monolithic RTG1 across seam");

        // Verify continuous NavGroundSampler::rtg_tiles height across seam
        NavGroundSampler sampler{};
        sampler.rtg_tiles = slices;
        const float h_left = sampler.sample_y(9.99f, 0.0f);
        const float h_right = sampler.sample_y(10.01f, 0.0f);
        require(std::fabs(h_left - h_right) < 0.002f && std::fabs(h_left - 0.30f) < 0.005f,
                "NavGroundSampler::rtg_tiles samples continuous DEM elevation across tile boundary");

        // Verify tiled road & place lookup across seam via WorldTileCache
        WorldTileCache cache{};
        auto a0 = std::make_shared<WorldTileAsset>();
        a0->coord = {0, 0}; a0->rtg = t0;
        a0->roads = std::make_shared<RoadLabelIndex>();
        require(a0->roads->load_from_json(R"({"version":2,"names":[["Ren'ai Rd","Ren'ai Rd"]],"anchors":[0,4,950,0,100,0]})", true),
                "Tile (0,0) road index loads");
        auto a1 = std::make_shared<WorldTileAsset>();
        a1->coord = {1, 0}; a1->rtg = t1;
        a1->roads = std::make_shared<RoadLabelIndex>();
        require(a1->roads->load_from_json(R"({"version":2,"names":[["Keelung Rd","Keelung Rd"]],"anchors":[0,4,-950,0,100,0]})", true),
                "Tile (1,0) road index loads");
        require(cache.insert(a0) && cache.insert(a1), "Cache inserts seam tile pair");

        const auto nr_left = cache.find_nearest_road(TileCoord{0, 0}, 9.6f, 0.0f);
        const auto nr_right = cache.find_nearest_road(TileCoord{0, 0}, 10.4f, 0.0f);
        require(nr_left.found && nr_left.primary == "Ren'ai Rd" &&
                nr_right.found && nr_right.primary == "Keelung Rd",
                "WorldTileCache::find_nearest_road transitions seamlessly across tile boundary");

        std::printf("[test] Multi-tile RTG1 stitching (seam_jump=%.2f, mono_diff=%.2f) & tiled HUD OK\n",
                    mean_seam_jump, mean_mono_diff);
    });

    run_case("two_finger_touch_gestures", [&]() {
        // 37. SSOT TwoFingerTracker: dead-zone-filtered 2-finger twist speed dial, +-pi angle wrap,
        //     and uniform pixel-delta pinch sensitivity across narrow & wide finger gaps.
        TwoFingerTracker trk;
        trk.on_down(1u, 100.0f, 100.0f);
        trk.on_down(2u, 160.0f, 100.0f); // dist = 60, ang = 0
        require(trk.active_count() == 2u, "Two fingers active");

        // Pure pinch with slight < 6 deg wobble MUST emit zero rotation (dead-zone protection)
        const TouchGestureDelta d_pinch1 = trk.on_move(2u, 190.0f, 104.0f); // dist ~= 90.09, ~2.5 deg
        require(std::fabs(d_pinch1.pinch_px - 30.09f) < 0.2f && d_pinch1.rotate_rad == 0.0f,
                "Small angle wobble during pinch stays inside dead-zone (rotate_rad == 0)");

        // Uniform pinch sensitivity: +30 px spread at wide gap (260 -> 290) yields identical pinch_px == 30
        trk.clear();
        trk.on_down(1u, 100.0f, 100.0f);
        trk.on_down(2u, 360.0f, 100.0f); // dist = 260
        const TouchGestureDelta d_wide = trk.on_move(2u, 390.0f, 100.0f);
        require(std::fabs(d_wide.pinch_px - 30.0f) < 1e-3f && d_wide.rotate_rad == 0.0f,
                "Pinch delta is uniform (+30 px) regardless of starting finger separation");

        // Deliberate clockwise twist across +pi -> -pi seam emits smooth positive rotation; CCW reverses it
        trk.clear();
        const float r = 80.0f;
        const float a0 = kPi - 0.15f; // near +171 deg
        trk.on_down(10u, 200.0f, 200.0f);
        trk.on_down(11u, 200.0f + r * std::cos(a0), 200.0f + r * std::sin(a0));
        require(trk.consume_entered_multi() && trk.single_finger_suppressed(),
                "Entering 2-finger mode triggers entered_multi once and latches suppression");
        float total_cw = 0.0f;
        for (int s = 1; s <= 12; ++s) {
            const float a = a0 + static_cast<float>(s) * 0.10f; // +1.20 rad CW crossing +-pi seam
            const TouchGestureDelta gd = trk.on_move(11u, 200.0f + r * std::cos(a), 200.0f + r * std::sin(a));
            total_cw += gd.rotate_rad;
        }
        const float expected_cw = 1.20f - kTwoFingerTwistDeadzoneRad;
        require(std::fabs(total_cw - expected_cw) < 0.02f,
                "Clockwise 2-finger twist wraps cleanly across +-pi seam with smooth dead-zone excess");

        float total_ccw = 0.0f;
        for (int s = 11; s >= 0; --s) {
            const float a = a0 + static_cast<float>(s) * 0.10f;
            const TouchGestureDelta gd = trk.on_move(11u, 200.0f + r * std::cos(a), 200.0f + r * std::sin(a));
            total_ccw += gd.rotate_rad;
        }
        require(std::fabs(total_ccw - (-1.20f)) < 0.02f,
                "Engaged CCW 2-finger twist tracks full reverse rotation smoothly");

        require(trk.has_finger(11u) && !trk.has_finger(999u), "has_finger tracks active IDs accurately");
        require(trk.on_up(11u) && !trk.on_up(11u) && trk.active_count() == 1u && trk.single_finger_suppressed(),
                "Releasing second finger returns true once and keeps 1-finger rotation suppressed until ALL fingers lift");
        // Re-adding a 2nd finger before lifting the 1st MUST NOT re-fire entered_multi (don't undo 2F pan/pinch)
        trk.on_down(12u, 260.0f, 200.0f);
        require(!trk.consume_entered_multi() && trk.single_finger_suppressed(),
                "Re-entering 2-finger before full lift does not re-trigger initial 1F reset");
        trk.on_up(12u);
        require(trk.single_finger_suppressed(), "Still suppressed while 1 finger remains on screen");
        trk.on_up(10u);
        require(trk.active_count() == 0u && !trk.single_finger_suppressed(),
                "Lifting final finger clears suppression latch for next fresh touch session");
        // Fresh 1F -> 2F session fires consume_entered_multi() exactly once
        trk.on_down(30u, 100.0f, 100.0f);
        require(!trk.single_finger_suppressed() && !trk.consume_entered_multi(),
                "Single finger down starts unsuppressed");
        trk.on_down(31u, 180.0f, 100.0f);
        require(trk.single_finger_suppressed() && trk.consume_entered_multi() && !trk.consume_entered_multi(),
                "First 1F->2F transition latches suppression and fires entered_multi exactly once");

        // Slow high-Hz sub-0.25px pinch steps MUST accumulate losslessly (no per-event deadband drop)
        trk.clear();
        trk.on_down(20u, 100.0f, 100.0f);
        trk.on_down(21u, 200.0f, 100.0f);
        float slow_pinch_sum = 0.0f;
        for (int s = 1; s <= 10; ++s) {
            slow_pinch_sum += trk.on_move(21u, 200.0f + static_cast<float>(s) * 0.15f, 100.0f).pinch_px;
        }
        require(std::fabs(slow_pinch_sum - 1.50f) < 1e-3f,
                "Slow high-Hz sub-0.25px pinch updates accumulate without loss");

        // FOV-matched 1-finger touch_look: inverted vs mouse, tracks screen center 1:1 across FOVs & oblique pitch
        OrbitCamera cam_t{};
        cam_t.target = {0.0f, 0.0f, 0.0f};
        cam_t.yaw = 0.0f;
        cam_t.pitch = 0.0f;
        cam_t.distance = 10.0f;
        cam_t.fov_deg = 45.0f;
        const Vec3 eye_before = cam_t.position();
        cam_t.touch_look(100.0f, 50.0f, 720); // finger drags right (+100) and down (+50)
        const float expected_rpp = (2.0f * std::tan(deg_to_rad(45.0f) * 0.5f)) / 720.0f;
        require(std::fabs(cam_t.yaw - 100.0f * expected_rpp) < 1e-4f &&
                std::fabs(cam_t.pitch - (-50.0f * expected_rpp)) < 1e-4f &&
                length(cam_t.position() - eye_before) < 1e-4f,
                "1F touch_look rotates inverted vs mouse, matches FOV 2*tan(fov/2)/H, and keeps eye fixed");

        // Narrower FOV (25 deg) rotates proportionally slower than wide FOV (85 deg) for the same finger drag
        OrbitCamera cam_narrow = cam_t;
        OrbitCamera cam_wide = cam_t;
        cam_narrow.yaw = 0.0f; cam_narrow.pitch = 0.0f; cam_narrow.fov_deg = 25.0f;
        cam_wide.yaw = 0.0f;   cam_wide.pitch = 0.0f;   cam_wide.fov_deg = 85.0f;
        cam_narrow.touch_look(100.0f, 0.0f, 720);
        cam_wide.touch_look(100.0f, 0.0f, 720);
        require(cam_wide.yaw > cam_narrow.yaw * 3.5f,
                "1F touch_look scales proportionally with tan(fov/2)");

        // Oblique pitch (60 deg, cos=0.5) compensates yaw by 1/cos(pitch) so horizontal tracking stays 1:1
        OrbitCamera cam_steep = cam_t;
        cam_steep.yaw = 0.0f;
        cam_steep.pitch = deg_to_rad(60.0f);
        cam_steep.fov_deg = 45.0f;
        cam_steep.touch_look(100.0f, 0.0f, 720);
        require(std::fabs(cam_steep.yaw - 2.0f * 100.0f * expected_rpp) < 1e-3f,
                "1F touch_look compensates horizontal yaw by 1/cos(pitch)");

        // Free-fly 2F dolly_free & pan_screen: linear, symmetric, and invariant to hidden orbit `distance`
        OrbitCamera cam_near{}, cam_far{};
        cam_near.yaw = 0.0f; cam_near.pitch = 0.0f; cam_near.distance = 0.25f; cam_near.target = {0.0f, 0.0f, 0.0f};
        cam_far.yaw = 0.0f;  cam_far.pitch = 0.0f;  cam_far.distance = 40.0f;  cam_far.target = {0.0f, 0.0f, 0.0f};
        const Vec3 eye_near0 = cam_near.position();
        const Vec3 eye_far0 = cam_far.position();
        cam_near.dolly_free(180.0f, 3.5f * kTwoFingerDollySpeedScale, 720);
        cam_far.dolly_free(180.0f, 3.5f * kTwoFingerDollySpeedScale, 720);
        const float d_near = length(cam_near.position() - eye_near0);
        const float d_far = length(cam_far.position() - eye_far0);
        require(std::fabs(d_near - 1.75f) < 1e-4f && std::fabs(d_near - d_far) < 1e-4f &&
                std::fabs(cam_near.distance - 0.25f) < 1e-6f && std::fabs(cam_far.distance - 40.0f) < 1e-6f,
                "Free-fly 2F dolly_free moves linearly independent of orbit distance");
        cam_near.dolly_free(-180.0f, 3.5f * kTwoFingerDollySpeedScale, 720);
        require(length(cam_near.position() - eye_near0) < 1e-4f,
                "Free-fly 2F dolly_free is 100% symmetric forward/backward");

        std::printf("[test] Touch gestures (1F FOV-matched look, linear 2F pan/pinch, +-pi twist dead-zone) OK\n");
    });

    if (matched_cases == 0) {
        std::fprintf(stderr, "[FAIL] No test cases matched --only '%s'\n", filter.c_str());
        return 1;
    }
    if (list_only) {
        std::printf("[test] Listed %d test cases\n", matched_cases);
        return 0;
    }
    if (filter_lc.empty()) {
        std::printf("ALL TESTS PASSED\n");
    } else {
        std::printf("MATCHED %d TEST CASE(S) PASSED\n", matched_cases);
    }
    return 0;
}
