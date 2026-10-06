// XAPI's heap functions over the process heap (spec M11 §4 item 7).
#include "game/global.h"
#include "xapi/heap.h"

namespace game::xapi {

// 0x0014A838: MOV EAX, [0x0027DCD4]; RET.
xmem::GuestAddr process_heap() {
    return global<xmem::GuestAddr>(kProcessHeap);
}

// 0x0014A821: MOVZX EAX, AL after RtlFreeHeap.
uint32_t heap_free(xmem::GuestAddr heap, uint32_t flags, xmem::GuestAddr pointer) {
    return free_block(heap, flags, pointer);
}

// 0x0014A83E: RtlAllocateHeap([0x0027DCD4], (flags >> 3) & 8, size): LMEM_ZEROINIT (0x40) becomes HEAP_ZERO_MEMORY (8).
xmem::GuestAddr local_alloc(uint32_t flags, uint32_t size) {
    return allocate(global<xmem::GuestAddr>(kProcessHeap), (flags >> 3) & kHeapZeroMemory, size);
}

// 0x0014A85B: NEG AL; SBB EAX, EAX; NOT EAX; AND EAX, pointer: 0 when RtlFreeHeap succeeded, the pointer otherwise.
xmem::GuestAddr local_free(xmem::GuestAddr pointer) {
    return free_block(global<xmem::GuestAddr>(kProcessHeap), 0, pointer) != 0 ? 0 : pointer;
}

// 0x0014A805.
uint32_t heap_destroy(xmem::GuestAddr heap) {
    if (destroy_heap(heap) == 0) return 1;
    kernel::set_last_error(6);
    return 0;
}

}  // namespace game::xapi
