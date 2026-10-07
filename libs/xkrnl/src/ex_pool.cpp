// The kernel pool (spec M2 §4.4): ExAllocatePool blocks come from the low pool, which keeps each block's size.
#include "kernel_state.h"
#include "xkrnl/functions.h"

namespace xkrnl {

PVOID XBOXAPI ExAllocatePoolWithTag(ULONG NumberOfBytes, ULONG /*Tag*/) {
    // The tag only labels the block for debugging tools. A failed allocation is guest address 0.
    void* block = detail::state().pool.alloc(NumberOfBytes);
    return block ? xmem::guest(block) : 0;
}

PVOID XBOXAPI ExAllocatePool(ULONG NumberOfBytes) {
    return ExAllocatePoolWithTag(NumberOfBytes, 0x656E6F4E);   // 'None', the tag the Xbox kernel uses here
}

void XBOXAPI ExFreePool(PVOID P) {
    detail::state().pool.free(P ? xmem::host<void>(P) : nullptr);
}

ULONG XBOXAPI ExQueryPoolBlockSize(PVOID PoolBlock) {
    return ULONG(detail::state().pool.size_of(PoolBlock ? xmem::host<void>(PoolBlock) : nullptr));
}

}  // namespace xkrnl
