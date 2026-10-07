// xplat window and events on SDL3 (spec M3a §4.5).
#include <SDL3/SDL.h>

#include <atomic>

#include "sdl/input_internal.h"
#include "xplat/xplat.h"

struct xplat_window {
    SDL_Window* window;
};

namespace {

// Set once a close request has been seen; xplat_pump_events() keeps returning 0 after that, so a caller that polls
// it again cannot miss the request. jsrf.exe has one window; creating a window starts with no request pending.
std::atomic<bool> g_close_requested{false};

}  // namespace

extern "C" xplat_window* xplat_window_create(const char* title, int width, int height, int hidden) {
    return xplat_window_create_ex(title, width, height, hidden ? XPLAT_WINDOW_HIDDEN : 0);
}

extern "C" xplat_window* xplat_window_create_ex(const char* title, int width, int height, uint32_t flags) {
    if (width <= 0 || height <= 0) {
        SDL_SetError("xplat_window_create: size %dx%d is not positive", width, height);
        return nullptr;
    }
    // SDL_InitSubSystem counts its calls, so every window adds one reference and xplat_window_destroy drops it.
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) return nullptr;
    g_close_requested = false;
    SDL_WindowFlags sdl_flags = 0;
    if (flags & XPLAT_WINDOW_HIDDEN) sdl_flags |= SDL_WINDOW_HIDDEN;
    if (flags & XPLAT_WINDOW_OPENGL_ES) {
        // OpenGL ES 2.0 (the Vita's API, spec M13 §3). The attributes stay set for later windows; a window without the
        // flag never makes a GL context, so they do not matter there.
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
        sdl_flags |= SDL_WINDOW_OPENGL;
    }
    SDL_Window* sdl = SDL_CreateWindow(title, width, height, sdl_flags);
    if (!sdl) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        return nullptr;
    }
    return new xplat_window{sdl};
}

extern "C" void xplat_window_set_title(xplat_window* window, const char* title) {
    SDL_SetWindowTitle(window->window, title);
}

extern "C" void xplat_window_destroy(xplat_window* window) {
    if (!window) return;
    SDL_DestroyWindow(window->window);
    delete window;
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

extern "C" void* xplat_window_native(xplat_window* window) {
    return window->window;
}

extern "C" int xplat_pump_events(void) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
            g_close_requested = true;
        xplat_sdl::input_handle_event(event);   // gamepads plugged in or out, keys (spec M4a-D7)
    }
    xplat_sdl::input_publish();   // the per-port snapshot the game's thread reads
    return g_close_requested ? 0 : 1;
}

extern "C" const char* xplat_last_error(void) {
    return SDL_GetError();   // SDL keeps the message per thread and returns "" when there is none
}
