// Spec M4b-R3: in a fresh process, before anything else maps memory, the fixed guest arena range is free. This probe
// makes the same call jsrf.exe makes first thing in main(), but it is a different executable (randomised base, own
// imports), so it only shows the range is free in a plain process. `jsrf --check-layout` (the layout_check test) makes
// the same check in jsrf.exe itself.
#include <cstdint>
#include <cstdio>

#include "guest_arena.h"

int main() {
    const host::GuestArenaReservation arena = host::reserve_guest_arena();
    std::printf("arena: %s at 0x%08X\n", arena.fixed ? "fixed" : "fallback", unsigned(uintptr_t(arena.base)));
    // Spec M4b-D12: the kernel-state slot is reserved right after the arena and must be free too.
    const host::KernelStateSlot slot = host::reserve_kernel_state_slot();
    std::printf("kernel state slot: %s at 0x%08X\n", slot.fixed ? "fixed" : "missing", unsigned(uintptr_t(slot.base)));
    return arena.fixed && slot.fixed ? 0 : 1;
}
