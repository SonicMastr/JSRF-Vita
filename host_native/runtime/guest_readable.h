#pragma once
// Whether [address, address + size) of guest memory may be read (the snapshot code reads objects the allocator may have freed since
// they were registered).
//   - On the PC (Windows, POSIX) a decommitted page faults, so the page book answers (xplat_vm_query).
//   - On the PS Vita the guest block is one physical block whose commit, decommit and protect change only xplat's book
//     (libs/xplat/src/vita/vm.cpp), so a read never faults inside it, and the book's mutex-guarded lookup is far too slow to ask
//     per object and per bone tree node (the device's s35: VmBook::query was 9.4 ms of a frame). A freed object is told from a live
//     one by its vtable, as before.
#include <xplat/xplat.h>

#include <cstdint>

#include <xmem/guest.h>

namespace native {

inline bool guest_readable(uint32_t address, uint32_t size) {
#if defined(__vita__)
    constexpr uint32_t kGuestEnd = 0x0A000000u;   // the XBE image then the arena (AGENTS.md, kernel rules)
    return address < kGuestEnd && size <= kGuestEnd - address;
#else
    const uint8_t* host = xmem::host<const uint8_t>(address);
    xplat_vm_region region;
    if (!xplat_vm_query(host, &region) || region.state != XPLAT_VM_COMMITTED || (region.prot & XPLAT_VM_READ) == 0) return false;
    return host + size <= static_cast<const uint8_t*>(region.base) + region.size;
#endif
}

}  // namespace native
