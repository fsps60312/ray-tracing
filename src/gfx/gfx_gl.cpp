#include "gfx/gfx.h"
#include "gfx/gl_loader.h"
#include "platform/log.h"
#include "tracer/shader_sources.h"

#include <bit>
#include <cstdio>
#include <string>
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
        rt::log_fmt(rt::LogLevel::Error, "GL", "Missing required OpenGL function: %s", #name); \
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

namespace {

struct NamespaceGlApi {
#define RT_GL_BIND_MEMBER(ret, name, args) rt_gl::PFN_##name name = rt_gl::name;
    RT_GL_SHADER_FUNCS(RT_GL_BIND_MEMBER)
#undef RT_GL_BIND_MEMBER
};

[[nodiscard]] NamespaceGlApi current_gl_shader_api() noexcept {
    return NamespaceGlApi{};
}

} // namespace

[[nodiscard]] static GLuint compile_shader(GLenum type,
                                           std::string_view src,
                                           const char* label = nullptr,
                                           std::string* out_err = nullptr) {
    return gl_util::compile_shader(current_gl_shader_api(), type, src, "GL", label, out_err);
}

[[nodiscard]] static GLuint link_program(GLuint s0,
                                         GLuint s1 = 0,
                                         const char* label = nullptr,
                                         std::string* out_err = nullptr) {
    return gl_util::link_program(current_gl_shader_api(), s0, s1, "GL", label, out_err);
}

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

    static constexpr int kGpuTimerSlots = 3;
    GLuint gpu_timer_q[kGpuTimerSlots]{};
    bool gpu_timer_pending[kGpuTimerSlots]{};
    int gpu_timer_write = 0;
    bool gpu_timer_active = false;
    float last_gpu_ms = 0.0f;
    bool has_gpu_ms = false;
};

GfxPtr gfx_init() {
    if (!rt_gl::load_functions()) {
        rt::log_error("GL", "Failed to load OpenGL 4.3 functions.");
        return nullptr;
    }

    const GLubyte* vendor = glGetString(GL_VENDOR);
    const GLubyte* renderer = glGetString(GL_RENDERER);
    const GLubyte* version = glGetString(GL_VERSION);
    const GLubyte* glsl_ver = glGetString(GL_SHADING_LANGUAGE_VERSION);
    rt::log_fmt(rt::LogLevel::Info, "GL", "Vendor:   %s",
                vendor ? reinterpret_cast<const char*>(vendor) : "unknown");
    rt::log_fmt(rt::LogLevel::Info, "GL", "Renderer: %s",
                renderer ? reinterpret_cast<const char*>(renderer) : "unknown");
    rt::log_fmt(rt::LogLevel::Info, "GL", "Version:  %s",
                version ? reinterpret_cast<const char*>(version) : "unknown");
    rt::log_fmt(rt::LogLevel::Info, "GL", "GLSL:     %s",
                glsl_ver ? reinterpret_cast<const char*>(glsl_ver) : "unknown");

    GfxPtr ctx(new GfxContext());
    rt_gl::glGenVertexArrays(1, &ctx->fullscreen_vao);

    const std::string tonemap_vs = shaders::build_tonemap_vert_shader();
    const std::string tonemap_fs = shaders::build_tonemap_frag_shader();
    const GLuint tvs = compile_shader(GL_VERTEX_SHADER, tonemap_vs, "tonemap_vert");
    const GLuint tfs = compile_shader(GL_FRAGMENT_SHADER, tonemap_fs, "tonemap_frag");
    if (!tvs || !tfs) {
        if (tvs) rt_gl::glDeleteShader(tvs);
        if (tfs) rt_gl::glDeleteShader(tfs);
        return nullptr;
    }
    ctx->tonemap_prog.reset(link_program(tvs, tfs, "tonemap"));
    rt_gl::glDeleteShader(tvs);
    rt_gl::glDeleteShader(tfs);
    if (!ctx->tonemap_prog) {
        return nullptr;
    }
    ctx->tonemap_u_accum = rt_gl::glGetUniformLocation(ctx->tonemap_prog.id(), "u_accum");
    ctx->tonemap_u_exposure = rt_gl::glGetUniformLocation(ctx->tonemap_prog.id(), "u_exposure");

    const GLuint uvs = compile_shader(GL_VERTEX_SHADER, kUiVertSrc, "ui_vert");
    const GLuint ufs = compile_shader(GL_FRAGMENT_SHADER, kUiFragSrc, "ui_frag");
    if (!uvs || !ufs) {
        if (uvs) rt_gl::glDeleteShader(uvs);
        if (ufs) rt_gl::glDeleteShader(ufs);
        return nullptr;
    }
    ctx->ui_prog.reset(link_program(uvs, ufs, "ui"));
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
    rt_gl::glGenQueries(GfxContext::kGpuTimerSlots, ctx->gpu_timer_q);

    return ctx;
}

