#pragma once
// The GXM device fixtures' two streaming frames (fixture_suite.cpp), which the libgxm shim also runs on the whole
// renderer (tests/cmake/vita_gxm/test_fixture_streaming.cpp). Each is one pass of full-screen triangle strips, every
// vertex referenced: kStreamingVertices vertices of 32 bytes (position and diffuse colour, the presentation frames'
// layout, so the bank needs no other program), the four corners over and over, the strips alternately red and green,
// the last green. They differ in where the renderer reads their runs (spec M17-D5, D5a):
//
//   kArenaStreamingDraws   5,898,240 bytes of runs, more than the census peak of 5.17 MiB a frame: the title's heaviest
//                          geometry, which the game's frames bring in their 8 MiB frame arenas (8,384,512 bytes each)
//                          and the renderer draws in place. The device app records it into an arena (frame_arenas.h).
//                          Copied into the 2 MiB frame slots, it would not fit two.
//   kSlotStreamingDraws    2,949,120 bytes of runs, executed from the heap: the frame slots' own path, which a game
//                          frame takes when it outgrew its arena. More than one slot (2 MiB less the 16-byte guard)
//                          holds, so the frame continues into a second slot, with room left there for its uniform
//                          blocks: a frame may span two slots and no more.
#include <rhi/rhi.h>

#include <cstddef>
#include <cstdint>

namespace gxm_smoke {

constexpr unsigned kStreamingVertices = 7680;
constexpr size_t kStreamingDrawBytes = size_t(kStreamingVertices) * 32;   // 245,760 bytes a draw
constexpr unsigned kArenaStreamingDraws = 24;
constexpr unsigned kSlotStreamingDraws = 12;

// The frame numbered `number` with `draws` strips (draws is even, so the last strip is green).
rhi::FrameList streaming_frame(uint64_t number, unsigned draws);

}  // namespace gxm_smoke
