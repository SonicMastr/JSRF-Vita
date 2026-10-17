#pragma once
// M15-D4: PC GLES2 new_game measurement and installed newlib findings are recorded in the M15 memory note.
#include <cstdint>

namespace host::native_host::vita {
// PC debug CRT peak: 52,244,060 payload bytes; 64 MiB leaves 14,864,804 bytes for allocator and platform differences.
inline constexpr uint32_t kHeapBytes = 64u << 20;
// PC Windows x64 committed backing: guest max 28,672 bytes, launcher 73,728 bytes (M15 memory note).
// Allow larger ARM/compiler/platform frames and unmeasured routes; device checks are still required.
inline constexpr uint32_t kGuestHostStackBytes = 256u << 10;
inline constexpr uint32_t kMainStackBytes = 512u << 10;
// Future guest/worker/service stacks use at most 2.5 MiB in the observed route; retain 5.5 MiB extra headroom.
// This is free RAM outside vitaGL, after the heap and guest block are backed (M15 memory note).
inline constexpr uint32_t kRendererFreeRamBytes = 8u << 20;
// Each of the three frame recordings (rhi::FrameQueue's fresh_recordings on the Vita) is given this arena and this many
// draw records when it is first acquired, in the first frames of the run while the heap is still whole, and never
// allocates again (rhi::FrameReservation; docs/superpowers/notes/2026-10-17-arena-fragmentation.md). Allocating and
// freeing arenas of 5, 6, 8 and 11 MiB between the game's other allocations left no 8 MiB hole in the 64 MiB heap by
// frame 1,329 of fast_route213, with 27 MB free. 8 MiB holds the largest frame measured (7.9 MiB of draw bytes in
// the new_game route, 5.3 MiB in fast_route213 with GPU vertices); 1,024 draws hold the 605 of fast_route213's
// largest. A frame beyond either still records, by growing as before, and is counted ("over their reservation" in
// the log). Three recordings of this size are 24 MiB of arena and about 4 MiB of draw records.
inline constexpr uint32_t kRecordingArenaMib = 8;
inline constexpr uint32_t kRecordingDraws = 1024;
void log_free_memory(const char* phase);
// One log line with newlib's heap state: bytes obtained from the system, in use, free (and the largest single free
// block, which mallinfo does not report, is bounded by the free total). Fragmentation shows as a large free total
// with allocation failures (docs/superpowers/notes/2026-10-17-arena-fragmentation.md).
void log_heap(const char* phase);
// Spec M17-D3, at render-loop exit: "memory: heap arena <n>, in use <n>, free user <n>, cdram <n>, contiguous <n>" (newlib's
// mallinfo and the kernel's free bytes), so a route's heap peak with the bank loaded is read against the 64 MiB heap.
void log_exit_memory();
// Spec M16-D10: ARM 444, bus 222, GPU 222 and GPU crossbar 166 MHz, the highest standard Vita configuration (the
// defaults are lower: the GPU runs at 111 MHz, M16 GPU dive). Logs a warning for a setting the system refuses.
void raise_clocks();
void install_allocation_failure_handler();
}  // namespace host::native_host::vita
