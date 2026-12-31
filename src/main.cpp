#include "gfx/gfx.h"
#include "platform/platform.h"
#include "scene/scene.h"
#include "tracer/tracer.h"
#include "ui/ui.h"

#include <cstdio>

int main() {
    using namespace rt;

    constexpr int kInitWidth = 1280;
    constexpr int kInitHeight = 720;

    PlatformWindow* win = platform_create_window("DIY Ray Tracer (GL 4.3 Compute + CPU Debug)",
                                                 kInitWidth, kInitHeight);
    if (!win) {
        return 1;
    }

    GfxContext* gfx = gfx_init();
    if (!gfx) {
        platform_show_error("Graphics Init Error",
                            "OpenGL 4.3 initialization failed. Verify your GPU driver supports GL 4.3.");
        platform_destroy_window(win);
        return 1;
    }

    UiContext ui;
    ui_init(&ui, gfx);

    Scene scene = create_default_scene();
    TraceSettings settings;
    settings.mode = TracerMode::GPU;
    settings.max_bounces = 6;
    settings.exposure = 1.0f;
    settings.vsync = true;

    GpuTracer gpu_tracer;
    if (!gpu_tracer.init(kInitWidth, kInitHeight)) {
        platform_show_error("Shader Error", "Failed to initialize GPU compute ray tracer.");
        gfx_shutdown(gfx);
        platform_destroy_window(win);
        return 1;
    }

    CpuTracer cpu_tracer;
    cpu_tracer.resize(kInitWidth / 2, kInitHeight / 2); // half-res for snappy CPU debug preview
    uint32_t cpu_tex = gfx_create_texture_rgba32f(cpu_tracer.width(), cpu_tracer.height());

    InputState input;
    input.fb_width = kInitWidth;
    input.fb_height = kInitHeight;

    PixelInspectResult inspect;
    double last_time = platform_get_time();
    double fps_timer = last_time;
    int fps_frames = 0;
    float display_fps = 0.0f;
    float display_ms = 0.0f;
    bool prev_vsync = settings.vsync;
    TracerMode prev_mode = settings.mode;

    auto reset_all_accum = [&]() {
        gpu_tracer.reset_accumulation();
        cpu_tracer.reset_accumulation();
    };

    while (platform_poll_events(win, &input)) {
        double now = platform_get_time();
        float dt = static_cast<float>(now - last_time);
        if (dt > 0.1f) dt = 0.1f;
        last_time = now;

        ++fps_frames;
        if (now - fps_timer >= 0.35) {
            display_fps = static_cast<float>(fps_frames / (now - fps_timer));
            display_ms = (display_fps > 0.0f) ? (1000.0f / display_fps) : 0.0f;
            fps_frames = 0;
            fps_timer = now;
        }

        if (input.keys_pressed[KEY_ESCAPE]) {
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
                gfx_destroy_texture(cpu_tex);
                cpu_tex = gfx_create_texture_rgba32f(cw, ch);
            }
        }

        bool cam_changed = false;
        if (!ui_wants_mouse(&ui)) {
            // Shift + Left-Click inspects that pixel with the CPU debug path tracer
            if (input.keys[KEY_SHIFT] && input.mouse_pressed[0]) {
                int gl_x = static_cast<int>(input.mouse_x * static_cast<float>(cpu_tracer.width()) /
                                            static_cast<float>(input.fb_width));
                int gl_y = static_cast<int>((static_cast<float>(input.fb_height) - 1.0f - input.mouse_y) *
                                            static_cast<float>(cpu_tracer.height()) /
                                            static_cast<float>(input.fb_height));
                inspect = cpu_tracer.inspect_pixel(scene, gl_x, gl_y, settings.max_bounces, true);
            } else {
                bool orbiting = input.mouse_down[0] || (input.mouse_down[1] && !input.keys[KEY_SHIFT]);
                bool panning = input.mouse_down[2] || (input.mouse_down[1] && input.keys[KEY_SHIFT]);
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

        float move_speed = 3.5f * dt * (input.keys[KEY_SHIFT] ? 2.0f : 1.0f);
        float fwd = (input.keys[KEY_W] ? 1.0f : 0.0f) - (input.keys[KEY_S] ? 1.0f : 0.0f);
        float rgt = (input.keys[KEY_D] ? 1.0f : 0.0f) - (input.keys[KEY_A] ? 1.0f : 0.0f);
        float up  = (input.keys[KEY_E] ? 1.0f : 0.0f) - (input.keys[KEY_Q] ? 1.0f : 0.0f);
        if (fwd != 0.0f || rgt != 0.0f || up != 0.0f) {
            scene.camera.move_target(fwd * move_speed, rgt * move_speed, up * move_speed);
            cam_changed = true;
        }

        if (input.keys_pressed[KEY_R]) {
            scene.camera.reset();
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
            platform_set_vsync(win, settings.vsync);
            prev_vsync = settings.vsync;
        }

        uint32_t display_tex = 0;
        if (settings.mode == TracerMode::GPU) {
            gpu_tracer.render_frame(scene, settings.max_bounces);
            display_tex = gpu_tracer.texture();
        } else {
            cpu_tracer.trace_step(scene, settings.max_bounces, 24);
            gfx_upload_texture_rgba32f(cpu_tex, cpu_tracer.width(), cpu_tracer.height(), cpu_tracer.pixels());
            display_tex = cpu_tex;
        }

        gfx_blit_tonemapped(gfx, display_tex, input.fb_width, input.fb_height, settings.exposure);

        // Build immediate-mode UI panel
        ui_begin(&ui, input);
        ui_begin_panel(&ui, "Ray Tracer Controls", 16.0f, 16.0f, 320.0f, 520.0f);

        ui_labelf(&ui, "FPS: %.1f (%.2f ms)", display_fps, display_ms);
        ui_labelf(&ui, "Res: %dx%d",
                  settings.mode == TracerMode::GPU ? gpu_tracer.width() : cpu_tracer.width(),
                  settings.mode == TracerMode::GPU ? gpu_tracer.height() : cpu_tracer.height());
        ui_labelf(&ui, "SPP: %d  (%s)",
                  settings.mode == TracerMode::GPU ? gpu_tracer.frame_index() : cpu_tracer.frame_index(),
                  settings.mode == TracerMode::GPU ? "GPU Compute" : "CPU Debug");

        ui_spacer(&ui, 6.0f);
        if (ui_button(&ui, settings.mode == TracerMode::GPU ? "Switch to CPU Debug" : "Switch to GPU Compute")) {
            settings.mode = (settings.mode == TracerMode::GPU) ? TracerMode::CPU : TracerMode::GPU;
        }

        ui_spacer(&ui, 4.0f);
        if (ui_slider_int(&ui, "Max Bounces", &settings.max_bounces, 1, 12)) {
            reset_all_accum();
        }
        ui_slider_float(&ui, "Exposure", &settings.exposure, 0.2f, 3.0f);
        if (ui_slider_float(&ui, "FOV", &scene.camera.fov_deg, 20.0f, 90.0f)) {
            reset_all_accum();
        }
        if (ui_slider_float(&ui, "Metal Rough", &scene.metal_roughness, 0.0f, 0.8f)) {
            scene.sync_material_params();
            reset_all_accum();
        }
        if (ui_slider_float(&ui, "Sky Intensity", &scene.sky_intensity, 0.0f, 2.5f)) {
            reset_all_accum();
        }

        ui_checkbox(&ui, "VSync", &settings.vsync);

        ui_spacer(&ui, 4.0f);
        if (ui_button(&ui, "Reset Camera (R)")) {
            scene.camera.reset();
            reset_all_accum();
        }
        if (ui_button(&ui, "Reset Accumulation")) {
            reset_all_accum();
        }

        ui_spacer(&ui, 8.0f);
        ui_label(&ui, "Pixel Inspector (Shift+LMB):", 0.65f, 0.82f, 1.0f);
        if (inspect.valid) {
            if (inspect.hit) {
                ui_labelf(&ui, "px=(%d,%d) sphere=%d", inspect.px, inspect.py, inspect.sphere_idx);
                ui_labelf(&ui, "dist=%.2f rgb=%.2f,%.2f,%.2f",
                          inspect.dist, inspect.color.x, inspect.color.y, inspect.color.z);
                ui_labelf(&ui, "n=(%.2f,%.2f,%.2f)",
                          inspect.normal.x, inspect.normal.y, inspect.normal.z);
            } else {
                ui_labelf(&ui, "px=(%d,%d) HIT: Sky", inspect.px, inspect.py);
                ui_labelf(&ui, "rgb=%.2f,%.2f,%.2f",
                          inspect.color.x, inspect.color.y, inspect.color.z);
            }
        } else {
            ui_label(&ui, "(none yet)", 0.60f, 0.64f, 0.72f);
        }

        ui_end_panel(&ui);
        ui_end(&ui, gfx, input.fb_width, input.fb_height);

        platform_swap_buffers(win);
    }

    gfx_destroy_texture(cpu_tex);
    gpu_tracer.shutdown();
    gfx_shutdown(gfx);
    platform_destroy_window(win);
    return 0;
}