void gfx_shutdown(GfxContext* ctx) noexcept {
    if (!ctx) return;
    if (ctx->gpu_timer_q[0] != 0u) {
        rt_gl::glDeleteQueries(GfxContext::kGpuTimerSlots, ctx->gpu_timer_q);
    }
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

GpuBuffer gfx_create_ssbo_sized(size_t total_bytes, std::span<const std::byte> init_bytes) {
    GLuint buf = 0;
    rt_gl::glGenBuffers(1, &buf);
    rt_gl::glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
    const size_t alloc = std::max(total_bytes, init_bytes.size());
    rt_gl::glBufferData(GL_SHADER_STORAGE_BUFFER,
                        static_cast<GLsizeiptr>(alloc),
                        nullptr,
                        GL_DYNAMIC_DRAW);
    if (!init_bytes.empty()) {
        rt_gl::glBufferSubData(GL_SHADER_STORAGE_BUFFER,
                               0,
                               static_cast<GLsizeiptr>(init_bytes.size()),
                               init_bytes.data());
    }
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

void gfx_update_ssbo_subdata(const GpuBuffer& buf, size_t byte_offset, std::span<const std::byte> bytes) {
    if (!buf || bytes.empty()) return;
    rt_gl::glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf.id());
    rt_gl::glBufferSubData(GL_SHADER_STORAGE_BUFFER,
                           static_cast<GLintptr>(byte_offset),
                           static_cast<GLsizeiptr>(bytes.size()),
                           bytes.data());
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

GpuTexture gfx_create_texture_rgba16f(int width, int height) {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, width, height, 0, GL_RGBA, GL_FLOAT, nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);
    return GpuTexture(tex);
}

GpuTexture gfx_create_texture_r32ui(int width, int height) {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R32UI, width, height, 0, GL_RED_INTEGER, GL_UNSIGNED_INT, nullptr);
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
    return GpuTexture(gl_util::create_rgba8_texture(width, height, rgba));
}

void gfx_upload_texture_rgba8(const GpuTexture& tex, int width, int height, std::span<const uint8_t> rgba) {
    if (!tex || width <= 0 || height <= 0 ||
        rgba.size() < static_cast<size_t>(width) * static_cast<size_t>(height) * 4u) {
        return;
    }
    glBindTexture(GL_TEXTURE_2D, tex.id());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glBindTexture(GL_TEXTURE_2D, 0);
}

GpuProgram gfx_create_compute_program(std::string_view glsl_src,
                                      std::string_view label,
                                      std::string* out_err) {
    const std::string label_str(label.empty() ? std::string_view("compute") : label);
    const GLuint cs = compile_shader(GL_COMPUTE_SHADER, glsl_src, label_str.c_str(), out_err);
    if (!cs) return GpuProgram{};
    const GLuint prog = link_program(cs, 0, label_str.c_str(), out_err);
    rt_gl::glDeleteShader(cs);
    if (!prog) return GpuProgram{};
    rt::log_fmt(rt::LogLevel::Info, "GL", "Compiled compute shader '%s' (program=%u).",
                label_str.c_str(), static_cast<unsigned int>(prog));
    return GpuProgram(prog);
}

