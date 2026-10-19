// xplat threads on SDL3 (spec M2 §6).
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdint>
#include <thread>
#include <type_traits>

#include "common/thread_handle.h"
#include "common/thread_registry.h"
#include "xplat/xplat.h"

// The thread entry function is handed to SDL as-is, so the two function types must be identical. SDL_ThreadFunction
// is declared SDLCALL, which is __cdecl on Windows, the same as MSVC's default for xplat_thread_fn.
static_assert(std::is_same_v<xplat_thread_fn, SDL_ThreadFunction>,
              "xplat_thread_fn must match SDL_ThreadFunction (calling convention included)");

// xplat_thread wraps SDL's handle so the C API does not expose SDL types (common/thread_handle.h); on the PS Vita it may
// instead be a thread xplat created itself (src/vita/thread_placed.cpp).

extern "C" xplat_thread* xplat_thread_create(xplat_thread_fn fn, void* arg, size_t stack_size, const char* name) {
    SDL_PropertiesID props = SDL_CreateProperties();
    if (!props) return nullptr;
    SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, reinterpret_cast<void*>(fn));
    SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_USERDATA_POINTER, arg);
    SDL_SetStringProperty(props, SDL_PROP_THREAD_CREATE_NAME_STRING, name ? name : "xplat");
    if (stack_size != 0) SDL_SetNumberProperty(props, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, Sint64(stack_size));
    SDL_Thread* t = SDL_CreateThreadWithProperties(props);
    SDL_DestroyProperties(props);
    if (!t) return nullptr;
    // The census (spec M18-D1): every SDL backend sets the thread's id on the creating thread (the Vita's is the
    // SceUID, src/thread/vita/SDL_systhread.c), and it equals what SDL_GetCurrentThreadID returns inside the thread.
    xplat::detail::register_thread(SDL_GetThreadID(t), name ? name : "xplat");
    auto* thread = new xplat_thread;
    thread->sdl = t;
    return thread;
}

extern "C" int xplat_thread_join(xplat_thread* thread) {
#if defined(__vita__)
    if (thread->placed) return xplat::detail::placed_join(thread);
#endif
    int status = 0;
    const SDL_ThreadID id = SDL_GetThreadID(thread->sdl);
    SDL_WaitThread(thread->sdl, &status);
    xplat::detail::unregister_thread(id);
    delete thread;
    return status;
}

extern "C" void xplat_thread_detach(xplat_thread* thread) {
#if defined(__vita__)
    if (thread->placed) {
        xplat::detail::placed_detach(thread);
        return;
    }
#endif
    SDL_DetachThread(thread->sdl);
    delete thread;
}

extern "C" int xplat_thread_set_priority_of(xplat_thread* thread, xplat_placement placement) {
    if (!thread) return 0;
#if defined(__vita__)
    const uint64_t id = thread->placed ? xplat::detail::placed_id(thread) : uint64_t(SDL_GetThreadID(thread->sdl));
#else
    const uint64_t id = uint64_t(SDL_GetThreadID(thread->sdl));
#endif
    return xplat::detail::set_thread_priority_by_id(id, placement);
}

#if !defined(__vita__)
namespace {

// A desktop's placed thread (spec M18-D5): SDL creates it, and it sets its level before its function runs, since SDL
// takes no priority at creation. The Vita's own creation is src/vita/thread_placed.cpp.
struct DesktopStart {
    xplat_thread_fn fn;
    void* arg;
    xplat_priority level;
};

int SDLCALL run_at_level(void* data) {
    const DesktopStart start = *static_cast<DesktopStart*>(data);
    delete static_cast<DesktopStart*>(data);
    xplat_thread_set_priority(start.level);
    return start.fn(start.arg);
}

}  // namespace

extern "C" xplat_thread* xplat_thread_create_placed(xplat_thread_fn fn, void* arg, size_t stack_size, const char* name,
                                                    xplat_placement placement) {
    auto* start = new DesktopStart{fn, arg, placement.desktop_level};
    xplat_thread* thread = xplat_thread_create(&run_at_level, start, stack_size, name);
    if (!thread) delete start;
    return thread;
}

extern "C" int xplat_thread_set_own_placement(xplat_placement placement) {
    return xplat_thread_set_priority(placement.desktop_level);
}

extern "C" int xplat_cpu_usable(int cpu) {
    return cpu >= 0 && cpu < xplat_cpu_count() ? 1 : 0;
}
#endif

extern "C" uint64_t xplat_thread_current_id(void) {
    return SDL_GetCurrentThreadID();
}

extern "C" int xplat_cpu_count(void) {
    return std::max(SDL_GetNumLogicalCPUCores(), 1);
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

#if !defined(__vita__)
namespace {

// The last stretch of a sleep is done with SDL_DelayPrecise, which wakes up early and busy-waits for the rest, so
// short Xbox delays (KeDelayExecutionThread) stay accurate. 2 ms leaves room for the ~1 ms timer granularity.
constexpr uint64_t kPreciseTailNs = 2'000'000;

// The longest single SDL_DelayNS call. SDL's Windows timer takes a signed 64-bit count of 100 ns units, so a huge
// request would wrap; sleeping in chunks of this size keeps every call well inside that range.
constexpr uint64_t kLongestChunkNs = 1'000'000'000;

}  // namespace

extern "C" void xplat_sleep_ns(uint64_t ns) {
    // NT's zero-length delay gives up the time slice, and so does this.
    if (ns == 0) {
        xplat_yield();
        return;
    }
    // Work towards a deadline instead of adding up sleeps, so oversleeping one chunk shortens the next.
    // The deadline saturates, so a huge `ns` means "very long", not "wrapped to nothing".
    const uint64_t start = SDL_GetTicksNS();
    const uint64_t deadline = ns > UINT64_MAX - start ? UINT64_MAX : start + ns;
    for (;;) {
        const uint64_t now = SDL_GetTicksNS();
        if (now >= deadline) return;
        const uint64_t remaining = deadline - now;
        if (remaining <= kPreciseTailNs) {
            SDL_DelayPrecise(remaining);
            return;
        }
        const uint64_t coarse = remaining - kPreciseTailNs;
        SDL_DelayNS(coarse < kLongestChunkNs ? coarse : kLongestChunkNs);
    }
}

extern "C" void xplat_yield(void) {
    // SDL_DelayNS(0) is not a yield on Windows: it arms a waitable timer that is already due and returns without
    // a context switch. std::this_thread::yield is SwitchToThread on MSVC and sched_yield elsewhere.
    std::this_thread::yield();
}
#endif
