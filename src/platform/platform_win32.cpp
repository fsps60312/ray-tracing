#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>

#include "platform/platform.h"

#include <cstdio>
#include <cstring>

// Manually defined WGL extension constants (avoids <GL/wglext.h> dependency)
#ifndef WGL_DRAW_TO_WINDOW_ARB
#define WGL_DRAW_TO_WINDOW_ARB            0x2001
#define WGL_SUPPORT_OPENGL_ARB            0x2010
#define WGL_DOUBLE_BUFFER_ARB             0x2011
#define WGL_PIXEL_TYPE_ARB                0x2013
#define WGL_TYPE_RGBA_ARB                 0x202B
#define WGL_COLOR_BITS_ARB                0x2014
#define WGL_DEPTH_BITS_ARB                0x2022
#define WGL_STENCIL_BITS_ARB              0x2023
#define WGL_CONTEXT_MAJOR_VERSION_ARB     0x2091
#define WGL_CONTEXT_MINOR_VERSION_ARB     0x2092
#define WGL_CONTEXT_PROFILE_MASK_ARB      0x9126
#define WGL_CONTEXT_CORE_PROFILE_BIT_ARB  0x00000001
#endif

typedef HGLRC(WINAPI* PFNWGLCREATECONTEXTATTRIBSARBPROC)(HDC, HGLRC, const int*);
typedef BOOL(WINAPI* PFNWGLCHOOSEPIXELFORMATARBPROC)(HDC, const int*, const FLOAT*, UINT, int*, UINT*);
typedef BOOL(WINAPI* PFNWGLSWAPINTERVALEXTPROC)(int);

namespace rt {

struct PlatformWindow {
    HWND hwnd = nullptr;
    HDC hdc = nullptr;
    HGLRC hglrc = nullptr;
    HINSTANCE hinstance = nullptr;
    bool should_close = false;
    bool has_mouse_pos = false;
    float last_mouse_x = 0.0f;
    float last_mouse_y = 0.0f;
    InputState* active_input = nullptr;
    PFNWGLSWAPINTERVALEXTPROC swap_interval = nullptr;
};

static double g_perf_freq_inv = 0.0;
static bool g_perf_inited = false;

static void ensure_timer_init() {
    if (!g_perf_inited) {
        LARGE_INTEGER freq;
        QueryPerformanceFrequency(&freq);
        g_perf_freq_inv = (freq.QuadPart > 0) ? (1.0 / static_cast<double>(freq.QuadPart)) : 0.0;
        g_perf_inited = true;
    }
}

double platform_get_time() {
    ensure_timer_init();
    LARGE_INTEGER counter;
    QueryPerformanceCounter(&counter);
    return static_cast<double>(counter.QuadPart) * g_perf_freq_inv;
}

void platform_show_error(const char* title, const char* message) {
    std::fprintf(stderr, "[ERROR] %s: %s\n", title, message);
    MessageBoxA(nullptr, message, title, MB_OK | MB_ICONERROR);
}

static int translate_vk_key(WPARAM vk) {
    switch (vk) {
        case 'W': return KEY_W;
        case 'A': return KEY_A;
        case 'S': return KEY_S;
        case 'D': return KEY_D;
        case 'Q': return KEY_Q;
        case 'E': return KEY_E;
        case 'R': return KEY_R;
        case VK_SHIFT:
        case VK_LSHIFT:
        case VK_RSHIFT: return KEY_SHIFT;
        case VK_ESCAPE: return KEY_ESCAPE;
        default: return -1;
    }
}

static LRESULT CALLBACK win32_wndproc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    PlatformWindow* win = reinterpret_cast<PlatformWindow*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));
    InputState* input = (win != nullptr) ? win->active_input : nullptr;

    switch (msg) {
        case WM_CLOSE:
            if (win) win->should_close = true;
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;

        case WM_SIZE:
            if (input) {
                int w = LOWORD(lparam);
                int h = HIWORD(lparam);
                if (w > 0 && h > 0) {
                    input->fb_width = w;
                    input->fb_height = h;
                    input->resized = true;
                }
            }
            return 0;

        case WM_MOUSEMOVE:
            if (win && input) {
                float mx = static_cast<float>(static_cast<int>(static_cast<short>(LOWORD(lparam))));
                float my = static_cast<float>(static_cast<int>(static_cast<short>(HIWORD(lparam))));
                if (win->has_mouse_pos) {
                    input->mouse_dx += mx - win->last_mouse_x;
                    input->mouse_dy += my - win->last_mouse_y;
                }
                win->last_mouse_x = mx;
                win->last_mouse_y = my;
                win->has_mouse_pos = true;
                input->mouse_x = mx;
                input->mouse_y = my;
            }
            return 0;

        case WM_LBUTTONDOWN:
            if (input) {
                SetCapture(hwnd);
                input->mouse_down[0] = true;
                input->mouse_pressed[0] = true;
            }
            return 0;

        case WM_LBUTTONUP:
            if (input) {
                ReleaseCapture();
                input->mouse_down[0] = false;
                input->mouse_released[0] = true;
            }
            return 0;

        case WM_RBUTTONDOWN:
            if (input) {
                SetCapture(hwnd);
                input->mouse_down[1] = true;
                input->mouse_pressed[1] = true;
            }
            return 0;

        case WM_RBUTTONUP:
            if (input) {
                ReleaseCapture();
                input->mouse_down[1] = false;
                input->mouse_released[1] = true;
            }
            return 0;

        case WM_MBUTTONDOWN:
            if (input) {
                SetCapture(hwnd);
                input->mouse_down[2] = true;
                input->mouse_pressed[2] = true;
            }
            return 0;

        case WM_MBUTTONUP:
            if (input) {
                ReleaseCapture();
                input->mouse_down[2] = false;
                input->mouse_released[2] = true;
            }
            return 0;

        case WM_MOUSEWHEEL:
            if (input) {
                int delta = GET_WHEEL_DELTA_WPARAM(wparam);
                input->scroll_y += static_cast<float>(delta) / 120.0f;
            }
            return 0;

        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (input) {
                int k = translate_vk_key(wparam);
                if (k >= 0) {
                    if (!input->keys[k]) {
                        input->keys_pressed[k] = true;
                    }
                    input->keys[k] = true;
                }
            }
            return 0;

        case WM_KEYUP:
        case WM_SYSKEYUP:
            if (input) {
                int k = translate_vk_key(wparam);
                if (k >= 0) {
                    input->keys[k] = false;
                }
            }
            return 0;

        default:
            return DefWindowProcA(hwnd, msg, wparam, lparam);
    }
}