GpuProgram gfx_create_fullscreen_program(std::string_view frag_src,
                                         std::string_view label,
                                         std::string* out_err) {
    const std::string label_str(label.empty() ? std::string_view("fullscreen") : label);
    const std::string vert_src = shaders::build_tonemap_vert_shader();
    const std::string vert_label = label_str + "_vert";
    const std::string frag_label = label_str + "_frag";
    const GLuint vs = compile_shader(GL_VERTEX_SHADER, vert_src, vert_label.c_str(), out_err);
    if (!vs) return GpuProgram{};
    const GLuint fs = compile_shader(GL_FRAGMENT_SHADER, frag_src, frag_label.c_str(), out_err);
    if (!fs) {
        rt_gl::glDeleteShader(vs);
        return GpuProgram{};
    }
    const GLuint prog = link_program(vs, fs, label_str.c_str(), out_err);
    rt_gl::glDeleteShader(vs);
    rt_gl::glDeleteShader(fs);
    if (!prog) return GpuProgram{};
    rt::log_fmt(rt::LogLevel::Info, "GL", "Compiled fullscreen shader '%s' (program=%u).",
                label_str.c_str(), static_cast<unsigned int>(prog));
    return GpuProgram(prog);
}

bool gfx_check_gl_errors(std::string_view stage, std::string* out_err) {
    bool ok = true;
    std::string combined;
    for (int i = 0; i < 16; ++i) {
        const GLenum err = glGetError();
        if (err == GL_NO_ERROR) break;
        ok = false;
        char code[32]{};
        std::snprintf(code, sizeof(code), "0x%04x", static_cast<unsigned int>(err));
        if (!combined.empty()) combined += ", ";
        combined += code;
    }
    if (!ok) {
        const std::string stage_str(stage);
        const std::string msg = "GL error(s) at '" + stage_str + "': " + combined;
        rt::log_error("GL", msg);
        if (out_err) {
            if (!out_err->empty()) out_err->push_back('\n');
            *out_err += msg;
        }
    }
    return ok;
}

void gfx_finish() noexcept {
    glFinish();
}

void gfx_gpu_timer_begin(GfxContext& ctx) noexcept {
    // Poll completed timer queries from oldest to newest without stalling the CPU.
    for (int i = 0; i < GfxContext::kGpuTimerSlots; ++i) {
        const int slot = (ctx.gpu_timer_write + 1 + i) % GfxContext::kGpuTimerSlots;
        if (!ctx.gpu_timer_pending[slot] || ctx.gpu_timer_q[slot] == 0u) continue;
        GLint avail = 0;
        rt_gl::glGetQueryObjectiv(ctx.gpu_timer_q[slot], GL_QUERY_RESULT_AVAILABLE, &avail);
        if (avail != 0) {
            uint64_t ns = 0u;
            rt_gl::glGetQueryObjectui64v(ctx.gpu_timer_q[slot], GL_QUERY_RESULT, &ns);
            ctx.last_gpu_ms = static_cast<float>(static_cast<double>(ns) * 1e-6);
            ctx.has_gpu_ms = true;
            ctx.gpu_timer_pending[slot] = false;
        }
    }
    if (!ctx.gpu_timer_active && !ctx.gpu_timer_pending[ctx.gpu_timer_write] &&
        ctx.gpu_timer_q[ctx.gpu_timer_write] != 0u) {
        rt_gl::glBeginQuery(GL_TIME_ELAPSED, ctx.gpu_timer_q[ctx.gpu_timer_write]);
        ctx.gpu_timer_active = true;
    }
}

void gfx_gpu_timer_end(GfxContext& ctx) noexcept {
    if (!ctx.gpu_timer_active) return;
    rt_gl::glEndQuery(GL_TIME_ELAPSED);
    ctx.gpu_timer_pending[ctx.gpu_timer_write] = true;
    ctx.gpu_timer_active = false;
    ctx.gpu_timer_write = (ctx.gpu_timer_write + 1) % GfxContext::kGpuTimerSlots;
}

std::optional<float> gfx_gpu_timer_last_ms(const GfxContext& ctx) noexcept {
    if (!ctx.has_gpu_ms) return std::nullopt;
    return ctx.last_gpu_ms;
}

