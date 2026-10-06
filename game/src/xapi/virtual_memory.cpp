// XAPI's virtual memory (spec M11 §4 item 9).
#include "xapi/virtual_memory.h"

#include "game/kernel.h"

namespace game::xapi {

// 0x00145A2F: NtAllocateVirtualMemory(&address, 0, &size, type, protect); the updated address on success.
xmem::GuestAddr virtual_alloc(xmem::GuestAddr address, uint32_t size, uint32_t type, uint32_t protect) {
    const kernel::NtStatus status = kernel::allocate_virtual_memory(&address, 0, &size, type, protect);
    if (status >= 0) return address;
    kernel::set_last_nt_error(status);
    return 0;
}

// 0x00145A5D. TEST BYTE PTR [type + 1], 0x80 is MEM_RELEASE (0x8000).
uint32_t virtual_free(xmem::GuestAddr address, uint32_t size, uint32_t type) {
    kernel::NtStatus status = kernel::NtStatus(0xC000000D);   // STATUS_INVALID_PARAMETER
    if ((type & 0x8000) == 0 || size == 0) {
        status = kernel::free_virtual_memory(&address, &size, type);
        if (status >= 0) return 1;
    }
    kernel::set_last_nt_error(status);
    return 0;
}

}  // namespace game::xapi
