#pragma once
// Counters of the frame arenas' allocations and of the frames the queue absorbed (docs/superpowers/notes/
// 2026-10-17-arena-fragmentation.md). A frame arena is one contiguous allocation, so the PS Vita's 64 MiB newlib heap
// fails when no free hole is large enough, however much memory is free in total. These counters show what the
// recorder asks of the heap: how big the biggest allocation is, how often an arena that holds bytes is replaced
// (old and new storage then exist together), how large frames get, and what the queue's absorption policy kept or
// discarded.
//
// Process-wide and thread-safe (relaxed atomics): the game thread reserves and pushes, and the queue's absorption runs
// on the game thread under the queue lock, while the render thread reads the totals for its log lines.
#include <cstddef>
#include <cstdint>
#include <string>

namespace rhi {

struct ArenaStats {
    uint64_t allocations = 0;           // arena allocations (a reserve that changed the capacity)
    uint64_t fresh_allocations = 0;     // of those, into an arena with no bytes: nothing was copied
    uint64_t populated_regrowths = 0;   // of those, into an arena holding bytes: old and new storage coexisted
    uint64_t large_allocations = 0;     // of all, of 1 MiB or more: the ones that need a big hole in the heap
    uint64_t largest_allocation = 0;    // the biggest capacity allocated, in bytes
    uint64_t largest_coexisting = 0;    // the biggest old + new capacity of a populated regrowth, in bytes
    uint64_t frames_pushed = 0;         // frames the game handed to the queue
    uint64_t largest_frame_bytes = 0;   // the most arena bytes one pushed frame held
    uint64_t largest_frame_draws = 0;   // the most draws one pushed frame held
    uint64_t largest_draw_storage = 0;  // the biggest capacity of a frame's draw vector, in bytes (contiguous too)
    uint64_t frames_over_reservation = 0;   // pushed frames that outgrew the queue's FrameReservation
    uint64_t absorbed_frames = 0;       // dropped frames whose resources moved into the next frame
    uint64_t absorbed_passes = 0;       // target passes moved with them
    uint64_t discarded_passes = 0;      // target passes not moved: the receiving frame had no room (the bound)
    uint64_t absorbed_bytes = 0;        // arena bytes the moved passes' draws occupy in the receiving frames
    uint64_t discarded_bytes = 0;       // arena bytes of the discarded passes' draws
};

ArenaStats arena_stats();
void reset_arena_stats();
// One log line: "rhi arena: <n> allocations (...), ...". Sizes in KiB.
std::string format_arena_stats(const ArenaStats& stats);

namespace detail {
// Recorders for the arena code; not for callers outside rhi.
void note_arena_allocation(size_t old_capacity, size_t new_capacity, bool populated);
void note_frame_pushed(uint64_t arena_bytes, uint64_t draws, uint64_t draw_storage_bytes);
void note_frame_over_reservation();
void note_absorption(uint64_t passes_moved, uint64_t passes_discarded, uint64_t bytes_moved, uint64_t bytes_discarded);
}  // namespace detail

}  // namespace rhi
