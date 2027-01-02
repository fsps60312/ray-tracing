#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <GL/gl.h>

#include "platform/platform.h"
#include "platform/log.h"
#include "platform/touch_gesture.h"

#include <cstdio>
#include <optional>
#include <string>

#ifndef WM_MOUSEHWHEEL
#define WM_MOUSEHWHEEL 0x020E
#endif
#ifndef WM_POINTERUPDATE
#define WM_POINTERUPDATE 0x0245
#endif
#ifndef WM_POINTERDOWN
#define WM_POINTERDOWN 0x0246
#endif
#ifndef WM_POINTERUP
#define WM_POINTERUP 0x0247
#endif
#ifndef WM_POINTERLEAVE
#define WM_POINTERLEAVE 0x024A
#endif
#ifndef WM_POINTERCAPTURECHANGED
#define WM_POINTERCAPTURECHANGED 0x024C
#endif
#ifndef PT_TOUCH
#define PT_TOUCH 2
#endif

typedef BOOL(WINAPI* RT_PFNGETPOINTERTYPE)(UINT32, UINT32*);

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
    RT_PFNGETPOINTERTYPE get_pointer_type = nullptr;
    TwoFingerTracker touch_tracker{};
};

void PlatformWindowDeleter::operator()(PlatformWindow* win) const noexcept {
    platform_destroy_window(win);
}

static double g_perf_freq_inv = 0.0;
static bool g_perf_inited = false;

static void ensure_timer_init() noexcept {
    if (!g_perf_inited) {
        LARGE_INTEGER freq{};
        QueryPerformanceFrequency(&freq);
        g_perf_freq_inv = (freq.QuadPart > 0) ? (1.0 / static_cast<double>(freq.QuadPart)) : 0.0;
        g_perf_inited = true;
    }
}

double platform_get_time() noexcept {
    ensure_timer_init();
    LARGE_INTEGER counter{};
    QueryPerformanceCounter(&counter);
    return static_cast<double>(counter.QuadPart) * g_perf_freq_inv;
}

void platform_show_error(std::string_view title, std::string_view message) {
    const std::string title_str(title);
    const std::string msg_str(message);
    rt::log_error(title_str, msg_str);
    MessageBoxA(nullptr, msg_str.c_str(), title_str.c_str(), MB_OK | MB_ICONERROR);
}

std::string platform_get_clipboard_text(PlatformWindow& win) {
    std::string out;
    if (!OpenClipboard(win.hwnd)) return out;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto* wptr = static_cast<const wchar_t*>(GlobalLock(h))) {
            const int need = WideCharToMultiByte(CP_UTF8, 0, wptr, -1, nullptr, 0, nullptr, nullptr);
            if (need > 1) {
                out.resize(static_cast<size_t>(need - 1));
                (void)WideCharToMultiByte(CP_UTF8, 0, wptr, -1, out.data(), need, nullptr, nullptr);
            }
            GlobalUnlock(h);
        }
    } else if (HANDLE ha = GetClipboardData(CF_TEXT)) {
        if (const auto* cptr = static_cast<const char*>(GlobalLock(ha))) {
            out.assign(cptr);
            GlobalUnlock(ha);
        }
    }
    CloseClipboard();
    return out;
}

