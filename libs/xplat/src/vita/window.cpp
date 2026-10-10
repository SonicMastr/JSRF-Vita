// The xplat window on the PS Vita (spec M13 §3, M15). The display belongs to rhi's GLES2 backend, which drives it
// through vitaGL (libs/rhi/src/gles2/context_vita.cpp), and the installed SDL3 has no Vita GL driver, so SDL's video
// subsystem is not started here: two owners of sceGxm's display would fight. The window is only a record for the API;
// the event pump runs on SDL's event subsystem, which also polls the pad (SDL's Vita joystick driver) once
// xplat_input_init has started gamepads. There is no keyboard and no close button; the system's PS button suspends the
// application without telling it.
#include <SDL3/SDL.h>

#include <atomic>

#include "sdl/input_internal.h"
#include "common/vita_pad.h"
#include "vita/pad.h"
#include "xplat/xplat.h"

struct xplat_window {
    int width, height;   // as asked; the display is always 960x544
};

namespace {

// Set once a quit request has been seen (SDL_EVENT_QUIT); xplat_pump_events() keeps returning 0 after that.
std::atomic<bool> g_close_requested{false};
xplat::VitaQuitHold g_quit_hold;

}  // namespace

extern "C" xplat_window* xplat_window_create(const char* title, int width, int height, int hidden) {
    return xplat_window_create_ex(title, width, height, hidden ? XPLAT_WINDOW_HIDDEN : 0);
}

extern "C" xplat_window* xplat_window_create_ex(const char*, int width, int height, uint32_t) {
    if (width <= 0 || height <= 0) {
        SDL_SetError("xplat_window_create: size %dx%d is not positive", width, height);
        return nullptr;
    }
    // Counted like the SDL backend's video reference: xplat_window_destroy drops it.
    if (!SDL_InitSubSystem(SDL_INIT_EVENTS)) return nullptr;
    if (!xplat_vita::init_pad()) {
        SDL_QuitSubSystem(SDL_INIT_EVENTS);
        return nullptr;
    }
    g_close_requested = false;
    g_quit_hold = {};
    return new xplat_window{width, height};
}

extern "C" void xplat_window_set_title(xplat_window*, const char*) {}   // the Vita shows no title

extern "C" void xplat_window_destroy(xplat_window* window) {
    if (!window) return;
    delete window;
    xplat_vita::shutdown_pad();
    SDL_QuitSubSystem(SDL_INIT_EVENTS);
}

extern "C" void* xplat_window_native(xplat_window*) {
    return nullptr;   // no SDL window: the GLES2 backend opens the display itself
}

extern "C" int xplat_pump_events(void) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT) g_close_requested = true;
        xplat_sdl::input_handle_event(event);   // the pad arriving, and its buttons (spec M4a-D7)
    }
    xplat_vita::poll_pad();
    if (g_quit_hold.update(xplat_vita::pad_state().buttons, xplat_monotonic_ns())) g_close_requested = true;
    xplat_sdl::input_publish();
    return g_close_requested ? 0 : 1;
}

extern "C" const char* xplat_last_error(void) {
    return SDL_GetError();
}
