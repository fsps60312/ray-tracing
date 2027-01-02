#include "gfx/gfx.h"
#include "io/hero_loader.h"
#include "io/proc_mesh.h"
#include "io/scene_loader.h"
#include "physics/scene_collider.h"
#include "physics/vehicle_3d.h"
#include "physics/vehicle_mesh.h"
#include "platform/log.h"
#include "platform/platform.h"
#include "platform/touch_gesture.h"
#include "scene/async_updater.h"
#include "scene/camera_script.h"
#include "scene/console_cmd.h"
#include "scene/scene.h"
#include "tracer/adaptive_budget.h"
#include "tracer/tracer.h"
#include "ui/nav_overlay.h"
#include "ui/ui.h"
#include "version.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

int main(int argc, char** argv) {
    using namespace rt;

    constexpr int kInitWidth = 1280;
    constexpr int kInitHeight = 720;

    std::string log_file_path = "raytracer.log";
    bool check_shaders_only = false;
    int profile_frames = 0;
    bool has_cam_override = false;
    bool has_fov_override = false;
    bool has_sun_override = false;
    bool has_sky_override = false;
    bool has_sun_direct_override = false;
    bool has_haze_override = false;
    bool has_exposure_override = false;
    bool has_bounces_override = false;
    OrbitCamera cam_override{};
    Vec3 sun_override{};
    float sky_override = 1.0f;
    float sun_direct_override = 0.0f;
    float haze_override = 0.0f;
    float exposure_override = 1.0f;
    int bounces_override = 6;
    std::string custom_scene_path;
    std::string script_path;
    bool start_paused = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--log" && i + 1 < argc) {
            log_file_path = argv[++i];
        } else if (arg == "--check-shaders") {
            check_shaders_only = true;
        } else if (arg == "--profile" && i + 1 < argc) {
            profile_frames = std::max(1, std::atoi(argv[++i]));
        } else if (arg == "--cam" && i + 1 < argc) {
            const std::string_view next(argv[i + 1]);
            if (next.find(',') != std::string_view::npos) {
                ++i;
                float tx = 0, ty = 0, tz = 0, yaw = 0, pitch = 0, dist = 0, fov = 45.0f;
                const int nread = std::sscanf(argv[i], "%f,%f,%f,%f,%f,%f,%f",
                                              &tx, &ty, &tz, &yaw, &pitch, &dist, &fov);
                if (nread == 6 || nread == 7) {
                    cam_override.target = {tx, ty, tz};
                    cam_override.yaw = yaw;
                    cam_override.pitch = pitch;
                    cam_override.distance = dist;
                    has_cam_override = true;
                    if (nread == 7) {
                        cam_override.fov_deg = std::clamp(fov, 10.0f, 120.0f);
                        has_fov_override = true;
                    }
                } else {
                    rt::log_fmt(rt::LogLevel::Warn, "main",
                                "Ignoring malformed --cam '%s' (expected tx,ty,tz,yaw,pitch,dist[,fov])", argv[i]);
                }
            } else if (i + 6 < argc) {
                cam_override.target.x = static_cast<float>(std::atof(argv[++i]));
                cam_override.target.y = static_cast<float>(std::atof(argv[++i]));
                cam_override.target.z = static_cast<float>(std::atof(argv[++i]));
                cam_override.yaw = static_cast<float>(std::atof(argv[++i]));
                cam_override.pitch = static_cast<float>(std::atof(argv[++i]));
                cam_override.distance = static_cast<float>(std::atof(argv[++i]));
                has_cam_override = true;
            }
        } else if (arg == "--sun" && i + 1 < argc) {
            float sx = 0, sy = 0, sz = 0;
            if (std::sscanf(argv[++i], "%f,%f,%f", &sx, &sy, &sz) == 3) {
                const Vec3 s{sx, sy, sz};
                if (length_sq(s) > 1e-8f) {
                    sun_override = normalize(s);
                    has_sun_override = true;
                }
            }
        } else if (arg == "--sky" && i + 1 < argc) {
            sky_override = std::clamp(static_cast<float>(std::atof(argv[++i])), 0.0f, 5.0f);
            has_sky_override = true;
        } else if (arg == "--sun-direct" && i + 1 < argc) {
            sun_direct_override = std::clamp(static_cast<float>(std::atof(argv[++i])), 0.0f, 20.0f);
            has_sun_direct_override = true;
        } else if (arg == "--haze" && i + 1 < argc) {
            haze_override = std::max(0.0f, static_cast<float>(std::atof(argv[++i])));
            has_haze_override = true;
        } else if (arg == "--exposure" && i + 1 < argc) {
            exposure_override = std::clamp(static_cast<float>(std::atof(argv[++i])), 0.05f, 10.0f);
            has_exposure_override = true;
        } else if (arg == "--bounces" && i + 1 < argc) {
            bounces_override = std::clamp(std::atoi(argv[++i]), 1, 12);
            has_bounces_override = true;
        } else if (arg == "--script" && i + 1 < argc) {
            script_path = argv[++i];
        } else if (arg == "--paused") {
            start_paused = true;
        } else if (custom_scene_path.empty() && !arg.starts_with("--")) {
            custom_scene_path = std::string(arg);
        }
    }

    const std::string active_log = rt::log_init(log_file_path);
    rt::log_fmt(rt::LogLevel::Info, "main", "DIY Ray Tracer v%.*s starting (argc=%d, check_shaders=%d)",
                static_cast<int>(kVersionString.size()), kVersionString.data(),
                argc, check_shaders_only ? 1 : 0);

    const auto fail_fatal = [&](std::string_view title, const std::string& detail) {
        std::string msg = detail;
        if (msg.empty()) {
            msg = rt::log_recent_errors();
        }
        if (!active_log.empty()) {
            msg += "\n\nLog file: " + active_log;
        }
        if (check_shaders_only) {
            rt::log_error(title, msg);
        } else {
            platform_show_error(title, msg);
        }
    };

    std::array<char, 96> win_title{};
    std::snprintf(win_title.data(), win_title.size(),
                  "DIY Ray Tracer v%.*s (C++23 / GL 4.3 + CPU Debug)",
                  static_cast<int>(kVersionString.size()), kVersionString.data());
    WindowPtr win = platform_create_window(win_title.data(), kInitWidth, kInitHeight);
    if (!win) {
        rt::log_error("main", "platform_create_window returned null.");
        return 1;
    }

    GfxPtr gfx = gfx_init();
    if (!gfx) {
        std::string msg = "OpenGL 4.3 initialization failed. Verify your GPU driver supports GL 4.3.";
        const std::string recent = rt::log_recent_errors();
        if (!recent.empty()) {
            msg += "\n\nDetails:\n" + recent;
        }
        fail_fatal("Graphics Init Error", msg);
        return 1;
    }

    UiContext ui;
    ui_init(ui, *gfx);

    const auto presets = get_scene_presets();
    size_t preset_idx = 0;

    std::optional<CameraScript> camera_script;
    if (!script_path.empty()) {
        std::string err;
        camera_script = load_camera_script_file(script_path, &err);
        if (!camera_script) {
            rt::log_fmt(rt::LogLevel::Error, "main", "Failed to load script '%s': %s",
                        script_path.c_str(), err.c_str());
        }
    }

    if (custom_scene_path.empty() && camera_script) {
        if (!camera_script->scene_file.empty() && std::filesystem::exists(camera_script->scene_file)) {
            custom_scene_path = camera_script->scene_file;
        } else if (!camera_script->fallback_scene_file.empty() &&
                   std::filesystem::exists(camera_script->fallback_scene_file)) {
            custom_scene_path = camera_script->fallback_scene_file;
        } else if (!camera_script->preset.empty()) {
            for (size_t i = 0; i < presets.size(); ++i) {
                if (presets[i].id == camera_script->preset) {
                    preset_idx = i;
                    break;
                }
            }
        }
    }

    Scene scene;
    if (!custom_scene_path.empty()) {
        std::string err;
        if (auto loaded = load_scene_from_file(custom_scene_path, &err)) {
            scene = std::move(*loaded);
        } else {
            rt::log_fmt(rt::LogLevel::Error, "main", "Failed to load '%s': %s",
                        custom_scene_path.c_str(), err.c_str());
            custom_scene_path.clear();
            scene = presets[preset_idx].build();
        }
    } else {
        scene = presets[preset_idx].build();
    }
    TraceSettings settings{};
    bool script_playing = camera_script.has_value() && !start_paused;
    float script_time = 0.0f;
    bool script_loop = camera_script ? camera_script->loop : true;
    if (camera_script) {
        scene.tri_budget = camera_script->tri_budget;
        camera_script->apply_to(scene, settings.exposure, 0.0f);
    }
    if (has_sun_override) scene.sun_dir = sun_override;
    if (has_sky_override) scene.sky_intensity = sky_override;
    if (has_sun_direct_override) scene.sun_direct = sun_direct_override;
    if (has_haze_override) scene.haze_density = haze_override;
    if (has_exposure_override) settings.exposure = exposure_override;
    if (has_bounces_override) settings.max_bounces = bounces_override;
    if (has_cam_override) {
        if (!has_fov_override) cam_override.fov_deg = scene.camera.fov_deg;
        scene.camera = cam_override;
        if (scene.blueprint) {
            (void)scene.rebuild_adaptive_lod(scene.tri_budget);
        }
        if (scene.ground_mat_index >= 0 && !scene.ground_rtg_bytes.empty()) {
            (void)scene.update_ground_detail(2048);
        }
    }

    GpuTracer gpu_tracer;
    std::string gpu_err;
    if (!gpu_tracer.init(kInitWidth, kInitHeight, &gpu_err)) {
        std::string msg = "Failed to initialize GPU compute ray tracer.";
        if (!gpu_err.empty()) {
            msg += "\n\n" + gpu_err;
        }
        fail_fatal("Shader Error", msg);
        return 1;
    }

    if (check_shaders_only) {
        if (scene.ground_mat_index >= 0 && !scene.ground_rtg_bytes.empty()) {
            const bool gd_ok = scene.update_ground_detail(2048);
            rt::log_fmt(rt::LogLevel::Info, "ground",
                        "check-shaders ground detail: updated=%d tier=%d res=%dpx mat=%d",
                        gd_ok ? 1 : 0, scene.detail_lod_tier, scene.detail_res_current, scene.detail_mat_index);
        }
        // Verify fresh frame + depth-tested temporal reprojection + fused sparse_present.
        gpu_tracer.render_frame_sparse(scene, {.max_bounces = 4, .ray_count = 4096, .clear_accum = true, .allow_reproject = false});
        gpu_tracer.present_sparse(*gfx, kInitWidth, kInitHeight, settings.exposure);
        const OrbitCamera saved_cam = scene.camera;
        scene.camera.yaw += 0.01f;
        gpu_tracer.render_frame_sparse(scene, {.max_bounces = 4, .ray_count = 4096, .clear_accum = true, .allow_reproject = true});
        gpu_tracer.present_sparse(*gfx, kInitWidth, kInitHeight, settings.exposure);
        scene.camera = saved_cam;
        gfx_finish();
        std::string gl_err;
        if (!gfx_check_gl_errors("sparse_smoke_frame", &gl_err)) {
            rt::log_fmt(rt::LogLevel::Error, "main", "check-shaders FAILED: %s", gl_err.c_str());
            return 1;
        }
        rt::log_info("main", "check-shaders PASSED: all 8 compute + 1 fullscreen shaders compiled and fresh+reprojected+present executed with zero GL errors.");
        return 0;
    }

    if (profile_frames > 0) {
        platform_set_vsync(*win, false);
        InputState p_input{};
        p_input.fb_width = kInitWidth;
        p_input.fb_height = kInitHeight;
        const Vec3 eye = scene.camera.position();
        rt::log_fmt(rt::LogLevel::Info, "profile",
                    "Scene ready: eye=(%.2f,%.2f,%.2f) tris=%zu bvh=%zu inst=%zu/%zu (blueprint=%d) gnd=T%d/%dpx bounces=%d",
                    static_cast<double>(eye.x), static_cast<double>(eye.y), static_cast<double>(eye.z),
                    scene.triangles.size(), scene.bvh_nodes.size(),
                    scene.lod_stats.inst_active, scene.lod_stats.inst_active + scene.lod_stats.inst_culled,
                    scene.blueprint ? 1 : 0, scene.detail_lod_tier, scene.detail_res_current, settings.max_bounces);

        // Warm up scene buffers and shaders once before timing.
        gpu_tracer.render_frame_sparse(scene, {.max_bounces = settings.max_bounces, .ray_count = 32768, .clear_accum = true, .allow_reproject = false});
        gpu_tracer.present_sparse(*gfx, kInitWidth, kInitHeight, settings.exposure);
        gfx_finish();

        auto render_profile_ui = [&](int rays_shown) {
            ui_begin(ui, p_input);
            ui_begin_panel(ui, "Profile", 16.0f, 16.0f, 320.0f, 220.0f);
            ui_labelf(ui, "Rays/f: %d", rays_shown);
            ui_labelf(ui, "Geo: %zu tri", scene.triangles.size());
            ui_end_panel(ui);
            ui_end(ui, *gfx, kInitWidth, kInitHeight);
        };

        // Pass 1: Un-stalled interactive loop with adaptive 60 FPS ray budget (async GL_TIME_ELAPSED)
        AdaptiveRayBudget p_budget{};
        p_budget.target_fps = settings.target_fps;
        p_budget.reset(kInitWidth, kInitHeight, 32768);
        double sum_submit = 0.0, sum_swap = 0.0, sum_total = 0.0;
        double prev_t = platform_get_time();
        int last_rays = 32768;
        float last_gpu_ms = 0.0f;
        for (int f = 0; f < profile_frames; ++f) {
            (void)platform_poll_events(*win, p_input);
            const double t0 = platform_get_time();
            const float dt_ms = static_cast<float>((t0 - prev_t) * 1000.0);
            prev_t = t0;
            const auto gpu_ms_opt = gfx_gpu_timer_last_ms(*gfx);
            if (gpu_ms_opt) last_gpu_ms = *gpu_ms_opt;
            last_rays = (f == 0) ? 32768 : p_budget.update(gpu_ms_opt.value_or(dt_ms));
            gfx_gpu_timer_begin(*gfx);
            gpu_tracer.render_frame_sparse(scene, {.max_bounces = settings.max_bounces, .ray_count = last_rays, .clear_accum = (f == 0), .allow_reproject = settings.sparse_reproject});
            gpu_tracer.present_sparse(*gfx, kInitWidth, kInitHeight, settings.exposure);
            render_profile_ui(last_rays);
            gfx_gpu_timer_end(*gfx);
            const double t1 = platform_get_time();
            platform_swap_buffers(*win);
            const double t2 = platform_get_time();
            sum_submit += (t1 - t0) * 1000.0;
            sum_swap += (t2 - t1) * 1000.0;
            sum_total += (t2 - t0) * 1000.0;
        }
        gfx_finish();
        const double inv_n = 1.0 / static_cast<double>(profile_frames);
        const double avg_total = sum_total * inv_n;
        rt::log_fmt(rt::LogLevel::Info, "profile",
                    "Pass 1 (interactive %d f, vsync=off): submit=%.2f ms | swap=%.2f ms | total=%.2f ms (%.1f FPS) | gpu_timer=%.2f ms | final_rays=%d | bypass=%d",
                    profile_frames, sum_submit * inv_n, sum_swap * inv_n, avg_total,
                    avg_total > 1e-4 ? (1000.0 / avg_total) : 0.0,
                    static_cast<double>(last_gpu_ms), last_rays,
                    gpu_tracer.last_bypassed_pyramid() ? 1 : 0);

        // Pass 1b: VSync ON regression check (async GL_TIME_ELAPSED prevents 60Hz clamp from starving rays)
        platform_set_vsync(*win, true);
        p_budget.reset(kInitWidth, kInitHeight, 32768);
        int vsync_rays = 32768;
        float vsync_gpu_ms = 0.0f;
        for (int f = 0; f < 20; ++f) {
            (void)platform_poll_events(*win, p_input);
            const auto g_opt = gfx_gpu_timer_last_ms(*gfx);
            if (g_opt) {
                vsync_gpu_ms = *g_opt;
                vsync_rays = p_budget.update(*g_opt);
            }
            gfx_gpu_timer_begin(*gfx);
            gpu_tracer.render_frame_sparse(scene, {.max_bounces = settings.max_bounces, .ray_count = vsync_rays, .clear_accum = (f == 0), .allow_reproject = settings.sparse_reproject});
            gpu_tracer.present_sparse(*gfx, kInitWidth, kInitHeight, settings.exposure);
            render_profile_ui(vsync_rays);
            gfx_gpu_timer_end(*gfx);
            platform_swap_buffers(*win);
        }
        platform_set_vsync(*win, false);
        gfx_finish();
        rt::log_fmt(rt::LogLevel::Info, "profile",
                    "Pass 1b (vsync=on 20 f, async GL_TIME_ELAPSED): gpu_timer=%.2f ms | final_rays=%d",
                    static_cast<double>(vsync_gpu_ms), vsync_rays);

        // Pass 2: Synchronized per-stage GPU breakdown
        const auto run_stage_prof = [&](const char* label, int rays, int iters, bool move_reproj, bool settled_bypass) {
            const OrbitCamera saved_cam = scene.camera;
            if (move_reproj) {
                gpu_tracer.render_frame_sparse(scene, {.max_bounces = settings.max_bounces, .ray_count = rays, .clear_accum = true, .allow_reproject = false});
                gfx_finish();
            } else if (settled_bypass) {
                // Pre-accumulate >= 4x pixel density stationary so the pyramid bypass activates.
                const int full_px = kInitWidth * kInitHeight;
                for (int w = 0; w < 5; ++w) {
                    gpu_tracer.render_frame_sparse(scene, {.max_bounces = settings.max_bounces, .ray_count = full_px, .clear_accum = (w == 0), .allow_reproject = false});
                    gfx_finish();
                }
            }

            GpuSparseTimings acc{};
            double ui_ms = 0.0;
            bool any_bypass = false;
            for (int f = 0; f < iters; ++f) {
                if (move_reproj) {
                    scene.camera.yaw = saved_cam.yaw + ((f & 1) ? 0.005f : -0.005f);
                }
                const bool do_clear = move_reproj ? true : (!settled_bypass && f == 0);
                GpuSparseTimings cur{};
                gpu_tracer.render_frame_sparse_profiled(
                    scene,
                    {.max_bounces = settings.max_bounces, .ray_count = rays, .clear_accum = do_clear, .allow_reproject = move_reproj},
                    cur,
                    {.gfx = gfx.get(), .fb_w = kInitWidth, .fb_h = kInitHeight, .exposure = settings.exposure});
                acc.sync_ms += cur.sync_ms;
                acc.clear_reproj_ms += cur.clear_reproj_ms;
                acc.scatter_ms += cur.scatter_ms;
                acc.pull_ms += cur.pull_ms;
                acc.pyr_bot_ms += cur.pyr_bot_ms;
                acc.push_mid_ms += cur.push_mid_ms;
                acc.present_ms += cur.present_ms;
                if (cur.bypassed_pyramid) any_bypass = true;

                const double t0 = platform_get_time();
                render_profile_ui(rays);
                gfx_finish();
                ui_ms += (platform_get_time() - t0) * 1000.0;
            }
            scene.camera = saved_cam;

            const double inv = 1.0 / static_cast<double>(iters);
            const double s_sync = acc.sync_ms * inv;
            const double s_clr = acc.clear_reproj_ms * inv;
            const double s_scat = acc.scatter_ms * inv;
            const double s_pull = acc.pull_ms * inv;
            const double s_pbot = acc.pyr_bot_ms * inv;
            const double s_pmid = acc.push_mid_ms * inv;
            const double s_pres = acc.present_ms * inv;
            const double s_ui = ui_ms * inv;
            const double tot = s_sync + s_clr + s_scat + s_pull + s_pbot + s_pmid + s_pres + s_ui;
            const double pct = tot > 1e-6 ? (100.0 / tot) : 0.0;
            rt::log_fmt(rt::LogLevel::Info, "profile",
                        "%s (%d rays, %d f avg, bypass=%d): total=%.2f ms (%.1f FPS) | sync=%.2f (%.1f%%) clr/rep=%.2f (%.1f%%) scatter=%.2f (%.1f%%) pull=%.2f (%.1f%%) pyr_bot=%.2f (%.1f%%) push_mid=%.2f (%.1f%%) present=%.2f (%.1f%%) ui=%.2f (%.1f%%)",
                        label, rays, iters, any_bypass ? 1 : 0, tot, tot > 1e-4 ? (1000.0 / tot) : 0.0,
                        s_sync, s_sync * pct, s_clr, s_clr * pct, s_scat, s_scat * pct,
                        s_pull, s_pull * pct, s_pbot, s_pbot * pct, s_pmid, s_pmid * pct,
                        s_pres, s_pres * pct, s_ui, s_ui * pct);
        };
        run_stage_prof("Pass 2a (moving+reproject)", 32768, 10, true, false);
        run_stage_prof("Pass 2b (accumulating)", 32768, 10, false, false);
        run_stage_prof("Pass 2b (accumulating)", 16384, 10, false, false);
        run_stage_prof("Pass 2c (settled bypass)", 32768, 10, false, true);

        // Pass 3: Dense 1-SPP baseline (1280x720 = 921,600 rays/f)
        constexpr int kDenseIters = 10;
        gpu_tracer.reset_accumulation();
        const double td0 = platform_get_time();
        for (int f = 0; f < kDenseIters; ++f) {
            gpu_tracer.render_frame(scene, {.max_bounces = settings.max_bounces, .interactive_nav = false, .auto_update_detail = false});
            gfx_finish();
        }
        const double dense_ms = (platform_get_time() - td0) * 1000.0 / static_cast<double>(kDenseIters);
        rt::log_fmt(rt::LogLevel::Info, "profile",
                    "Pass 3 (dense 1-SPP 1280x720, %d f avg): %.2f ms (%.1f FPS)",
                    kDenseIters, dense_ms, dense_ms > 1e-4 ? (1000.0 / dense_ms) : 0.0);
        return 0;
    }

    CpuTracer cpu_tracer;
    cpu_tracer.resize(kInitWidth / 2, kInitHeight / 2); // half-res for snappy CPU debug preview
    GpuTexture cpu_tex = gfx_create_texture_rgba32f(cpu_tracer.width(), cpu_tracer.height());

    InputState input{};
    input.fb_width = kInitWidth;
    input.fb_height = kInitHeight;

    std::optional<PixelInspectResult> inspect;
    double last_time = platform_get_time();
    double fps_timer = last_time;
    int fps_frames = 0;
    float display_fps = 0.0f;
    float display_ms = 0.0f;
    bool prev_vsync = settings.vsync;
    TracerMode prev_mode = settings.mode;
    AsyncSceneUpdater async_updater;
    double last_cam_move_time = -1.0;
    bool was_navigating = false;
    bool pending_budget_rebuild = false;
    std::vector<uint32_t> failed_hero_ids;
    bool sparse_reset = true;
    AdaptiveRayBudget ray_budget{};
    ray_budget.target_fps = settings.target_fps;
    ray_budget.reset(kInitWidth, kInitHeight);

    enum class DragMode : uint8_t { Look = 0, Orbit = 1, Pan = 2, Zoom = 3, Inspect = 4 };
    DragMode drag_mode = DragMode::Look;
    static constexpr std::array<std::string_view, 5> kDragLabels = {{
        "Drag: Look", "Drag: Orbit", "Drag: Pan", "Drag: Zoom", "Drag: Inspect"
    }};
    float move_speed = 3.5f;
    float script_speed = 1.0f;
    const auto adjust_script_speed = [](float v) noexcept -> float {
        const float c = clampf(v, 0.0625f, 16.0f);
        return (std::fabs(c - 1.0f) < 0.04f) ? 1.0f : c;
    };
    bool show_nav_overlay = false;
    RoadLabelIndex road_labels;
    bool road_labels_tried = false;
    PlaceIndex place_index;
    bool place_index_tried = false;
    StreetSignCache sign_cache;
    bool sign_assigned_for_scene = false;

    // 6-DOF 3D Car Driving Gameplay state
    bool drive_mode = false;
    Vehicle3D vehicle;
    VehicleCameraMode drive_cam_mode = VehicleCameraMode::Chase;
    VehicleTelemetry drive_tel{};
    double drive_world_scale = 0.01;
    const auto compute_drive_spawn = [&](double& out_scale, double& out_x, double& out_z, double& out_yaw) {
        const bool is_tp = (custom_scene_path.empty() && presets[preset_idx].id == "taipei_city") ||
                           (scene.ground_mat_index >= 0);
        if (is_tp) {
            out_scale = 0.01;
            out_x = 44.20; // Ren'ai Rd Sec. 4 Eastbound lane facing Taipei City Hall & Taipei 101
            out_z = 11.20;
            out_yaw = -1.5707963;
        } else {
            out_scale = 1.0;
            out_x = 0.0;
            out_z = 2.5;
            out_yaw = 0.0;
        }
    };
    const auto start_or_reset_drive = [&]() {
        double sc = 0.01, sx = 0.0, sz = 0.0, syaw = 0.0;
        compute_drive_spawn(sc, sx, sz, syaw);
        drive_world_scale = sc;
        const SceneCollider3D col(&scene, drive_world_scale, nullptr);
        vehicle.spawn_on_ground(col, sx / drive_world_scale, sz / drive_world_scale, syaw);
        build_dynamic_vehicle_mesh(vehicle, drive_world_scale,
                                   scene.dyn_tri_geom, scene.dyn_tri_shade,
                                   scene.dyn_bvh_nodes, scene.dyn_materials);
        scene.dyn_dirty = true;
        const VehicleCameraPose cp = vehicle.compute_camera(drive_cam_mode, col, drive_world_scale, 1.0 / 60.0);
        drive_tel = vehicle.telemetry(drive_world_scale, cp, drive_cam_mode);
        scene.camera.target = {static_cast<float>(cp.target_world.x), static_cast<float>(cp.target_world.y), static_cast<float>(cp.target_world.z)};
        const Vec3 eye_w{static_cast<float>(cp.eye_world.x), static_cast<float>(cp.eye_world.y), static_cast<float>(cp.eye_world.z)};
        const Vec3 d = eye_w - scene.camera.target;
        const float dist = std::max(0.05f, length(d));
        scene.camera.distance = dist;
        scene.camera.yaw = std::atan2(d.x, d.z);
        scene.camera.pitch = std::asin(clampf(d.y / dist, -0.98f, 0.98f));
        scene.camera.fov_deg = cp.fov_deg;
    };
    int saved_drive_bounces = settings.max_bounces;
    bool saved_drive_reproject = settings.sparse_reproject;
    bool drive_saved_render_opts = false;
    const auto enter_drive = [&]() {
        script_playing = false;
        if (!drive_mode) {
            saved_drive_bounces = settings.max_bounces;
            saved_drive_reproject = settings.sparse_reproject;
            drive_saved_render_opts = true;
            settings.max_bounces = 1;
            settings.sparse_reproject = false;
        }
        drive_mode = true;
        start_or_reset_drive();
    };
    const auto flip_drive_car = [&]() {
        const SceneCollider3D col(&scene, drive_world_scale, nullptr);
        vehicle.flip_upright(col);
        build_dynamic_vehicle_mesh(vehicle, drive_world_scale,
                                   scene.dyn_tri_geom, scene.dyn_tri_shade,
                                   scene.dyn_bvh_nodes, scene.dyn_materials);
        scene.dyn_dirty = true;
        const VehicleCameraPose cp = vehicle.compute_camera(drive_cam_mode, col, drive_world_scale, 1.0 / 60.0);
        drive_tel = vehicle.telemetry(drive_world_scale, cp, drive_cam_mode);
        scene.camera.target = {static_cast<float>(cp.target_world.x), static_cast<float>(cp.target_world.y), static_cast<float>(cp.target_world.z)};
        const Vec3 eye_w{static_cast<float>(cp.eye_world.x), static_cast<float>(cp.eye_world.y), static_cast<float>(cp.eye_world.z)};
        const Vec3 d = eye_w - scene.camera.target;
        const float dist = std::max(0.05f, length(d));
        scene.camera.distance = dist;
        scene.camera.yaw = std::atan2(d.x, d.z);
        scene.camera.pitch = std::asin(clampf(d.y / dist, -0.98f, 0.98f));
        scene.camera.fov_deg = cp.fov_deg;
    };
    const auto exit_drive = [&]() {
        drive_mode = false;
        if (drive_saved_render_opts) {
            settings.max_bounces = saved_drive_bounces;
            settings.sparse_reproject = saved_drive_reproject;
            drive_saved_render_opts = false;
        }
        scene.dyn_tri_geom.clear();
        scene.dyn_tri_shade.clear();
        scene.dyn_bvh_nodes.clear();
        scene.dyn_materials.clear();
        scene.dyn_dirty = true;
    };

    const auto inspect_screen_pixel = [&](float sx, float sy) {
        const int gl_x = static_cast<int>(sx * static_cast<float>(cpu_tracer.width()) /
                                          static_cast<float>(input.fb_width));
        const int gl_y = static_cast<int>((static_cast<float>(input.fb_height) - 1.0f - sy) *
                                          static_cast<float>(cpu_tracer.height()) /
                                          static_cast<float>(input.fb_height));
        inspect = cpu_tracer.inspect_pixel(scene, gl_x, gl_y, settings.max_bounces, true);
    };

    const auto reset_all_accum = [&](bool hard_clear = true) noexcept {
        if (hard_clear) {
            gpu_tracer.reset_accumulation();
        }
        cpu_tracer.reset_accumulation();
        sparse_reset = true;
    };

    std::string last_export_msg;
    bool cmd_open = false;
    std::string cmd_buf;
    std::string cmd_status;
    double cmd_status_until = 0.0;
    std::vector<std::string> cmd_history;
    int cmd_hist_idx = -1;
    double last_export_time = -10.0;

    // Load SSOT Official Camera Angles (assets/scenes/taipei_views.json) & Motions (assets/scenes/official_motions.json)
    const auto resolve_asset_file = [](std::string_view rel) -> std::string {
        const std::array<std::string, 3> candidates = {{
            std::string(rel),
            "../" + std::string(rel),
            "../../" + std::string(rel),
        }};
        for (const auto& c : candidates) {
            if (std::filesystem::exists(c)) return c;
        }
        return {};
    };
    std::vector<OfficialCameraView> official_views;
    std::vector<OfficialCameraMotion> official_motions;
    if (const std::string p = resolve_asset_file("assets/scenes/taipei_views.json"); !p.empty()) {
        std::string err;
        if (!load_camera_views_file(p, "taipei_city", official_views, &err)) {
            rt::log_fmt(rt::LogLevel::Warn, "camera", "Skipped official views '%s': %s", p.c_str(), err.c_str());
        }
    }
    if (const std::string p = resolve_asset_file("assets/scenes/official_motions.json"); !p.empty()) {
        std::string err;
        if (!load_official_motions_file(p, official_motions, &err)) {
            rt::log_fmt(rt::LogLevel::Warn, "camera", "Skipped official motions '%s': %s", p.c_str(), err.c_str());
        }
    }
    bool show_official_panel = !official_views.empty() || !official_motions.empty();
    size_t official_view_page = 0u;
    int active_official_view = -1;
    int active_official_motion = -1;

    const auto ensure_scene_for_target = [&](std::string_view target_preset,
                                             std::string_view pref_file,
                                             std::string_view fb_file) {
        const bool want_taipei = (target_preset == "taipei_city") ||
                                 (pref_file.find("taipei_city") != std::string_view::npos) ||
                                 (fb_file.find("taipei_city") != std::string_view::npos);
        const bool is_taipei_now = (scene.ground_mat_index >= 0) ||
                                   (!custom_scene_path.empty() && custom_scene_path.find("taipei_city") != std::string::npos);
        if (want_taipei) {
            if (is_taipei_now) return;
            async_updater.invalidate();
            std::string chosen;
            const std::array<std::string_view, 5> try_paths = {{
                pref_file, fb_file,
                "assets/taipei/taipei_city.rtp",
                "build/taipei/taipei_city.rtp",
                "assets/taipei/taipei_city.rtb",
            }};
            for (std::string_view cand : try_paths) {
                if (cand.empty()) continue;
                const std::string rp = resolve_asset_file(cand);
                if (!rp.empty()) { chosen = rp; break; }
            }
            if (!chosen.empty()) {
                std::string err;
                if (auto loaded = load_scene_from_file(chosen, &err)) {
                    custom_scene_path = chosen;
                    scene = std::move(*loaded);
                    sign_cache.reset();
                    sign_assigned_for_scene = false;
                    pending_budget_rebuild = false;
                    failed_hero_ids.clear();
                    return;
                }
            }
        }
        if (!target_preset.empty()) {
            for (size_t i = 0u; i < presets.size(); ++i) {
                if (presets[i].id == target_preset) {
                    if (!custom_scene_path.empty() || preset_idx != i) {
                        async_updater.invalidate();
                        custom_scene_path.clear();
                        preset_idx = i;
                        scene = presets[preset_idx].build();
                        sign_cache.reset();
                        sign_assigned_for_scene = false;
                        pending_budget_rebuild = false;
                        failed_hero_ids.clear();
                    }
                    return;
                }
            }
        }
    };

    const auto jump_to_official_view = [&](size_t idx) {
        if (idx >= official_views.size()) return;
        const OfficialCameraView& v = official_views[idx];
        if (drive_mode) exit_drive();
        script_playing = false;
        async_updater.invalidate();
        ensure_scene_for_target(v.preset, "", "");
        scene.camera = v.camera;
        if (v.has_lighting) {
            if (v.has_sun) scene.sun_dir = v.sun;
            if (v.has_sky) scene.sky_intensity = v.sky;
            if (v.has_sun_direct) scene.sun_direct = v.sun_direct;
            if (v.has_haze) scene.haze_density = v.haze;
            if (v.has_exposure) settings.exposure = v.exposure;
        }
        if (v.bounces > 0) {
            settings.max_bounces = std::clamp(v.bounces, 1, 12);
        }
        if (scene.blueprint) {
            (void)scene.rebuild_adaptive_lod(scene.tri_budget);
        }
        if (scene.ground_mat_index >= 0 && !scene.ground_rtg_bytes.empty()) {
            (void)scene.update_ground_detail(2048);
        }
        active_official_view = static_cast<int>(idx);
        active_official_motion = -1;
        last_cam_move_time = -1.0;
        last_export_msg = "Angle: " + v.title;
        last_export_time = platform_get_time();
        reset_all_accum();
    };

    const auto play_official_motion = [&](size_t idx) {
        if (idx >= official_motions.size()) return;
        const OfficialCameraMotion& m = official_motions[idx];
        const std::string spath = resolve_asset_file("assets/scenes/" + m.file);
        if (spath.empty()) {
            last_export_msg = "Missing motion: " + m.file;
            last_export_time = platform_get_time();
            return;
        }
        std::string err;
        auto loaded_script = load_camera_script_file(spath, &err);
        if (!loaded_script) {
            rt::log_fmt(rt::LogLevel::Error, "camera", "Failed to load motion '%s': %s", spath.c_str(), err.c_str());
            last_export_msg = "Motion error: " + m.id;
            last_export_time = platform_get_time();
            return;
        }
        if (drive_mode) exit_drive();
        async_updater.invalidate();
        const std::string_view eff_preset = !loaded_script->preset.empty()
                                                ? std::string_view(loaded_script->preset)
                                                : std::string_view(m.preset);
        ensure_scene_for_target(eff_preset, loaded_script->scene_file, loaded_script->fallback_scene_file);
        camera_script = std::move(*loaded_script);
        script_time = 0.0f;
        script_loop = camera_script->loop;
        script_playing = true;
        if (camera_script->bounces > 0) {
            settings.max_bounces = std::clamp(camera_script->bounces, 1, 12);
        }
        scene.tri_budget = camera_script->tri_budget;
        camera_script->apply_to(scene, settings.exposure, 0.0f);
        if (scene.blueprint) {
            (void)scene.rebuild_adaptive_lod(scene.tri_budget);
        }
        if (scene.ground_mat_index >= 0 && !scene.ground_rtg_bytes.empty()) {
            (void)scene.update_ground_detail(2048);
        }
        active_official_motion = static_cast<int>(idx);
        active_official_view = -1;
        last_cam_move_time = platform_get_time();
        last_export_msg = "Motion: " + m.title;
        last_export_time = platform_get_time();
        reset_all_accum();
    };
    const auto export_camera_json = [&]() {
        const std::time_t tt = std::time(nullptr);
        std::tm tm_buf{};
#ifdef _WIN32
        localtime_s(&tm_buf, &tt);
#else
        localtime_r(&tt, &tm_buf);
#endif
        char ts[32];
        std::snprintf(ts, sizeof(ts), "%04d%02d%02d_%02d%02d%02d",
                      tm_buf.tm_year + 1900, tm_buf.tm_mon + 1, tm_buf.tm_mday,
                      tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec);
        const std::string_view tag = !custom_scene_path.empty()
                                         ? std::string_view("custom")
                                         : presets[preset_idx].id;
        const std::string fname = "camera_" + std::string(tag) + "_" + ts + ".json";
        const std::string_view preset_id = custom_scene_path.empty() ? presets[preset_idx].id : std::string_view("");
        std::string_view sf;
        std::string_view fb;
        if (!custom_scene_path.empty()) {
            sf = custom_scene_path;
        } else if (preset_id == "taipei_city") {
            sf = "assets/taipei/taipei_city.rtp";
            fb = "assets/taipei/taipei_city.rtb";
        }
        const std::string sname = custom_scene_path.empty()
                                      ? (std::string(presets[preset_idx].name) + " Snapshot")
                                      : "Custom Camera Snapshot";
        std::string err;
        if (write_camera_snapshot_json(fname, scene, settings.exposure, settings.max_bounces,
                                       sname, preset_id, sf, fb, &err)) {
            last_export_msg = "Saved: " + fname;
            rt::log_fmt(rt::LogLevel::Info, "camera", "Exported camera JSON to '%s'", fname.c_str());
        } else {
            last_export_msg = "Export failed!";
            rt::log_fmt(rt::LogLevel::Error, "camera", "Camera JSON export failed: %s", err.c_str());
        }
        last_export_time = platform_get_time();
    };

    OrbitCamera touch_1f_snap{};
    bool touch_1f_rotated = false;
    bool touch_1f_was_playing = false;

    while (platform_poll_events(*win, input)) {
        const double now = platform_get_time();
        const float raw_dt_ms = static_cast<float>((now - last_time) * 1000.0);
        float dt = static_cast<float>(now - last_time);
        if (dt > 0.1f) dt = 0.1f;
        last_time = now;

        ++fps_frames;
        if (now - fps_timer >= 0.35) {
            display_fps = static_cast<float>(static_cast<double>(fps_frames) / (now - fps_timer));
            display_ms = (display_fps > 0.0f) ? (1000.0f / display_fps) : 0.0f;
            fps_frames = 0;
            fps_timer = now;
        }

        if (input.key_pressed(Key::Escape) && !cmd_open) {
            break;
        }

        if (input.resized && input.fb_width > 0 && input.fb_height > 0) {
            gpu_tracer.resize(input.fb_width, input.fb_height);
            ray_budget.reset(input.fb_width, input.fb_height);
            int cw = input.fb_width / 2;
            int ch = input.fb_height / 2;
            if (cw < 64) cw = 64;
            if (ch < 64) ch = 64;
            if (cw != cpu_tracer.width() || ch != cpu_tracer.height()) {
                cpu_tracer.resize(cw, ch);
                cpu_tex = gfx_create_texture_rgba32f(cw, ch);
            }
        }

        bool cam_changed = false;
        bool touch_restored_script = false;
        if (input.touch_entered_multi) {
            if (touch_1f_rotated) {
                // Undo any accidental 1-finger pre-rotation (and motion pause) before the 2nd finger landed.
                scene.camera = touch_1f_snap;
                if (touch_1f_was_playing && camera_script) {
                    script_playing = true;
                    touch_restored_script = true;
                }
                touch_1f_rotated = false;
                touch_1f_was_playing = false;
                cam_changed = true;
            }
        }
        if (!input.touch_active) {
            touch_1f_rotated = false;
            touch_1f_was_playing = false;
        }
        if (!ui_wants_mouse(ui)) {
            const bool inspect_click = input.mouse_pressed(MouseButton::Left) &&
                                       (input.key_down(Key::Shift) || drag_mode == DragMode::Inspect);
            if (inspect_click) {
                inspect_screen_pixel(input.mouse_x, input.mouse_y);
            } else {
                const bool pan_btn = input.mouse_down(MouseButton::Right) || input.mouse_down(MouseButton::Middle);
                const bool has_delta = (input.mouse_dx != 0.0f || input.mouse_dy != 0.0f);
                const bool block_1f_touch = input.pointer_is_touch && input.touch_suppress_single;
                if (pan_btn && has_delta) {
                    scene.camera.pan(input.mouse_dx, input.mouse_dy);
                    cam_changed = true;
                } else if (input.mouse_down(MouseButton::Left) && has_delta && !block_1f_touch) {
                    switch (drag_mode) {
                        case DragMode::Look:
                            if (input.pointer_is_touch) {
                                if (!touch_1f_rotated) {
                                    touch_1f_snap = scene.camera;
                                    touch_1f_was_playing = script_playing;
                                    touch_1f_rotated = true;
                                }
                                scene.camera.touch_look(input.mouse_dx, input.mouse_dy, input.fb_height);
                            } else {
                                scene.camera.look(input.mouse_dx, input.mouse_dy);
                            }
                            cam_changed = true;
                            break;
                        case DragMode::Orbit:
                            if (input.pointer_is_touch) {
                                if (!touch_1f_rotated) {
                                    touch_1f_snap = scene.camera;
                                    touch_1f_was_playing = script_playing;
                                    touch_1f_rotated = true;
                                }
                                scene.camera.touch_orbit(input.mouse_dx, input.mouse_dy, input.fb_height);
                            } else {
                                scene.camera.orbit(input.mouse_dx, input.mouse_dy);
                            }
                            cam_changed = true;
                            break;
                        case DragMode::Pan:
                            if (input.pointer_is_touch) {
                                scene.camera.pan_screen(input.mouse_dx, input.mouse_dy,
                                                        move_speed * kTwoFingerPanSpeedScale, input.fb_height);
                            } else {
                                scene.camera.pan(input.mouse_dx, input.mouse_dy);
                            }
                            cam_changed = true;
                            break;
                        case DragMode::Zoom:
                            if (input.pointer_is_touch) {
                                scene.camera.dolly_free(-input.mouse_dy,
                                                        move_speed * kTwoFingerDollySpeedScale,
                                                        input.fb_height);
                            } else {
                                scene.camera.zoom(-input.mouse_dy * 0.05f);
                            }
                            cam_changed = true;
                            break;
                        case DragMode::Inspect:
                            break;
                    }
                }
            }

            if (input.scroll_y != 0.0f) {
                scene.camera.zoom(input.scroll_y);
                cam_changed = true;
            }
            if (input.scroll_x != 0.0f) {
                scene.camera.pan(-input.scroll_x * 28.0f, 0.0f);
                cam_changed = true;
            }
            // Two-finger touchscreen pan + linear/uniform pinch + twist speed dial (1:1 with Web controls.js).
            if (!drive_mode && !cmd_open && !(camera_script && script_playing)) {
                if (input.touch_pan_x != 0.0f || input.touch_pan_y != 0.0f) {
                    const float pan_ref = (drag_mode == DragMode::Orbit)
                        ? scene.camera.distance
                        : (move_speed * kTwoFingerPanSpeedScale);
                    scene.camera.pan_screen(input.touch_pan_x, input.touch_pan_y, pan_ref, input.fb_height);
                    cam_changed = true;
                }
                if (input.touch_pinch_px != 0.0f) {
                    if (drag_mode == DragMode::Orbit) {
                        const float vh = static_cast<float>(std::max(1, input.fb_height));
                        scene.camera.zoom((input.touch_pinch_px / vh) * (kTwoFingerOrbitPinchGain / 0.12f));
                    } else {
                        scene.camera.dolly_free(input.touch_pinch_px,
                                                move_speed * kTwoFingerDollySpeedScale,
                                                input.fb_height);
                    }
                    cam_changed = true;
                }
            }
            if (!cmd_open && std::fabs(input.touch_rotate_rad) > 1e-4f) {
                const float fac = std::exp(input.touch_rotate_rad * kTwoFingerTwistSpeedGain);
                if (camera_script && script_playing) {
                    script_speed = adjust_script_speed(script_speed * fac);
                } else {
                    move_speed = clampf(move_speed * fac, 0.02f, 50.0f);
                }
            }
        }

        // Live command console input box (G, /, ` to summon; Ctrl+V paste; Enter runs; Esc closes)
        const bool ctrl_held = input.key_down(Key::Ctrl);
        auto append_clipboard_to_cmd = [&]() {
            const std::string clip = platform_get_clipboard_text(*win);
            if (clip.empty()) {
                cmd_status = "Clipboard empty";
                cmd_status_until = now + 2.5;
                return;
            }
            for (char raw_ch : clip) {
                const unsigned char uch = static_cast<unsigned char>(raw_ch);
                if (cmd_buf.size() >= 512u) break;
                if (uch == '\r' || uch == '\n' || uch == '\t') {
                    if (!cmd_buf.empty() && cmd_buf.back() != ' ') cmd_buf.push_back(' ');
                } else if (uch >= 32u && uch != 127u) {
                    cmd_buf.push_back(static_cast<char>(uch));
                }
            }
            cmd_status = "Pasted clipboard (press Enter to run)";
            cmd_status_until = now + 2.5;
        };
        bool cmd_opened_this_frame = false;
        if (!cmd_open && !ctrl_held && (input.key_pressed(Key::G) || input.key_pressed(Key::Slash) || input.key_pressed(Key::Grave))) {
            cmd_open = true;
            cmd_opened_this_frame = true;
            cmd_hist_idx = -1;
            cmd_buf.clear();
        }
        if (cmd_open && !cmd_opened_this_frame) {
            const bool paste_combo = (ctrl_held && input.key_pressed(Key::V)) ||
                                     (input.key_down(Key::Shift) && input.key_pressed(Key::Insert));
            if (input.key_pressed(Key::Escape)) {
                cmd_open = false;
            } else if (paste_combo) {
                append_clipboard_to_cmd();
            } else if (input.key_pressed(Key::Backspace)) {
                if (!cmd_buf.empty()) cmd_buf.pop_back();
            } else if (input.key_pressed(Key::Up) && !cmd_history.empty()) {
                cmd_hist_idx = (cmd_hist_idx < 0)
                    ? static_cast<int>(cmd_history.size()) - 1
                    : std::max(0, cmd_hist_idx - 1);
                cmd_buf = cmd_history[static_cast<size_t>(cmd_hist_idx)];
            } else if (input.key_pressed(Key::Down) && !cmd_history.empty()) {
                if (cmd_hist_idx >= 0) {
                    ++cmd_hist_idx;
                    if (cmd_hist_idx >= static_cast<int>(cmd_history.size())) {
                        cmd_hist_idx = -1;
                        cmd_buf.clear();
                    } else {
                        cmd_buf = cmd_history[static_cast<size_t>(cmd_hist_idx)];
                    }
                }
            } else if (input.key_pressed(Key::Enter)) {
                if (!cmd_buf.empty()) {
                    if (cmd_history.empty() || cmd_history.back() != cmd_buf) {
                        cmd_history.push_back(cmd_buf);
                        if (cmd_history.size() > 40u) cmd_history.erase(cmd_history.begin());
                    }
                    ConsoleCommandContext cctx{
                        .scene = &scene,
                        .exposure = &settings.exposure,
                        .move_speed = &move_speed,
                        .script_speed = &script_speed,
                        .script_playing = camera_script.has_value() && script_playing,
                        .max_bounces = &settings.max_bounces,
                        .official_views = &official_views,
                        .official_motions = &official_motions,
                    };
                    const ConsoleCommandResult cr = execute_console_command(cmd_buf, cctx);
                    cmd_status = cr.message;
                    cmd_status_until = now + 4.5;
                    if (cr.jump_view_index >= 0) {
                        jump_to_official_view(static_cast<size_t>(cr.jump_view_index));
                    } else if (cr.play_motion_index >= 0) {
                        play_official_motion(static_cast<size_t>(cr.play_motion_index));
                    }
                    if (cr.toggle_drive) {
                        if (!drive_mode) enter_drive();
                        else exit_drive();
                        cam_changed = true;
                    }
                    if (cr.toggle_overlay) {
                        show_nav_overlay = !show_nav_overlay;
                    }
                    if (cr.reset_cam) {
                        if (drive_mode) {
                            start_or_reset_drive();
                            cam_changed = true;
                        } else {
                            async_updater.invalidate();
                            if (!custom_scene_path.empty()) {
                                if (auto reloaded = load_scene_from_file(custom_scene_path)) scene = std::move(*reloaded);
                            } else {
                                scene = presets[preset_idx].build();
                            }
                            sign_cache.reset();
                            sign_assigned_for_scene = false;
                            pending_budget_rebuild = false;
                            active_official_view = -1;
                            active_official_motion = -1;
                            last_cam_move_time = -1.0;
                            cam_changed = true;
                        }
                    } else if (cr.camera_changed) {
                        script_playing = false;
                        async_updater.invalidate();
                        if (scene.blueprint) (void)scene.rebuild_adaptive_lod(scene.tri_budget);
                        if (scene.ground_mat_index >= 0 && !scene.ground_rtg_bytes.empty()) (void)scene.update_ground_detail(2048);
                        last_cam_move_time = -1.0;
                        cam_changed = true;
                        reset_all_accum();
                    } else if (cr.lighting_changed) {
                        reset_all_accum();
                    }
                    std::string cmd_lc = cmd_buf;
                    while (!cmd_lc.empty() && cmd_lc.front() == ' ') cmd_lc.erase(cmd_lc.begin());
                    while (!cmd_lc.empty() && cmd_lc.back() == ' ') cmd_lc.pop_back();
                    for (char& ch : cmd_lc) {
                        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch + ('a' - 'A'));
                    }
                    const bool keep_open = !cr.ok || cmd_lc == "help" || cmd_lc == "?" ||
                                           cmd_lc == "views" || cmd_lc == "motions" || cmd_lc == "tours";
                    cmd_hist_idx = -1;
                    if (!keep_open) {
                        cmd_buf.clear();
                        cmd_open = false;
                    }
                } else {
                    cmd_open = false;
                }
            } else if (!ctrl_held) {
                for (char ch : input.typed_chars) {
                    if (cmd_buf.size() < 512u) cmd_buf.push_back(ch);
                }
            }
        }

        if (!cmd_open && input.key_pressed(Key::BracketLeft)) {
            if (camera_script && script_playing) {
                script_speed = adjust_script_speed(script_speed / 1.5f);
            } else {
                move_speed = clampf(move_speed / 1.5f, 0.02f, 50.0f);
            }
        }
        if (!cmd_open && input.key_pressed(Key::BracketRight)) {
            if (camera_script && script_playing) {
                script_speed = adjust_script_speed(script_speed * 1.5f);
            } else {
                move_speed = clampf(move_speed * 1.5f, 0.02f, 50.0f);
            }
        }

        const float speed_mul = input.key_down(Key::Shift) ? 2.0f : 1.0f;
        const float step_dist = move_speed * dt * speed_mul;
        if (!drive_mode && !cmd_open) {
            const float fwd = (input.key_down(Key::W) ? 1.0f : 0.0f) - (input.key_down(Key::S) ? 1.0f : 0.0f);
            const float rgt = (input.key_down(Key::D) ? 1.0f : 0.0f) - (input.key_down(Key::A) ? 1.0f : 0.0f);
            const float up  = (input.key_down(Key::E) ? 1.0f : 0.0f) - (input.key_down(Key::Q) ? 1.0f : 0.0f);
            if (fwd != 0.0f || rgt != 0.0f || up != 0.0f) {
                scene.camera.move_target(fwd * step_dist, rgt * step_dist, up * step_dist);
                cam_changed = true;
            }
        }

        if (!drive_mode && !cmd_open) {
            const float look_px = 220.0f * dt * speed_mul;
            const float o_x = (input.key_down(Key::Right) ? 1.0f : 0.0f) - (input.key_down(Key::Left) ? 1.0f : 0.0f);
            const float o_y = (input.key_down(Key::Down) ? 1.0f : 0.0f) - (input.key_down(Key::Up) ? 1.0f : 0.0f);
            if (o_x != 0.0f || o_y != 0.0f) {
                scene.camera.look(o_x * look_px, o_y * look_px);
                cam_changed = true;
            }

            const float z_dir = (input.key_down(Key::Plus) ? 1.0f : 0.0f) - (input.key_down(Key::Minus) ? 1.0f : 0.0f);
            if (z_dir != 0.0f) {
                scene.camera.zoom(z_dir * 4.0f * dt * speed_mul);
                cam_changed = true;
            }
        }

        if (!cmd_open && input.key_pressed(Key::N)) {
            if (drive_mode) exit_drive();
            async_updater.invalidate();
            custom_scene_path.clear();
            preset_idx = (preset_idx + 1u) % presets.size();
            scene = presets[preset_idx].build();
            sign_cache.reset();
            sign_assigned_for_scene = false;
            pending_budget_rebuild = false;
            failed_hero_ids.clear();
            active_official_view = -1;
            active_official_motion = -1;
            script_speed = 1.0f;
            last_cam_move_time = -1.0;
            cam_changed = true;
        }

        if (!cmd_open && input.key_pressed(Key::M)) {
            settings.mode = (settings.mode == TracerMode::GPU) ? TracerMode::CPU : TracerMode::GPU;
        }

        if (!cmd_open && input.key_pressed(Key::O)) {
            show_nav_overlay = !show_nav_overlay;
        }

        if (!cmd_open && !ctrl_held && input.key_pressed(Key::V)) {
            if (!drive_mode) {
                enter_drive();
            } else {
                exit_drive();
            }
            cam_changed = true;
        }

        if (!cmd_open && drive_mode && input.key_pressed(Key::U)) {
            flip_drive_car();
            cam_changed = true;
        }

        if (drive_mode && !cmd_open) {
            if (input.key_pressed(Key::Tab)) {
                drive_cam_mode = static_cast<VehicleCameraMode>(
                    (static_cast<int>(drive_cam_mode) + 1) % static_cast<int>(VehicleCameraMode::Count));
            }
            const Vec3 prev_target = scene.camera.target;
            const float prev_yaw = scene.camera.yaw;
            const float prev_pitch = scene.camera.pitch;
            const float prev_dist = scene.camera.distance;
            const float prev_fov = scene.camera.fov_deg;
            VehicleInput vi{};
            vi.throttle = (input.key_down(Key::W) || input.key_down(Key::Up)) ? 1.0 : 0.0;
            vi.brake = (input.key_down(Key::S) || input.key_down(Key::Down)) ? 1.0 : 0.0;
            vi.steer = ((input.key_down(Key::D) || input.key_down(Key::Right)) ? 1.0 : 0.0)
                     - ((input.key_down(Key::A) || input.key_down(Key::Left)) ? 1.0 : 0.0);
            vi.handbrake = input.key_down(Key::Space);
            const SceneCollider3D col(&scene, drive_world_scale, nullptr);
            vehicle.step(static_cast<double>(dt), vi, col);
            build_dynamic_vehicle_mesh(vehicle, drive_world_scale,
                                       scene.dyn_tri_geom, scene.dyn_tri_shade,
                                       scene.dyn_bvh_nodes, scene.dyn_materials);
            scene.dyn_dirty = true;
            const VehicleCameraPose cp = vehicle.compute_camera(drive_cam_mode, col, drive_world_scale, static_cast<double>(dt));
            drive_tel = vehicle.telemetry(drive_world_scale, cp, drive_cam_mode);
            scene.camera.target = {static_cast<float>(cp.target_world.x), static_cast<float>(cp.target_world.y), static_cast<float>(cp.target_world.z)};
            const Vec3 eye_w{static_cast<float>(cp.eye_world.x), static_cast<float>(cp.eye_world.y), static_cast<float>(cp.eye_world.z)};
            const Vec3 d = eye_w - scene.camera.target;
            const float dist = std::max(0.05f, length(d));
            scene.camera.distance = dist;
            scene.camera.yaw = std::atan2(d.x, d.z);
            scene.camera.pitch = std::asin(clampf(d.y / dist, -0.98f, 0.98f));
            scene.camera.fov_deg = cp.fov_deg;
            const bool pose_moved =
                length_sq(scene.camera.target - prev_target) > 1e-8f ||
                std::fabs(scene.camera.yaw - prev_yaw) > 1e-4f ||
                std::fabs(scene.camera.pitch - prev_pitch) > 1e-4f ||
                std::fabs(scene.camera.distance - prev_dist) > 1e-4f ||
                std::fabs(scene.camera.fov_deg - prev_fov) > 1e-3f;
            const bool car_moving =
                std::fabs(vehicle.speed_ms()) > 0.02 ||
                length_sq(vehicle.body().angular_velocity) > 1e-6;
            if (pose_moved || car_moving) {
                cam_changed = true;
            }
        }

        if (!cmd_open && input.key_pressed(Key::P) && camera_script) {
            if (!script_playing && !script_loop && script_time >= camera_script->duration() - 1e-4f) {
                script_time = 0.0f;
            }
            script_playing = !script_playing;
        }

        if (cam_changed && script_playing && !touch_restored_script) {
            script_playing = false;
        }

        if (camera_script && script_playing) {
            const float dur = camera_script->duration();
            script_time += dt * script_speed * speed_mul;
            if (dur > 1e-5f) {
                if (script_loop) {
                    script_time = std::fmod(script_time, dur);
                    if (script_time < 0.0f) script_time += dur;
                } else if (script_time >= dur) {
                    script_time = dur;
                    script_playing = false;
                }
            } else {
                script_time = 0.0f;
                script_playing = false;
            }
            camera_script->loop = script_loop;
            camera_script->apply_to(scene, settings.exposure, script_time);
            cam_changed = true;
        }

        if (!cmd_open && input.key_pressed(Key::Space)) {
            inspect_screen_pixel(static_cast<float>(input.fb_width) * 0.5f,
                                 static_cast<float>(input.fb_height) * 0.5f);
        }

        if (!cmd_open && input.key_pressed(Key::C)) {
            export_camera_json();
        }

        if (!cmd_open && input.key_pressed(Key::R)) {
            if (drive_mode) {
                start_or_reset_drive();
                cam_changed = true;
            } else {
                async_updater.invalidate();
                if (!custom_scene_path.empty()) {
                    if (auto reloaded = load_scene_from_file(custom_scene_path)) {
                        scene = std::move(*reloaded);
                    }
                } else {
                    scene = presets[preset_idx].build();
                }
                sign_cache.reset();
                sign_assigned_for_scene = false;
                pending_budget_rebuild = false;
                failed_hero_ids.clear();
                active_official_view = -1;
                active_official_motion = -1;
                script_speed = 1.0f;
                last_cam_move_time = -1.0;
                cam_changed = true;
            }
        }

        if (cam_changed) {
            last_cam_move_time = now;
            reset_all_accum(false);
        }

        const double idle_s = (last_cam_move_time > 0.0) ? (now - last_cam_move_time) : 10.0;
        const bool cam_moving = (last_cam_move_time > 0.0) && (idle_s < 0.16);
        const bool interactive_nav = settings.fast_nav && cam_moving;
        if (was_navigating && !interactive_nav) {
            reset_all_accum(false);
        }
        was_navigating = interactive_nav;

        // Poll completed background multi-LOD ground detail & adaptive blueprint LOD results
        bool applied_gd = false;
        while (auto gd_res = async_updater.poll_ground_detail()) {
            scene.apply_ground_detail(gd_res->req, std::move(gd_res->img));
            rt::log_fmt(rt::LogLevel::Info, "ground",
                        "Applied ground detail T%d %dpx (half=%.2f center=(%.2f,%.2f) mat=%d)",
                        gd_res->req.tier, gd_res->req.resolution,
                        static_cast<double>(gd_res->req.half_win),
                        static_cast<double>(gd_res->req.focus_x),
                        static_cast<double>(gd_res->req.focus_z),
                        scene.detail_mat_index);
            applied_gd = true;
        }
        if (applied_gd) reset_all_accum();
        if (auto lod_res = async_updater.poll_adaptive_lod()) {
            scene.triangles = std::move(lod_res->triangles);
            scene.tri_geom_cache = std::move(lod_res->tri_geom);
            scene.tri_shade_cache = std::move(lod_res->tri_shade);
            scene.bvh_nodes = std::move(lod_res->bvh_nodes);
            scene.instances = std::move(lod_res->instances);
            scene.tlas_root = lod_res->tlas_root;
            scene.sign_cantilever_blas_root = lod_res->sign_cantilever_blas_root;
            scene.sign_pole_blas_root = lod_res->sign_pole_blas_root;
            scene.lod_stats = lod_res->lod_stats;
            scene.lod_center_xz = lod_res->lod_center_xz;
            scene.lod_eye_pos = lod_res->lod_eye_pos;
            scene.lod_fwd_xz = lod_res->lod_fwd_xz;
            if (road_labels.loaded()) {
                (void)update_scene_street_signs(scene, road_labels, sign_cache);
                sign_assigned_for_scene = true;
            } else {
                sign_assigned_for_scene = false;
            }
            scene.dirty = true;
            rt::log_fmt(rt::LogLevel::Info, "lod",
                        "Applied adaptive LOD: tris=%zu inst=%zu/%zu q=%.2f",
                        scene.triangles.size(),
                        scene.lod_stats.inst_active,
                        scene.lod_stats.inst_active + scene.lod_stats.inst_culled,
                        static_cast<double>(scene.lod_stats.quality_scale));
            reset_all_accum();
        }

        // Schedule non-blocking 3-ring nested Ground-Detail clipmap (largest ring first T2->T1->T0;
        // rasterizes multiple stale rings in parallel across idle CPU cores when LOD worker is idle).
        if (auto decoded = scene.ensure_rtg_decoded()) {
            std::vector<GroundDetailRequest> reqs;
            if (drive_mode) {
                reqs = scene.plan_ground_detail_updates(true, 2048);
                if (reqs.empty()) {
                    reqs = scene.plan_ground_detail_updates(false, 2048);
                }
            } else {
                const bool want_draft = (cam_moving || scene.detail_mat_index < 0);
                if (want_draft || idle_s >= 0.18) {
                    reqs = scene.plan_ground_detail_updates(want_draft, 2048);
                }
            }
            if (!reqs.empty()) {
                std::vector<GroundDetailRequest> raster_reqs;
                bool deactivated = false;
                for (const auto& r : reqs) {
                    if (r.tier >= Scene::kDetailRingCount || r.resolution <= 0) {
                        scene.apply_ground_detail(r, ImageRgba8{});
                        rt::log_fmt(rt::LogLevel::Info, "ground", "Deactivated ground detail ring=%d", r.tier);
                        deactivated = true;
                    } else {
                        raster_reqs.push_back(r);
                    }
                }
                if (deactivated) reset_all_accum();
                if (!raster_reqs.empty() && !async_updater.ground_detail_busy()) {
                    async_updater.submit_ground_detail_batch(decoded, std::move(raster_reqs));
                }
            }
        }

        if (auto hres = async_updater.poll_hero_loaded()) {
            if (hres->ok) {
                pending_budget_rebuild = true;
                rt::log_fmt(rt::LogLevel::Info, "hero",
                            "Streamed hero #%u into LRU cache (resident=%zu)",
                            hres->hero_id,
                            scene.hero_cache ? scene.hero_cache->count() : 0u);
            } else {
                failed_hero_ids.push_back(hres->hero_id);
            }
        }

        // Stream nearest uncached hero building .rth on demand on background thread
        if (scene.blueprint && !scene.blueprint->heroes.empty() &&
            scene.hero_cache && !async_updater.hero_load_busy()) {
            const int hi = plan_next_missing_hero(*scene.blueprint, scene.hero_cache.get(),
                                                  scene.camera, failed_hero_ids);
            if (hi >= 0) {
                const auto& h = scene.blueprint->heroes[static_cast<size_t>(hi)];
                const std::string rp = resolve_asset_file("assets/taipei/heroes/" + h.slug + ".rth");
                if (!rp.empty()) {
                    async_updater.submit_hero_load(h.hero_id, rp, scene.hero_cache);
                } else {
                    failed_hero_ids.push_back(h.hero_id);
                }
            }
        }

        // Schedule debounced non-blocking adaptive blueprint LOD rebuild (stays active while driving or long free-flight)
        if (scene.blueprint && !async_updater.adaptive_lod_busy()) {
            const Vec3 eye = scene.camera.position();
            const float moved_xz = std::hypot(eye.x - scene.lod_eye_pos.x, eye.z - scene.lod_eye_pos.z);
            const float moved_y = std::fabs(eye.y - scene.lod_eye_pos.y);
            const bool settled = (idle_s >= 0.08);
            const bool long_flight = (cam_moving && (moved_xz >= 6.0f || moved_y >= 1.5f));
            if (settled || drive_mode || long_flight) {
                const Vec3 cam_fwd = scene.camera.forward();
                const float fl = std::hypot(cam_fwd.x, cam_fwd.z);
                const Vec2 fwd_xz = (fl > 1e-4f) ? Vec2{cam_fwd.x / fl, cam_fwd.z / fl} : scene.lod_fwd_xz;
                const float fwd_dot = fwd_xz.x * scene.lod_fwd_xz.x + fwd_xz.y * scene.lod_fwd_xz.y;
                const float xz_thresh = (drive_mode && cam_moving) ? 1.2f : ((eye.y < 1.5f) ? 0.6f : 2.0f);
                const float dot_thresh = (drive_mode && cam_moving) ? 0.65f : 0.75f;
                if (pending_budget_rebuild || long_flight || moved_xz >= xz_thresh || moved_y >= 0.45f || fwd_dot < dot_thresh) {
                    async_updater.submit_adaptive_lod(AdaptiveLodRequest{
                        .blueprint = scene.blueprint,
                        .hero_cache = scene.hero_cache,
                        .camera = scene.camera,
                        .tri_budget = scene.tri_budget,
                        .ground_mat_index = scene.ground_mat_index,
                        .rtg_decoded = scene.ground_rtg_decoded,
                        .rtg_bytes = scene.ground_rtg_decoded ? std::vector<uint8_t>{} : scene.ground_rtg_bytes,
                    });
                    pending_budget_rebuild = false;
                }
            }
        }

        if (settings.mode != prev_mode) {
            reset_all_accum();
            if (settings.mode == TracerMode::GPU) {
                ray_budget.reset(gpu_tracer.width(), gpu_tracer.height());
            } else {
                ray_budget.reset(cpu_tracer.width(), cpu_tracer.height(), 8192);
            }
            prev_mode = settings.mode;
        }

        if (settings.vsync != prev_vsync) {
            platform_set_vsync(*win, settings.vsync);
            prev_vsync = settings.vsync;
        }

        ray_budget.target_fps = settings.target_fps;
        const auto gpu_ms_opt = (settings.mode == TracerMode::GPU)
                                    ? gfx_gpu_timer_last_ms(*gfx)
                                    : std::optional<float>{};
        const bool has_gpu_ms = gpu_ms_opt.has_value();
        const float gpu_ms_val = gpu_ms_opt.value_or(0.0f);
        const int active_rays = ray_budget.update(has_gpu_ms ? gpu_ms_val : raw_dt_ms);
        const bool clear_sparse = cam_changed || sparse_reset;
        if (settings.mode == TracerMode::GPU) {
            gfx_gpu_timer_begin(*gfx);
            if (settings.adaptive_sparse) {
                const int sparse_bounces = interactive_nav ? std::min(settings.max_bounces, 3) : settings.max_bounces;
                gpu_tracer.render_frame_sparse(scene, {.max_bounces = sparse_bounces, .ray_count = active_rays, .clear_accum = clear_sparse, .allow_reproject = settings.sparse_reproject});
                gpu_tracer.present_sparse(*gfx, input.fb_width, input.fb_height, settings.exposure);
            } else {
                gpu_tracer.render_frame(scene, {.max_bounces = settings.max_bounces, .interactive_nav = interactive_nav, .auto_update_detail = false});
                gfx_blit_tonemapped(*gfx, gpu_tracer.texture(), input.fb_width, input.fb_height, settings.exposure);
            }
        } else {
            const int cpu_bounces = interactive_nav ? std::min(settings.max_bounces, 2) : settings.max_bounces;
            if (settings.adaptive_sparse) {
                const int cpu_max = cpu_tracer.width() * cpu_tracer.height();
                cpu_tracer.trace_sparse_frame(scene, cpu_bounces, std::min(active_rays, cpu_max), clear_sparse);
            } else {
                cpu_tracer.trace_step(scene, cpu_bounces, interactive_nav ? 48 : 24);
            }
            gfx_upload_texture_rgba32f(cpu_tex, cpu_tracer.width(), cpu_tracer.height(), cpu_tracer.pixels());
            gfx_blit_tonemapped(*gfx, cpu_tex, input.fb_width, input.fb_height, settings.exposure);
        }
        sparse_reset = false;

        // Build immediate-mode UI panel
        ui_begin(ui, input);
        std::array<char, 64> panel_title{};
        std::snprintf(panel_title.data(), panel_title.size(),
                      "Ray Tracer v%.*s",
                      static_cast<int>(kVersionString.size()), kVersionString.data());
        const bool show_export_msg = !last_export_msg.empty() && (now - last_export_time) < 4.0;
        const bool has_official_catalog = !official_views.empty() || !official_motions.empty();
        const float panel_h = (camera_script.has_value() ? 1038.0f : 894.0f)
                            + (has_official_catalog ? 30.0f : 0.0f)
                            + (show_export_msg ? 20.0f : 0.0f)
                            + (drive_mode ? 28.0f : 0.0f);
        ui_begin_panel(ui, panel_title.data(), 16.0f, 16.0f, 320.0f, panel_h);

        if (has_gpu_ms) {
            ui_labelf(ui, "FPS: %.1f (GPU %.2f ms)",
                      static_cast<double>(display_fps), static_cast<double>(gpu_ms_val));
        } else {
            ui_labelf(ui, "FPS: %.1f (%.2f ms)",
                      static_cast<double>(display_fps), static_cast<double>(display_ms));
        }
        if (settings.adaptive_sparse) {
            const int act_w = settings.mode == TracerMode::GPU ? gpu_tracer.width() : cpu_tracer.width();
            const int act_h = settings.mode == TracerMode::GPU ? gpu_tracer.height() : cpu_tracer.height();
            const double total_px = static_cast<double>(std::max(1, act_w * act_h));
            const int shown_rays = settings.mode == TracerMode::GPU ? gpu_tracer.last_rays_dispatched() : active_rays;
            const uint64_t accum_r = settings.mode == TracerMode::GPU
                                         ? gpu_tracer.total_rays_accumulated()
                                         : cpu_tracer.total_rays_accumulated();
            const bool is_direct = (settings.mode == TracerMode::GPU && gpu_tracer.last_bypassed_pyramid());
            ui_labelf(ui, "Rays/f: %d (%.1f%%)", shown_rays, 100.0 * static_cast<double>(shown_rays) / total_px);
            ui_labelf(ui, "Accum: %.1fk rays%s", static_cast<double>(accum_r) * 0.001, is_direct ? " (Direct)" : "");
        }
        ui_labelf(ui, "Res: %dx%d",
                  settings.mode == TracerMode::GPU ? gpu_tracer.width() : cpu_tracer.width(),
                  settings.mode == TracerMode::GPU ? gpu_tracer.height() : cpu_tracer.height());
        ui_labelf(ui, "SPP: %d  (%s)",
                  settings.mode == TracerMode::GPU ? gpu_tracer.frame_index() : cpu_tracer.frame_index(),
                  settings.mode == TracerMode::GPU ? "GPU Compute" : "CPU Debug");
        if (!custom_scene_path.empty()) {
            ui_label(ui, "Scene: Custom File", 0.72f, 0.90f, 0.78f);
        } else {
            ui_labelf(ui, "Scene: %.*s",
                      static_cast<int>(presets[preset_idx].name.size()), presets[preset_idx].name.data());
        }
        ui_labelf(ui, "Geo: %zu sph | %zu tri", scene.spheres.size(), scene.triangles.size());
        if (scene.blueprint) {
            if (ui_slider_int(ui, "Tri Budget", scene.tri_budget, 200000, 2300000)) {
                pending_budget_rebuild = true;
            }
            ui_labelf(ui, "LOD q=%.2f inst=%zu/%zu",
                      static_cast<double>(scene.lod_stats.quality_scale),
                      scene.lod_stats.inst_active,
                      scene.lod_stats.inst_active + scene.lod_stats.inst_culled);
        }
        if (scene.ground_mat_index >= 0) {
            const bool busy = async_updater.ground_detail_busy() || async_updater.adaptive_lod_busy();
            if (scene.detail_mat_index >= 0 && scene.detail_lod_tier >= 0 && scene.detail_lod_tier < Scene::kDetailRingCount) {
                if (scene.detail_lod_tier < Scene::kDetailRingCount - 1) {
                    ui_labelf(ui, "Gnd: T%d..%d %dpx%s", scene.detail_lod_tier, Scene::kDetailRingCount - 1,
                              scene.detail_res_current, busy ? " (Async)" : "");
                } else {
                    ui_labelf(ui, "Gnd: T%d %dpx%s", scene.detail_lod_tier,
                              scene.detail_res_current, busy ? " (Async)" : "");
                }
            } else {
                ui_labelf(ui, "Gnd: Global%s", busy ? " (Async)" : "");
            }
        }

        ui_spacer(ui, 6.0f);
        if (ui_button(ui, "Next Scene")) {
            if (drive_mode) exit_drive();
            async_updater.invalidate();
            custom_scene_path.clear();
            preset_idx = (preset_idx + 1u) % presets.size();
            scene = presets[preset_idx].build();
            sign_cache.reset();
            sign_assigned_for_scene = false;
            pending_budget_rebuild = false;
            failed_hero_ids.clear();
            active_official_view = -1;
            active_official_motion = -1;
            script_speed = 1.0f;
            last_cam_move_time = -1.0;
            reset_all_accum();
        }
        if (has_official_catalog && ui_button(ui, show_official_panel ? "Hide Angles & Motions" : "Official Angles & Motions")) {
            show_official_panel = !show_official_panel;
        }
        if (ui_button(ui, settings.mode == TracerMode::GPU ? "Switch to CPU Debug" : "Switch to GPU Compute")) {
            settings.mode = (settings.mode == TracerMode::GPU) ? TracerMode::CPU : TracerMode::GPU;
        }
        if (ui_button(ui, kDragLabels[static_cast<size_t>(drag_mode)])) {
            drag_mode = static_cast<DragMode>((static_cast<size_t>(drag_mode) + 1u) % kDragLabels.size());
        }

        ui_spacer(ui, 4.0f);
        if (ui_slider_int(ui, "Max Bounces", settings.max_bounces, 1, 12)) {
            reset_all_accum();
        }
        ui_slider_float(ui, "Exposure", settings.exposure, 0.2f, 3.0f);
        if (ui_slider_float(ui, "FOV", scene.camera.fov_deg, 20.0f, 90.0f)) {
            reset_all_accum();
        }
        if (ui_slider_float(ui, "Metal Rough", scene.metal_roughness, 0.0f, 0.8f)) {
            scene.sync_material_params();
            reset_all_accum();
        }
        if (ui_slider_float(ui, "Sky Intensity", scene.sky_intensity, 0.0f, 2.5f)) {
            reset_all_accum();
        }
        ui_slider_float(ui, "Move Speed", move_speed, 0.05f, 25.0f);

        ui_checkbox(ui, "VSync", settings.vsync);
        ui_checkbox(ui, "Fast Nav (0.5x)", settings.fast_nav);
        if (ui_checkbox(ui, "Adaptive Sparse (60fps)", settings.adaptive_sparse)) {
            reset_all_accum();
        }
        ui_checkbox(ui, "Temporal Reproject", settings.sparse_reproject);
        ui_checkbox(ui, "Nav Overlay (O)", show_nav_overlay);
        ui_slider_float(ui, "Target FPS", settings.target_fps, 24.0f, 144.0f);

        if (camera_script.has_value()) {
            ui_spacer(ui, 6.0f);
            const std::string_view sname = camera_script->name.empty() ? std::string_view("Camera Script")
                                                                       : std::string_view(camera_script->name);
            ui_labelf(ui, "Script: %.*s (%.2fx)", static_cast<int>(sname.size()), sname.data(),
                      static_cast<double>(script_speed));
            if (ui_button(ui, script_playing ? "Pause Script (P)" : "Play Script (P)")) {
                if (!script_playing && !script_loop && script_time >= camera_script->duration() - 1e-4f) {
                    script_time = 0.0f;
                }
                script_playing = !script_playing;
            }
            if (ui_button(ui, "Restart Script")) {
                script_time = 0.0f;
                camera_script->apply_to(scene, settings.exposure, 0.0f);
                last_cam_move_time = now;
                reset_all_accum();
            }
            ui_checkbox(ui, "Loop Script", script_loop);
            ui_slider_float(ui, "Motion Speed ([/])", script_speed, 0.10f, 8.0f);
            const float dur = std::max(0.01f, camera_script->duration());
            if (ui_slider_float(ui, "Script Time", script_time, 0.0f, dur)) {
                camera_script->loop = script_loop;
                camera_script->apply_to(scene, settings.exposure, script_time);
                last_cam_move_time = now;
                reset_all_accum();
            }
        }

        ui_spacer(ui, 4.0f);
        if (ui_button(ui, "Reset Camera (R)")) {
            async_updater.invalidate();
            if (!custom_scene_path.empty()) {
                if (auto reloaded = load_scene_from_file(custom_scene_path)) {
                    scene = std::move(*reloaded);
                }
            } else {
                scene = presets[preset_idx].build();
            }
            sign_cache.reset();
            sign_assigned_for_scene = false;
            pending_budget_rebuild = false;
            failed_hero_ids.clear();
            active_official_view = -1;
            active_official_motion = -1;
            script_speed = 1.0f;
            last_cam_move_time = -1.0;
            reset_all_accum();
        }
        if (ui_button(ui, "Cmd / Jump (G)")) {
            cmd_open = !cmd_open;
            if (cmd_open) { cmd_buf.clear(); cmd_hist_idx = -1; }
        }
        if (cmd_open && ui_button(ui, "Paste Cmd (Ctrl+V)")) {
            append_clipboard_to_cmd();
        }
        if (ui_button(ui, "Export Cam JSON (C)")) {
            export_camera_json();
        }
        if (ui_button(ui, drive_mode ? "Exit Drive Mode (V)" : "Drive Car (V)")) {
            if (!drive_mode) {
                enter_drive();
            } else {
                exit_drive();
            }
            reset_all_accum();
        }
        if (drive_mode && ui_button(ui, "Flip Car (U)")) {
            flip_drive_car();
            reset_all_accum();
        }
        if (show_export_msg) {
            ui_label(ui, last_export_msg.c_str(), 0.55f, 0.92f, 0.72f);
        }
        if (ui_button(ui, "Reset Accumulation")) {
            reset_all_accum();
        }

        ui_spacer(ui, 8.0f);
        ui_label(ui, "Inspect (Shift+LMB / Space):", 0.65f, 0.82f, 1.0f);
        if (inspect.has_value()) {
            if (inspect->hit) {
                ui_labelf(ui, "px=(%d,%d) %s=%d",
                          inspect->px, inspect->py,
                          inspect->is_triangle ? "mat" : "sph", inspect->sphere_idx);
                ui_labelf(ui, "dist=%.2f rgb=%.2f,%.2f,%.2f",
                          static_cast<double>(inspect->dist),
                          static_cast<double>(inspect->color.x),
                          static_cast<double>(inspect->color.y),
                          static_cast<double>(inspect->color.z));
                ui_labelf(ui, "n=(%.2f,%.2f,%.2f)",
                          static_cast<double>(inspect->normal.x),
                          static_cast<double>(inspect->normal.y),
                          static_cast<double>(inspect->normal.z));
            } else {
                ui_labelf(ui, "px=(%d,%d) HIT: Sky", inspect->px, inspect->py);
                ui_labelf(ui, "rgb=%.2f,%.2f,%.2f",
                          static_cast<double>(inspect->color.x),
                          static_cast<double>(inspect->color.y),
                          static_cast<double>(inspect->color.z));
            }
        } else {
            ui_label(ui, "(none yet)", 0.60f, 0.64f, 0.72f);
        }

        ui_end_panel(ui);
        if (show_official_panel && has_official_catalog) {
            constexpr size_t kViewsPerPage = 6u;
            const size_t total_views = official_views.size();
            const size_t total_pages = (total_views + kViewsPerPage - 1u) / kViewsPerPage;
            if (total_pages > 0u && official_view_page >= total_pages) {
                official_view_page = total_pages - 1u;
            }
            const size_t page_start = official_view_page * kViewsPerPage;
            const size_t page_end = std::min(total_views, page_start + kViewsPerPage);
            const size_t shown_views = (page_end > page_start) ? (page_end - page_start) : 0u;
            const float cat_w = 336.0f;
            const float cat_h = 46.0f
                              + (total_views > 0u ? (54.0f + static_cast<float>(shown_views) * 30.0f) : 0.0f)
                              + (!official_motions.empty() ? (28.0f + static_cast<float>(official_motions.size()) * 30.0f) : 0.0f)
                              + 34.0f;
            const float cat_x = std::max(348.0f, static_cast<float>(input.fb_width) - cat_w - 16.0f);
            const float cat_y = show_nav_overlay ? 176.0f : 16.0f;
            ui_begin_panel(ui, "Official Angles & Motions", cat_x, cat_y, cat_w, cat_h);

            const auto fit_btn_label = [](std::string_view prefix, std::string_view s, std::string_view fallback_id) -> std::string {
                auto append_clean = [](std::string& dst, std::string_view src) {
                    for (size_t i = 0u; i < src.size(); ) {
                        const unsigned char c = static_cast<unsigned char>(src[i]);
                        if (c < 0x80u) {
                            dst.push_back((c >= 32u && c < 127u) ? static_cast<char>(c) : ' ');
                            ++i;
                        } else if (c == 0xE2u && i + 2u < src.size() &&
                                   static_cast<unsigned char>(src[i + 1u]) == 0x80u &&
                                   (static_cast<unsigned char>(src[i + 2u]) == 0x93u ||
                                    static_cast<unsigned char>(src[i + 2u]) == 0x94u)) {
                            dst.push_back('-');
                            i += 3u;
                        } else {
                            size_t step = 1u;
                            if ((c & 0xE0u) == 0xC0u) step = 2u;
                            else if ((c & 0xF0u) == 0xE0u) step = 3u;
                            else if ((c & 0xF8u) == 0xF0u) step = 4u;
                            i += std::min(step, src.size() - i);
                        }
                    }
                };
                std::string body;
                body.reserve(s.size());
                append_clean(body, s);
                const bool has_visible = std::any_of(body.begin(), body.end(), [](char ch) { return ch != ' '; });
                if (!has_visible) {
                    body.clear();
                    append_clean(body, fallback_id);
                }
                std::string out(prefix);
                out += body;
                constexpr size_t kMaxChars = 25u;
                if (out.size() > kMaxChars) {
                    out.resize(kMaxChars - 2u);
                    out += "..";
                }
                return out;
            };

            if (total_views > 0u) {
                ui_labelf(ui, "Angles %zu-%zu / %zu", page_start + 1u, page_end, total_views);
                const UiButtonPairResult nav = ui_button_pair(ui, "< Prev", "Next >");
                if (nav.left && total_pages > 1u) {
                    official_view_page = (official_view_page + total_pages - 1u) % total_pages;
                }
                if (nav.right && total_pages > 1u) {
                    official_view_page = (official_view_page + 1u) % total_pages;
                }
                for (size_t vi = page_start; vi < page_end; ++vi) {
                    char pfx[16];
                    std::snprintf(pfx, sizeof(pfx), "%s%zu. ",
                                  (active_official_view == static_cast<int>(vi)) ? "*" : "",
                                  vi + 1u);
                    const std::string lbl = fit_btn_label(pfx, official_views[vi].title, official_views[vi].id);
                    if (ui_button(ui, lbl)) {
                        jump_to_official_view(vi);
                    }
                }
            }
            if (!official_motions.empty()) {
                ui_spacer(ui, 6.0f);
                ui_labelf(ui, "Official Motions (%zu)", official_motions.size());
                for (size_t mi = 0u; mi < official_motions.size(); ++mi) {
                    char pfx[16];
                    std::snprintf(pfx, sizeof(pfx), "%s%zu. ",
                                  (active_official_motion == static_cast<int>(mi) && script_playing) ? ">" : "",
                                  mi + 1u);
                    const std::string lbl = fit_btn_label(pfx, official_motions[mi].title, official_motions[mi].id);
                    if (ui_button(ui, lbl)) {
                        play_official_motion(mi);
                    }
                }
            }
            ui_spacer(ui, 4.0f);
            if (ui_button(ui, "Hide Panel")) {
                show_official_panel = false;
            }
            ui_end_panel(ui);
        }
        if (drive_mode) {
            const float hw = 380.0f;
            const float hh = 96.0f;
            const float hx = (static_cast<float>(input.fb_width) - hw) * 0.5f;
            const float hy = static_cast<float>(input.fb_height) - hh - 16.0f;
            ui_draw_rect(ui, hx, hy, hw, hh, 0.06f, 0.09f, 0.14f, 0.86f);
            ui_draw_rect(ui, hx, hy, hw, 2.0f, 0.45f, 0.72f, 1.0f, 0.90f);

            char spd_buf[32];
            std::snprintf(spd_buf, sizeof(spd_buf), "%3d km/h", static_cast<int>(std::round(std::fabs(drive_tel.speed_kmh))));
            ui_draw_text(ui, spd_buf, hx + 16.0f, hy + 14.0f, 2.4f, 0.95f, 0.97f, 1.0f);

            const char* g_str = (drive_tel.gear == -1) ? "R" : (drive_tel.gear == 0 ? "N" : nullptr);
            char gear_buf[8];
            if (g_str) std::snprintf(gear_buf, sizeof(gear_buf), "%s", g_str);
            else std::snprintf(gear_buf, sizeof(gear_buf), "%d", drive_tel.gear);
            ui_draw_rect(ui, hx + 178.0f, hy + 12.0f, 34.0f, 30.0f, 0.16f, 0.25f, 0.38f, 0.95f);
            ui_draw_text(ui, gear_buf, hx + 188.0f, hy + 17.0f, 2.1f, 0.55f, 0.82f, 1.0f);

            const float rpm_frac = clampf(static_cast<float>((drive_tel.rpm - 800.0) / 6400.0), 0.0f, 1.0f);
            ui_draw_rect(ui, hx + 16.0f, hy + 48.0f, 196.0f, 10.0f, 0.16f, 0.20f, 0.28f, 0.95f);
            const float rr = (rpm_frac > 0.82f) ? 0.98f : (rpm_frac > 0.62f ? 0.98f : 0.36f);
            const float rg = (rpm_frac > 0.82f) ? 0.25f : (rpm_frac > 0.62f ? 0.78f : 0.88f);
            const float rb = (rpm_frac > 0.82f) ? 0.25f : (rpm_frac > 0.62f ? 0.20f : 0.62f);
            ui_draw_rect(ui, hx + 16.0f, hy + 48.0f, 196.0f * rpm_frac, 10.0f, rr, rg, rb, 0.98f);

            // Throttle / Brake / Handbrake bars
            ui_draw_rect(ui, hx + 226.0f, hy + 14.0f, 10.0f, 44.0f, 0.16f, 0.20f, 0.28f, 0.9f);
            ui_draw_rect(ui, hx + 226.0f, hy + 58.0f - 44.0f * static_cast<float>(drive_tel.throttle),
                         10.0f, 44.0f * static_cast<float>(drive_tel.throttle), 0.25f, 0.90f, 0.55f, 0.98f);
            ui_draw_rect(ui, hx + 242.0f, hy + 14.0f, 10.0f, 44.0f, 0.16f, 0.20f, 0.28f, 0.9f);
            ui_draw_rect(ui, hx + 242.0f, hy + 58.0f - 44.0f * static_cast<float>(drive_tel.brake),
                         10.0f, 44.0f * static_cast<float>(drive_tel.brake), 0.96f, 0.28f, 0.28f, 0.98f);

            // 4-wheel suspension compression + slip mini-diagram
            const std::array<std::pair<float, float>, 4> wpos = {{{hx + 270.0f, hy + 16.0f}, {hx + 294.0f, hy + 16.0f},
                                                                  {hx + 270.0f, hy + 40.0f}, {hx + 294.0f, hy + 40.0f}}};
            for (size_t wi = 0u; wi < 4u; ++wi) {
                const float comp = clampf(static_cast<float>(drive_tel.wheel_comp[wi]), 0.0f, 1.0f);
                const float slip = clampf(static_cast<float>(drive_tel.wheel_slip[wi]), 0.0f, 1.0f);
                ui_draw_rect(ui, wpos[wi].first, wpos[wi].second, 14.0f, 18.0f, 0.14f, 0.18f, 0.26f, 0.95f);
                ui_draw_rect(ui, wpos[wi].first, wpos[wi].second + 18.0f * (1.0f - comp), 14.0f, 18.0f * comp,
                             0.35f + 0.62f * slip, 0.85f - 0.58f * slip, 0.55f - 0.35f * slip, 0.95f);
            }
            char g_buf[40];
            std::snprintf(g_buf, sizeof(g_buf), "G %.1f/%.1f", drive_tel.g_lat, drive_tel.g_lon);
            ui_draw_text(ui, g_buf, hx + 318.0f, hy + 16.0f, 1.15f, 0.82f, 0.88f, 0.96f);
            const char* cm_names[4] = {"CHASE", "HOOD", "FPV", "ORBIT"};
            ui_draw_text(ui, cm_names[clampi(drive_tel.cam_mode, 0, 3)], hx + 318.0f, hy + 38.0f, 1.2f, 0.55f, 0.82f, 1.0f);
            ui_draw_text(ui, "WASD/Arrows Drive  Space Drift  Tab Cam  U Flip  R Reset  V Exit",
                         hx + 16.0f, hy + 72.0f, 1.08f, 0.72f, 0.80f, 0.90f);
        }
        {
            const bool is_taipei = (custom_scene_path.empty() && presets[preset_idx].id == "taipei_city") ||
                                   (scene.ground_mat_index >= 0);
            if (is_taipei && !road_labels_tried) {
                road_labels_tried = true;
                (void)road_labels.load_default_taipei(false);
            }
            if (is_taipei && !place_index_tried) {
                place_index_tried = true;
                (void)place_index.load_default_taipei();
            }
            if (is_taipei && road_labels.loaded() && !sign_assigned_for_scene) {
                if (update_scene_street_signs(scene, road_labels, sign_cache)) {
                    scene.dirty = true;
                }
                sign_assigned_for_scene = true;
            }
            uint32_t hovered_nid = UINT32_MAX;
            uint32_t hovered_place_id = UINT32_MAX;
            if (is_taipei && (road_labels.loaded() || place_index.loaded())) {
                if (show_nav_overlay && !ui_wants_mouse(ui)) {
                    const float vp_w = static_cast<float>(input.fb_width);
                    const float vp_h = static_cast<float>(input.fb_height);
                    const float u = ui.mouse_x / std::max(1.0f, vp_w);
                    const float v = ui.mouse_y / std::max(1.0f, vp_h);
                    const float aspect = vp_w / std::max(1.0f, vp_h);
                    const float half_h = std::tan(deg_to_rad(scene.camera.fov_deg * 0.5f));
                    const float half_w = half_h * aspect;
                    const Vec3 ro = scene.camera.position();
                    const Vec3 rd = normalize(scene.camera.forward() +
                                              scene.camera.right() * ((u * 2.0f - 1.0f) * half_w) +
                                              scene.camera.up() * ((1.0f - v * 2.0f) * half_h));
                    const SceneRayHit rh = scene.raycast_primary(ro, rd);
                    BuildingObb obb{};
                    const bool has_obb = (rh.hit && rh.is_tri && rh.obj_id > 0u) &&
                                         get_blueprint_building_obb(&scene, rh.obj_id, obb);
                    const bool is_ground = rh.hit && rh.is_tri &&
                                           (scene.ground_mat_index < 0 || rh.mat_idx == scene.ground_mat_index);
                    const HoverPickResult hp = resolve_hover_pick(
                        HoverPickInput{
                            .hit = rh.hit && rh.is_tri,
                            .is_ground = is_ground,
                            .is_inst = rh.is_inst,
                            .obj_id = rh.obj_id,
                            .hit_x = rh.pos.x,
                            .hit_z = rh.pos.z,
                            .hit_t = rh.t,
                            .opt_obb = has_obb ? &obb : nullptr,
                        },
                        &road_labels, &place_index);
                    hovered_nid = hp.road_nid;
                    hovered_place_id = hp.place_id;
                    scene.hover_bld_enabled = hp.bld_enabled;
                    scene.hover_bld_obj_id = hp.bld_obj_id;
                    if (hp.bld_enabled) {
                        scene.hover_bld_box = {hp.obb[0], hp.obb[1], hp.obb[2], hp.obb[3]};
                        scene.hover_bld_rot = {hp.obb[4], hp.obb[5], hp.pad, 0.0f};
                        scene.hover_bld_y = {hp.obb[6], hp.obb[7], 0.0f, 0.0f};
                    }
                } else {
                    scene.hover_bld_enabled = false;
                    scene.hover_bld_obj_id = 0u;
                }
                if (road_labels.loaded()) {
                    (void)update_road_texture_overlay(scene, road_labels, show_nav_overlay, hovered_nid);
                }
            } else {
                scene.hover_bld_enabled = false;
                scene.hover_bld_obj_id = 0u;
            }
            if (show_nav_overlay) {
                const std::string_view disp_name = custom_scene_path.empty()
                                                       ? presets[preset_idx].name
                                                       : std::string_view("Custom Scene");
                draw_nav_overlay(ui, NavOverlayDesc{
                    .scene = &scene,
                    .scene_name = disp_name,
                    .is_taipei = is_taipei,
                    .roads = is_taipei ? &road_labels : nullptr,
                    .places = is_taipei ? &place_index : nullptr,
                    .fb_width = input.fb_width,
                    .fb_height = input.fb_height,
                    .left_panel_right_x = 344.0f,
                    .hovered_nid = hovered_nid,
                    .hovered_place_id = hovered_place_id,
                });
            }
        }
        if (cmd_open || (!cmd_status.empty() && now < cmd_status_until)) {
            const float right_limit = (show_official_panel && has_official_catalog)
                                          ? (static_cast<float>(input.fb_width) - 364.0f)
                                          : (static_cast<float>(input.fb_width) - 24.0f);
            const float avail_w = std::max(280.0f, right_limit - 352.0f);
            const float bw = std::min(760.0f, avail_w);
            const float bx = 352.0f + std::max(0.0f, (avail_w - bw) * 0.5f);
            const float by = 18.0f;
            if (cmd_open) {
                ui_draw_rect(ui, bx, by, bw, 58.0f, 0.04f, 0.06f, 0.11f, 0.92f);
                ui_draw_rect(ui, bx, by, bw, 2.0f, 0.22f, 0.74f, 0.97f, 0.90f);
                const bool blink = (static_cast<int>(now * 2.0) & 1) == 0;
                const std::string line = std::string("> ") + cmd_buf + (blink ? "_" : "");
                const size_t max_chars = static_cast<size_t>(std::max(20.0f, (bw - 24.0f) / (8.0f * 1.45f)));
                const std::string_view shown = (line.size() > max_chars) ? std::string_view(line).substr(line.size() - max_chars) : std::string_view(line);
                ui_draw_text(ui, shown, bx + 12.0f, by + 11.0f, 1.45f, 0.94f, 0.97f, 1.0f);
                ui_draw_text(ui, "Ctrl+V | view <id> | motion <id> | --cam | tp | gps | help",
                             bx + 12.0f, by + 35.0f, 1.10f, 0.62f, 0.72f, 0.84f);
            }
            if (!cmd_status.empty() && now < cmd_status_until) {
                const float ty = cmd_open ? (by + 64.0f) : by;
                ui_draw_rect(ui, bx, ty, bw, 28.0f, 0.05f, 0.10f, 0.15f, 0.88f);
                ui_draw_text(ui, cmd_status, bx + 12.0f, ty + 7.0f, 1.25f, 0.55f, 0.92f, 0.72f);
            }
        }
        ui_end(ui, *gfx, input.fb_width, input.fb_height);
        if (settings.mode == TracerMode::GPU) {
            gfx_gpu_timer_end(*gfx);
        }

        platform_swap_buffers(*win);
    }

    // All OS & OpenGL resources release automatically via RAII.
    return 0;
}
