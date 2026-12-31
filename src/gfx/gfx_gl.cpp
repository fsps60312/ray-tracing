#include "gfx/gfx.h"
#include "gfx/gl_loader.h"

#include <bit>
#include <cstdio>
#include <vector>

namespace rt_gl {

#define RT_GL_DEFINE_PFN(ret, name, args) PFN_##name name = nullptr;
RT_GL_FUNCTIONS(RT_GL_DEFINE_PFN)
#undef RT_GL_DEFINE_PFN

static void* get_proc_address(const char* name) noexcept {
#ifdef _WIN32
    void* p = reinterpret_cast<void*>(wglGetProcAddress(name));
    const uintptr_t addr = std::bit_cast<uintptr_t>(p);
    if (addr == 0u || addr == 1u || addr == 2u || addr == 3u || addr == ~uintptr_t{0}) {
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

bool load_functions() noexcept {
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

namespace detail {
void destroy_buffer_raw(uint32_t id) noexcept {
    if (id != 0u) {
        const GLuint b = id;
        rt_gl::glDeleteBuffers(1, &b);
    }
}

void destroy_texture_raw(uint32_t id) noexcept {
    if (id != 0u) {
        const GLuint t = id;
        glDeleteTextures(1, &t);
    }
}

void destroy_program_raw(uint32_t id) noexcept {
    if (id != 0u) {
        rt_gl::glDeleteProgram(id);
    }
}
} // namespace detail

void GfxContextDeleter::operator()(GfxContext* ctx) const noexcept {
    gfx_shutdown(ctx);
}

[[nodiscard]] static GLuint compile_shader(GLenum type, std::string_view src) {
    const GLuint shader = rt_gl::glCreateShader(type);
    const char* data = src.data();
    const auto len = static_cast<GLint>(src.size());
    rt_gl::glShaderSource(shader, 1, &data, &len);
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

[[nodiscard]] static GLuint link_program(GLuint s0, GLuint s1 = 0) {
    const GLuint prog = rt_gl::glCreateProgram();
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

static constexpr std::string_view kTonemapVertSrc = R"(#version 430 core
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

static constexpr std::string_view kTonemapFragSrc = R"(#version 430 core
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

static constexpr std::string_view kUiVertSrc = R"(#version 430 core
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

static constexpr std::string_view kUiFragSrc = R"(#version 430 core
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
    GpuProgram tonemap_prog;
    GLint tonemap_u_accum = -1;
    GLint tonemap_u_exposure = -1;

    GpuProgram ui_prog;
    GLuint ui_vao = 0;
    GpuBuffer ui_vbo;
    GpuTexture ui_font_tex;
    GLint ui_u_viewport = -1;
    GLint ui_u_font = -1;
    size_t ui_vbo_capacity = 0;
};

GfxPtr gfx_init() {
    if (!rt_gl::load_functions()) {
        std::fprintf(stderr, "[GL] Failed to load OpenGL 4.3 functions.\n");
        return nullptr;
    }

    const GLubyte* renderer = glGetString(GL_RENDERER);
    const GLubyte* version = glGetString(GL_VERSION);
    std::fprintf(stderr, "[GL] Renderer: %s\n[GL] Version:  %s\n",
                 renderer ? reinterpret_cast<const char*>(renderer) : "unknown",
                 version ? reinterpret_cast<const char*>(version) : "unknown");

    GfxPtr ctx(new GfxContext());
    rt_gl::glGenVertexArrays(1, &ctx->fullscreen_vao);

    const GLuint tvs = compile_shader(GL_VERTEX_SHADER, kTonemapVertSrc);
    const GLuint tfs = compile_shader(GL_FRAGMENT_SHADER, kTonemapFragSrc);
    if (!tvs || !tfs) {
        if (tvs) rt_gl::glDeleteShader(tvs);
        if (tfs) rt_gl::glDeleteShader(tfs);
        return nullptr;
    }
    ctx->tonemap_prog.reset(link_program(tvs, tfs));
    rt_gl::glDeleteShader(tvs);
    rt_gl::glDeleteShader(tfs);
    if (!ctx->tonemap_prog) {
        return nullptr;
    }
    ctx->tonemap_u_accum = rt_gl::glGetUniformLocation(ctx->tonemap_prog.id(), "u_accum");
    ctx->tonemap_u_exposure = rt_gl::glGetUniformLocation(ctx->tonemap_prog.id(), "u_exposure");

    const GLuint uvs = compile_shader(GL_VERTEX_SHADER, kUiVertSrc);
    const GLuint ufs = compile_shader(GL_FRAGMENT_SHADER, kUiFragSrc);
    if (!uvs || !ufs) {
        if (uvs) rt_gl::glDeleteShader(uvs);
        if (ufs) rt_gl::glDeleteShader(ufs);
        return nullptr;
    }
    ctx->ui_prog.reset(link_program(uvs, ufs));
    rt_gl::glDeleteShader(uvs);
    rt_gl::glDeleteShader(ufs);
    if (!ctx->ui_prog) {
        return nullptr;
    }
    ctx->ui_u_viewport = rt_gl::glGetUniformLocation(ctx->ui_prog.id(), "u_viewport");
    ctx->ui_u_font = rt_gl::glGetUniformLocation(ctx->ui_prog.id(), "u_font");

    rt_gl::glGenVertexArrays(1, &ctx->ui_vao);
    GLuint raw_vbo = 0;
    rt_gl::glGenBuffers(1, &raw_vbo);
    ctx->ui_vbo.reset(raw_vbo);

    rt_gl::glBindVertexArray(ctx->ui_vao);
    rt_gl::glBindBuffer(GL_ARRAY_BUFFER, ctx->ui_vbo.id());

    rt_gl::glEnableVertexAttribArray(0);
    rt_gl::glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(sizeof(UiVertex)),
                                 reinterpret_cast<const void*>(offsetof(UiVertex, x)));
    rt_gl::glEnableVertexAttribArray(1);
    rt_gl::glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(sizeof(UiVertex)),
                                 reinterpret_cast<const void*>(offsetof(UiVertex, u)));
    rt_gl::glEnableVertexAttribArray(2);
    rt_gl::glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(sizeof(UiVertex)),
                                 reinterpret_cast<const void*>(offsetof(UiVertex, r)));
    rt_gl::glBindVertexArray(0);

    return ctx;
}

void gfx_shutdown(GfxContext* ctx) noexcept {
    if (!ctx) return;
    if (ctx->ui_vao) rt_gl::glDeleteVertexArrays(1, &ctx->ui_vao);
    if (ctx->fullscreen_vao) rt_gl::glDeleteVertexArrays(1, &ctx->fullscreen_vao);
    // GpuProgram / GpuBuffer / GpuTexture destructors automatically release GL objects.
    delete ctx;
}

GpuBuffer gfx_create_ssbo(std::span<const std::byte> bytes) {
    GLuint buf = 0;
    rt_gl::glGenBuffers(1, &buf);
    rt_gl::glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
    rt_gl::glBufferData(GL_SHADER_STORAGE_BUFFER,
                        static_cast<GLsizeiptr>(bytes.size()),
                        bytes.empty() ? nullptr : bytes.data(),
                        GL_DYNAMIC_DRAW);
    rt_gl::glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
    return GpuBuffer(buf);
}

void gfx_update_ssbo(const GpuBuffer& buf, std::span<const std::byte> bytes) {
    if (!buf) return;
    rt_gl::glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf.id());
    rt_gl::glBufferData(GL_SHADER_STORAGE_BUFFER,
                        static_cast<GLsizeiptr>(bytes.size()),
                        bytes.empty() ? nullptr : bytes.data(),
                        GL_DYNAMIC_DRAW);
    rt_gl::glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
}

GpuTexture gfx_create_texture_rgba32f(int width, int height) {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, width, height, 0, GL_RGBA, GL_FLOAT, nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);
    return GpuTexture(tex);
}

