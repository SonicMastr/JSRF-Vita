#pragma once
// The CRT's heap front end (spec M11 §4 item 8): the libcmt functions the game reaches through its malloc and free
// thunks (0x0004A8F0, 0x0004A900), over XAPILIB's process heap. They take and return guest addresses (spec M11-D1).
//
// Two CRT globals select paths the game never takes: __active_heap (0x0027E060) is 0, so the CRT uses the process heap
// without its own lock, and _newmode (0x00265204) is 0, so a failed malloc does not call the new handler. Nothing
// writes either (both are .bss, heap survey §8); the paths they would select stop the program (spec M11-D4).
#include <xmem/guest.h>

#include <cstdint>

namespace game::crt {

constexpr xmem::GuestAddr kActiveHeap = 0x0027E060;   // __active_heap
constexpr xmem::GuestAddr kNewMode = 0x00265204;      // _newmode

// _heap_alloc, 0x0017C900 (cdecl: size): the size (0 counts as 1) rounded up to 16 bytes, from the process heap.
xmem::GuestAddr heap_alloc(uint32_t size);
// __nh_malloc, 0x0017C927 (cdecl: size, new-handler mode): 0 for a size above 0xFFFFFFE0.
xmem::GuestAddr nh_malloc(uint32_t size, uint32_t new_handler_mode);
// _malloc, 0x0017C953 (cdecl: size).
xmem::GuestAddr malloc(uint32_t size);
// _free, 0x0017C965 (cdecl: pointer): a null pointer is ignored.
void free(xmem::GuestAddr pointer);
// Spec M19-D4 (MH3's DeferFree): while the overlapped draw thread may still read blocks the update frees (task
// deletions, trail records), the host keeps them allocated until the draw is done. A filter that returns true keeps
// `pointer`: free returns without freeing it, and the host frees it later through free, with the filter unset or saying
// false. Null (the default): every free frees, as the original does. Set by the host before guest code runs.
using FreeFilter = bool (*)(xmem::GuestAddr pointer);
void set_free_filter(FreeFilter filter);
// _realloc, 0x0017E64C (cdecl: pointer, size): malloc for a null pointer, free (and 0) for a size of 0.
xmem::GuestAddr realloc(xmem::GuestAddr pointer, uint32_t size);
// _msize, 0x0017E807 (cdecl: pointer).
uint32_t msize(xmem::GuestAddr pointer);
// _calloc_crt, 0x00180D39 (cdecl: count, size): count * size zeroed bytes (the product wraps, as the original's IMUL).
xmem::GuestAddr calloc_crt(uint32_t count, uint32_t size);

}  // namespace game::crt
