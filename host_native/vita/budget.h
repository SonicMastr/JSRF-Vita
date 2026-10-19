#pragma once
// M15-D4: PC GLES2 new_game measurement and installed newlib findings are recorded in the M15 memory note.
#include <cstdint>

namespace host::native_host::vita {
// PC debug CRT peak: 52,244,060 payload bytes, of which 3 x 8,388,608 were the frame recordings' arenas. Spec M17-D5a
// moves the arenas out of the heap into memblocks of their own (vita/frame_arenas.cpp), so the heap shrinks by the same
// 24 MiB and user RAM is unchanged: 27,078,236 bytes in 40 MiB leave the 14,864,804 bytes for allocator and platform
// differences that 64 MiB left. (The device's peaks: the gxm bring-up's 59.9 MB with the 3.5 MiB headroom block
// becomes 34.7 MB; S6's game run with the arenas out obtained 31,358,976 bytes.)
inline constexpr uint32_t kHeapBytes = 40u << 20;
// PC Windows x64 committed backing: guest max 28,672 bytes, launcher 73,728 bytes (M15 memory note).
// Allow larger ARM/compiler/platform frames and unmeasured routes; device checks are still required.
inline constexpr uint32_t kGuestHostStackBytes = 256u << 10;
// The process main thread's stack (budget.cpp's sceUserMainThreadStackSize) and, from spec M18-D5, the render thread's:
// main creates the render thread (vita/render_thread.cpp) with a stack of its own of the same size and waits, so the
// render loop's stack is now two 512 KiB stacks in the budget below (the main thread keeps its size until T3's device
// session measures its use).
inline constexpr uint32_t kMainStackBytes = 512u << 10;
// Future guest/worker/service stacks use at most 2.5 MiB in the observed route; retain 5.5 MiB extra headroom.
// This is free RAM outside vitaGL, after the heap and guest block are backed (M15 memory note).
inline constexpr uint32_t kRendererFreeRamBytes = 8u << 20;
// Each of the three frame recordings (rhi::FrameQueue's fresh_recordings on the Vita) records into an 8 MiB memblock of
// its own, allocated at boot outside the newlib heap and never freed (spec M17-D5a; host_common/frame_arena_plan.h,
// vita/frame_arenas.cpp): uncached for the gxm renderer, which draws the runs in place, cached for GLES2. The block's
// last 4 KiB page is the GPU's overfetch guard, so an arena holds 8,384,512 bytes. Each recording is also given this
// many draw records when it is first acquired, and never allocates again (rhi::FrameReservation;
// docs/superpowers/notes/2026-10-17-arena-fragmentation.md: allocating and freeing arenas of 5, 6, 8 and 11 MiB between
// the game's other allocations once left no 8 MiB hole in the heap). 8 MiB holds the largest frame measured (7.9 MiB
// of draw bytes in the new_game route, 5.3 MiB in fast_route213 with GPU vertices); 1,024 draws hold the 605 of
// fast_route213's largest. A frame beyond either still records, its arena continuing in a heap vector, and is counted
// ("over their reservation" in the log). Three recordings are 24 MiB of blocks and about 4 MiB of draw records (in the
// heap).
inline constexpr uint32_t kRecordingArenaMib = 8;
inline constexpr uint32_t kRecordingDraws = 1024;
// Spec M18-D4a item 1: xd3d8's VertexDrawData pool (libs/xd3d8/src/vertex_program.h kVertexDrawPoolSizes), reserved in
// the heap at CreateDevice and never freed: 320 small slots of 640 bytes and 1,216 full slots of 3,200 bytes on the
// Vita (rhi::VertexDrawDataPool::slot_bytes: a slot holds the control block, the object and its rows), 4,096,000 bytes
// in all. It replaces the heap's own peak of live draws, about 2.6 MB (810 full and 212 small at once on
// rokkaku_stage.txt), so the 40 MiB heap's margin above shrinks by about 1.5 MB.
// Spec M18-D4.7, the D3D recorder: its back's scratch, reserved when the device is made in every mode (512 clip vertices
// of 112 bytes, 1,024 converted indices, a 2,048-entry compaction: 75,776 bytes; BackRecorder::kScratch*) and its
// private block (4 KiB, BackMemory::kBlockBytes); and in `thread` mode the packet ring (512 KiB, --d3d-ring's Vita
// default from plan Task T4.6's sweep), the message ring and once-set (256 messages of 176 bytes and 1,024 pairs of 8:
// 53,248 bytes) and the recorder thread's 256 KiB stack (xd3d8 recorder_thread.cpp). About 0.9 MiB in all, out of the
// margin above; M17-D15.2's --gxm-headroom-bytes check holds it on the device.
void log_free_memory(const char* phase);
// One log line with newlib's heap state: bytes obtained from the system, in use, free (and the largest single free
// block, which mallinfo does not report, is bounded by the free total). Fragmentation shows as a large free total
// with allocation failures (docs/superpowers/notes/2026-10-17-arena-fragmentation.md).
void log_heap(const char* phase);
// Spec M17-D3, at render-loop exit: "memory: heap arena <n>, in use <n>, free user <n>, cdram <n>, contiguous <n>" (newlib's
// mallinfo and the kernel's free bytes), so a route's heap peak with the bank loaded is read against the 40 MiB heap.
void log_exit_memory();
// Spec M16-D10: ARM 444, bus 222, GPU 222 and GPU crossbar 166 MHz, the highest standard Vita configuration (the
// defaults are lower: the GPU runs at 111 MHz, M16 GPU dive). Logs a warning for a setting the system refuses.
void raise_clocks();
void install_allocation_failure_handler();
}  // namespace host::native_host::vita
