#pragma once
// The kernel's pool and contiguous memory as host pointers, for the libraries that keep host pointers to what they
// allocate there (xd3d8, xdsound). The kernel's exports take and give guest addresses (spec M14-D2, D3); what they hand
// out is guest memory, so the conversion always holds.
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

#include "xkrnl/functions.h"

namespace xkrnl {

// ExAllocatePool and ExFreePool (nullptr when the pool is full).
inline void* pool_alloc(size_t bytes) {
    const PVOID block = ExAllocatePool(ULONG(bytes));
    return block ? xmem::host<void>(block) : nullptr;
}
inline void pool_free(const void* block) {
    if (block) ExFreePool(xmem::guest(block));
}

// MmAllocateContiguousMemoryEx and MmFreeContiguousMemory (nullptr when out of memory).
inline void* contiguous_alloc(ULONG bytes, ULONG highest, ULONG alignment, ULONG protect) {
    const PVOID block = MmAllocateContiguousMemoryEx(bytes, 0, highest, alignment, protect);
    return block ? xmem::host<void>(block) : nullptr;
}
inline void contiguous_free(const void* block) {
    if (block) MmFreeContiguousMemory(xmem::guest(block));
}

}  // namespace xkrnl