[[nodiscard]] static std::optional<Key> translate_vk_key(WPARAM vk) noexcept {
    switch (vk) {
        case 'W': return Key::W;
        case 'A': return Key::A;
        case 'S': return Key::S;
        case 'D': return Key::D;
        case 'Q': return Key::Q;
        case 'E': return Key::E;
        case 'R': return Key::R;
        case 'N': return Key::N;
        case 'M': return Key::M;
        case 'P': return Key::P;
        case 'C': return Key::C;
        case 'G': return Key::G;
        case 'O': return Key::O;
        case 'V': return Key::V;
        case 'U': return Key::U;
        case VK_OEM_3: return Key::Grave;
        case VK_OEM_2: return Key::Slash;
        case VK_RETURN: return Key::Enter;
        case VK_BACK: return Key::Backspace;
        case VK_TAB: return Key::Tab;
        case VK_UP: return Key::Up;
        case VK_DOWN: return Key::Down;
        case VK_LEFT: return Key::Left;
        case VK_RIGHT: return Key::Right;
        case VK_OEM_PLUS:
        case VK_ADD: return Key::Plus;
        case VK_OEM_MINUS:
        case VK_SUBTRACT: return Key::Minus;
        case VK_OEM_4: return Key::BracketLeft;
        case VK_OEM_6: return Key::BracketRight;
        case VK_SPACE: return Key::Space;
        case VK_SHIFT:
        case VK_LSHIFT:
        case VK_RSHIFT: return Key::Shift;
        case VK_CONTROL:
        case VK_LCONTROL:
        case VK_RCONTROL: return Key::Ctrl;
        case VK_INSERT: return Key::Insert;
        case VK_ESCAPE: return Key::Escape;
        default: return std::nullopt;
    }
}

