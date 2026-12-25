// A colour of floats packed into a D3DCOLOR (CColourPacker::PackColour, 0x00156050, and scalePack, 0x001560C0) in NEON.
// The stage's draw packs a part's specular colour for every draw. Number by number that is a compare whose flags the
// integer side waits for, twice, and a result moved over, once: here all the numbers cross in one move.
//
// Each number is the game's rint(x * 255.0f), to nearest, halves to even. For |n| up to 2^22, n + 1.5 * 2^23 is a float
// whose last bit is worth 1, so the addition itself rounds n that way and the low bits of the sum are the integer. The
// functions answer false, and write nothing, for a number past 2^21 or a NaN: the caller then runs the game's code.
#pragma once

#include <arm_neon.h>
#include <stdint.h>

static inline bool jet2_pack_shifted(float32x4_t colour, const int32_t * shifts, uint32_t * packed) {
    const float32x4_t scaled = vmulq_f32(colour, vdupq_n_f32(255.0f));
    const float32x4_t sums = vaddq_f32(scaled, vdupq_n_f32(12582912.0f));
    const int32x4_t rounded = vsubq_s32(vreinterpretq_s32_f32(sums), vdupq_n_s32(0x4B400000));   // 12582912.0f's bits
    const uint32x4_t shifted = vreinterpretq_u32_s32(vshlq_s32(rounded, vld1q_s32(shifts)));
    const uint32x4_t in_range = vcaleq_f32(scaled, vdupq_n_f32(2097152.0f));
    uint32x2_t word = vorr_u32(vget_low_u32(shifted), vget_high_u32(shifted));
    word = vorr_u32(word, vrev64_u32(word));
    uint32x2_t all = vand_u32(vget_low_u32(in_range), vget_high_u32(in_range));
    all = vand_u32(all, vrev64_u32(all));
    const uint32x2_t answer = vzip_u32(word, all).val[0];
    uint32_t colour_word, all_in_range;
#if defined(__arm__)
    // (written out: clang splits the intrinsic into a move for the test and, behind the branch, one for the colour)
    __asm__("vmov %0, %1, %P2" : "=r"(colour_word), "=r"(all_in_range) : "w"(answer));
#else
    colour_word = vget_lane_u32(answer, 0);
    all_in_range = vget_lane_u32(answer, 1);
#endif
    if (all_in_range == 0) return false;
    *packed = colour_word;
    return true;
}

// x, y, z and w into the bytes w, x, y, z, the lowest last. A number outside 0 to 1 runs into its neighbours' bytes, as
// it does in the game.
static inline bool jet2_pack_colour(const float * v, uint32_t * packed) {
    static const int32_t kShifts[4] = {16, 8, 0, 24};
    return jet2_pack_shifted(vld1q_f32(v), kShifts, packed);
}

// x, y and z alone. They are read as (x, y) and (y, z), nothing past z; the second y is shifted out (VSHL by 32 is 0).
static inline bool jet2_pack_colour3(const float * v, uint32_t * packed) {
    static const int32_t kShifts[4] = {16, 8, 32, 0};
    return jet2_pack_shifted(vcombine_f32(vld1_f32(v), vld1_f32(v + 1)), kShifts, packed);
}