static bool load_wgl_extensions(HINSTANCE hinstance,
                                PFNWGLCREATECONTEXTATTRIBSARBPROC* out_create_ctx,
                                PFNWGLCHOOSEPIXELFORMATARBPROC* out_choose_pf,
                                PFNWGLSWAPINTERVALEXTPROC* out_swap_interval) {
    WNDCLASSA dummy_wc = {};
    dummy_wc.style = CS_OWNDC;
    dummy_wc.lpfnWndProc = DefWindowProcA;
    dummy_wc.hInstance = hinstance;
    dummy_wc.lpszClassName = "RayTracerDummyWGLClass";

    if (!RegisterClassA(&dummy_wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    HWND dummy_hwnd = CreateWindowExA(
        0, dummy_wc.lpszClassName, "DummyWGL",
        WS_OVERLAPPEDWINDOW, 0, 0, 1, 1,
        nullptr, nullptr, hinstance, nullptr);
    if (!dummy_hwnd) {
        return false;
    }

    HDC dummy_dc = GetDC(dummy_hwnd);
    PIXELFORMATDESCRIPTOR pfd = {};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.cStencilBits = 8;
    pfd.iLayerType = PFD_MAIN_PLANE;

    int pf = ChoosePixelFormat(dummy_dc, &pfd);
    if (!pf || !SetPixelFormat(dummy_dc, pf, &pfd)) {
        ReleaseDC(dummy_hwnd, dummy_dc);
        DestroyWindow(dummy_hwnd);
        return false;
    }

    HGLRC dummy_rc = wglCreateContext(dummy_dc);
    if (!dummy_rc || !wglMakeCurrent(dummy_dc, dummy_rc)) {
        if (dummy_rc) wglDeleteContext(dummy_rc);
        ReleaseDC(dummy_hwnd, dummy_dc);
        DestroyWindow(dummy_hwnd);
        return false;
    }

    *out_create_ctx = reinterpret_cast<PFNWGLCREATECONTEXTATTRIBSARBPROC>(
        wglGetProcAddress("wglCreateContextAttribsARB"));
    *out_choose_pf = reinterpret_cast<PFNWGLCHOOSEPIXELFORMATARBPROC>(
        wglGetProcAddress("wglChoosePixelFormatARB"));
    *out_swap_interval = reinterpret_cast<PFNWGLSWAPINTERVALEXTPROC>(
        wglGetProcAddress("wglSwapIntervalEXT"));

    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(dummy_rc);
    ReleaseDC(dummy_hwnd, dummy_dc);
    DestroyWindow(dummy_hwnd);
    UnregisterClassA(dummy_wc.lpszClassName, hinstance);

    return (*out_create_ctx != nullptr) && (*out_choose_pf != nullptr);
}

PlatformWindow* platform_create_window(const char* title, int width, int height) {
    ensure_timer_init();

    PlatformWindow* win = new PlatformWindow();
    win->hinstance = GetModuleHandleA(nullptr);

    PFNWGLCREATECONTEXTATTRIBSARBPROC wglCreateContextAttribsARB = nullptr;
    PFNWGLCHOOSEPIXELFORMATARBPROC wglChoosePixelFormatARB = nullptr;
    if (!load_wgl_extensions(win->hinstance, &wglCreateContextAttribsARB,
                             &wglChoosePixelFormatARB, &win->swap_interval)) {
        platform_show_error("OpenGL Init Error",
                            "Failed to load WGL extensions for OpenGL 4.3 Core context.");
        delete win;
        return nullptr;
    }

    WNDCLASSA wc = {};
    wc.style = CS_OWNDC | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = win32_wndproc;
    wc.hInstance = win->hinstance;
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    wc.lpszClassName = "RayTracerWin32Class";

    if (!RegisterClassA(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        platform_show_error("Window Error", "RegisterClassA failed.");
        delete win;
        return nullptr;
    }

    RECT rect = {0, 0, width, height};
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);

    win->hwnd = CreateWindowExA(
        0, wc.lpszClassName, title,
        WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rect.right - rect.left,
        rect.bottom - rect.top,
        nullptr, nullptr, win->hinstance, nullptr);

    if (!win->hwnd) {
        platform_show_error("Window Error", "CreateWindowExA failed.");
        delete win;
        return nullptr;
    }

    SetWindowLongPtrA(win->hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(win));
    win->hdc = GetDC(win->hwnd);

    const int pf_attribs[] = {
        WGL_DRAW_TO_WINDOW_ARB, GL_TRUE,
        WGL_SUPPORT_OPENGL_ARB, GL_TRUE,
        WGL_DOUBLE_BUFFER_ARB,  GL_TRUE,
        WGL_PIXEL_TYPE_ARB,     WGL_TYPE_RGBA_ARB,
        WGL_COLOR_BITS_ARB,     32,
        WGL_DEPTH_BITS_ARB,     24,
        WGL_STENCIL_BITS_ARB,   8,
        0
    };

    int pixel_format = 0;
    UINT num_formats = 0;
    if (!wglChoosePixelFormatARB(win->hdc, pf_attribs, nullptr, 1, &pixel_format, &num_formats) ||
        num_formats == 0) {
        platform_show_error("OpenGL Error", "wglChoosePixelFormatARB failed.");
        platform_destroy_window(win);
        return nullptr;
    }

    PIXELFORMATDESCRIPTOR pfd = {};
    DescribePixelFormat(win->hdc, pixel_format, sizeof(pfd), &pfd);
    if (!SetPixelFormat(win->hdc, pixel_format, &pfd)) {
        platform_show_error("OpenGL Error", "SetPixelFormat failed.");
        platform_destroy_window(win);
        return nullptr;
    }

    const int ctx_attribs[] = {
        WGL_CONTEXT_MAJOR_VERSION_ARB, 4,
        WGL_CONTEXT_MINOR_VERSION_ARB, 3,
        WGL_CONTEXT_PROFILE_MASK_ARB,  WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
        0
    };

    win->hglrc = wglCreateContextAttribsARB(win->hdc, nullptr, ctx_attribs);
    if (!win->hglrc || !wglMakeCurrent(win->hdc, win->hglrc)) {
        platform_show_error("OpenGL Error",
                            "Failed to create OpenGL 4.3 Core context. Please check GPU drivers.");
        platform_destroy_window(win);
        return nullptr;
    }

    if (win->swap_interval) {
        win->swap_interval(1);
    }

    ShowWindow(win->hwnd, SW_SHOW);
    UpdateWindow(win->hwnd);
    return win;
}

void platform_destroy_window(PlatformWindow* win) {
    if (!win) return;
    if (win->hglrc) {
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(win->hglrc);
    }
    if (win->hdc && win->hwnd) {
        ReleaseDC(win->hwnd, win->hdc);
    }
    if (win->hwnd) {
        DestroyWindow(win->hwnd);
    }
    delete win;
}

bool platform_poll_events(PlatformWindow* win, InputState* input) {
    if (!win || !input) return false;

    input->mouse_dx = 0.0f;
    input->mouse_dy = 0.0f;
    input->scroll_y = 0.0f;
    input->resized = false;
    for (int i = 0; i < 3; ++i) {
        input->mouse_pressed[i] = false;
        input->mouse_released[i] = false;
    }
    for (int i = 0; i < KEY_COUNT; ++i) {
        input->keys_pressed[i] = false;
    }

    win->active_input = input;
    MSG msg;
    while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            win->should_close = true;
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    win->active_input = nullptr;

    return !win->should_close;
}

void platform_swap_buffers(PlatformWindow* win) {
    if (win && win->hdc) {
        SwapBuffers(win->hdc);
    }
}

void platform_set_vsync(PlatformWindow* win, bool enabled) {
    if (win && win->swap_interval) {
        win->swap_interval(enabled ? 1 : 0);
    }
}

} // namespace rt

#endif // _WIN32
