#pragma once
// Animation time: 0x0005E030 moves a frame position on by a step and keeps it inside an animation's frames, by looping
// or by clamping. Its 258 callers pass an animation's header (a signed 16-bit frame count at +2), the address of a
// float frame position (`object + 0x64`, for example), the step (0.5 at most sites: 0x3F000000) and the mode.
//
// The header's other fields are unknown here; that +2 holds the frame count is read from this function's use of it [I].
#include <cstddef>
#include <cstdint>

namespace game::motion {

constexpr uint32_t kZero = 0x001C43D0;   // the float 0.0 the original compares with
constexpr uint32_t kOne = 0x001C4578;    // the float 1.0 the clamp subtracts from the frame count

struct AnimationHeader {
    uint8_t unknown_0x00[2];
    int16_t frame_count;   // +0x02: read with MOVSX
};
static_assert(offsetof(AnimationHeader, frame_count) == 2, "MOVSX EAX, word ptr [EDX+2]");

// 0x0005E030, cdecl: *frame += step (rounded to a float). Then:
// - loop (clamp == 0): the frame count is subtracted while the frame is at or past it, and added while the frame is
//   below 0. Returns 0.
// - clamp (clamp != 0): a frame past frame_count - 1 becomes frame_count - 1, and one below 0 becomes 0; returns 1
//   when it clamped, else 0.
// Comparisons keep the x87's unordered outcome (spec M10-D4): a NaN frame is left as it is.
uint32_t advance_frame(const AnimationHeader* animation, float* frame, float step, uint32_t clamp);

}  // namespace game::motion
