#include "gfx/gfx.h"
#include "gfx/gl_loader.h"

#include <cstdio>
#include <cstring>
#include <vector>

namespace rt_gl {

#define RT_GL_DEFINE_PFN(ret, name, args) PFN_##name name = nullptr;
RT_GL_FUNCTIONS(RT_GL_DEFINE_PFN)
#undef RT_GL_DEFINE_PFN

static void* get_proc_address(const char* name) {
#ifdef _WIN32
    void* p = reinterpret_cast<void*>(wglGetProcAddress(name));
    if (p == nullptr ||
        p == reinterpret_cast<void*>(1) ||
        p == reinterpret_cast<void*>(2) ||
        p == reinterpret_cast<void*>(3) ||
        p == reinterpret_cast<void*>(-1)) {
        static HMODULE opengl32 = GetModuleHandleA("opengl32.dll");
        if (opengl32) {
            p = reinterpret_cast<void*>(GetProcAddress(opengl32, name));
        }
    }
    return p;
#else
    return reinterpret_cast<void*>(
        glXGetProcAddressARB(reinterpret_cast<const GLubyte*>(name)));
#endif
}

bool load_functions() {
    bool ok = true;
#define RT_GL_LOAD_PFN(ret, name, args) \
    name = reinterpret_cast<PFN_##name>(get_proc_address(#name)); \
    if (!name) { \
        std::fprintf(stderr, "[GL] Missing required function: %s\n", #name); \
        ok = false; \
    }
    RT_GL_FUNCTIONS(RT_GL_LOAD_PFN)
#undef RT_GL_LOAD_PFN
    return ok;
}

} // namespace rt_gl

namespace rt {

static GLuint compile_shader(GLenum type, const char* src) {
    GLuint shader = rt_gl::glCreateShader(type);
    rt_gl::glShaderSource(shader, 1, &src, nullptr);
    rt_gl::glCompileShader(shader);

    GLint ok = 0;
    rt_gl::glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        GLint log_len = 0;
        rt_gl::glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &log_len);
        std::vector<char> log(static_cast<size_t>(log_len > 1 ? log_len : 1));
        rt_gl::glGetShaderInfoLog(shader, static_cast<GLsizei>(log.size()), nullptr, log.data());
        std::fprintf(stderr, "[GL] Shader compile error:\n%s\n", log.data());
        rt_gl::glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static GLuint link_program(GLuint s0, GLuint s1 = 0) {
    GLuint prog = rt_gl::glCreateProgram();
    rt_gl::glAttachShader(prog, s0);
    if (s1) rt_gl::glAttachShader(prog, s1);
    rt_gl::glLinkProgram(prog);

    GLint ok = 0;
    rt_gl::glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        GLint log_len = 0;
        rt_gl::glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &log_len);
        std::vector<char> log(static_cast<size_t>(log_len > 1 ? log_len : 1));
        rt_gl::glGetProgramInfoLog(prog, static_cast<GLsizei>(log.size()), nullptr, log.data());
        std::fprintf(stderr, "[GL] Program link error:\n%s\n", log.data());
        rt_gl::glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

static const char* kTonemapVertSrc = R"(#version 430 core
out vec2 v_uv;
void main() {
    vec2 pos[3] = vec2[](
        vec2(-1.0, -1.0),
        vec2( 3.0, -1.0),
        vec2(-1.0,  3.0)
    );
    v_uv = pos[gl_VertexID] * 0.5 + 0.5;
    gl_Position = vec4(pos[gl_VertexID], 0.0, 1.0);
}
)";

static const char* kTonemapFragSrc = R"(#version 430 core
in vec2 v_uv;
out vec4 frag_color;
uniform sampler2D u_accum;
uniform float u_exposure;

// ACES Filmic approximation
vec3 aces_tonemap(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

void main() {
    vec3 color = texture(u_accum, v_uv).rgb;
    color = max(color, vec3(0.0)) * u_exposure;
    color = aces_tonemap(color);
    color = pow(color, vec3(1.0 / 2.2));
    frag_color = vec4(color, 1.0);
}
)";

static const char* kUiVertSrc = R"(#version 430 core
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_uv;
layout(location = 2) in vec4 a_color;

uniform vec2 u_viewport;

out vec2 v_uv;
out vec4 v_color;

void main() {
    vec2 ndc = vec2(
        (a_pos.x / u_viewport.x) * 2.0 - 1.0,
        1.0 - (a_pos.y / u_viewport.y) * 2.0
    );
    v_uv = a_uv;
    v_color = a_color;
    gl_Position = vec4(ndc, 0.0, 1.0);
}
)";

