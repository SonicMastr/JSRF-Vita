// SDL's Vita timer truncates nanoseconds to microseconds, and its precise tail
// can call sceKernelDelayThreadCB(0). The devkit rejects that with INVALID_ARGUMENT
// (Vita notes section 5; external/SDL/src/timer/vita/SDL_systimer.c).
#include <psp2/kernel/threadmgr.h>
#include <algorithm>
#include <cstdint>
#include "xplat/xplat.h"

extern "C" void xplat_yield(void) {
    // A positive minimum delay lets other ready threads run without the invalid zero call.
    sceKernelDelayThreadCB(1);
}

extern "C" void xplat_sleep_ns(uint64_t ns) {
    if (ns == 0) {
        xplat_yield();
        return;
    }
    const uint64_t start = xplat_monotonic_ns();
    const uint64_t deadline = ns > UINT64_MAX - start ? UINT64_MAX : start + ns;
    for (;;) {
        const uint64_t now = xplat_monotonic_ns();
        if (now >= deadline) return;
        // Keep long waits interruptible, correct oversleep against the deadline,
        // and round up so every positive remainder makes a positive SDK call.
        const uint64_t chunk = std::min(deadline - now, uint64_t(1'000'000'000));
        const uint32_t usec = uint32_t(chunk / 1000 + (chunk % 1000 != 0));
        sceKernelDelayThreadCB(usec);
    }
}