void gfx_upload_texture_rgba32f(const GpuTexture& tex, int width, int height, std::span<const float> rgba) {
    if (!tex || rgba.size() < static_cast<size_t>(width) * static_cast<size_t>(height) * 4u) return;
    glBindTexture(GL_TEXTURE_2D, tex.id());
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_FLOAT, rgba.data());
    glBindTexture(GL_TEXTURE_2D, 0);
}

GpuTexture gfx_create_texture_rgba8(int width, int height, std::span<const uint8_t> rgba) {
    if (width <= 0 || height <= 0 ||
        rgba.size() < static_cast<size_t>(width) * static_cast<size_t>(height) * 4u) {
        return GpuTexture{};
    }
    GLuint tex = 0;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return GpuTexture(tex);
}

GpuProgram gfx_create_compute_program(std::string_view glsl_src) {
    const GLuint cs = compile_shader(GL_COMPUTE_SHADER, glsl_src);
    if (!cs) return GpuProgram{};
    const GLuint prog = link_program(cs);
    rt_gl::glDeleteShader(cs);
    return GpuProgram(prog);
}

void gfx_dispatch_compute(const GpuProgram& prog,
                          const GpuTexture& accum_tex,
                          const GpuBuffer& sphere_ssbo,
                          int sphere_count,
                          const GpuBuffer& tri_ssbo,
                          const GpuBuffer& bvh_ssbo,
                          int bvh_node_count,
                          const GpuBuffer& mat_ssbo,
                          int material_count,
                          const GpuTexture& tex_atlas,
                          const GpuCamera& cam,
                          int width,
                          int height,
                          int frame_index,
                          int max_bounces,
                          float sky_intensity) {
    if (!prog || !accum_tex || !sphere_ssbo || !tri_ssbo || !bvh_ssbo || !mat_ssbo || !tex_atlas ||
        width <= 0 || height <= 0) {
        return;
    }

    const GLuint pid = prog.id();
    rt_gl::glUseProgram(pid);
    rt_gl::glBindImageTexture(0, accum_tex.id(), 0, GL_FALSE, 0, GL_READ_WRITE, GL_RGBA32F);
    rt_gl::glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, sphere_ssbo.id());
    rt_gl::glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, tri_ssbo.id());
    rt_gl::glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, bvh_ssbo.id());
    rt_gl::glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, mat_ssbo.id());

    rt_gl::glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_atlas.id());
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_tex_atlas"), 0);

    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_sphere_count"), sphere_count);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_bvh_node_count"), bvh_node_count);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_material_count"), material_count);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_frame_index"), frame_index);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_max_bounces"), max_bounces);
    rt_gl::glUniform1f(rt_gl::glGetUniformLocation(pid, "u_sky_intensity"), sky_intensity);

    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_cam_origin_fov"),
                       cam.origin_fov.x, cam.origin_fov.y, cam.origin_fov.z, cam.origin_fov.w);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_cam_forward_aspect"),
                       cam.forward_aspect.x, cam.forward_aspect.y, cam.forward_aspect.z, cam.forward_aspect.w);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_cam_right"),
                       cam.right_pad.x, cam.right_pad.y, cam.right_pad.z, cam.right_pad.w);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_cam_up"),
                       cam.up_pad.x, cam.up_pad.y, cam.up_pad.z, cam.up_pad.w);

    const auto gx = static_cast<GLuint>((width + 7) / 8);
    const auto gy = static_cast<GLuint>((height + 7) / 8);
    rt_gl::glDispatchCompute(gx, gy, 1);
    rt_gl::glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
}

