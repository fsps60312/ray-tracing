#ifndef _WIN32

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <GL/gl.h>
#include <GL/glx.h>

#include "platform/platform.h"

#include <cstdio>
#include <cstring>
#include <ctime>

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
};

double platform_get_time() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<double>(ts.tv_sec) + static_cast<double>(ts.tv_nsec) * 1e-9;
}

void platform_show_error(const char* title, const char* message) {
    std::fprintf(stderr, "[ERROR] %s: %s\n", title, message);
}

static int translate_keysym(KeySym sym) {
    switch (sym) {
        case XK_w:
        case XK_W: return KEY_W;
        case XK_a:
        case XK_A: return KEY_A;
        case XK_s:
        case XK_S: return KEY_S;
        case XK_d:
        case XK_D: return KEY_D;
        case XK_q:
        case XK_Q: return KEY_Q;
        case XK_e:
        case XK_E: return KEY_E;
        case XK_r:
        case XK_R: return KEY_R;
        case XK_Shift_L:
        case XK_Shift_R: return KEY_SHIFT;
        case XK_Escape: return KEY_ESCAPE;
        default: return -1;
    }
}

PlatformWindow* platform_create_window(const char* title, int width, int height) {
    PlatformWindow* win = new PlatformWindow();
    win->display = XOpenDisplay(nullptr);
    if (!win->display) {
        platform_show_error("X11 Error", "Failed to open X11 display (is DISPLAY set?).");
        delete win;
        return nullptr;
    }

    int screen = DefaultScreen(win->display);
    const int visual_attribs[] = {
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
        platform_destroy_window(win);
        return nullptr;
    }

    GLXFBConfig chosen_fbc = fbc[0];
    XFree(fbc);

    XVisualInfo* vi = glXGetVisualFromFBConfig(win->display, chosen_fbc);
    if (!vi) {
        platform_show_error("GLX Error", "glXGetVisualFromFBConfig failed.");
        platform_destroy_window(win);
        return nullptr;
    }

    Window root = RootWindow(win->display, vi->screen);
    win->colormap = XCreateColormap(win->display, root, vi->visual, AllocNone);

    XSetWindowAttributes swa = {};
    swa.colormap = win->colormap;
    swa.event_mask = ExposureMask | KeyPressMask | KeyReleaseMask |
                     ButtonPressMask | ButtonReleaseMask |
                     PointerMotionMask | StructureNotifyMask;

    win->window = XCreateWindow(
        win->display, root, 0, 0,
        static_cast<unsigned int>(width), static_cast<unsigned int>(height),
        0, vi->depth, InputOutput, vi->visual,
        CWColormap | CWEventMask, &swa);
    XFree(vi);

    if (!win->window) {
        platform_show_error("X11 Error", "XCreateWindow failed.");
        platform_destroy_window(win);
        return nullptr;
    }

    XStoreName(win->display, win->window, title);
    win->wm_delete = XInternAtom(win->display, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(win->display, win->window, &win->wm_delete, 1);
    XMapWindow(win->display, win->window);

    auto glXCreateContextAttribsARB = reinterpret_cast<RT_PFNGLXCREATECONTEXTATTRIBSARBPROC>(
        glXGetProcAddressARB(reinterpret_cast<const GLubyte*>("glXCreateContextAttribsARB")));
    if (!glXCreateContextAttribsARB) {
        platform_show_error("GLX Error", "glXCreateContextAttribsARB not available.");
        platform_destroy_window(win);
        return nullptr;
    }

    const int ctx_attribs[] = {
        GLX_CONTEXT_MAJOR_VERSION_ARB, 4,
        GLX_CONTEXT_MINOR_VERSION_ARB, 3,
        GLX_CONTEXT_PROFILE_MASK_ARB,  GLX_CONTEXT_CORE_PROFILE_BIT_ARB,
        None
    };

    win->ctx = glXCreateContextAttribsARB(win->display, chosen_fbc, nullptr, True, ctx_attribs);
    if (!win->ctx || !glXMakeCurrent(win->display, win->window, win->ctx)) {
        platform_show_error("GLX Error", "Failed to create OpenGL 4.3 Core context.");
        platform_destroy_window(win);
        return nullptr;
    }

    win->swap_interval_ext = reinterpret_cast<RT_PFNGLXSWAPINTERVALEXTPROC>(
        glXGetProcAddressARB(reinterpret_cast<const GLubyte*>("glXSwapIntervalEXT")));
    win->swap_interval_mesa = reinterpret_cast<RT_PFNGLXSWAPINTERVALMESAPROC>(
        glXGetProcAddressARB(reinterpret_cast<const GLubyte*>("glXSwapIntervalMESA")));

    platform_set_vsync(win, true);
    return win;
}

void platform_destroy_window(PlatformWindow* win) {
    if (!win) return;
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

bool platform_poll_events(PlatformWindow* win, InputState* input) {
    if (!win || !input || !win->display) return false;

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

    while (XPending(win->display) > 0) {
        XEvent ev;
        XNextEvent(win->display, &ev);

        switch (ev.type) {
            case ClientMessage:
                if (static_cast<Atom>(ev.xclient.data.l[0]) == win->wm_delete) {
                    win->should_close = true;
                }
                break;

            case ConfigureNotify:
                if (ev.xconfigure.width > 0 && ev.xconfigure.height > 0) {
                    if (ev.xconfigure.width != input->fb_width ||
                        ev.xconfigure.height != input->fb_height) {
                        input->fb_width = ev.xconfigure.width;
                        input->fb_height = ev.xconfigure.height;
                        input->resized = true;
                    }
                }
                break;

            case MotionNotify: {
                float mx = static_cast<float>(ev.xmotion.x);
                float my = static_cast<float>(ev.xmotion.y);
                if (win->has_mouse_pos) {
                    input->mouse_dx += mx - win->last_mouse_x;
                    input->mouse_dy += my - win->last_mouse_y;
                }
                win->last_mouse_x = mx;
                win->last_mouse_y = my;
                win->has_mouse_pos = true;
                input->mouse_x = mx;
                input->mouse_y = my;
                break;
            }

            case ButtonPress:
                if (ev.xbutton.button == Button1) {
                    input->mouse_down[0] = true;
                    input->mouse_pressed[0] = true;
                } else if (ev.xbutton.button == Button3) {
                    input->mouse_down[1] = true;
                    input->mouse_pressed[1] = true;
                } else if (ev.xbutton.button == Button2) {
                    input->mouse_down[2] = true;
                    input->mouse_pressed[2] = true;
                } else if (ev.xbutton.button == Button4) {
                    input->scroll_y += 1.0f;
                } else if (ev.xbutton.button == Button5) {
                    input->scroll_y -= 1.0f;
                }
                break;

            case ButtonRelease:
                if (ev.xbutton.button == Button1) {
                    input->mouse_down[0] = false;
                    input->mouse_released[0] = true;
                } else if (ev.xbutton.button == Button3) {
                    input->mouse_down[1] = false;
                    input->mouse_released[1] = true;
                } else if (ev.xbutton.button == Button2) {
                    input->mouse_down[2] = false;
                    input->mouse_released[2] = true;
                }
                break;

            case KeyPress: {
                KeySym sym = XLookupKeysym(&ev.xkey, 0);
                int k = translate_keysym(sym);
                if (k >= 0) {
                    if (!input->keys[k]) {
                        input->keys_pressed[k] = true;
                    }
                    input->keys[k] = true;
                }
                break;
            }

            case KeyRelease: {
                // Ignore X11 auto-repeat key release immediately followed by press
                if (XPending(win->display) > 0) {
                    XEvent next_ev;
                    XPeekEvent(win->display, &next_ev);
                    if (next_ev.type == KeyPress &&
                        next_ev.xkey.time == ev.xkey.time &&
                        next_ev.xkey.keycode == ev.xkey.keycode) {
                        break;
                    }
                }
                KeySym sym = XLookupKeysym(&ev.xkey, 0);
                int k = translate_keysym(sym);
                if (k >= 0) {
                    input->keys[k] = false;
                }
                break;
            }

            default:
                break;
        }
    }

    return !win->should_close;
}

void platform_swap_buffers(PlatformWindow* win) {
    if (win && win->display && win->window) {
        glXSwapBuffers(win->display, win->window);
    }
}

void platform_set_vsync(PlatformWindow* win, bool enabled) {
    if (!win || !win->display) return;
    int interval = enabled ? 1 : 0;
    if (win->swap_interval_ext) {
        win->swap_interval_ext(win->display, win->window, interval);
    } else if (win->swap_interval_mesa) {
        win->swap_interval_mesa(static_cast<unsigned int>(interval));
    }
}

} // namespace rt

#endif // _WIN32
