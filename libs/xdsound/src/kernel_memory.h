#pragma once
// The kernel's pool and contiguous memory as host pointers. The kernel's exports take and give guest addresses
// (spec M14-D2), and xdsound keeps host pointers to what it allocates; both are guest memory.
#include <xkrnl/functions.h>
#include <xmem/guest.h>

#include <cstddef>

namespace xdsound::detail {

// ExAllocatePool and ExFreePool (nullptr when the pool is full).
inline void* pool_alloc(size_t bytes) {
    const xkrnl::PVOID block = xkrnl::ExAllocatePool(xkrnl::ULONG(bytes));
    return block ? xmem::host<void>(block) : nullptr;
}
inline void pool_free(const void* block) {
    if (block) xkrnl::ExFreePool(xmem::guest(block));
}

// MmAllocateContiguousMemoryEx and MmFreeContiguousMemory (nullptr when out of memory).
inline void* contiguous_alloc(xkrnl::ULONG bytes, xkrnl::ULONG highest, xkrnl::ULONG alignment, xkrnl::ULONG protect) {
    const xkrnl::PVOID block = xkrnl::MmAllocateContiguousMemoryEx(bytes, 0, highest, alignment, protect);
    return block ? xmem::host<void>(block) : nullptr;
}
inline void contiguous_free(const void* block) {
    if (block) xkrnl::MmFreeContiguousMemory(xmem::guest(block));
}

}  // namespace xdsound::detail
