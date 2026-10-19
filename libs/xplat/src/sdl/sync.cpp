// xplat mutexes and condition variables on SDL3 (spec M2 §6). The opaque xplat types are SDL's own objects
// under another name: they are only ever converted back here, never dereferenced as xplat types.
#include <SDL3/SDL.h>

#include <cstdint>

#include "xplat/xplat.h"

namespace {
SDL_Mutex* sdl(xplat_mutex* m) { return reinterpret_cast<SDL_Mutex*>(m); }
SDL_Condition* sdl(xplat_cond* c) { return reinterpret_cast<SDL_Condition*>(c); }
SDL_Semaphore* sdl(xplat_semaphore* s) { return reinterpret_cast<SDL_Semaphore*>(s); }

// SDL's public API takes whole milliseconds; round up so a wait never ends early. Dividing first, then adding the
// remainder, cannot overflow the way `ns + 999'999` would for ns near UINT64_MAX.
Sint32 whole_ms(uint64_t ns) {
    uint64_t ms = ns / 1'000'000 + (ns % 1'000'000 != 0 ? 1 : 0);
    if (ms > INT32_MAX) ms = INT32_MAX;   // about 24.8 days: the longest wait SDL can express
    return Sint32(ms);
}
}  // namespace

// SDL3 mutexes are recursive, which is what xplat.h promises.
extern "C" xplat_mutex* xplat_mutex_create(void) { return reinterpret_cast<xplat_mutex*>(SDL_CreateMutex()); }
extern "C" void xplat_mutex_lock(xplat_mutex* m) { SDL_LockMutex(sdl(m)); }
extern "C" int xplat_mutex_try_lock(xplat_mutex* m) { return SDL_TryLockMutex(sdl(m)) ? 1 : 0; }
extern "C" void xplat_mutex_unlock(xplat_mutex* m) { SDL_UnlockMutex(sdl(m)); }
extern "C" void xplat_mutex_destroy(xplat_mutex* m) { SDL_DestroyMutex(sdl(m)); }

extern "C" xplat_cond* xplat_cond_create(void) { return reinterpret_cast<xplat_cond*>(SDL_CreateCondition()); }
extern "C" void xplat_cond_wait(xplat_cond* c, xplat_mutex* m) { SDL_WaitCondition(sdl(c), sdl(m)); }

extern "C" int xplat_cond_wait_timeout_ns(xplat_cond* c, xplat_mutex* m, uint64_t ns) {
    return SDL_WaitConditionTimeout(sdl(c), sdl(m), whole_ms(ns)) ? 1 : 0;
}

extern "C" void xplat_cond_signal(xplat_cond* c) { SDL_SignalCondition(sdl(c)); }
extern "C" void xplat_cond_broadcast(xplat_cond* c) { SDL_BroadcastCondition(sdl(c)); }
extern "C" void xplat_cond_destroy(xplat_cond* c) { SDL_DestroyCondition(sdl(c)); }

extern "C" xplat_semaphore* xplat_semaphore_create(uint32_t initial_count) {
    return reinterpret_cast<xplat_semaphore*>(SDL_CreateSemaphore(initial_count));
}
extern "C" void xplat_semaphore_post(xplat_semaphore* s) { SDL_SignalSemaphore(sdl(s)); }
extern "C" int xplat_semaphore_wait_timeout_ns(xplat_semaphore* s, uint64_t ns) {
    return SDL_WaitSemaphoreTimeout(sdl(s), whole_ms(ns)) ? 1 : 0;
}
extern "C" void xplat_semaphore_destroy(xplat_semaphore* s) { SDL_DestroySemaphore(sdl(s)); }
