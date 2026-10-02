// xplat time on SDL3 (spec M2 §6).
#include <SDL3/SDL.h>

#include "xplat/xplat.h"

extern "C" uint64_t xplat_monotonic_ns(void) {
    return SDL_GetTicksNS();
}

extern "C" int64_t xplat_utc_ns(void) {
    SDL_Time now = 0;   // nanoseconds since 1970-01-01 UTC
    SDL_GetCurrentTime(&now);
    return now;
}
