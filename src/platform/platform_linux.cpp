#ifndef _WIN32

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/extensions/XInput2.h>
#include <GL/gl.h>
#include <GL/glx.h>
#include <dlfcn.h>

#include "platform/platform.h"
#include "platform/log.h"
#include "platform/touch_gesture.h"

#include <cstdio>
#include <ctime>
#include <optional>
#include <string>

// Manually defined GLX ARB constants (avoids <GL/glxext.h> dependency)
#ifndef GLX_CONTEXT_MAJOR_VERSION_ARB
#define GLX_CONTEXT_MAJOR_VERSION_ARB    0x2091
#define GLX_CONTEXT_MINOR_VERSION_ARB    0x2092
#define GLX_CONTEXT_PROFILE_MASK_ARB     0x9126
#define GLX_CONTEXT_CORE_PROFILE_BIT_ARB 0x00000001
#endif

typedef GLXContext (*RT_PFNGLXCREATECONTEXTATTRIBSARBPROC)(Display*, GLXFBConfig, GLXContext, Bool, const int*);
typedef void (*RT_PFNGLXSWAPINTERVALEXTPROC)(Display*, GLXDrawable, int);
typedef int (*RT_PFNGLXSWAPINTERVALMESAPROC)(unsigned int);
typedef Status (*RT_PFNXIQUERYVERSION)(Display*, int*, int*);
typedef int (*RT_PFNXISELECTEVENTS)(Display*, Window, XIEventMask*, int);