static LRESULT CALLBACK win32_wndproc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    auto* win = reinterpret_cast<PlatformWindow*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));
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
                const int w = static_cast<int>(LOWORD(lparam));
                const int h = static_cast<int>(HIWORD(lparam));
                if (w > 0 && h > 0) {
                    input->fb_width = w;
                    input->fb_height = h;
                    input->resized = true;
                }
            }
            return 0;

        case WM_MOUSEMOVE:
            if (win && input) {
                // Distinguish real mouse input from Windows touch/pen-synthesized mouse events (MI_WP_SIGNATURE).
                const bool synth_touch = (static_cast<uint32_t>(GetMessageExtraInfo()) & 0xFFFFFF00u) == 0xFF515700u;
                if (!synth_touch && win->touch_tracker.active_count() == 0u) {
                    input->pointer_is_touch = false;
                }
                const float mx = static_cast<float>(static_cast<int>(static_cast<short>(LOWORD(lparam))));
                const float my = static_cast<float>(static_cast<int>(static_cast<short>(HIWORD(lparam))));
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
                const bool synth_touch = (static_cast<uint32_t>(GetMessageExtraInfo()) & 0xFFFFFF00u) == 0xFF515700u;
                if (!synth_touch && (!win || win->touch_tracker.active_count() == 0u)) {
                    input->pointer_is_touch = false;
                }
                SetCapture(hwnd);
                input->set_mouse_button(MouseButton::Left, true);
            }
            return 0;

        case WM_LBUTTONUP:
            if (input) {
                ReleaseCapture();
                input->set_mouse_button(MouseButton::Left, false);
            }
            return 0;

        case WM_RBUTTONDOWN:
            if (input) {
                SetCapture(hwnd);
                input->set_mouse_button(MouseButton::Right, true);
            }
            return 0;

        case WM_RBUTTONUP:
            if (input) {
                ReleaseCapture();
                input->set_mouse_button(MouseButton::Right, false);
            }
            return 0;

        case WM_MBUTTONDOWN:
            if (input) {
                SetCapture(hwnd);
                input->set_mouse_button(MouseButton::Middle, true);
            }
            return 0;

        case WM_MBUTTONUP:
            if (input) {
                ReleaseCapture();
                input->set_mouse_button(MouseButton::Middle, false);
            }
            return 0;

        case WM_MOUSEWHEEL:
            if (input) {
                const int delta = GET_WHEEL_DELTA_WPARAM(wparam);
                input->scroll_y += static_cast<float>(delta) / 120.0f;
            }
            return 0;

        case WM_MOUSEHWHEEL:
            if (input) {
                const int delta = GET_WHEEL_DELTA_WPARAM(wparam);
                input->scroll_x += static_cast<float>(delta) / 120.0f;
            }
            return 0;

        case WM_KEYDOWN:
        case WM_SYSKEYDOWN:
            if (input) {
                if (const auto k = translate_vk_key(wparam)) {
                    input->set_key(*k, true);
                }
            }
            return 0;

        case WM_KEYUP:
        case WM_SYSKEYUP:
            if (input) {
                if (const auto k = translate_vk_key(wparam)) {
                    input->set_key(*k, false);
                }
            }
            return 0;

        case WM_POINTERDOWN:
        case WM_POINTERUPDATE:
        case WM_POINTERUP:
        case WM_POINTERLEAVE:
        case WM_POINTERCAPTURECHANGED:
            if (win && input && win->get_pointer_type) {
                const UINT32 pid = static_cast<UINT32>(LOWORD(wparam));
                UINT32 ptype = 0u;
                const bool is_touch = (win->get_pointer_type(pid, &ptype) && ptype == PT_TOUCH);
                const bool tracked = win->touch_tracker.has_finger(pid);
                const bool in_contact = (HIWORD(wparam) & 0x0004u) != 0u; // POINTER_MESSAGE_FLAG_INCONTACT
                if (is_touch || tracked) {
                    POINT pt{
                        static_cast<LONG>(static_cast<short>(LOWORD(lparam))),
                        static_cast<LONG>(static_cast<short>(HIWORD(lparam))),
                    };
                    ScreenToClient(hwnd, &pt);
                    const float px = static_cast<float>(pt.x);
                    const float py = static_cast<float>(pt.y);
                    const auto sync_touch_flags = [&]() {
                        input->touch_active = (win->touch_tracker.active_count() > 0u);
                        input->touch_suppress_single = win->touch_tracker.single_finger_suppressed();
                    };
                    // Handle ALL PT_TOUCH pointer events directly (never mixing DefWindowProcA mouse/gesture
                    // promotion with return 0, which caused Windows to drop WM_POINTERUP and leave fingers stuck).
                    if (msg == WM_POINTERDOWN && is_touch) {
                        input->pointer_is_touch = true;
                        win->touch_tracker.on_down(pid, px, py);
                        if (win->touch_tracker.consume_entered_multi()) {
                            input->touch_entered_multi = true;
                        }
                        sync_touch_flags();
                        if (win->touch_tracker.active_count() == 1u && !input->touch_suppress_single) {
                            win->last_mouse_x = px;
                            win->last_mouse_y = py;
                            win->has_mouse_pos = true;
                            input->mouse_x = px;
                            input->mouse_y = py;
                            input->set_mouse_button(MouseButton::Left, true);
                        } else if (input->mouse_down(MouseButton::Left)) {
                            input->set_mouse_button(MouseButton::Left, false);
                        }
                        return 0;
                    }
                    if (msg == WM_POINTERUPDATE) {
                        if (!in_contact) {
                            if (win->touch_tracker.on_up(pid)) {
                                sync_touch_flags();
                                if (win->touch_tracker.active_count() == 0u && input->mouse_down(MouseButton::Left)) {
                                    input->set_mouse_button(MouseButton::Left, false);
                                }
                            }
                            return 0;
                        }
                        if (!tracked && is_touch) {
                            win->touch_tracker.on_down(pid, px, py);
                            if (win->touch_tracker.consume_entered_multi()) {
                                input->touch_entered_multi = true;
                            }
                        }
                        input->pointer_is_touch = true;
                        const TouchGestureDelta gd = win->touch_tracker.on_move(pid, px, py);
                        sync_touch_flags();
                        if (win->touch_tracker.active_count() == 1u && !input->touch_suppress_single) {
                            if (win->has_mouse_pos) {
                                input->mouse_dx += px - win->last_mouse_x;
                                input->mouse_dy += py - win->last_mouse_y;
                            }
                            win->last_mouse_x = px;
                            win->last_mouse_y = py;
                            win->has_mouse_pos = true;
                            input->mouse_x = px;
                            input->mouse_y = py;
                        } else if (win->touch_tracker.active_count() >= 2u) {
                            input->touch_pan_x += gd.pan_x;
                            input->touch_pan_y += gd.pan_y;
                            input->touch_pinch_px += gd.pinch_px;
                            input->touch_rotate_rad += gd.rotate_rad;
                        }
                        return 0;
                    }
                    if (msg == WM_POINTERUP || msg == WM_POINTERLEAVE || msg == WM_POINTERCAPTURECHANGED) {
                        const bool removed = win->touch_tracker.on_up(pid);
                        sync_touch_flags();
                        if (removed || is_touch) {
                            if (win->touch_tracker.active_count() == 0u && input->mouse_down(MouseButton::Left)) {
                                input->set_mouse_button(MouseButton::Left, false);
                            }
                            return 0;
                        }
                    }
                }
            }
            return DefWindowProcA(hwnd, msg, wparam, lparam);

        case WM_KILLFOCUS:
        case WM_CANCELMODE:
            if (win) win->touch_tracker.clear();
            if (input) {
                if (input->pointer_is_touch && input->mouse_down(MouseButton::Left)) {
                    input->set_mouse_button(MouseButton::Left, false);
                }
                input->touch_active = false;
                input->touch_suppress_single = false;
            }
            return DefWindowProcA(hwnd, msg, wparam, lparam);

        case WM_CHAR:
            if (input && wparam >= 32 && wparam <= 126) {
                input->typed_chars.push_back(static_cast<char>(wparam));
            }
            return 0;

        default:
            return DefWindowProcA(hwnd, msg, wparam, lparam);
    }
}

