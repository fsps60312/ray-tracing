#include "render_egl.h"

#if defined(RT_USE_EGL) || defined(_WIN32)
#define RT_HAS_HEADLESS_GL 1
#endif

#ifdef RT_HAS_HEADLESS_GL
#include "gfx/gl_defs.h"
#include "tracer/shader_sources.h"

#if defined(RT_USE_EGL)
#include <EGL/egl.h>
#include <EGL/eglext.h>
#elif defined(_WIN32)
#ifndef WGL_CONTEXT_MAJOR_VERSION_ARB
#define WGL_CONTEXT_MAJOR_VERSION_ARB     0x2091
#define WGL_CONTEXT_MINOR_VERSION_ARB     0x2092
#define WGL_CONTEXT_PROFILE_MASK_ARB      0x9126
#define WGL_CONTEXT_CORE_PROFILE_BIT_ARB  0x00000001
#endif
typedef HGLRC(WINAPI* RT_PFNWGLCREATECONTEXTATTRIBSARBPROC)(HDC, HGLRC, const int*);
#endif

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string_view>
#include <type_traits>
#include <vector>
#endif

namespace rt::cli {

#ifdef RT_HAS_HEADLESS_GL
namespace {

constexpr int kSamplesPerPass = 8;
constexpr int kDataTexWidth = 1024;

[[nodiscard]] bool is_software_renderer(std::string_view name) noexcept {
    std::string lower;
    lower.reserve(name.size());
    for (const char ch : name) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return lower.find("llvmpipe") != std::string::npos ||
           lower.find("softpipe") != std::string::npos ||
           lower.find("swrast") != std::string::npos ||
           lower.find("swiftshader") != std::string::npos ||
           lower.find("gdi generic") != std::string::npos;
}

#if defined(_WIN32) && !defined(RT_USE_EGL)
[[nodiscard]] void* load_gl_proc(const char* name, HMODULE gl_mod) noexcept {
    PROC p = wglGetProcAddress(name);
    const uintptr_t pv = reinterpret_cast<uintptr_t>(p);
    if (pv == 0u || pv == 1u || pv == 2u || pv == 3u || pv == static_cast<uintptr_t>(-1)) {
        if (gl_mod) {
            p = GetProcAddress(gl_mod, name);
        } else {
            p = nullptr;
        }
    }
    return reinterpret_cast<void*>(p);
}
#endif

struct EglGlFuncs {
#define RT_EGL_DECL(ret, name, args) ret (APIENTRY *name) args = nullptr;
    RT_GL_COMMON_FUNCS(RT_EGL_DECL)
    RT_GL_FBO_FUNCS(RT_EGL_DECL)
    RT_GL_COMPUTE_FUNCS(RT_EGL_DECL)
#undef RT_EGL_DECL

