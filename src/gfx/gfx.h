#pragma once

#include "scene/scene.h"
#include <cstddef>
#include <cstdint>

namespace rt {

struct GfxContext;

struct UiVertex {
    float x, y;
    float u, v;
    float r, g, b, a;
};

GfxContext* gfx_init();
void gfx_shutdown(GfxContext* ctx);

uint32_t gfx_create_ssbo(const void* data, size_t size);
void gfx_update_ssbo(uint32_t buf, const void* data, size_t size);
void gfx_destroy_buffer(uint32_t buf);

uint32_t gfx_create_texture_rgba32f(int width, int height);
void gfx_upload_texture_rgba32f(uint32_t tex, int width, int height, const float* rgba);
void gfx_destroy_texture(uint32_t tex);

uint32_t gfx_create_compute_program(const char* glsl_src);
void gfx_destroy_program(uint32_t prog);

void gfx_dispatch_compute(uint32_t prog,
                          uint32_t accum_tex,
                          uint32_t sphere_ssbo,
                          int sphere_count,
                          const GpuCamera& cam,
                          int width,
                          int height,
                          int frame_index,
                          int max_bounces,
                          float sky_intensity);

void gfx_blit_tonemapped(GfxContext* ctx,
                         uint32_t accum_tex,
                         int fb_width,
                         int fb_height,
                         float exposure);

void gfx_init_ui_font(GfxContext* ctx, const uint8_t* alpha_pixels, int w, int h);
void gfx_draw_ui(GfxContext* ctx, const UiVertex* verts, int vert_count, int fb_width, int fb_height);

} // namespace rt