static const char* kUiFragSrc = R"(#version 430 core
in vec2 v_uv;
in vec4 v_color;
out vec4 frag_color;
uniform sampler2D u_font;

void main() {
    float alpha = texture(u_font, v_uv).r;
    frag_color = vec4(v_color.rgb, v_color.a * alpha);
}
)";

struct GfxContext {
    GLuint fullscreen_vao = 0;
    GLuint tonemap_prog = 0;
    GLint tonemap_u_accum = -1;
    GLint tonemap_u_exposure = -1;

    GLuint ui_prog = 0;
    GLuint ui_vao = 0;
    GLuint ui_vbo = 0;
    GLuint ui_font_tex = 0;
    GLint ui_u_viewport = -1;
    GLint ui_u_font = -1;
    size_t ui_vbo_capacity = 0;
};

GfxContext* gfx_init() {
    if (!rt_gl::load_functions()) {
        std::fprintf(stderr, "[GL] Failed to load OpenGL 4.3 functions.\n");
        return nullptr;
    }

    const GLubyte* renderer = glGetString(GL_RENDERER);
    const GLubyte* version = glGetString(GL_VERSION);
    std::fprintf(stderr, "[GL] Renderer: %s\n[GL] Version:  %s\n",
                 renderer ? reinterpret_cast<const char*>(renderer) : "unknown",
                 version ? reinterpret_cast<const char*>(version) : "unknown");

    GfxContext* ctx = new GfxContext();
    rt_gl::glGenVertexArrays(1, &ctx->fullscreen_vao);

    GLuint tvs = compile_shader(GL_VERTEX_SHADER, kTonemapVertSrc);
    GLuint tfs = compile_shader(GL_FRAGMENT_SHADER, kTonemapFragSrc);
    if (!tvs || !tfs) {
        if (tvs) rt_gl::glDeleteShader(tvs);
        if (tfs) rt_gl::glDeleteShader(tfs);
        gfx_shutdown(ctx);
        return nullptr;
    }
    ctx->tonemap_prog = link_program(tvs, tfs);
    rt_gl::glDeleteShader(tvs);
    rt_gl::glDeleteShader(tfs);
    if (!ctx->tonemap_prog) {
        gfx_shutdown(ctx);
        return nullptr;
    }
    ctx->tonemap_u_accum = rt_gl::glGetUniformLocation(ctx->tonemap_prog, "u_accum");
    ctx->tonemap_u_exposure = rt_gl::glGetUniformLocation(ctx->tonemap_prog, "u_exposure");

    GLuint uvs = compile_shader(GL_VERTEX_SHADER, kUiVertSrc);
    GLuint ufs = compile_shader(GL_FRAGMENT_SHADER, kUiFragSrc);
    if (!uvs || !ufs) {
        if (uvs) rt_gl::glDeleteShader(uvs);
        if (ufs) rt_gl::glDeleteShader(ufs);
        gfx_shutdown(ctx);
        return nullptr;
    }
    ctx->ui_prog = link_program(uvs, ufs);
    rt_gl::glDeleteShader(uvs);
    rt_gl::glDeleteShader(ufs);
    if (!ctx->ui_prog) {
        gfx_shutdown(ctx);
        return nullptr;
    }
    ctx->ui_u_viewport = rt_gl::glGetUniformLocation(ctx->ui_prog, "u_viewport");
    ctx->ui_u_font = rt_gl::glGetUniformLocation(ctx->ui_prog, "u_font");

    rt_gl::glGenVertexArrays(1, &ctx->ui_vao);
    rt_gl::glGenBuffers(1, &ctx->ui_vbo);
    rt_gl::glBindVertexArray(ctx->ui_vao);
    rt_gl::glBindBuffer(GL_ARRAY_BUFFER, ctx->ui_vbo);

    rt_gl::glEnableVertexAttribArray(0);
    rt_gl::glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(UiVertex),
                                 reinterpret_cast<const void*>(offsetof(UiVertex, x)));
    rt_gl::glEnableVertexAttribArray(1);
    rt_gl::glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(UiVertex),
                                 reinterpret_cast<const void*>(offsetof(UiVertex, u)));
    rt_gl::glEnableVertexAttribArray(2);
    rt_gl::glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(UiVertex),
                                 reinterpret_cast<const void*>(offsetof(UiVertex, r)));
    rt_gl::glBindVertexArray(0);

    return ctx;
}