    [[nodiscard]] bool load(bool need_compute) noexcept {
        bool ok = true;
#if defined(_WIN32) && !defined(RT_USE_EGL)
        HMODULE gl_mod = GetModuleHandleA("opengl32.dll");
#endif
        const auto fetch = [&](auto& fn, const char* name, bool required) {
            using FnType = std::remove_reference_t<decltype(fn)>;
#if defined(RT_USE_EGL)
            fn = reinterpret_cast<FnType>(eglGetProcAddress(name));
#elif defined(_WIN32)
            fn = reinterpret_cast<FnType>(load_gl_proc(name, gl_mod));
#endif
            if (required && !fn) {
                std::fprintf(stderr, "[render_cli] Missing GL function: %s\n", name);
                ok = false;
            }
        };
#define RT_EGL_LOAD_REQ(ret, name, args) fetch(name, #name, true);
#define RT_EGL_LOAD_CMP(ret, name, args) fetch(name, #name, need_compute);
        RT_GL_COMMON_FUNCS(RT_EGL_LOAD_REQ)
        RT_GL_FBO_FUNCS(RT_EGL_LOAD_REQ)
        RT_GL_COMPUTE_FUNCS(RT_EGL_LOAD_CMP)
#undef RT_EGL_LOAD_REQ
#undef RT_EGL_LOAD_CMP
        return ok;
    }
};

[[nodiscard]] GLuint create_rgba32f_data_tex(const void* data, size_t vec4_count) {
    const size_t safe_count = std::max(vec4_count, size_t{1});
    const int tex_h = static_cast<int>((safe_count + static_cast<size_t>(kDataTexWidth) - 1u) /
                                       static_cast<size_t>(kDataTexWidth));
    std::vector<float> padded(static_cast<size_t>(kDataTexWidth) * static_cast<size_t>(tex_h) * 4u, 0.0f);
    if (data && vec4_count > 0u) {
        std::memcpy(padded.data(), data, vec4_count * 4u * sizeof(float));
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, kDataTexWidth, tex_h, 0, GL_RGBA, GL_FLOAT, padded.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

void bind_common_scene_uniforms(const EglGlFuncs& gl,
                                GLuint prog,
                                const Scene& scene,
                                const GpuCamera& cam,
                                int max_bounces) {
    gl.glUniform1i(gl.glGetUniformLocation(prog, "u_sphere_count"), static_cast<GLint>(scene.spheres.size()));
    gl.glUniform1i(gl.glGetUniformLocation(prog, "u_bvh_node_count"), static_cast<GLint>(scene.bvh_nodes.size()));
    gl.glUniform1i(gl.glGetUniformLocation(prog, "u_material_count"), static_cast<GLint>(scene.materials.size()));
    gl.glUniform1i(gl.glGetUniformLocation(prog, "u_tlas_root"), static_cast<GLint>(scene.tlas_root));
    gl.glUniform1i(gl.glGetUniformLocation(prog, "u_max_bounces"), max_bounces);
    gl.glUniform1f(gl.glGetUniformLocation(prog, "u_sky_intensity"), scene.sky_intensity);
    gl.glUniform4f(gl.glGetUniformLocation(prog, "u_sun_dir_haze"),
                   scene.sun_dir.x, scene.sun_dir.y, scene.sun_dir.z, scene.haze_density);
    gl.glUniform1f(gl.glGetUniformLocation(prog, "u_sun_direct"), scene.sun_direct);
    gl.glUniform4f(gl.glGetUniformLocation(prog, "u_cam_origin_fov"),
                   cam.origin_fov.x, cam.origin_fov.y, cam.origin_fov.z, cam.origin_fov.w);
    gl.glUniform4f(gl.glGetUniformLocation(prog, "u_cam_forward_aspect"),
                   cam.forward_aspect.x, cam.forward_aspect.y, cam.forward_aspect.z, cam.forward_aspect.w);
    gl.glUniform4f(gl.glGetUniformLocation(prog, "u_cam_right"),
                   cam.right_pad.x, cam.right_pad.y, cam.right_pad.z, cam.right_pad.w);
    gl.glUniform4f(gl.glGetUniformLocation(prog, "u_cam_up"),
                   cam.up_pad.x, cam.up_pad.y, cam.up_pad.z, cam.up_pad.w);
    const auto& r0 = scene.detail_rings[0].uv_rect;
    const auto& r1 = scene.detail_rings[1].uv_rect;
    const auto& r2 = scene.detail_rings[2].uv_rect;
    gl.glUniform4f(gl.glGetUniformLocation(prog, "u_detail_rect"), r0.x, r0.y, r0.z, r0.w);
    gl.glUniform4f(gl.glGetUniformLocation(prog, "u_detail_rect1"), r1.x, r1.y, r1.z, r1.w);
    gl.glUniform4f(gl.glGetUniformLocation(prog, "u_detail_rect2"), r2.x, r2.y, r2.z, r2.w);
    gl.glUniform1i(gl.glGetUniformLocation(prog, "u_detail_mat"), scene.detail_mat_index);
}

} // namespace

struct HeadlessEglContext::Impl {
#if defined(RT_USE_EGL)
    EGLDisplay dpy = EGL_NO_DISPLAY;
    EGLContext ctx = EGL_NO_CONTEXT;
    EGLSurface surf = EGL_NO_SURFACE;
#elif defined(_WIN32)
    HWND hwnd = nullptr;
    HDC hdc = nullptr;
    HGLRC hglrc = nullptr;
    HINSTANCE hinstance = nullptr;
    bool class_registered = false;
#endif
    bool has_compute = false;
    bool device_lost = false;
    std::string renderer;
    EglGlFuncs gl{};

    struct PersistentState {
        // Compute path
        GLuint c_prog = 0;
        GLuint c_sph_b = 0;
        GLuint c_tri_b = 0;
        GLuint c_tri_shade_b = 0;
        GLuint c_bvh_b = 0;
        GLuint c_mat_b = 0;
        GLuint c_inst_b = 0;
        GLint c_u_start = -1;
        GLint c_u_count = -1;
        int c_samples_per_pass = kSamplesPerPass;
        bool c_init = false;

        // Fragment FBO fallback path
        GLuint f_prog = 0;
        GLuint f_vao = 0;
        GLuint f_sph_t = 0;
        GLuint f_tri_t = 0;
        GLuint f_bvh_t = 0;
        GLuint f_mat_t = 0;
        GLuint f_inst_t = 0;
        GLint f_u_start = -1;
        GLint f_u_count = -1;
        int f_samples_per_pass = kSamplesPerPass;
        bool f_init = false;

        // Shared textures / framebuffer
        GLuint atlas_tex = 0;
        GLuint detail_tex[Scene::kDetailRingCount]{0, 0, 0};
        GLuint accum_tex = 0;
        GLuint fbo = 0;
        int accum_w = 0;
        int accum_h = 0;
        int detail_w[Scene::kDetailRingCount]{0, 0, 0};
        int detail_h[Scene::kDetailRingCount]{0, 0, 0};
        const Scene* last_scene = nullptr;

        void release(const EglGlFuncs& g) noexcept {
            if (fbo) { g.glDeleteFramebuffers(1, &fbo); fbo = 0; }
            if (accum_tex) { glDeleteTextures(1, &accum_tex); accum_tex = 0; }
            if (atlas_tex) { glDeleteTextures(1, &atlas_tex); atlas_tex = 0; }
            for (int r = 0; r < Scene::kDetailRingCount; ++r) {
                if (detail_tex[r]) { glDeleteTextures(1, &detail_tex[r]); detail_tex[r] = 0; }
                detail_w[r] = detail_h[r] = 0;
            }
            if (c_sph_b) { g.glDeleteBuffers(1, &c_sph_b); c_sph_b = 0; }
            if (c_tri_b) { g.glDeleteBuffers(1, &c_tri_b); c_tri_b = 0; }
            if (c_tri_shade_b) { g.glDeleteBuffers(1, &c_tri_shade_b); c_tri_shade_b = 0; }
            if (c_bvh_b) { g.glDeleteBuffers(1, &c_bvh_b); c_bvh_b = 0; }
            if (c_mat_b) { g.glDeleteBuffers(1, &c_mat_b); c_mat_b = 0; }
            if (c_inst_b) { g.glDeleteBuffers(1, &c_inst_b); c_inst_b = 0; }
            if (c_prog) { g.glDeleteProgram(c_prog); c_prog = 0; }
            if (f_sph_t) { glDeleteTextures(1, &f_sph_t); f_sph_t = 0; }
            if (f_tri_t) { glDeleteTextures(1, &f_tri_t); f_tri_t = 0; }
            if (f_bvh_t) { glDeleteTextures(1, &f_bvh_t); f_bvh_t = 0; }
            if (f_mat_t) { glDeleteTextures(1, &f_mat_t); f_mat_t = 0; }
            if (f_inst_t) { glDeleteTextures(1, &f_inst_t); f_inst_t = 0; }
            if (f_vao) { g.glDeleteVertexArrays(1, &f_vao); f_vao = 0; }
            if (f_prog) { g.glDeleteProgram(f_prog); f_prog = 0; }
            accum_w = accum_h = 0;
            c_init = f_init = false;
            last_scene = nullptr;
        }
    };
    PersistentState ps{};

    ~Impl() noexcept { destroy(); }

    void destroy() noexcept {
#if defined(RT_USE_EGL)
        if (device_lost) {
            // Skip Mesa D3D12 teardown after WDDM device reset to avoid hanging in eglTerminate().
            dpy = EGL_NO_DISPLAY;
            ctx = EGL_NO_CONTEXT;
            surf = EGL_NO_SURFACE;
            return;
        }
        if (dpy != EGL_NO_DISPLAY) {
            ps.release(gl);
            eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (surf != EGL_NO_SURFACE) eglDestroySurface(dpy, surf);
            if (ctx != EGL_NO_CONTEXT) eglDestroyContext(dpy, ctx);
            eglTerminate(dpy);
            dpy = EGL_NO_DISPLAY;
            ctx = EGL_NO_CONTEXT;
            surf = EGL_NO_SURFACE;
        }
#elif defined(_WIN32)
        if (hglrc) {
            if (!device_lost) ps.release(gl);
            wglMakeCurrent(nullptr, nullptr);
            wglDeleteContext(hglrc);
            hglrc = nullptr;
        }
        if (hdc && hwnd) {
            ReleaseDC(hwnd, hdc);
            hdc = nullptr;
        }
        if (hwnd) {
            DestroyWindow(hwnd);
            hwnd = nullptr;
        }
        if (class_registered && hinstance) {
            UnregisterClassA("RtHeadlessGlClass", hinstance);
            class_registered = false;
        }
#endif
    }
};

HeadlessEglContext::HeadlessEglContext() = default;
HeadlessEglContext::~HeadlessEglContext() noexcept = default;

bool HeadlessEglContext::init(bool allow_software) {
    auto impl = std::make_unique<Impl>();
#if defined(RT_USE_EGL)
    auto get_plat_dpy = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
        eglGetProcAddress("eglGetPlatformDisplayEXT"));
    auto query_devs = reinterpret_cast<PFNEGLQUERYDEVICESEXTPROC>(
        eglGetProcAddress("eglQueryDevicesEXT"));

    std::vector<EGLDisplay> candidates;
    if (query_devs && get_plat_dpy) {
        EGLDeviceEXT devs[8]{};
        EGLint nd = 0;
        if (query_devs(8, devs, &nd) && nd > 0) {
            for (int i = 0; i < nd; ++i) {
                EGLDisplay cand = get_plat_dpy(EGL_PLATFORM_DEVICE_EXT, devs[i], nullptr);
                if (cand != EGL_NO_DISPLAY) candidates.push_back(cand);
            }
        }
    }
    if (get_plat_dpy) {
        EGLDisplay cand = get_plat_dpy(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
        if (cand != EGL_NO_DISPLAY) candidates.push_back(cand);
    }

    for (EGLDisplay cand : candidates) {
        EGLint maj = 0, min = 0;
        if (!eglInitialize(cand, &maj, &min)) continue;
        if (!eglBindAPI(EGL_OPENGL_API)) {
            eglTerminate(cand);
            continue;
        }
        const EGLint cfg_attr[] = {
            EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
            EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT,
            EGL_NONE
        };
        EGLConfig cfg = nullptr;
        EGLint nc = 0;
        if (!eglChooseConfig(cand, cfg_attr, &cfg, 1, &nc) || nc == 0) {
            eglTerminate(cand);
            continue;
        }

        constexpr int kVersions[2][2] = {{4, 3}, {3, 3}};
        for (const auto& ver : kVersions) {
            const EGLint ctx_attr[] = {
                EGL_CONTEXT_MAJOR_VERSION, ver[0],
                EGL_CONTEXT_MINOR_VERSION, ver[1],
                EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
                EGL_NONE
            };
            EGLContext c = eglCreateContext(cand, cfg, EGL_NO_CONTEXT, ctx_attr);
            if (!c) continue;

            EGLSurface s = EGL_NO_SURFACE;
            if (!eglMakeCurrent(cand, EGL_NO_SURFACE, EGL_NO_SURFACE, c)) {
                const EGLint pb_attr[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
                s = eglCreatePbufferSurface(cand, cfg, pb_attr);
                if (s == EGL_NO_SURFACE || !eglMakeCurrent(cand, s, s, c)) {
                    if (s != EGL_NO_SURFACE) eglDestroySurface(cand, s);
                    eglDestroyContext(cand, c);
                    continue;
                }
            }

            const char* r = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
            const std::string r_str = r ? r : "unknown";
            if (!allow_software && is_software_renderer(r_str)) {
                eglMakeCurrent(cand, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
                if (s != EGL_NO_SURFACE) eglDestroySurface(cand, s);
                eglDestroyContext(cand, c);
                break;
            }

            const bool compute = (ver[0] > 4) || (ver[0] == 4 && ver[1] >= 3);
            if (!impl->gl.load(compute)) {
                eglMakeCurrent(cand, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
                if (s != EGL_NO_SURFACE) eglDestroySurface(cand, s);
                eglDestroyContext(cand, c);
                continue;
            }
            impl->dpy = cand;
            impl->ctx = c;
            impl->surf = s;
            impl->has_compute = compute;
            impl->renderer = r_str;
            impl_ = std::move(impl);
            return true;
        }
        eglTerminate(cand);
    }
    return false;
#elif defined(_WIN32)
    impl->hinstance = GetModuleHandleA(nullptr);
    WNDCLASSA wc{};
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = impl->hinstance;
    wc.lpszClassName = "RtHeadlessGlClass";
    if (!RegisterClassA(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }
    impl->class_registered = true;
    impl->hwnd = CreateWindowExA(
        0, "RtHeadlessGlClass", "rt_headless_gl",
        WS_OVERLAPPEDWINDOW, 0, 0, 1, 1,
        nullptr, nullptr, impl->hinstance, nullptr);
    if (!impl->hwnd) return false;
    impl->hdc = GetDC(impl->hwnd);
    if (!impl->hdc) return false;

    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.cStencilBits = 8;
    pfd.iLayerType = PFD_MAIN_PLANE;

    const int pf = ChoosePixelFormat(impl->hdc, &pfd);
    if (pf == 0 || !SetPixelFormat(impl->hdc, pf, &pfd)) return false;

    HGLRC legacy = wglCreateContext(impl->hdc);
    if (!legacy || !wglMakeCurrent(impl->hdc, legacy)) {
        if (legacy) wglDeleteContext(legacy);
        return false;
    }

    auto create_ctx_attribs = reinterpret_cast<RT_PFNWGLCREATECONTEXTATTRIBSARBPROC>(
        wglGetProcAddress("wglCreateContextAttribsARB"));
    HGLRC chosen = nullptr;
    bool compute = false;
    if (create_ctx_attribs) {
        constexpr int kVersions[2][2] = {{4, 3}, {3, 3}};
        for (const auto& ver : kVersions) {
            const int attribs[] = {
                WGL_CONTEXT_MAJOR_VERSION_ARB, ver[0],
                WGL_CONTEXT_MINOR_VERSION_ARB, ver[1],
                WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
                0
            };
            HGLRC c = create_ctx_attribs(impl->hdc, nullptr, attribs);
            if (c) {
                chosen = c;
                compute = (ver[0] > 4) || (ver[0] == 4 && ver[1] >= 3);
                break;
            }
        }
    }
    if (!chosen) return false;

    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(legacy);
    if (!wglMakeCurrent(impl->hdc, chosen)) {
        wglDeleteContext(chosen);
        return false;
    }
    impl->hglrc = chosen;

    const char* r = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    const std::string r_str = r ? r : "unknown";
    if (!allow_software && is_software_renderer(r_str)) return false;
    if (!impl->gl.load(compute)) return false;

    impl->has_compute = compute;
    impl->renderer = r_str;
    impl_ = std::move(impl);
    return true;
#endif
}

bool HeadlessEglContext::available() const noexcept { return static_cast<bool>(impl_); }
bool HeadlessEglContext::has_compute() const noexcept { return impl_ && impl_->has_compute; }
const std::string& HeadlessEglContext::renderer() const noexcept {
    static const std::string kEmpty{};
    return impl_ ? impl_->renderer : kEmpty;
}

std::optional<std::vector<Vec3>> render_scene_gpu_session(
    HeadlessEglContext& egl,
    Scene& scene,
    int width,
    int height,
    int spp,
    int max_bounces,
    std::string& out_mode_label,
    bool quiet_progress,
    const PreviewCallback& on_preview,
    double preview_interval_s) {
    if (!egl.impl_ || egl.impl_->device_lost) return std::nullopt;
    const auto& gl = egl.impl_->gl;
    auto& ps = egl.impl_->ps;
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    const GpuCamera cam = scene.camera.compute_gpu_camera(aspect);

    const size_t pixel_count = static_cast<size_t>(width) * static_cast<size_t>(height);
    std::vector<float> rgba(pixel_count * 4u, 0.0f);
    std::vector<Vec3> preview_buf;
    if (on_preview) preview_buf.resize(pixel_count);
    const double safe_interval = std::max(0.3, preview_interval_s);
    const auto emit_preview = [&](int completed) {
        if (!on_preview || completed <= 0) return;
        glFinish();
        glReadPixels(0, 0, width, height, GL_RGBA, GL_FLOAT, rgba.data());
        const float inv = 1.0f / static_cast<float>(completed);
        for (size_t i = 0; i < pixel_count; ++i) {
            preview_buf[i] = Vec3{rgba[i * 4u + 0u] * inv,
                                  rgba[i * 4u + 1u] * inv,
                                  rgba[i * 4u + 2u] * inv};
        }
        on_preview(completed, spp, preview_buf);
    };

    const bool scene_changed = (ps.last_scene != &scene);

    // Ensure shared atlas texture is uploaded only when changed.
    if (!ps.atlas_tex || scene_changed || scene.atlas_dirty) {
        if (ps.atlas_tex) glDeleteTextures(1, &ps.atlas_tex);
        ps.atlas_tex = gl_util::create_rgba8_texture(scene.atlas_width, scene.atlas_height, scene.atlas_rgba);
        scene.atlas_dirty = false;
    }

    // Update 3-ring ground detail clipmap in-place via glTexSubImage2D when dimensions match.
    for (int r = 0; r < Scene::kDetailRingCount; ++r) {
        auto& ring = scene.detail_rings[static_cast<size_t>(r)];
        if (!ps.detail_tex[r] || scene_changed || ring.dirty) {
            if (ps.detail_tex[r] && ring.width == ps.detail_w[r] && ring.height == ps.detail_h[r]) {
                glBindTexture(GL_TEXTURE_2D, ps.detail_tex[r]);
                glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, ps.detail_w[r], ps.detail_h[r],
                                GL_RGBA, GL_UNSIGNED_BYTE, ring.rgba.data());
                glBindTexture(GL_TEXTURE_2D, 0);
            } else {
                if (ps.detail_tex[r]) glDeleteTextures(1, &ps.detail_tex[r]);
                ps.detail_tex[r] = gl_util::create_rgba8_texture(ring.width, ring.height, ring.rgba);
                ps.detail_w[r] = ring.width;
                ps.detail_h[r] = ring.height;
            }
            ring.dirty = false;
        }
    }

    // Ensure accumulation texture & FBO match requested resolution.
    if (!ps.accum_tex || ps.accum_w != width || ps.accum_h != height) {
        if (ps.accum_tex) glDeleteTextures(1, &ps.accum_tex);
        glGenTextures(1, &ps.accum_tex);
        glBindTexture(GL_TEXTURE_2D, ps.accum_tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, width, height, 0, GL_RGBA, GL_FLOAT, nullptr);
        glBindTexture(GL_TEXTURE_2D, 0);
        ps.accum_w = width;
        ps.accum_h = height;
        if (!ps.fbo) gl.glGenFramebuffers(1, &ps.fbo);
        gl.glBindFramebuffer(GL_FRAMEBUFFER, ps.fbo);
        gl.glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ps.accum_tex, 0);
    } else {
        gl.glBindFramebuffer(GL_FRAMEBUFFER, ps.fbo);
    }

    if (egl.impl_->has_compute) {
        if (!ps.c_init) {
            const std::string compute_src = shaders::build_compute_batch_shader();
            const GLuint cs = gl_util::compile_shader(gl, GL_COMPUTE_SHADER, compute_src, "render_cli");
            if (!cs) return std::nullopt;
            const GLuint prog = gl_util::link_program(gl, cs, 0, "render_cli");
            gl.glDeleteShader(cs);
            if (!prog) return std::nullopt;
            ps.c_prog = prog;
            gl.glGenBuffers(1, &ps.c_sph_b);
            gl.glGenBuffers(1, &ps.c_tri_b);
            gl.glGenBuffers(1, &ps.c_tri_shade_b);
            gl.glGenBuffers(1, &ps.c_bvh_b);
            gl.glGenBuffers(1, &ps.c_mat_b);
            gl.glGenBuffers(1, &ps.c_inst_b);
            ps.c_u_start = gl.glGetUniformLocation(ps.c_prog, "u_sample_start");
            ps.c_u_count = gl.glGetUniformLocation(ps.c_prog, "u_sample_count");
            ps.c_samples_per_pass = (scene.triangles.size() > 500000u) ? 1 :
                                    (scene.triangles.size() > 300000u) ? 2 :
                                    (scene.triangles.size() > 50000u) ? 4 : kSamplesPerPass;
            ps.c_init = true;
        }

        auto upload_ssbo = [&](GLuint buf, const void* data, size_t bytes, size_t min_bytes) {
            gl.glBindBuffer(GL_SHADER_STORAGE_BUFFER, buf);
            if (bytes > 0u) {
                gl.glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(bytes), data, GL_DYNAMIC_DRAW);
            } else {
                std::vector<uint8_t> z(min_bytes, 0u);
                gl.glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(z.size()), z.data(), GL_DYNAMIC_DRAW);
            }
        };

        if (scene_changed || scene.dirty) {
            struct TriGeom { Vec4 v0_u0, e1_v0, e2_u1; };
            struct TriShade { Vec4 n0_v1, n1_u2, n2_v2, mat_pad; };
            const size_t nt = scene.triangles.size();
            std::vector<TriGeom> t_geom(nt);
            std::vector<TriShade> t_shade(nt);
            for (size_t i = 0u; i < nt; ++i) {
                const auto& t = scene.triangles[i];
                t_geom[i] = TriGeom{t.v0_u0, t.e1_v0, t.e2_u1};
                t_shade[i] = TriShade{t.n0_v1, t.n1_u2, t.n2_v2, t.mat_pad};
            }
            upload_ssbo(ps.c_sph_b, scene.spheres.data(), scene.spheres.size() * sizeof(GpuSphere), sizeof(GpuSphere));
            upload_ssbo(ps.c_tri_b, t_geom.data(), t_geom.size() * sizeof(TriGeom), sizeof(TriGeom));
            upload_ssbo(ps.c_tri_shade_b, t_shade.data(), t_shade.size() * sizeof(TriShade), sizeof(TriShade));
            upload_ssbo(ps.c_bvh_b, scene.bvh_nodes.data(), scene.bvh_nodes.size() * sizeof(GpuBvhNode), sizeof(GpuBvhNode));
            upload_ssbo(ps.c_mat_b, scene.materials.data(), scene.materials.size() * sizeof(GpuMaterial), sizeof(GpuMaterial));
            upload_ssbo(ps.c_inst_b, scene.instances.data(), scene.instances.size() * sizeof(GpuInstance), sizeof(GpuInstance));
            scene.dirty = false;
            scene.materials_dirty = false;
        } else if (scene.materials_dirty) {
            upload_ssbo(ps.c_mat_b, scene.materials.data(), scene.materials.size() * sizeof(GpuMaterial), sizeof(GpuMaterial));
            scene.materials_dirty = false;
        }
        ps.last_scene = &scene;

        glDisable(GL_BLEND);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        gl.glUseProgram(ps.c_prog);
        gl.glBindImageTexture(0, ps.accum_tex, 0, GL_FALSE, 0, GL_READ_WRITE, GL_RGBA32F);
        gl.glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, ps.c_sph_b);
        gl.glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, ps.c_tri_b);
        gl.glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 3, ps.c_bvh_b);
        gl.glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 4, ps.c_mat_b);
        gl.glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 5, ps.c_inst_b);
        gl.glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 7, ps.c_tri_shade_b);
        gl.glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, ps.atlas_tex);
        gl.glUniform1i(gl.glGetUniformLocation(ps.c_prog, "u_tex_atlas"), 0);
        gl.glActiveTexture(GL_TEXTURE0 + 1u);
        glBindTexture(GL_TEXTURE_2D, ps.detail_tex[0]);
        gl.glUniform1i(gl.glGetUniformLocation(ps.c_prog, "u_detail_tex"), 1);
        gl.glActiveTexture(GL_TEXTURE0 + 2u);
        glBindTexture(GL_TEXTURE_2D, ps.detail_tex[1]);
        gl.glUniform1i(gl.glGetUniformLocation(ps.c_prog, "u_detail_tex1"), 2);
        gl.glActiveTexture(GL_TEXTURE0 + 3u);
        glBindTexture(GL_TEXTURE_2D, ps.detail_tex[2]);
        gl.glUniform1i(gl.glGetUniformLocation(ps.c_prog, "u_detail_tex2"), 3);
        bind_common_scene_uniforms(gl, ps.c_prog, scene, cam, max_bounces);

        constexpr int kMaxComputePass = 16;
        int& samples_per_pass = ps.c_samples_per_pass;
        const auto gx = static_cast<GLuint>((width + 7) / 8);
        const auto gy = static_cast<GLuint>((height + 7) / 8);
        const auto t_start = std::chrono::steady_clock::now();
        auto last_report = t_start;
        auto last_preview = t_start;
        for (int s = 0; s < spp; ) {
            const int batch = std::min(samples_per_pass, spp - s);
            const auto pass_t0 = std::chrono::steady_clock::now();
            gl.glUniform1i(ps.c_u_start, s);
            gl.glUniform1i(ps.c_u_count, batch);
            gl.glDispatchCompute(gx, gy, 1);
            gl.glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
            glFinish();
            const auto now = std::chrono::steady_clock::now();
            const double pass_s = std::chrono::duration<double>(now - pass_t0).count();
            s += batch;
            if (batch == samples_per_pass) {
                if (pass_s < 0.15 && samples_per_pass < kMaxComputePass) {
                    samples_per_pass = std::min(samples_per_pass * 2, kMaxComputePass);
                } else if (pass_s > 0.45 && samples_per_pass > 1) {
                    samples_per_pass = std::max(samples_per_pass / 2, 1);
                }
            }
            const int completed = s;
            if (!quiet_progress) {
                const double since = std::chrono::duration<double>(now - last_report).count();
                if (since >= 1.5 || (completed == spp && spp >= 32)) {
                    const double elapsed = std::chrono::duration<double>(now - t_start).count();
                    const double pct = 100.0 * static_cast<double>(completed) / static_cast<double>(spp);
                    const double eta = (completed > 0) ? elapsed * static_cast<double>(spp - completed) / static_cast<double>(completed) : 0.0;
                    std::printf("[progress] stage=render_gpu done=%d total=%d pct=%.1f elapsed_s=%.1f eta_s=%.1f label=GPU %d/%d spp\n",
                                completed, spp, pct, elapsed, eta, completed, spp);
                    std::fflush(stdout);
                    last_report = now;
                }
            }
            if (on_preview && completed < spp &&
                std::chrono::duration<double>(now - last_preview).count() >= safe_interval) {
                emit_preview(completed);
                last_preview = now;
            }
        }
        glFinish();
        glReadPixels(0, 0, width, height, GL_RGBA, GL_FLOAT, rgba.data());
        const GLenum err = glGetError();
        if (err != GL_NO_ERROR) {
            std::fprintf(stderr, "[render_cli] WARN: GL error 0x%x after readback; falling back to CPU\n",
                         static_cast<unsigned>(err));
            egl.impl_->device_lost = true;
            return std::nullopt;
        }
        out_mode_label = "GL Compute";
    } else {
        if (!ps.f_init) {
            const std::string vs_src = shaders::build_fullscreen_vert_330();
            const std::string fs_src = shaders::build_fragment_batch_shader();
            const GLuint vs = gl_util::compile_shader(gl, GL_VERTEX_SHADER, vs_src, "render_cli");
            const GLuint fs = gl_util::compile_shader(gl, GL_FRAGMENT_SHADER, fs_src, "render_cli");
            if (!vs || !fs) {
                if (vs) gl.glDeleteShader(vs);
                if (fs) gl.glDeleteShader(fs);
                return std::nullopt;
            }
            const GLuint prog = gl_util::link_program(gl, vs, fs, "render_cli");
            gl.glDeleteShader(vs);
            gl.glDeleteShader(fs);
            if (!prog) return std::nullopt;
            ps.f_prog = prog;
            gl.glGenVertexArrays(1, &ps.f_vao);
            ps.f_u_start = gl.glGetUniformLocation(ps.f_prog, "u_sample_start");
            ps.f_u_count = gl.glGetUniformLocation(ps.f_prog, "u_sample_count");
            ps.f_samples_per_pass = (scene.triangles.size() > 500000u) ? 1 :
                                    (scene.triangles.size() > 300000u) ? 2 :
                                    (scene.triangles.size() > 50000u) ? 4 : kSamplesPerPass;
            ps.f_init = true;
        }

        if (gl.glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            std::fprintf(stderr, "[render_cli] RGBA32F FBO incomplete\n");
            return std::nullopt;
        }

        if (scene_changed || scene.dirty) {
            if (ps.f_sph_t) glDeleteTextures(1, &ps.f_sph_t);
            if (ps.f_tri_t) glDeleteTextures(1, &ps.f_tri_t);
            if (ps.f_bvh_t) glDeleteTextures(1, &ps.f_bvh_t);
            if (ps.f_mat_t) glDeleteTextures(1, &ps.f_mat_t);
            if (ps.f_inst_t) glDeleteTextures(1, &ps.f_inst_t);
            ps.f_sph_t = create_rgba32f_data_tex(scene.spheres.data(), scene.spheres.size() * 3u);
            ps.f_tri_t = create_rgba32f_data_tex(scene.triangles.data(), scene.triangles.size() * 7u);
            ps.f_bvh_t = create_rgba32f_data_tex(scene.bvh_nodes.data(), scene.bvh_nodes.size() * 2u);
            ps.f_mat_t = create_rgba32f_data_tex(scene.materials.data(), scene.materials.size() * 4u);
            ps.f_inst_t = create_rgba32f_data_tex(scene.instances.data(), scene.instances.size() * 2u);
            scene.dirty = false;
            scene.materials_dirty = false;
        } else if (scene.materials_dirty) {
            if (ps.f_mat_t) glDeleteTextures(1, &ps.f_mat_t);
            ps.f_mat_t = create_rgba32f_data_tex(scene.materials.data(), scene.materials.size() * 4u);
            scene.materials_dirty = false;
        }
        ps.last_scene = &scene;

        glViewport(0, 0, width, height);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_BLEND);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);

        gl.glUseProgram(ps.f_prog);
        gl.glBindVertexArray(ps.f_vao);
        gl.glActiveTexture(GL_TEXTURE0 + 0u); glBindTexture(GL_TEXTURE_2D, ps.atlas_tex);
        gl.glActiveTexture(GL_TEXTURE0 + 1u); glBindTexture(GL_TEXTURE_2D, ps.f_sph_t);
        gl.glActiveTexture(GL_TEXTURE0 + 2u); glBindTexture(GL_TEXTURE_2D, ps.f_tri_t);
        gl.glActiveTexture(GL_TEXTURE0 + 3u); glBindTexture(GL_TEXTURE_2D, ps.f_bvh_t);
        gl.glActiveTexture(GL_TEXTURE0 + 4u); glBindTexture(GL_TEXTURE_2D, ps.f_mat_t);
        gl.glActiveTexture(GL_TEXTURE0 + 5u); glBindTexture(GL_TEXTURE_2D, ps.f_inst_t);
        gl.glActiveTexture(GL_TEXTURE0 + 6u); glBindTexture(GL_TEXTURE_2D, ps.detail_tex[0]);
        gl.glActiveTexture(GL_TEXTURE0 + 7u); glBindTexture(GL_TEXTURE_2D, ps.detail_tex[1]);
        gl.glActiveTexture(GL_TEXTURE0 + 8u); glBindTexture(GL_TEXTURE_2D, ps.detail_tex[2]);
        gl.glUniform1i(gl.glGetUniformLocation(ps.f_prog, "u_tex_atlas"), 0);
        gl.glUniform1i(gl.glGetUniformLocation(ps.f_prog, "u_sphere_tex"), 1);
        gl.glUniform1i(gl.glGetUniformLocation(ps.f_prog, "u_tri_tex"), 2);
        gl.glUniform1i(gl.glGetUniformLocation(ps.f_prog, "u_bvh_tex"), 3);
        gl.glUniform1i(gl.glGetUniformLocation(ps.f_prog, "u_mat_tex"), 4);
        gl.glUniform1i(gl.glGetUniformLocation(ps.f_prog, "u_inst_tex"), 5);
        gl.glUniform1i(gl.glGetUniformLocation(ps.f_prog, "u_detail_tex"), 6);
        gl.glUniform1i(gl.glGetUniformLocation(ps.f_prog, "u_detail_tex1"), 7);
        gl.glUniform1i(gl.glGetUniformLocation(ps.f_prog, "u_detail_tex2"), 8);
        gl.glUniform2f(gl.glGetUniformLocation(ps.f_prog, "u_res"), static_cast<float>(width), static_cast<float>(height));
        bind_common_scene_uniforms(gl, ps.f_prog, scene, cam, max_bounces);

        constexpr int kMaxFboPass = 8;
        int& samples_per_pass = ps.f_samples_per_pass;
        const auto t_start = std::chrono::steady_clock::now();
        auto last_report = t_start;
        auto last_preview = t_start;
        for (int s = 0; s < spp; ) {
            const int batch = std::min(samples_per_pass, spp - s);
            const auto pass_t0 = std::chrono::steady_clock::now();
            gl.glUniform1i(ps.f_u_start, s);
            gl.glUniform1i(ps.f_u_count, batch);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            glFinish();
            const auto now = std::chrono::steady_clock::now();
            const double pass_s = std::chrono::duration<double>(now - pass_t0).count();
            s += batch;
            if (batch == samples_per_pass) {
                if (pass_s < 0.15 && samples_per_pass < kMaxFboPass) {
                    samples_per_pass = std::min(samples_per_pass * 2, kMaxFboPass);
                } else if (pass_s > 0.45 && samples_per_pass > 1) {
                    samples_per_pass = std::max(samples_per_pass / 2, 1);
                }
            }
            const int completed = s;
            if (!quiet_progress) {
                const double since = std::chrono::duration<double>(now - last_report).count();
                if (since >= 1.5 || (completed == spp && spp >= 32)) {
                    const double elapsed = std::chrono::duration<double>(now - t_start).count();
                    const double pct = 100.0 * static_cast<double>(completed) / static_cast<double>(spp);
                    const double eta = (completed > 0) ? elapsed * static_cast<double>(spp - completed) / static_cast<double>(completed) : 0.0;
                    std::printf("[progress] stage=render_gpu done=%d total=%d pct=%.1f elapsed_s=%.1f eta_s=%.1f label=GPU %d/%d spp\n",
                                completed, spp, pct, elapsed, eta, completed, spp);
                    std::fflush(stdout);
                    last_report = now;
                }
            }
            if (on_preview && completed < spp &&
                std::chrono::duration<double>(now - last_preview).count() >= safe_interval) {
                emit_preview(completed);
                last_preview = now;
            }
        }
        glFinish();
        glReadPixels(0, 0, width, height, GL_RGBA, GL_FLOAT, rgba.data());
        glDisable(GL_BLEND);
        gl.glBindVertexArray(0);
        const GLenum err = glGetError();
        if (err != GL_NO_ERROR) {
            std::fprintf(stderr, "[render_cli] WARN: GL error 0x%x after readback; falling back to CPU\n",
                         static_cast<unsigned>(err));
            egl.impl_->device_lost = true;
            return std::nullopt;
        }
        out_mode_label = "GL Fragment FBO";
    }

    const float inv_spp = 1.0f / static_cast<float>(spp);
    std::vector<Vec3> accum(pixel_count);
    for (size_t i = 0; i < pixel_count; ++i) {
        accum[i] = Vec3{rgba[i * 4u + 0u] * inv_spp,
                        rgba[i * 4u + 1u] * inv_spp,
                        rgba[i * 4u + 2u] * inv_spp};
    }
    return accum;
}

