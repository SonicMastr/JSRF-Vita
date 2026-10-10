#include "guest_memory.h"

#include <xmem/guest.h>
#include <xplat/xplat.h>

namespace native {

GuestMemory::~GuestMemory() {
    if (!base_) return;
    xplat_vm_release(base_);
    xmem::set_base(saved_base_);
}

bool GuestMemory::reserve(std::string& err, ReserveBlock reserve_block) {
    // Anywhere: nothing in the block depends on its host address (spec M14-D2). Below 4 GB is not needed either.
    base_ = static_cast<uint8_t*>(reserve_block ? reserve_block(kGuestBlockEnd)
                                              : xplat_vm_reserve(nullptr, kGuestBlockEnd, 0));
    if (!base_) {
        err = "cannot reserve the guest block (" + std::to_string(kGuestBlockEnd) + " bytes, " +
              std::to_string(kGuestBlockEnd >> 20) + " MiB)";
        return false;
    }
    saved_base_ = xmem::base();
    xmem::set_base(reinterpret_cast<uintptr_t>(base_));
    return true;
}

bool GuestMemory::commit_image(uint32_t address, uint32_t size) {
    if (!base_ || size == 0 || address >= kImageEnd || size > kImageEnd - address) return false;
    // Freshly committed pages read as zeros, which the XBE's uninitialised data relies on.
    return xplat_vm_commit(base_ + address, size, XPLAT_VM_READ | XPLAT_VM_WRITE) != 0;
}

xkrnl::GuestArenaRange GuestMemory::arena() const {
    xkrnl::GuestArenaRange range;
    range.base = base_ ? base_ + kArenaBase : nullptr;
    range.size = base_ ? kArenaBytes : 0;
    return range;
}

}  // namespace native