[[nodiscard]] static bool load_wgl_extensions(HINSTANCE hinstance,
                                              PFNWGLCREATECONTEXTATTRIBSARBPROC& out_create_ctx,
                                              PFNWGLCHOOSEPIXELFORMATARBPROC& out_choose_pf,
                                              PFNWGLSWAPINTERVALEXTPROC& out_swap_interval) {
    WNDCLASSA dummy_wc{};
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
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.cStencilBits = 8;
    pfd.iLayerType = PFD_MAIN_PLANE;

    const int pf = ChoosePixelFormat(dummy_dc, &pfd);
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

    out_create_ctx = reinterpret_cast<PFNWGLCREATECONTEXTATTRIBSARBPROC>(
        wglGetProcAddress("wglCreateContextAttribsARB"));
    out_choose_pf = reinterpret_cast<PFNWGLCHOOSEPIXELFORMATARBPROC>(
        wglGetProcAddress("wglChoosePixelFormatARB"));
    out_swap_interval = reinterpret_cast<PFNWGLSWAPINTERVALEXTPROC>(
        wglGetProcAddress("wglSwapIntervalEXT"));

    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(dummy_rc);
    ReleaseDC(dummy_hwnd, dummy_dc);
    DestroyWindow(dummy_hwnd);
    UnregisterClassA(dummy_wc.lpszClassName, hinstance);

    return (out_create_ctx != nullptr) && (out_choose_pf != nullptr);
}