void gfx_dispatch_compute(const GpuProgram& prog,
                          const GpuTexture& accum_tex,
                          const GpuBuffer& sphere_ssbo,
                          int sphere_count,
                          const GpuBuffer& tri_ssbo,
                          const GpuBuffer& tri_shade_ssbo,
                          const GpuBuffer& bvh_ssbo,
                          int bvh_node_count,
                          const GpuBuffer& mat_ssbo,
                          int material_count,
                          const GpuBuffer& inst_ssbo,
                          int tlas_root,
                          const GpuTexture& tex_atlas,
                          const GpuTexture* const detail_tex[3],
                          const Vec4 detail_uv_rect[3],
                          int detail_mat_index,
                          const GpuCamera& cam,
                          int width,
                          int height,
                          int frame_index,
                          int max_bounces,
                          float sky_intensity,
                          const Vec4& sun_dir_haze,
                          float sun_direct,
                          int dyn_bvh_root) {
    if (!prog || !accum_tex || !sphere_ssbo || !tri_ssbo || !tri_shade_ssbo || !bvh_ssbo || !mat_ssbo || !inst_ssbo || !tex_atlas ||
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
    rt_gl::glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, inst_ssbo.id());
    rt_gl::glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 7, tri_shade_ssbo.id());

    rt_gl::glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_atlas.id());
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_tex_atlas"), 0);
    rt_gl::glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, (detail_tex[0] && *detail_tex[0]) ? detail_tex[0]->id() : tex_atlas.id());
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_detail_tex"), 1);
    rt_gl::glActiveTexture(GL_TEXTURE0 + 2u);
    glBindTexture(GL_TEXTURE_2D, (detail_tex[1] && *detail_tex[1]) ? detail_tex[1]->id() : tex_atlas.id());
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_detail_tex1"), 2);
    rt_gl::glActiveTexture(GL_TEXTURE0 + 3u);
    glBindTexture(GL_TEXTURE_2D, (detail_tex[2] && *detail_tex[2]) ? detail_tex[2]->id() : tex_atlas.id());
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_detail_tex2"), 3);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_detail_rect"),
                       detail_uv_rect[0].x, detail_uv_rect[0].y, detail_uv_rect[0].z, detail_uv_rect[0].w);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_detail_rect1"),
                       detail_uv_rect[1].x, detail_uv_rect[1].y, detail_uv_rect[1].z, detail_uv_rect[1].w);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_detail_rect2"),
                       detail_uv_rect[2].x, detail_uv_rect[2].y, detail_uv_rect[2].z, detail_uv_rect[2].w);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_detail_mat"), detail_mat_index);

    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_sphere_count"), sphere_count);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_bvh_node_count"), bvh_node_count);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_material_count"), material_count);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_tlas_root"), tlas_root);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_dyn_bvh_root"), dyn_bvh_root);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_frame_index"), frame_index);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_max_bounces"), max_bounces);
    rt_gl::glUniform1f(rt_gl::glGetUniformLocation(pid, "u_sky_intensity"), sky_intensity);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_sun_dir_haze"),
                       sun_dir_haze.x, sun_dir_haze.y, sun_dir_haze.z, sun_dir_haze.w);
    rt_gl::glUniform1f(rt_gl::glGetUniformLocation(pid, "u_sun_direct"), sun_direct);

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

void gfx_dispatch_sparse_clear(const GpuProgram& prog,
                               const GpuBuffer& sparse_ssbo,
                               const GpuTexture& depth_tex,
                               const GpuTexture& obj_id_tex,
                               int width,
                               int height) {
    if (!prog || !sparse_ssbo || !depth_tex || !obj_id_tex || width <= 0 || height <= 0) return;
    const GLuint pid = prog.id();
    rt_gl::glUseProgram(pid);
    rt_gl::glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 6, sparse_ssbo.id());
    rt_gl::glBindImageTexture(0, depth_tex.id(), 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32UI);
    rt_gl::glBindImageTexture(1, obj_id_tex.id(), 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32UI);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_width"), width);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_height"), height);
    const auto gx = static_cast<GLuint>((width + 7) / 8);
    const auto gy = static_cast<GLuint>((height + 7) / 8);
    rt_gl::glDispatchCompute(gx, gy, 1);
    rt_gl::glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_SHADER_STORAGE_BARRIER_BIT |
                           GL_TEXTURE_FETCH_BARRIER_BIT);
}

