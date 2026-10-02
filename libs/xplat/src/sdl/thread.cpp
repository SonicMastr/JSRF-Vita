// xplat threads on SDL3 (spec M2 §6).
#include <SDL3/SDL.h>

#include "xplat/xplat.h"

// Wraps SDL's handle so the C API does not expose SDL types.
struct xplat_thread {
    SDL_Thread* sdl = nullptr;
};

extern "C" xplat_thread* xplat_thread_create(xplat_thread_fn fn, void* arg, size_t stack_size, const char* name) {
    SDL_PropertiesID props = SDL_CreateProperties();
    if (!props) return nullptr;
    // xplat_thread_fn and SDL_ThreadFunction are both int (*)(void*) with the default calling convention.
    SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, reinterpret_cast<void*>(fn));
    SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_USERDATA_POINTER, arg);
    SDL_SetStringProperty(props, SDL_PROP_THREAD_CREATE_NAME_STRING, name ? name : "xplat");
    if (stack_size != 0) SDL_SetNumberProperty(props, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, Sint64(stack_size));
    SDL_Thread* t = SDL_CreateThreadWithProperties(props);
    SDL_DestroyProperties(props);
    if (!t) return nullptr;
    return new xplat_thread{t};
}

extern "C" int xplat_thread_join(xplat_thread* thread) {
    int status = 0;
    SDL_WaitThread(thread->sdl, &status);
    delete thread;
    return status;
}

extern "C" void xplat_thread_detach(xplat_thread* thread) {
    SDL_DetachThread(thread->sdl);
    delete thread;
}

extern "C" uint64_t xplat_thread_current_id(void) {
    return SDL_GetCurrentThreadID();
}

extern "C" int xplat_thread_set_priority(xplat_priority priority) {
    SDL_ThreadPriority p = SDL_THREAD_PRIORITY_NORMAL;
    switch (priority) {
        case XPLAT_PRIORITY_LOW: p = SDL_THREAD_PRIORITY_LOW; break;
        case XPLAT_PRIORITY_NORMAL: p = SDL_THREAD_PRIORITY_NORMAL; break;
        case XPLAT_PRIORITY_HIGH: p = SDL_THREAD_PRIORITY_HIGH; break;
        case XPLAT_PRIORITY_TIME_CRITICAL: p = SDL_THREAD_PRIORITY_TIME_CRITICAL; break;
    }
    return SDL_SetCurrentThreadPriority(p) ? 1 : 0;
}

extern "C" void xplat_sleep_ns(uint64_t ns) {
    // SDL_DelayPrecise busy-waits the last stretch, so short Xbox delays (KeDelayExecutionThread) stay accurate.
    SDL_DelayPrecise(ns);
}

extern "C" void xplat_yield(void) {
    // A zero-length delay gives up the rest of the time slice.
    SDL_DelayNS(0);
}
