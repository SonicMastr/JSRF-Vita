#include "guest_arena.h"

#include <xplat/xplat.h>

namespace host {

GuestArenaReservation reserve_guest_arena() {
    GuestArenaReservation r;
    r.base = xplat_vm_reserve_fixed(reinterpret_cast<void*>(kGuestArenaBase), kGuestArenaBytes);
    r.fixed = r.base != nullptr;
    if (!r.base) r.base = xplat_vm_reserve(nullptr, kGuestArenaBytes, 1);
    r.size = r.base ? kGuestArenaBytes : 0;
    return r;
}

}  // namespace host