void gfx_dispatch_sparse_reproject(const GpuProgram& prog,
                                   const GpuBuffer& prev_ssbo,
                                   const GpuBuffer& cur_ssbo,
                                   const GpuTexture& prev_depth_tex,
                                   const GpuTexture& cur_depth_tex,
                                   const GpuTexture& prev_obj_id_tex,
                                   const GpuTexture& cur_obj_id_tex,
                                   const GpuCamera& prev_cam,
                                   const GpuCamera& cur_cam,
                                   int width,
                                   int height,
                                   int frame_seed) {
    if (!prog || !prev_ssbo || !cur_ssbo || !prev_depth_tex || !cur_depth_tex ||
        !prev_obj_id_tex || !cur_obj_id_tex || width <= 0 || height <= 0) {
        return;
    }
    const GLuint pid = prog.id();
    rt_gl::glUseProgram(pid);
    rt_gl::glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 6, prev_ssbo.id());
    rt_gl::glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 7, cur_ssbo.id());
    rt_gl::glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, prev_depth_tex.id());
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_prev_depth"), 0);
    rt_gl::glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, prev_obj_id_tex.id());
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_prev_obj_id"), 1);
    rt_gl::glBindImageTexture(0, cur_depth_tex.id(), 0, GL_FALSE, 0, GL_READ_WRITE, GL_R32UI);
    rt_gl::glBindImageTexture(1, cur_obj_id_tex.id(), 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32UI);

    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_width"), width);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_height"), height);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_frame_seed"), frame_seed);

    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_prev_cam_origin_fov"),
                       prev_cam.origin_fov.x, prev_cam.origin_fov.y, prev_cam.origin_fov.z, prev_cam.origin_fov.w);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_prev_cam_forward_aspect"),
                       prev_cam.forward_aspect.x, prev_cam.forward_aspect.y, prev_cam.forward_aspect.z, prev_cam.forward_aspect.w);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_prev_cam_right"),
                       prev_cam.right_pad.x, prev_cam.right_pad.y, prev_cam.right_pad.z, prev_cam.right_pad.w);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_prev_cam_up"),
                       prev_cam.up_pad.x, prev_cam.up_pad.y, prev_cam.up_pad.z, prev_cam.up_pad.w);

    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_cur_cam_origin_fov"),
                       cur_cam.origin_fov.x, cur_cam.origin_fov.y, cur_cam.origin_fov.z, cur_cam.origin_fov.w);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_cur_cam_forward_aspect"),
                       cur_cam.forward_aspect.x, cur_cam.forward_aspect.y, cur_cam.forward_aspect.z, cur_cam.forward_aspect.w);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_cur_cam_right"),
                       cur_cam.right_pad.x, cur_cam.right_pad.y, cur_cam.right_pad.z, cur_cam.right_pad.w);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_cur_cam_up"),
                       cur_cam.up_pad.x, cur_cam.up_pad.y, cur_cam.up_pad.z, cur_cam.up_pad.w);

    const auto gx = static_cast<GLuint>((width + 7) / 8);
    const auto gy = static_cast<GLuint>((height + 7) / 8);
    rt_gl::glDispatchCompute(gx, gy, 1);
    rt_gl::glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_SHADER_STORAGE_BARRIER_BIT |
                           GL_TEXTURE_FETCH_BARRIER_BIT);
}

