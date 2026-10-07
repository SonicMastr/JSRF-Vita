#include "guest_arena.h"

#include <xplat/xplat.h>

namespace host {

bool image_block_covers(const ImageBlock& block, uintptr_t begin, uintptr_t end) {
    return block.start && uintptr_t(block.start) <= begin && end <= uintptr_t(block.end);
}

GuestArenaReservation reserve_guest_arena(const ImageBlock& block) {
    GuestArenaReservation r;
    if (image_block_covers(block, kGuestArenaBase, kGuestArenaBase + kGuestArenaBytes)) {
        r.base = reinterpret_cast<void*>(kGuestArenaBase);
        r.fixed = true;
        r.committed = true;
    } else {
        r.base = xplat_vm_reserve(nullptr, kGuestArenaBytes, 1);
    }
    r.size = r.base ? kGuestArenaBytes : 0;
    return r;
}

void protect_unused_image_block(const ImageBlock& block) {
    const uintptr_t slot_end = kKernelStateSlotBase + kKernelStateSlotBytes;
    if (!image_block_covers(block, kGuestArenaBase, slot_end)) return;
    const uintptr_t start = uintptr_t(block.start);
    const uintptr_t end = uintptr_t(block.end);
    // The section starts on a page (the linker's section alignment) and its size is whole pages (reserve.asm).
    if (kGuestArenaBase > start)
        xplat_vm_protect(reinterpret_cast<void*>(start), kGuestArenaBase - start, XPLAT_VM_NOACCESS, nullptr);
    if (end > slot_end) xplat_vm_protect(reinterpret_cast<void*>(slot_end), end - slot_end, XPLAT_VM_NOACCESS, nullptr);
}

KernelStateSlot reserve_kernel_state_slot(const ImageBlock& block) {
    KernelStateSlot s;
    if (image_block_covers(block, kKernelStateSlotBase, kKernelStateSlotBase + kKernelStateSlotBytes)) {
        s.base = reinterpret_cast<void*>(kKernelStateSlotBase);
        s.size = kKernelStateSlotBytes;
        s.fixed = true;
    }
    return s;
}

std::optional<std::string> deterministic_refusal(const GuestArenaReservation& arena, const KernelStateSlot& slot) {
    if (!arena.fixed) {
        return "lockstep: --deterministic needs the guest arena at 0x02000000, which was unavailable (see the arena: "
               "lines above)";
    }
    if (!slot.fixed) {
        return "lockstep: --deterministic needs the kernel state slot at 0x0A000000, which was unavailable (see the "
               "kernel state slot: line above)";
    }
    return std::nullopt;
}

}  // namespace host