void gfx_shutdown(GfxContext* ctx) {
    if (!ctx) return;
    if (ctx->ui_font_tex) glDeleteTextures(1, &ctx->ui_font_tex);
    if (ctx->ui_vbo) rt_gl::glDeleteBuffers(1, &ctx->ui_vbo);
    if (ctx->ui_vao) rt_gl::glDeleteVertexArrays(1, &ctx->ui_vao);
    if (ctx->ui_prog) rt_gl::glDeleteProgram(ctx->ui_prog);
    if (ctx->tonemap_prog) rt_gl::glDeleteProgram(ctx->tonemap_prog);
    if (ctx->fullscreen_vao) rt_gl::glDeleteVertexArrays(1, &ctx->fullscreen_vao);
    delete ctx;
}

uint32_t gfx_create_ssbo(const void* data, size_t size) {
    GLuint buf = 0;
    rt_gl::glGenBuffers(1, &buf);
    rt_gl::glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
    rt_gl::glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(size), data, GL_DYNAMIC_DRAW);
    rt_gl::glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
    return buf;
}

void gfx_update_ssbo(uint32_t buf, const void* data, size_t size) {
    rt_gl::glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
    rt_gl::glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(size), data, GL_DYNAMIC_DRAW);
    rt_gl::glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
}

void gfx_destroy_buffer(uint32_t buf) {
    if (buf) {
        GLuint b = buf;
        rt_gl::glDeleteBuffers(1, &b);
    }
}

uint32_t gfx_create_texture_rgba32f(int width, int height) {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, width, height, 0, GL_RGBA, GL_FLOAT, nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

void gfx_upload_texture_rgba32f(uint32_t tex, int width, int height, const float* rgba) {
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_FLOAT, rgba);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void gfx_destroy_texture(uint32_t tex) {
    if (tex) {
        GLuint t = tex;
        glDeleteTextures(1, &t);
    }
}

uint32_t gfx_create_compute_program(const char* glsl_src) {
    GLuint cs = compile_shader(GL_COMPUTE_SHADER, glsl_src);
    if (!cs) return 0;
    GLuint prog = link_program(cs);
    rt_gl::glDeleteShader(cs);
    return prog;
}

void gfx_destroy_program(uint32_t prog) {
    if (prog) {
        rt_gl::glDeleteProgram(prog);
    }
}

void gfx_dispatch_compute(uint32_t prog,
                          uint32_t accum_tex,
                          uint32_t sphere_ssbo,
                          int sphere_count,
                          const GpuCamera& cam,
                          int width,
                          int height,
                          int frame_index,
                          int max_bounces,
                          float sky_intensity) {
    if (!prog || !accum_tex || !sphere_ssbo || width <= 0 || height <= 0) return;

    rt_gl::glUseProgram(prog);
    rt_gl::glBindImageTexture(0, accum_tex, 0, GL_FALSE, 0, GL_READ_WRITE, GL_RGBA32F);
    rt_gl::glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, sphere_ssbo);

    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(prog, "u_sphere_count"), sphere_count);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(prog, "u_frame_index"), frame_index);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(prog, "u_max_bounces"), max_bounces);
    rt_gl::glUniform1f(rt_gl::glGetUniformLocation(prog, "u_sky_intensity"), sky_intensity);

    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(prog, "u_cam_origin_fov"),
                       cam.origin_fov.x, cam.origin_fov.y, cam.origin_fov.z, cam.origin_fov.w);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(prog, "u_cam_forward_aspect"),
                       cam.forward_aspect.x, cam.forward_aspect.y, cam.forward_aspect.z, cam.forward_aspect.w);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(prog, "u_cam_right"),
                       cam.right_pad.x, cam.right_pad.y, cam.right_pad.z, cam.right_pad.w);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(prog, "u_cam_up"),
                       cam.up_pad.x, cam.up_pad.y, cam.up_pad.z, cam.up_pad.w);

    GLuint gx = static_cast<GLuint>((width + 7) / 8);
    GLuint gy = static_cast<GLuint>((height + 7) / 8);
    rt_gl::glDispatchCompute(gx, gy, 1);
    rt_gl::glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
}

