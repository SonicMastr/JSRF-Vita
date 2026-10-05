#pragma once
// The guest arena's address range (spec M4b-D2): 512 MB at 0x10000000, reserved at the very start of main(), before
// the log, SDL and the GPU driver map anything, so that the same requests get the same addresses on every run.
#include <cstddef>
#include <cstdint>

namespace host {

constexpr uintptr_t kGuestArenaBase = 0x10000000;
constexpr size_t kGuestArenaBytes = size_t(512) << 20;   // up to 0x30000000

struct GuestArenaReservation {
    void* base = nullptr;   // null if not even the fallback could be reserved
    size_t size = 0;
    bool fixed = false;     // at kGuestArenaBase: the only layout deterministic runs accept
};

// The fixed range, or else any free 512 MB below 2 GB (spec M4b-D2's fallback, which keeps normal play working).
GuestArenaReservation reserve_guest_arena();

}  // namespace host