void gfx_dispatch_sparse_scatter(const GpuProgram& prog,
                                 const GpuBuffer& sparse_ssbo,
                                 const GpuTexture& depth_tex,
                                 const GpuTexture& obj_id_tex,
                                 const GpuBuffer& sphere_ssbo,
                                 int sphere_count,
                                 const GpuBuffer& tri_ssbo,
                                 const GpuBuffer& tri_shade_ssbo,
                                 const GpuBuffer& bvh_ssbo,
                                 int bvh_node_count,
                                 const GpuBuffer& mat_ssbo,
                                 int material_count,
                                 const GpuBuffer& inst_ssbo,
                                 int tlas_root,
                                 const GpuTexture& tex_atlas,
                                 const GpuTexture* const detail_tex[3],
                                 const Vec4 detail_uv_rect[3],
                                 int detail_mat_index,
                                 const GpuCamera& cam,
                                 int width,
                                 int height,
                                 int grid_w,
                                 int grid_h,
                                 int frame_seed,
                                 int max_bounces,
                                 float sky_intensity,
                                 const Vec4& sun_dir_haze,
                                 float sun_direct,
                                 int dyn_bvh_root) {
    if (!prog || !sparse_ssbo || !depth_tex || !obj_id_tex || !sphere_ssbo || !tri_ssbo || !tri_shade_ssbo || !bvh_ssbo || !mat_ssbo || !inst_ssbo || !tex_atlas ||
        width <= 0 || height <= 0 || grid_w <= 0 || grid_h <= 0) {
        return;
    }
    const GLuint pid = prog.id();
    rt_gl::glUseProgram(pid);
    rt_gl::glBindImageTexture(0, depth_tex.id(), 0, GL_FALSE, 0, GL_READ_WRITE, GL_R32UI);
    rt_gl::glBindImageTexture(1, obj_id_tex.id(), 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32UI);
    rt_gl::glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, sphere_ssbo.id());
    rt_gl::glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, tri_ssbo.id());
    rt_gl::glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, bvh_ssbo.id());
    rt_gl::glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, mat_ssbo.id());
    rt_gl::glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, inst_ssbo.id());
    rt_gl::glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 6, sparse_ssbo.id());
    rt_gl::glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 7, tri_shade_ssbo.id());

    rt_gl::glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_atlas.id());
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_tex_atlas"), 0);
    rt_gl::glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, (detail_tex[0] && *detail_tex[0]) ? detail_tex[0]->id() : tex_atlas.id());
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_detail_tex"), 1);
    rt_gl::glActiveTexture(GL_TEXTURE0 + 2u);
    glBindTexture(GL_TEXTURE_2D, (detail_tex[1] && *detail_tex[1]) ? detail_tex[1]->id() : tex_atlas.id());
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_detail_tex1"), 2);
    rt_gl::glActiveTexture(GL_TEXTURE0 + 3u);
    glBindTexture(GL_TEXTURE_2D, (detail_tex[2] && *detail_tex[2]) ? detail_tex[2]->id() : tex_atlas.id());
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_detail_tex2"), 3);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_detail_rect"),
                       detail_uv_rect[0].x, detail_uv_rect[0].y, detail_uv_rect[0].z, detail_uv_rect[0].w);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_detail_rect1"),
                       detail_uv_rect[1].x, detail_uv_rect[1].y, detail_uv_rect[1].z, detail_uv_rect[1].w);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_detail_rect2"),
                       detail_uv_rect[2].x, detail_uv_rect[2].y, detail_uv_rect[2].z, detail_uv_rect[2].w);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_detail_mat"), detail_mat_index);

    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_sphere_count"), sphere_count);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_bvh_node_count"), bvh_node_count);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_material_count"), material_count);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_tlas_root"), tlas_root);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_dyn_bvh_root"), dyn_bvh_root);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_grid_w"), grid_w);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_grid_h"), grid_h);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_width"), width);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_height"), height);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_frame_seed"), frame_seed);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_max_bounces"), max_bounces);
    rt_gl::glUniform1f(rt_gl::glGetUniformLocation(pid, "u_sky_intensity"), sky_intensity);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_sun_dir_haze"),
                       sun_dir_haze.x, sun_dir_haze.y, sun_dir_haze.z, sun_dir_haze.w);
    rt_gl::glUniform1f(rt_gl::glGetUniformLocation(pid, "u_sun_direct"), sun_direct);

    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_cam_origin_fov"),
                       cam.origin_fov.x, cam.origin_fov.y, cam.origin_fov.z, cam.origin_fov.w);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_cam_forward_aspect"),
                       cam.forward_aspect.x, cam.forward_aspect.y, cam.forward_aspect.z, cam.forward_aspect.w);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_cam_right"),
                       cam.right_pad.x, cam.right_pad.y, cam.right_pad.z, cam.right_pad.w);
    rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_cam_up"),
                       cam.up_pad.x, cam.up_pad.y, cam.up_pad.z, cam.up_pad.w);

    const auto gx = static_cast<GLuint>((grid_w + 7) / 8);
    const auto gy = static_cast<GLuint>((grid_h + 7) / 8);
    rt_gl::glDispatchCompute(gx, gy, 1);
    rt_gl::glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_SHADER_STORAGE_BARRIER_BIT |
                           GL_TEXTURE_FETCH_BARRIER_BIT);
}

