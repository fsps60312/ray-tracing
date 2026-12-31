#include "gfx/gfx.h"
#include "platform/platform.h"
#include "scene/scene.h"
#include "tracer/tracer.h"
#include "ui/ui.h"
#include "version.h"

#include <array>
#include <cstdio>
#include <optional>
#include <string_view>

int main() {
    using namespace rt;

    constexpr int kInitWidth = 1280;
    constexpr int kInitHeight = 720;

    std::array<char, 96> win_title{};
    std::snprintf(win_title.data(), win_title.size(),
                  "DIY Ray Tracer v%.*s (C++23 / GL 4.3 + CPU Debug)",
                  static_cast<int>(kVersionString.size()), kVersionString.data());
    WindowPtr win = platform_create_window(win_title.data(), kInitWidth, kInitHeight);
    if (!win) {
        return 1;
    }

    GfxPtr gfx = gfx_init();
    if (!gfx) {
        platform_show_error("Graphics Init Error",
                            "OpenGL 4.3 initialization failed. Verify your GPU driver supports GL 4.3.");
        return 1;
    }

    UiContext ui;
    ui_init(ui, *gfx);

    const auto presets = get_scene_presets();
    size_t preset_idx = 0;
    Scene scene = presets[preset_idx].build();
    TraceSettings settings{};

    GpuTracer gpu_tracer;
    if (!gpu_tracer.init(kInitWidth, kInitHeight)) {
        platform_show_error("Shader Error", "Failed to initialize GPU compute ray tracer.");
        return 1;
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

    const auto reset_all_accum = [&]() noexcept {
        gpu_tracer.reset_accumulation();
        cpu_tracer.reset_accumulation();
    };

    while (platform_poll_events(*win, input)) {
        const double now = platform_get_time();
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

        if (input.key_pressed(Key::Escape)) {
            break;
        }

        if (input.resized && input.fb_width > 0 && input.fb_height > 0) {
            gpu_tracer.resize(input.fb_width, input.fb_height);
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
        if (!ui_wants_mouse(ui)) {
            // Shift + Left-Click inspects that pixel with the CPU debug path tracer
            if (input.key_down(Key::Shift) && input.mouse_pressed(MouseButton::Left)) {
                const int gl_x = static_cast<int>(input.mouse_x * static_cast<float>(cpu_tracer.width()) /
                                                  static_cast<float>(input.fb_width));
                const int gl_y = static_cast<int>((static_cast<float>(input.fb_height) - 1.0f - input.mouse_y) *
                                                  static_cast<float>(cpu_tracer.height()) /
                                                  static_cast<float>(input.fb_height));
                inspect = cpu_tracer.inspect_pixel(scene, gl_x, gl_y, settings.max_bounces, true);
            } else {
                const bool orbiting = input.mouse_down(MouseButton::Left) ||
                                      (input.mouse_down(MouseButton::Right) && !input.key_down(Key::Shift));
                const bool panning = input.mouse_down(MouseButton::Middle) ||
                                     (input.mouse_down(MouseButton::Right) && input.key_down(Key::Shift));
                if (orbiting && (input.mouse_dx != 0.0f || input.mouse_dy != 0.0f)) {
                    scene.camera.orbit(input.mouse_dx, input.mouse_dy);
                    cam_changed = true;
                } else if (panning && (input.mouse_dx != 0.0f || input.mouse_dy != 0.0f)) {
                    scene.camera.pan(input.mouse_dx, input.mouse_dy);
                    cam_changed = true;
                }
            }

            if (input.scroll_y != 0.0f) {
                scene.camera.zoom(input.scroll_y);
                cam_changed = true;
            }
        }

        const float move_speed = 3.5f * dt * (input.key_down(Key::Shift) ? 2.0f : 1.0f);
        const float fwd = (input.key_down(Key::W) ? 1.0f : 0.0f) - (input.key_down(Key::S) ? 1.0f : 0.0f);
        const float rgt = (input.key_down(Key::D) ? 1.0f : 0.0f) - (input.key_down(Key::A) ? 1.0f : 0.0f);
        const float up  = (input.key_down(Key::E) ? 1.0f : 0.0f) - (input.key_down(Key::Q) ? 1.0f : 0.0f);
        if (fwd != 0.0f || rgt != 0.0f || up != 0.0f) {
            scene.camera.move_target(fwd * move_speed, rgt * move_speed, up * move_speed);
            cam_changed = true;
        }

        if (input.key_pressed(Key::R)) {
            scene = presets[preset_idx].build();
            cam_changed = true;
        }

        if (cam_changed) {
            reset_all_accum();
        }

        if (settings.mode != prev_mode) {
            reset_all_accum();
            prev_mode = settings.mode;
        }

        if (settings.vsync != prev_vsync) {
            platform_set_vsync(*win, settings.vsync);
            prev_vsync = settings.vsync;
        }

        if (settings.mode == TracerMode::GPU) {
            gpu_tracer.render_frame(scene, settings.max_bounces);
            gfx_blit_tonemapped(*gfx, gpu_tracer.texture(), input.fb_width, input.fb_height, settings.exposure);
        } else {
            cpu_tracer.trace_step(scene, settings.max_bounces, 24);
            gfx_upload_texture_rgba32f(cpu_tex, cpu_tracer.width(), cpu_tracer.height(), cpu_tracer.pixels());
            gfx_blit_tonemapped(*gfx, cpu_tex, input.fb_width, input.fb_height, settings.exposure);
        }

        // Build immediate-mode UI panel
        ui_begin(ui, input);
        std::array<char, 64> panel_title{};
        std::snprintf(panel_title.data(), panel_title.size(),
                      "Ray Tracer v%.*s",
                      static_cast<int>(kVersionString.size()), kVersionString.data());
        ui_begin_panel(ui, panel_title.data(), 16.0f, 16.0f, 320.0f, 575.0f);

        ui_labelf(ui, "FPS: %.1f (%.2f ms)", static_cast<double>(display_fps), static_cast<double>(display_ms));
        ui_labelf(ui, "Res: %dx%d",
                  settings.mode == TracerMode::GPU ? gpu_tracer.width() : cpu_tracer.width(),
                  settings.mode == TracerMode::GPU ? gpu_tracer.height() : cpu_tracer.height());
        ui_labelf(ui, "SPP: %d  (%s)",
                  settings.mode == TracerMode::GPU ? gpu_tracer.frame_index() : cpu_tracer.frame_index(),
                  settings.mode == TracerMode::GPU ? "GPU Compute" : "CPU Debug");
        ui_labelf(ui, "Scene: %.*s",
                  static_cast<int>(presets[preset_idx].name.size()), presets[preset_idx].name.data());

        ui_spacer(ui, 6.0f);
        if (ui_button(ui, "Next Scene")) {
            preset_idx = (preset_idx + 1u) % presets.size();
            scene = presets[preset_idx].build();
            reset_all_accum();
        }
        if (ui_button(ui, settings.mode == TracerMode::GPU ? "Switch to CPU Debug" : "Switch to GPU Compute")) {
            settings.mode = (settings.mode == TracerMode::GPU) ? TracerMode::CPU : TracerMode::GPU;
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

        ui_checkbox(ui, "VSync", settings.vsync);

        ui_spacer(ui, 4.0f);
        if (ui_button(ui, "Reset Camera (R)")) {
            scene = presets[preset_idx].build();
            reset_all_accum();
        }
        if (ui_button(ui, "Reset Accumulation")) {
            reset_all_accum();
        }

        ui_spacer(ui, 8.0f);
        ui_label(ui, "Pixel Inspector (Shift+LMB):", 0.65f, 0.82f, 1.0f);
        if (inspect.has_value()) {
            if (inspect->hit) {
                ui_labelf(ui, "px=(%d,%d) sphere=%d", inspect->px, inspect->py, inspect->sphere_idx);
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
        ui_end(ui, *gfx, input.fb_width, input.fb_height);

        platform_swap_buffers(*win);
    }

    // All OS & OpenGL resources release automatically via RAII.
    return 0;
}
