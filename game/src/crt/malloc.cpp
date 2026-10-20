// The CRT's heap front end (spec M11 §4 item 8), over XAPILIB's heap. Each calls GetProcessHeap (0x0014A838) and the
// heap's entry points as the original does.
#include "crt/malloc.h"

#include "game/global.h"
#include "game/kernel.h"
#include "xapi/heap.h"

namespace game::crt {

// 0x0017C900. The rounding is skipped only for __active_heap == 1 (another CRT heap; it is 0 here).
xmem::GuestAddr heap_alloc(uint32_t size) {
    if (size == 0) size = 1;
    if (global<uint32_t>(kActiveHeap) != 1) size = (size + 0xF) & 0xFFFFFFF0;
    return xapi::allocate(xapi::process_heap(), 0, size);
}

// 0x0017C927. On failure with a non-zero mode the original asks the new handler (_callnewh, 0x0017F1BC) and retries.
xmem::GuestAddr nh_malloc(uint32_t size, uint32_t new_handler_mode) {
    if (size > 0xFFFFFFE0) return 0;
    const xmem::GuestAddr block = heap_alloc(size);
    if (block != 0 || new_handler_mode == 0) return block;
    unreachable("__nh_malloc: the new handler (_newmode 0x00265204 is 0, heap survey §8)");
}

// 0x0017C953: __nh_malloc(size, _newmode).
xmem::GuestAddr malloc(uint32_t size) {
    return nh_malloc(size, global<uint32_t>(kNewMode));
}

namespace {
FreeFilter g_free_filter = nullptr;
}  // namespace

void set_free_filter(FreeFilter filter) {
    g_free_filter = filter;
}

// 0x0017C965: HeapFree(GetProcessHeap(), 0, pointer).
void free(xmem::GuestAddr pointer) {
    if (pointer == 0) return;
    if (g_free_filter && g_free_filter(pointer)) return;   // spec M19-D4: kept for the host to free later
    if (global<uint32_t>(kActiveHeap) == 3)
        unreachable("_free: the small-block heap (__active_heap 0x0027E060 is 0, heap survey §8)");
    xapi::heap_free(xapi::process_heap(), 0, pointer);
}

// 0x0017E64C. Unlike _heap_alloc it does not round the size; a size above 0xFFFFFFE0 fails.
xmem::GuestAddr realloc(xmem::GuestAddr pointer, uint32_t size) {
    if (pointer == 0) return crt::malloc(size);
    if (size == 0) {
        crt::free(pointer);
        return 0;
    }
    if (global<uint32_t>(kActiveHeap) == 3)
        unreachable("_realloc: the small-block heap (__active_heap 0x0027E060 is 0, heap survey §8)");
    xmem::GuestAddr moved = 0;
    if (size <= 0xFFFFFFE0) moved = xapi::reallocate(xapi::process_heap(), 0, pointer, size);
    if (moved != 0 || global<uint32_t>(kNewMode) == 0) return moved;
    unreachable("_realloc: the new handler (_newmode 0x00265204 is 0, heap survey §8)");
}

// 0x0017E807: RtlSizeHeap(GetProcessHeap(), 0, pointer).
uint32_t msize(xmem::GuestAddr pointer) {
    if (global<uint32_t>(kActiveHeap) == 3)
        unreachable("_msize: the small-block heap (__active_heap 0x0027E060 is 0, heap survey §8)");
    return xapi::block_size(xapi::process_heap(), 0, pointer);
}

// 0x00180D39. It rounds to 16 only for __active_heap == 3, which it is not.
xmem::GuestAddr calloc_crt(uint32_t count, uint32_t size) {
    uint32_t total = count * size;
    if (total == 0) total = 1;
    xmem::GuestAddr block = 0;
    if (total <= 0xFFFFFFE0) {
        if (global<uint32_t>(kActiveHeap) == 3) total = (total + 0xF) & 0xFFFFFFF0;
        block = xapi::allocate(xapi::process_heap(), xapi::kHeapZeroMemory, total);
    }
    if (block != 0 || global<uint32_t>(kNewMode) == 0) return block;
    unreachable("_calloc_crt: the new handler (_newmode 0x00265204 is 0, heap survey §8)");
}

}  // namespace game::crt