namespace rt {

struct PlatformWindow {
    Display* display = nullptr;
    Window window = 0;
    Colormap colormap = 0;
    GLXContext ctx = nullptr;
    Atom wm_delete = 0;
    bool should_close = false;
    bool has_mouse_pos = false;
    float last_mouse_x = 0.0f;
    float last_mouse_y = 0.0f;
    RT_PFNGLXSWAPINTERVALEXTPROC swap_interval_ext = nullptr;
    RT_PFNGLXSWAPINTERVALMESAPROC swap_interval_mesa = nullptr;
    void* xi_lib = nullptr;
    int xi_opcode = -1;
    TwoFingerTracker touch_tracker{};
};

void PlatformWindowDeleter::operator()(PlatformWindow* win) const noexcept {
    platform_destroy_window(win);
}

double platform_get_time() noexcept {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
}

void platform_show_error(std::string_view title, std::string_view message) {
    const std::string title_str(title);
    const std::string msg_str(message);
    rt::log_error(title_str, msg_str);
}

[[nodiscard]] static std::optional<Key> translate_keysym(KeySym sym) noexcept {
    switch (sym) {
        case XK_w:
        case XK_W: return Key::W;
        case XK_a:
        case XK_A: return Key::A;
        case XK_s:
        case XK_S: return Key::S;
        case XK_d:
        case XK_D: return Key::D;
        case XK_q:
        case XK_Q: return Key::Q;
        case XK_e:
        case XK_E: return Key::E;
        case XK_r:
        case XK_R: return Key::R;
        case XK_n:
        case XK_N: return Key::N;
        case XK_m:
        case XK_M: return Key::M;
        case XK_p:
        case XK_P: return Key::P;
        case XK_c:
        case XK_C: return Key::C;
        case XK_g:
        case XK_G: return Key::G;
        case XK_o:
        case XK_O: return Key::O;
        case XK_v:
        case XK_V: return Key::V;
        case XK_u:
        case XK_U: return Key::U;
        case XK_grave:
        case XK_asciitilde: return Key::Grave;
        case XK_slash: return Key::Slash;
        case XK_Return:
        case XK_KP_Enter: return Key::Enter;
        case XK_BackSpace: return Key::Backspace;
        case XK_Tab: return Key::Tab;
        case XK_Up: return Key::Up;
        case XK_Down: return Key::Down;
        case XK_Left: return Key::Left;
        case XK_Right: return Key::Right;
        case XK_plus:
        case XK_equal:
        case XK_KP_Add: return Key::Plus;
        case XK_minus:
        case XK_underscore:
        case XK_KP_Subtract: return Key::Minus;
        case XK_bracketleft: return Key::BracketLeft;
        case XK_bracketright: return Key::BracketRight;
        case XK_space: return Key::Space;
        case XK_Shift_L:
        case XK_Shift_R: return Key::Shift;
        case XK_Control_L:
        case XK_Control_R: return Key::Ctrl;
        case XK_Insert: return Key::Insert;
        case XK_Escape: return Key::Escape;
        default: return std::nullopt;
    }
}

WindowPtr platform_create_window(std::string_view title, int width, int height) {
    WindowPtr win(new PlatformWindow());
    win->display = XOpenDisplay(nullptr);
    if (!win->display) {
        platform_show_error("X11 Error", "Failed to open X11 display (is DISPLAY set?).");
        return nullptr;
    }

    const int screen = DefaultScreen(win->display);
    constexpr int visual_attribs[] = {
        GLX_X_RENDERABLE,  True,
        GLX_DRAWABLE_TYPE, GLX_WINDOW_BIT,
        GLX_RENDER_TYPE,   GLX_RGBA_BIT,
        GLX_X_VISUAL_TYPE, GLX_TRUE_COLOR,
        GLX_RED_SIZE,      8,
        GLX_GREEN_SIZE,    8,
        GLX_BLUE_SIZE,     8,
        GLX_ALPHA_SIZE,    8,
        GLX_DEPTH_SIZE,    24,
        GLX_STENCIL_SIZE,  8,
        GLX_DOUBLEBUFFER,  True,
        None
    };

    int fb_count = 0;
    GLXFBConfig* fbc = glXChooseFBConfig(win->display, screen, visual_attribs, &fb_count);
    if (!fbc || fb_count == 0) {
        platform_show_error("GLX Error", "glXChooseFBConfig failed.");
        return nullptr;
    }

    const GLXFBConfig chosen_fbc = fbc[0];
    XFree(fbc);

    XVisualInfo* vi = glXGetVisualFromFBConfig(win->display, chosen_fbc);
    if (!vi) {
        platform_show_error("GLX Error", "glXGetVisualFromFBConfig failed.");
        return nullptr;
    }

    const Window root = RootWindow(win->display, vi->screen);
    win->colormap = XCreateColormap(win->display, root, vi->visual, AllocNone);

    XSetWindowAttributes swa{};
    swa.colormap = win->colormap;
    swa.event_mask = ExposureMask | KeyPressMask | KeyReleaseMask |
                     ButtonPressMask | ButtonReleaseMask |
                     PointerMotionMask | StructureNotifyMask | FocusChangeMask;

    win->window = XCreateWindow(
        win->display, root, 0, 0,
        static_cast<unsigned int>(width), static_cast<unsigned int>(height),
        0, vi->depth, InputOutput, vi->visual,
        CWColormap | CWEventMask, &swa);
    XFree(vi);

    if (!win->window) {
        platform_show_error("X11 Error", "XCreateWindow failed.");
        return nullptr;
    }

    const std::string title_str(title);
    XStoreName(win->display, win->window, title_str.c_str());
    win->wm_delete = XInternAtom(win->display, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(win->display, win->window, &win->wm_delete, 1);
    XMapWindow(win->display, win->window);

    auto glXCreateContextAttribsARB = reinterpret_cast<RT_PFNGLXCREATECONTEXTATTRIBSARBPROC>(
        glXGetProcAddressARB(reinterpret_cast<const GLubyte*>("glXCreateContextAttribsARB")));
    if (!glXCreateContextAttribsARB) {
        platform_show_error("GLX Error", "glXCreateContextAttribsARB not available.");
        return nullptr;
    }

    constexpr int ctx_attribs[] = {
        GLX_CONTEXT_MAJOR_VERSION_ARB, 4,
        GLX_CONTEXT_MINOR_VERSION_ARB, 3,
        GLX_CONTEXT_PROFILE_MASK_ARB,  GLX_CONTEXT_CORE_PROFILE_BIT_ARB,
        None
    };

    win->ctx = glXCreateContextAttribsARB(win->display, chosen_fbc, nullptr, True, ctx_attribs);
    if (!win->ctx || !glXMakeCurrent(win->display, win->window, win->ctx)) {
        platform_show_error("GLX Error", "Failed to create OpenGL 4.3 Core context.");
        return nullptr;
    }

    win->swap_interval_ext = reinterpret_cast<RT_PFNGLXSWAPINTERVALEXTPROC>(
        glXGetProcAddressARB(reinterpret_cast<const GLubyte*>("glXSwapIntervalEXT")));
    win->swap_interval_mesa = reinterpret_cast<RT_PFNGLXSWAPINTERVALMESAPROC>(
        glXGetProcAddressARB(reinterpret_cast<const GLubyte*>("glXSwapIntervalMESA")));

    // Optional runtime XInput2 multi-touch (dlopen libXi.so.6 — zero extra link dependencies).
    int xi_op = -1, xi_ev = 0, xi_err = 0;
    if (XQueryExtension(win->display, "XInputExtension", &xi_op, &xi_ev, &xi_err)) {
        if (void* lib = dlopen("libXi.so.6", RTLD_LAZY)) {
            auto qver = reinterpret_cast<RT_PFNXIQUERYVERSION>(dlsym(lib, "XIQueryVersion"));
            auto sel = reinterpret_cast<RT_PFNXISELECTEVENTS>(dlsym(lib, "XISelectEvents"));
            int maj = 2, min = 2;
            if (qver && sel && qver(win->display, &maj, &min) == Success && (maj > 2 || (maj == 2 && min >= 2))) {
                unsigned char mask_bits[XIMaskLen(XI_LASTEVENT)]{};
                XISetMask(mask_bits, XI_TouchBegin);
                XISetMask(mask_bits, XI_TouchUpdate);
                XISetMask(mask_bits, XI_TouchEnd);
                XIEventMask em{};
                em.deviceid = XIAllMasterDevices;
                em.mask_len = static_cast<int>(sizeof(mask_bits));
                em.mask = mask_bits;
                sel(win->display, win->window, &em, 1);
                win->xi_lib = lib;
                win->xi_opcode = xi_op;
            } else {
                dlclose(lib);
            }
        }
    }

    platform_set_vsync(*win, true);
    return win;
}

void platform_destroy_window(PlatformWindow* win) noexcept {
    if (!win) return;
    if (win->xi_lib) {
        dlclose(win->xi_lib);
        win->xi_lib = nullptr;
    }
    if (win->display) {
        if (win->ctx) {
            glXMakeCurrent(win->display, None, nullptr);
            glXDestroyContext(win->display, win->ctx);
        }
        if (win->window) {
            XDestroyWindow(win->display, win->window);
        }
        if (win->colormap) {
            XFreeColormap(win->display, win->colormap);
        }
        XCloseDisplay(win->display);
    }
    delete win;
}

bool platform_poll_events(PlatformWindow& win, InputState& input) {
    if (!win.display) return false;
    input.begin_frame();

    while (XPending(win.display) > 0) {
        XEvent ev{};
        XNextEvent(win.display, &ev);

        switch (ev.type) {
            case GenericEvent:
                if (win.xi_opcode >= 0 && ev.xcookie.extension == win.xi_opcode &&
                    XGetEventData(win.display, &ev.xcookie)) {
                    const auto* de = static_cast<const XIDeviceEvent*>(ev.xcookie.data);
                    if (de) {
                        const uint32_t tid = static_cast<uint32_t>(de->detail);
                        const float tx = static_cast<float>(de->event_x);
                        const float ty = static_cast<float>(de->event_y);
                        if (ev.xcookie.evtype == XI_TouchBegin) {
                            input.pointer_is_touch = true;
                            win.touch_tracker.on_down(tid, tx, ty);
                            if (win.touch_tracker.consume_entered_multi()) {
                                input.touch_entered_multi = true;
                            }
                            input.touch_active = (win.touch_tracker.active_count() > 0u);
                            input.touch_suppress_single = win.touch_tracker.single_finger_suppressed();
                            if (win.touch_tracker.active_count() == 1u && !input.touch_suppress_single) {
                                win.last_mouse_x = tx;
                                win.last_mouse_y = ty;
                                win.has_mouse_pos = true;
                                input.mouse_x = tx;
                                input.mouse_y = ty;
                                input.set_mouse_button(MouseButton::Left, true);
                            } else if ((win.touch_tracker.active_count() >= 2u || input.touch_suppress_single) &&
                                       input.mouse_down(MouseButton::Left)) {
                                input.set_mouse_button(MouseButton::Left, false);
                            }
                        } else if (ev.xcookie.evtype == XI_TouchUpdate) {
                            input.pointer_is_touch = true;
                            const TouchGestureDelta gd = win.touch_tracker.on_move(tid, tx, ty);
                            input.touch_active = (win.touch_tracker.active_count() > 0u);
                            input.touch_suppress_single = win.touch_tracker.single_finger_suppressed();
                            if (win.touch_tracker.active_count() == 1u && !input.touch_suppress_single) {
                                if (win.has_mouse_pos) {
                                    input.mouse_dx += tx - win.last_mouse_x;
                                    input.mouse_dy += ty - win.last_mouse_y;
                                }
                                win.last_mouse_x = tx;
                                win.last_mouse_y = ty;
                                win.has_mouse_pos = true;
                                input.mouse_x = tx;
                                input.mouse_y = ty;
                            } else if (win.touch_tracker.active_count() >= 2u) {
                                input.touch_pan_x += gd.pan_x;
                                input.touch_pan_y += gd.pan_y;
                                input.touch_pinch_px += gd.pinch_px;
                                input.touch_rotate_rad += gd.rotate_rad;
                            }
                        } else if (ev.xcookie.evtype == XI_TouchEnd) {
                            const bool was_single = (win.touch_tracker.active_count() == 1u);
                            win.touch_tracker.on_up(tid);
                            input.touch_active = (win.touch_tracker.active_count() > 0u);
                            input.touch_suppress_single = win.touch_tracker.single_finger_suppressed();
                            if (was_single && input.mouse_down(MouseButton::Left)) {
                                input.set_mouse_button(MouseButton::Left, false);
                            }
                        }
                    }
                    XFreeEventData(win.display, &ev.xcookie);
                }
                break;

            case ClientMessage:
                if (static_cast<Atom>(ev.xclient.data.l[0]) == win.wm_delete) {
                    win.should_close = true;
                }
                break;

            case ConfigureNotify:
                if (ev.xconfigure.width > 0 && ev.xconfigure.height > 0) {
                    if (ev.xconfigure.width != input.fb_width ||
                        ev.xconfigure.height != input.fb_height) {
                        input.fb_width = ev.xconfigure.width;
                        input.fb_height = ev.xconfigure.height;
                        input.resized = true;
                    }
                }
                break;

            case FocusOut:
                win.touch_tracker.clear();
                input.touch_active = false;
                input.touch_suppress_single = false;
                break;

            case MotionNotify: {
                if (win.touch_tracker.active_count() == 0u) {
                    input.pointer_is_touch = false;
                }
                const float mx = static_cast<float>(ev.xmotion.x);
                const float my = static_cast<float>(ev.xmotion.y);
                if (win.has_mouse_pos) {
                    input.mouse_dx += mx - win.last_mouse_x;
                    input.mouse_dy += my - win.last_mouse_y;
                }
                win.last_mouse_x = mx;
                win.last_mouse_y = my;
                win.has_mouse_pos = true;
                input.mouse_x = mx;
                input.mouse_y = my;
                break;
            }

            case ButtonPress:
                if (win.touch_tracker.active_count() == 0u) {
                    input.pointer_is_touch = false;
                }
                if (ev.xbutton.button == Button1) {
                    input.set_mouse_button(MouseButton::Left, true);
                } else if (ev.xbutton.button == Button3) {
                    input.set_mouse_button(MouseButton::Right, true);
                } else if (ev.xbutton.button == Button2) {
                    input.set_mouse_button(MouseButton::Middle, true);
                } else if (ev.xbutton.button == Button4) {
                    input.scroll_y += 1.0f;
                } else if (ev.xbutton.button == Button5) {
                    input.scroll_y -= 1.0f;
                } else if (ev.xbutton.button == 6) {
                    input.scroll_x -= 1.0f;
                } else if (ev.xbutton.button == 7) {
                    input.scroll_x += 1.0f;
                }
                break;

            case ButtonRelease:
                if (ev.xbutton.button == Button1) {
                    input.set_mouse_button(MouseButton::Left, false);
                } else if (ev.xbutton.button == Button3) {
                    input.set_mouse_button(MouseButton::Right, false);
                } else if (ev.xbutton.button == Button2) {
                    input.set_mouse_button(MouseButton::Middle, false);
                }
                break;

            case KeyPress: {
                const KeySym sym = XLookupKeysym(&ev.xkey, 0);
                if (const auto k = translate_keysym(sym)) {
                    input.set_key(*k, true);
                }
                char buf[16]{};
                KeySym mapped = 0;
                const int len = XLookupString(&ev.xkey, buf, static_cast<int>(sizeof(buf)), &mapped, nullptr);
                for (int bi = 0; bi < len; ++bi) {
                    const unsigned char ch = static_cast<unsigned char>(buf[bi]);
                    if (ch >= 32u && ch <= 126u) input.typed_chars.push_back(static_cast<char>(ch));
                }
                break;
            }

            case KeyRelease: {
                // Ignore X11 auto-repeat key release immediately followed by press
                if (XPending(win.display) > 0) {
                    XEvent next_ev{};
                    XPeekEvent(win.display, &next_ev);
                    if (next_ev.type == KeyPress &&
                        next_ev.xkey.time == ev.xkey.time &&
                        next_ev.xkey.keycode == ev.xkey.keycode) {
                        break;
                    }
                }
                const KeySym sym = XLookupKeysym(&ev.xkey, 0);
                if (const auto k = translate_keysym(sym)) {
                    input.set_key(*k, false);
                }
                break;
            }

            default:
                break;
        }
    }

    return !win.should_close;
}

void platform_swap_buffers(PlatformWindow& win) noexcept {
    if (win.display && win.window) {
        glXSwapBuffers(win.display, win.window);
    }
}

void platform_set_vsync(PlatformWindow& win, bool enabled) noexcept {
    if (!win.display) return;
    const int interval = enabled ? 1 : 0;
    if (win.swap_interval_ext) {
        win.swap_interval_ext(win.display, win.window, interval);
    } else if (win.swap_interval_mesa) {
        win.swap_interval_mesa(static_cast<unsigned int>(interval));
    }
}

std::string platform_get_clipboard_text(PlatformWindow& win) {
    std::string out;
    if (!win.display || !win.window) return out;
    const Atom clip = XInternAtom(win.display, "CLIPBOARD", False);
    const Atom utf8 = XInternAtom(win.display, "UTF8_STRING", False);
    const Atom prop = XInternAtom(win.display, "RT_CLIP_PROP", False);
    const Atom targets[2] = {utf8, XA_STRING};
    for (const Atom target : targets) {
        XDeleteProperty(win.display, win.window, prop);
        XConvertSelection(win.display, clip, target, prop, win.window, CurrentTime);
        XFlush(win.display);
        const double deadline = platform_get_time() + 0.12;
        bool got_notify = false;
        XEvent ev{};
        while (platform_get_time() < deadline) {
            if (XCheckTypedWindowEvent(win.display, win.window, SelectionNotify, &ev)) {
                got_notify = true;
                break;
            }
            struct timespec ts{0, 2000000L}; // 2 ms poll slice
            nanosleep(&ts, nullptr);
        }
        if (!got_notify || ev.xselection.property == None) continue;
        Atom actual_type = None;
        int actual_fmt = 0;
        unsigned long nitems = 0;
        unsigned long bytes_after = 0;
        unsigned char* data = nullptr;
        if (XGetWindowProperty(win.display, win.window, prop, 0, 16384, True,
                               AnyPropertyType, &actual_type, &actual_fmt,
                               &nitems, &bytes_after, &data) == Success && data) {
            if (actual_fmt == 8 && nitems > 0) {
                out.assign(reinterpret_cast<const char*>(data), static_cast<size_t>(nitems));
            }
            XFree(data);
            if (!out.empty()) break;
        }
    }
    return out;
}

} // namespace rt

#endif // _WIN32