std::optional<std::vector<Vec3>> render_scene_gpu(
    HeadlessEglContext& egl,
    const Scene& scene,
    int width,
    int height,
    int spp,
    int max_bounces,
    std::string& out_mode_label,
    const PreviewCallback& on_preview,
    double preview_interval_s) {
    // Preserve const-ref compatibility for single-shot callers while clearing dirty flags on a local proxy?
    // Safe: dirty flags are cache-upload bookkeeping only; cast is safe since single-shot callers don't rely on them.
    Scene& mutable_scene = const_cast<Scene&>(scene);
    return render_scene_gpu_session(egl, mutable_scene, width, height, spp, max_bounces,
                                    out_mode_label, false, on_preview, preview_interval_s);
}
#else
struct HeadlessEglContext::Impl {};

HeadlessEglContext::HeadlessEglContext() = default;
HeadlessEglContext::~HeadlessEglContext() noexcept = default;
bool HeadlessEglContext::init(bool) { return false; }
bool HeadlessEglContext::available() const noexcept { return false; }
bool HeadlessEglContext::has_compute() const noexcept { return false; }
const std::string& HeadlessEglContext::renderer() const noexcept {
    static const std::string kEmpty{};
    return kEmpty;
}

std::optional<std::vector<Vec3>> render_scene_gpu_session(
    HeadlessEglContext&, Scene&, int, int, int, int, std::string&, bool, const PreviewCallback&, double) {
    return std::nullopt;
}

std::optional<std::vector<Vec3>> render_scene_gpu(
    HeadlessEglContext&, const Scene&, int, int, int, int, std::string&, const PreviewCallback&, double) {
    return std::nullopt;
}
#endif // RT_HAS_HEADLESS_GL

} // namespace rt::cli
