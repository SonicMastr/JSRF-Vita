// Spec M4b-R3: in a fresh process, before anything else maps memory, the fixed guest arena range is free. jsrf.exe makes
// the same call first thing in main(); this probe links the same host libraries, so it sees the same start-up mappings.
#include <cstdint>
#include <cstdio>

#include "guest_arena.h"

int main() {
    const host::GuestArenaReservation arena = host::reserve_guest_arena();
    std::printf("arena: %s at 0x%08X\n", arena.fixed ? "fixed" : "fallback", unsigned(uintptr_t(arena.base)));
    return arena.fixed ? 0 : 1;
}
