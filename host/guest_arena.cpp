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

KernelStateSlot reserve_kernel_state_slot() {
    KernelStateSlot s;
    s.base = xplat_vm_reserve_fixed(reinterpret_cast<void*>(kKernelStateSlotBase), kKernelStateSlotBytes);
    s.fixed = s.base != nullptr;
    s.size = s.base ? kKernelStateSlotBytes : 0;
    return s;
}

std::optional<std::string> deterministic_refusal(const GuestArenaReservation& arena, const KernelStateSlot& slot) {
    if (!arena.fixed) {
        return "lockstep: --deterministic needs the guest arena at 0x10000000, which was unavailable (see the arena: "
               "lines above)";
    }
    if (!slot.fixed) {
        return "lockstep: --deterministic needs the kernel state slot at 0x0F000000, which was unavailable (something "
               "already occupies that range; see the kernel state slot: line above)";
    }
    return std::nullopt;
}

}  // namespace host