void gfx_blit_tonemapped(GfxContext* ctx,
                         uint32_t accum_tex,
                         int fb_width,
                         int fb_height,
                         float exposure) {
    if (!ctx || !accum_tex || fb_width <= 0 || fb_height <= 0) return;

    glViewport(0, 0, fb_width, fb_height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);

    rt_gl::glUseProgram(ctx->tonemap_prog);
    rt_gl::glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, accum_tex);
    rt_gl::glUniform1i(ctx->tonemap_u_accum, 0);
    rt_gl::glUniform1f(ctx->tonemap_u_exposure, exposure);

    rt_gl::glBindVertexArray(ctx->fullscreen_vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    rt_gl::glBindVertexArray(0);
}

void gfx_init_ui_font(GfxContext* ctx, const uint8_t* alpha_pixels, int w, int h) {
    if (!ctx || !alpha_pixels) return;
    if (ctx->ui_font_tex) {
        glDeleteTextures(1, &ctx->ui_font_tex);
    }

    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glGenTextures(1, &ctx->ui_font_tex);
    glBindTexture(GL_TEXTURE_2D, ctx->ui_font_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, w, h, 0, GL_RED, GL_UNSIGNED_BYTE, alpha_pixels);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void gfx_draw_ui(GfxContext* ctx, const UiVertex* verts, int vert_count, int fb_width, int fb_height) {
    if (!ctx || !verts || vert_count <= 0 || fb_width <= 0 || fb_height <= 0) return;

    size_t byte_size = static_cast<size_t>(vert_count) * sizeof(UiVertex);
    rt_gl::glBindBuffer(GL_ARRAY_BUFFER, ctx->ui_vbo);
    if (byte_size > ctx->ui_vbo_capacity) {
        ctx->ui_vbo_capacity = byte_size * 2;
        rt_gl::glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(ctx->ui_vbo_capacity), nullptr, GL_STREAM_DRAW);
    }
    rt_gl::glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(byte_size), verts);

    glViewport(0, 0, fb_width, fb_height);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    rt_gl::glUseProgram(ctx->ui_prog);
    rt_gl::glUniform2f(ctx->ui_u_viewport, static_cast<float>(fb_width), static_cast<float>(fb_height));
    rt_gl::glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, ctx->ui_font_tex);
    rt_gl::glUniform1i(ctx->ui_u_font, 0);

    rt_gl::glBindVertexArray(ctx->ui_vao);
    glDrawArrays(GL_TRIANGLES, 0, vert_count);
    rt_gl::glBindVertexArray(0);
    glDisable(GL_BLEND);
}

} // namespace rt
