#pragma once
// Converting between host pointers and the 32-bit addresses Xbox structures hold, through xmem (spec M14-D2): every
// pointer xd3d8 stores in a guest-visible field comes from the kernel (the pool or contiguous memory), which is guest
// memory, so the address always fits; anything else is a bug and xmem::guest stops the process. The kernel's exports
// take and give guest addresses, so its memory is reached through the helpers below.
#include <xkrnl/functions.h>
#include <xmem/guest.h>

#include <cstdint>

#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

inline DWORD guest_address(const void* p) {
    return xmem::guest(p);
}

// Guest address 0 is a null pointer (nothing of the guest's lies there), which xmem::host alone would turn into the
// base's own address when the base is not 0.
template <typename T>
T* guest_ptr(DWORD address) {
    return address ? xmem::host<T>(address) : nullptr;
}

// A host pointer into guest memory as the GuestPtr an entry point takes (null stays null), for xd3d8's own calls of
// its entry points (spec M14-D3).
template <typename T>
xmem::GuestPtr<T> as_guest(T* p) {
    return xmem::GuestPtr<T>::from(p);
}

// ExAllocatePool and ExFreePool as host pointers (nullptr when the pool is full).
inline void* pool_alloc(size_t bytes) {
    const xkrnl::PVOID block = xkrnl::ExAllocatePool(xkrnl::ULONG(bytes));
    return block ? xmem::host<void>(block) : nullptr;
}
inline void pool_free(const void* block) {
    if (block) xkrnl::ExFreePool(xmem::guest(block));
}

// MmAllocateContiguousMemoryEx and MmFreeContiguousMemory as host pointers (nullptr when out of memory).
inline void* contiguous_alloc(DWORD bytes, DWORD highest, DWORD alignment, DWORD protect) {
    const xkrnl::PVOID block = xkrnl::MmAllocateContiguousMemoryEx(bytes, 0, highest, alignment, protect);
    return block ? xmem::host<void>(block) : nullptr;
}
inline void contiguous_free(const void* block) {
    if (block) xkrnl::MmFreeContiguousMemory(xmem::guest(block));
}

}  // namespace xd3d8::detail
