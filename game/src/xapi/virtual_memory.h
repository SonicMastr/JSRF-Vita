#pragma once
// XAPI's virtual memory (spec M11 §4 item 9): VirtualAlloc and VirtualFree, thin over the kernel's
// NtAllocateVirtualMemory and NtFreeVirtualMemory (game::kernel). The game calls VirtualAlloc with MEM_RESERVE |
// MEM_COMMIT (0x3000) and PAGE_READWRITE, and VirtualFree with MEM_RELEASE and size 0 (heap survey §1.2).
#include <xmem/guest.h>

#include <cstdint>

namespace game::xapi {

// VirtualAlloc, 0x00145A2F (stdcall: address, size, type, protect): the region's base, or 0 with the last error set
// from the kernel's status (XapiSetLastNTError).
xmem::GuestAddr virtual_alloc(xmem::GuestAddr address, uint32_t size, uint32_t type, uint32_t protect);
// VirtualFree, 0x00145A5D (stdcall: address, size, type): TRUE, or FALSE with the last error set. MEM_RELEASE with a
// non-zero size is refused first with STATUS_INVALID_PARAMETER, as the XDK does.
uint32_t virtual_free(xmem::GuestAddr address, uint32_t size, uint32_t type);

}  // namespace game::xapi