void gfx_dispatch_pull_ssbo(const GpuProgram& prog,
                            const GpuBuffer& sparse_ssbo,
                            const GpuTexture& dst_tex,
                            int src_w,
                            int src_h,
                            int dst_w,
                            int dst_h) {
    if (!prog || !sparse_ssbo || !dst_tex || src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0) return;
    const GLuint pid = prog.id();
    rt_gl::glUseProgram(pid);
    rt_gl::glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 6, sparse_ssbo.id());
    rt_gl::glBindImageTexture(0, dst_tex.id(), 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_src_w"), src_w);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_src_h"), src_h);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_dst_w"), dst_w);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_dst_h"), dst_h);
    const auto gx = static_cast<GLuint>((dst_w + 7) / 8);
    const auto gy = static_cast<GLuint>((dst_h + 7) / 8);
    rt_gl::glDispatchCompute(gx, gy, 1);
    rt_gl::glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
}

void gfx_dispatch_pull(const GpuProgram& prog,
                       const GpuTexture& src_tex,
                       const GpuTexture& dst_tex,
                       int src_w,
                       int src_h,
                       int dst_w,
                       int dst_h) {
    if (!prog || !src_tex || !dst_tex || src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0) return;
    const GLuint pid = prog.id();
    rt_gl::glUseProgram(pid);
    rt_gl::glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, src_tex.id());
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_src"), 0);
    rt_gl::glBindImageTexture(0, dst_tex.id(), 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_src_w"), src_w);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_src_h"), src_h);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_dst_w"), dst_w);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_dst_h"), dst_h);
    const auto gx = static_cast<GLuint>((dst_w + 7) / 8);
    const auto gy = static_cast<GLuint>((dst_h + 7) / 8);
    rt_gl::glDispatchCompute(gx, gy, 1);
    rt_gl::glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
}

void gfx_dispatch_pyr_bottom(const GpuProgram& prog,
                             const GpuTexture& io_tex,
                             int w,
                             int h) {
    if (!prog || !io_tex || w <= 0 || h <= 0 || w > 32 || h > 32) return;
    const GLuint pid = prog.id();
    rt_gl::glUseProgram(pid);
    rt_gl::glBindImageTexture(0, io_tex.id(), 0, GL_FALSE, 0, GL_READ_WRITE, GL_RGBA16F);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_w"), w);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_h"), h);
    rt_gl::glDispatchCompute(1, 1, 1);
    rt_gl::glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
}

void gfx_dispatch_push(const GpuProgram& prog,
                       const GpuTexture& coarse_tex,
                       const GpuTexture& dst_tex,
                       int dst_w,
                       int dst_h) {
    if (!prog || !coarse_tex || !dst_tex || dst_w <= 0 || dst_h <= 0) return;
    const GLuint pid = prog.id();
    rt_gl::glUseProgram(pid);
    rt_gl::glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, coarse_tex.id());
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_coarse"), 0);
    rt_gl::glBindImageTexture(0, dst_tex.id(), 0, GL_FALSE, 0, GL_READ_WRITE, GL_RGBA16F);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_dst_w"), dst_w);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_dst_h"), dst_h);
    const auto gx = static_cast<GLuint>((dst_w + 7) / 8);
    const auto gy = static_cast<GLuint>((dst_h + 7) / 8);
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

