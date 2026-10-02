// The kernel pool (spec M2 §4.4): ExAllocatePool blocks come from the low pool, which keeps each block's size.
#include "kernel_state.h"
#include "xkrnl/functions.h"

namespace xkrnl {

PVOID XBOXAPI ExAllocatePoolWithTag(ULONG NumberOfBytes, ULONG /*Tag*/) {
    // The tag only labels the block for debugging tools.
    return detail::state().pool.alloc(NumberOfBytes);
}

PVOID XBOXAPI ExAllocatePool(ULONG NumberOfBytes) {
    return ExAllocatePoolWithTag(NumberOfBytes, 0x656E6F4E);   // 'None', the tag the Xbox kernel uses here
}

void XBOXAPI ExFreePool(PVOID P) {
    detail::state().pool.free(P);
}

ULONG XBOXAPI ExQueryPoolBlockSize(PVOID PoolBlock) {
    return ULONG(detail::state().pool.size_of(PoolBlock));
}

}  // namespace xkrnl