WindowPtr platform_create_window(std::string_view title, int width, int height) {
    ensure_timer_init();

    WindowPtr win(new PlatformWindow());
    win->hinstance = GetModuleHandleA(nullptr);

    PFNWGLCREATECONTEXTATTRIBSARBPROC wglCreateContextAttribsARB = nullptr;
    PFNWGLCHOOSEPIXELFORMATARBPROC wglChoosePixelFormatARB = nullptr;
    if (!load_wgl_extensions(win->hinstance, wglCreateContextAttribsARB,
                             wglChoosePixelFormatARB, win->swap_interval)) {
        rt::log_error("win32", "load_wgl_extensions failed (wglCreateContextAttribsARB/wglChoosePixelFormatARB missing)");
        platform_show_error("OpenGL Init Error",
                            "Failed to load WGL extensions for OpenGL 4.3 Core context.");
        return nullptr;
    }

    WNDCLASSA wc{};
    wc.style = CS_OWNDC | CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = win32_wndproc;
    wc.hInstance = win->hinstance;
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    wc.lpszClassName = "RayTracerWin32Class";

    if (!RegisterClassA(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        rt::log_fmt(rt::LogLevel::Error, "win32", "RegisterClassA failed (GetLastError=%lu)",
                    static_cast<unsigned long>(GetLastError()));
        platform_show_error("Window Error", "RegisterClassA failed.");
        return nullptr;
    }

    RECT rect = {0, 0, width, height};
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);

    const std::string title_str(title);
    win->hwnd = CreateWindowExA(
        0, wc.lpszClassName, title_str.c_str(),
        WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rect.right - rect.left,
        rect.bottom - rect.top,
        nullptr, nullptr, win->hinstance, nullptr);

    if (!win->hwnd) {
        rt::log_fmt(rt::LogLevel::Error, "win32", "CreateWindowExA failed (GetLastError=%lu)",
                    static_cast<unsigned long>(GetLastError()));
        platform_show_error("Window Error", "CreateWindowExA failed.");
        return nullptr;
    }

    SetWindowLongPtrA(win->hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(win.get()));
    if (HMODULE user32 = GetModuleHandleA("user32.dll")) {
        win->get_pointer_type = reinterpret_cast<RT_PFNGETPOINTERTYPE>(
            GetProcAddress(user32, "GetPointerType"));
    }
    win->hdc = GetDC(win->hwnd);

    constexpr int pf_attribs[] = {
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
        rt::log_fmt(rt::LogLevel::Error, "win32", "wglChoosePixelFormatARB failed (num_formats=%u, err=%lu)",
                    static_cast<unsigned int>(num_formats), static_cast<unsigned long>(GetLastError()));
        platform_show_error("OpenGL Error", "wglChoosePixelFormatARB failed.");
        return nullptr;
    }

    PIXELFORMATDESCRIPTOR pfd{};
    DescribePixelFormat(win->hdc, pixel_format, sizeof(pfd), &pfd);
    if (!SetPixelFormat(win->hdc, pixel_format, &pfd)) {
        rt::log_fmt(rt::LogLevel::Error, "win32", "SetPixelFormat failed (GetLastError=%lu)",
                    static_cast<unsigned long>(GetLastError()));
        platform_show_error("OpenGL Error", "SetPixelFormat failed.");
        return nullptr;
    }

    constexpr int ctx_attribs[] = {
        WGL_CONTEXT_MAJOR_VERSION_ARB, 4,
        WGL_CONTEXT_MINOR_VERSION_ARB, 3,
        WGL_CONTEXT_PROFILE_MASK_ARB,  WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
        0
    };

    win->hglrc = wglCreateContextAttribsARB(win->hdc, nullptr, ctx_attribs);
    if (!win->hglrc || !wglMakeCurrent(win->hdc, win->hglrc)) {
        rt::log_fmt(rt::LogLevel::Error, "win32", "wglCreateContextAttribsARB/wglMakeCurrent failed (hglrc=%p, err=%lu)",
                    reinterpret_cast<void*>(win->hglrc), static_cast<unsigned long>(GetLastError()));
        platform_show_error("OpenGL Error",
                            "Failed to create OpenGL 4.3 Core context. Please check GPU drivers.");
        return nullptr;
    }

    if (win->swap_interval) {
        win->swap_interval(1);
    }

    ShowWindow(win->hwnd, SW_SHOW);
    UpdateWindow(win->hwnd);
    return win;
}

void platform_destroy_window(PlatformWindow* win) noexcept {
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

bool platform_poll_events(PlatformWindow& win, InputState& input) {
    input.begin_frame();
    win.active_input = &input;

    MSG msg{};
    while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) {
            win.should_close = true;
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }

    win.active_input = nullptr;
    return !win.should_close;
}

void platform_swap_buffers(PlatformWindow& win) noexcept {
    if (win.hdc) {
        SwapBuffers(win.hdc);
    }
}

void platform_set_vsync(PlatformWindow& win, bool enabled) noexcept {
    if (win.swap_interval) {
        win.swap_interval(enabled ? 1 : 0);
    }
}

} // namespace rt

#endif // _WIN32