void gfx_blit_sparse_tonemapped(GfxContext& ctx,
                                const GpuProgram& present_prog,
                                const GpuBuffer& sparse_ssbo,
                                const GpuTexture& coarse_tex,
                                int src_w,
                                int src_h,
                                int fb_width,
                                int fb_height,
                                float exposure,
                                bool use_coarse,
                                const GpuTexture* depth_tex,
                                const GpuTexture* const decal_tex[3],
                                const Vec4 decal_rect[3],
                                const GpuCamera* cam,
                                bool decal_enabled,
                                const Vec4* hover_bld_box,
                                const Vec4* hover_bld_rot,
                                const Vec4* hover_bld_y,
                                bool hover_bld_enabled,
                                const GpuTexture* obj_id_tex,
                                uint32_t hover_bld_obj_id) {
    if (!present_prog || !sparse_ssbo || src_w <= 0 || src_h <= 0 ||
        fb_width <= 0 || fb_height <= 0) {
        return;
    }

    glViewport(0, 0, fb_width, fb_height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);

    const GLuint pid = present_prog.id();
    rt_gl::glUseProgram(pid);
    rt_gl::glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 6, sparse_ssbo.id());
    rt_gl::glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, coarse_tex ? coarse_tex.id() : 0u);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_coarse"), 0);
    rt_gl::glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, (depth_tex && *depth_tex) ? depth_tex->id() : 0u);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_depth"), 1);
    rt_gl::glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + 5));
    glBindTexture(GL_TEXTURE_2D, (obj_id_tex && *obj_id_tex) ? obj_id_tex->id() : 0u);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_obj_id"), 5);

    static constexpr const char* kDecalTexUniforms[3] = {"u_decal_tex0", "u_decal_tex1", "u_decal_tex2"};
    static constexpr const char* kDecalRectUniforms[3] = {"u_decal_rect0", "u_decal_rect1", "u_decal_rect2"};
    for (int r = 0; r < 3; ++r) {
        rt_gl::glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + 2 + r));
        const GLuint tid = (decal_tex && decal_tex[r] && *decal_tex[r]) ? decal_tex[r]->id() : 0u;
        glBindTexture(GL_TEXTURE_2D, tid);
        rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, kDecalTexUniforms[r]), 2 + r);
        const Vec4 dr = (decal_rect && tid != 0u) ? decal_rect[r] : Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, kDecalRectUniforms[r]), dr.x, dr.y, dr.z, dr.w);
    }
    rt_gl::glActiveTexture(GL_TEXTURE0);

    const bool use_decals = decal_enabled && depth_tex && *depth_tex && cam != nullptr;
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_decal_enabled"), use_decals ? 1 : 0);
    const bool use_hb = hover_bld_enabled && obj_id_tex != nullptr && *obj_id_tex &&
                          (hover_bld_obj_id > 0u || (hover_bld_box != nullptr && hover_bld_rot != nullptr)) &&
                          depth_tex && *depth_tex && cam != nullptr;
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_hover_bld_enabled"), use_hb ? 1 : 0);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_hover_bld_obj_id"),
                       use_hb ? static_cast<int>(hover_bld_obj_id) : 0);
    if (use_hb) {
        const Vec4 hbb = hover_bld_box ? *hover_bld_box : Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        const Vec4 hbr = hover_bld_rot ? *hover_bld_rot : Vec4{1.0f, 0.0f, 0.015f, 0.0f};
        rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_hover_bld_box"),
                           hbb.x, hbb.y, hbb.z, hbb.w);
        rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_hover_bld_rot"),
                           hbr.x, hbr.y, hbr.z, hbr.w);
        const Vec4 hby = hover_bld_y ? *hover_bld_y : Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_hover_bld_y"),
                           hby.x, hby.y, hby.z, hby.w);
    }
    if (cam != nullptr) {
        rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_cam_origin_fov"),
                           cam->origin_fov.x, cam->origin_fov.y, cam->origin_fov.z, cam->origin_fov.w);
        rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_cam_forward_aspect"),
                           cam->forward_aspect.x, cam->forward_aspect.y, cam->forward_aspect.z, cam->forward_aspect.w);
        rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_cam_right"),
                           cam->right_pad.x, cam->right_pad.y, cam->right_pad.z, cam->right_pad.w);
        rt_gl::glUniform4f(rt_gl::glGetUniformLocation(pid, "u_cam_up"),
                           cam->up_pad.x, cam->up_pad.y, cam->up_pad.z, cam->up_pad.w);
    }

    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_width"), src_w);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_height"), src_h);
    rt_gl::glUniform1f(rt_gl::glGetUniformLocation(pid, "u_exposure"), exposure);
    rt_gl::glUniform1i(rt_gl::glGetUniformLocation(pid, "u_use_coarse"), (use_coarse && coarse_tex) ? 1 : 0);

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
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, w, h, 0, GL_RED, GL_UNSIGNED_BYTE, alpha_pixels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    ctx.ui_font_tex.reset(tex);
}

void gfx_update_ui_font_region(GfxContext& ctx, int x, int y, int w, int h, std::span<const uint8_t> alpha_pixels) {
    if (!ctx.ui_font_tex || w <= 0 || h <= 0) return;
    if (alpha_pixels.size() < static_cast<size_t>(w) * static_cast<size_t>(h)) return;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glBindTexture(GL_TEXTURE_2D, ctx.ui_font_tex.id());
    glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, GL_RED, GL_UNSIGNED_BYTE, alpha_pixels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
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