void gfx_blit_tonemapped(GfxContext& ctx,
                         const GpuTexture& accum_tex,
                         int fb_width,
                         int fb_height,
                         float exposure) {
    if (!accum_tex || fb_width <= 0 || fb_height <= 0) return;

    glViewport(0, 0, fb_width, fb_height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);

    rt_gl::glUseProgram(ctx.tonemap_prog.id());
    rt_gl::glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, accum_tex.id());
    rt_gl::glUniform1i(ctx.tonemap_u_accum, 0);
    rt_gl::glUniform1f(ctx.tonemap_u_exposure, exposure);

    rt_gl::glBindVertexArray(ctx.fullscreen_vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    rt_gl::glBindVertexArray(0);
}

void gfx_init_ui_font(GfxContext& ctx, std::span<const uint8_t> alpha_pixels, int w, int h) {
    if (alpha_pixels.size() < static_cast<size_t>(w) * static_cast<size_t>(h)) return;

    GLuint tex = 0;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, w, h, 0, GL_RED, GL_UNSIGNED_BYTE, alpha_pixels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    ctx.ui_font_tex.reset(tex);
}

void gfx_draw_ui(GfxContext& ctx, std::span<const UiVertex> verts, int fb_width, int fb_height) {
    if (verts.empty() || fb_width <= 0 || fb_height <= 0) return;

    const size_t byte_size = verts.size_bytes();
    rt_gl::glBindBuffer(GL_ARRAY_BUFFER, ctx.ui_vbo.id());
    if (byte_size > ctx.ui_vbo_capacity) {
        ctx.ui_vbo_capacity = byte_size * 2u;
        rt_gl::glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(ctx.ui_vbo_capacity), nullptr, GL_STREAM_DRAW);
    }
    rt_gl::glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(byte_size), verts.data());

    glViewport(0, 0, fb_width, fb_height);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    rt_gl::glUseProgram(ctx.ui_prog.id());
    rt_gl::glUniform2f(ctx.ui_u_viewport, static_cast<float>(fb_width), static_cast<float>(fb_height));
    rt_gl::glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, ctx.ui_font_tex.id());
    rt_gl::glUniform1i(ctx.ui_u_font, 0);

    rt_gl::glBindVertexArray(ctx.ui_vao);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(verts.size()));
    rt_gl::glBindVertexArray(0);
    glDisable(GL_BLEND);
}

} // namespace rt
