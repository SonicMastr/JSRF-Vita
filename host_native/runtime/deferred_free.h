#pragma once
// Spec M19-D4, stage 2 task 3: MH3's DeferFree. While the overlapped draw job may still read blocks the next update frees
// (a deleted task's object, a trail's records), the update's frees are kept: game::crt::free hands each block to this
// list instead of the heap, and the list frees them after the join, when the draw is done. Frees on the draw thread
// (xmem::thread_tag() == kDrawThreadTag) go to the heap at once: the update never reads what the draw frees.
//
// The heap itself needs no more: the process heap is serialized by its own kernel critical section (heap survey
// 2026-10-06-m11-heap-survey.md: XapiInitProcess 0x0014AE08 creates it with HEAP_GROWABLE and no HEAP_NO_SERIALIZE),
// so the two guest threads' allocations and frees take turns.
//
// Only the update thread opens, fills and flushes the list, so it needs no lock. Installed only for
// --draw-thread overlap.
#include <xmem/guest.h>

#include <cstddef>

namespace native {

// Sets game::crt's free filter to this list (once, at boot).
void install_deferred_free();
// Removes the filter and forgets the list (tests, and the exit).
void uninstall_deferred_free();
// From now on the calling thread's frees are kept (the update thread, when it hands a job to the draw thread).
void begin_deferring_frees();
// Stops keeping frees and frees every kept block in the order it was freed (the update thread, after the join).
// Returns how many it freed.
size_t flush_deferred_frees();
// Blocks kept and not yet flushed.
size_t deferred_free_count();

}  // namespace native
