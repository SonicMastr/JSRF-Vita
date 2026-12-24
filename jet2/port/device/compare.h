// Comparing two state blocks, as host/device.cpp does for every draw (pixel keys of 192 bytes, pixel constant inputs
// of 256). newlib's memcmp takes a word at a time with a branch for each, and a byte at a time when unaligned; this
// takes sixteen bytes at a time (NEON) and looks at the answer once, as the blocks are mostly equal. On the Vita the
// sum is kept in a NEON register by intrinsics, see words_differ.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace jet2::device {

// The same for a few words whose number is known, in core registers. A NEON compare ends in a move to a core register,
// which waits for every NEON instruction ahead of it: in FixedShader, run at every fixed-pipeline draw, that move was
// 0.29 ms a frame (CPU capture m3310-street).
template <unsigned Words>
__attribute__((always_inline)) inline bool words_differ_few(const void * a, const void * b) {
    const uint8_t * p = static_cast<const uint8_t *>(a), * q = static_cast<const uint8_t *>(b);
    uint32_t differs = 0;
    for (unsigned i = 0; i < Words; i++) {
        uint32_t x, y;
        memcpy(&x, p + 4 * i, 4);
        memcpy(&y, q + 4 * i, 4);
        // the empty instruction keeps x in a core register: without it clang 18 gathers the words into NEON registers
        // and takes them out a byte at a time
        __asm__("" : "+r"(x));
        differs |= x ^ y;
    }
    return differs != 0;
}

// The portable form: what every other form must answer, and what the PC tests run.
inline bool words_differ_portable(const void * a, const void * b, size_t bytes) {
    const uint8_t * p = static_cast<const uint8_t *>(a);
    const uint8_t * q = static_cast<const uint8_t *>(b);
    uint32_t differences[4] = {};
    for (; bytes >= 16; bytes -= 16, p += 16, q += 16) {
        uint32_t x[4], y[4];
        memcpy(x, p, 16);
        memcpy(y, q, 16);
        for (int i = 0; i < 4; i++) differences[i] |= x[i] ^ y[i];
    }
    uint32_t rest = differences[0] | differences[1] | differences[2] | differences[3];
    for (; bytes; bytes--) rest |= uint32_t(*p++ ^ *q++);
    return rest != 0;
}

#if defined(__ARM_NEON)
// Sixteen bytes a turn: exclusive-or, OR into a sum that stays in one NEON register, and a single move to a core
// register at the end. Written with intrinsics because clang built the portable form's four-word sum with a move per
// lane and spills between the turns (CPU capture g1, docs/superpowers/notes/2026-12-23-m29-cpu-capture-g1.md, C1:
// 75 instructions for 64 bytes). vld1q_u8 takes any alignment.
inline bool words_differ(const void * a, const void * b, size_t bytes) {
    const uint8_t * p = static_cast<const uint8_t *>(a);
    const uint8_t * q = static_cast<const uint8_t *>(b);
    uint8x16_t differences = vdupq_n_u8(0);
    for (; bytes >= 16; bytes -= 16, p += 16, q += 16)
        differences = vorrq_u8(differences, veorq_u8(vld1q_u8(p), vld1q_u8(q)));
    const uint32x4_t words = vreinterpretq_u32_u8(differences);
    const uint32x2_t halves = vorr_u32(vget_low_u32(words), vget_high_u32(words));
    uint32_t rest = vget_lane_u32(vpmax_u32(halves, halves), 0);   // the larger lane: zero only when both are
    for (; bytes; bytes--) rest |= uint32_t(*p++ ^ *q++);
    return rest != 0;
}

#else
inline bool words_differ(const void * a, const void * b, size_t bytes) { return words_differ_portable(a, b, bytes); }
#endif

// The form in use against the portable one: every length up to 80 bytes at four alignments, equal, with each single byte
// changed, and with a byte changed just past the end. The PC tests cannot run the NEON form, so the Vita runs this once
// at start (hooks.cpp) and logs the answer.
inline bool compare_self_check() {
    constexpr size_t LONGEST = 80, ALIGNMENTS = 4;
    uint8_t a[ALIGNMENTS + LONGEST + 1], b[sizeof a];
    for (size_t i = 0; i < sizeof a; i++) a[i] = b[i] = uint8_t(i * 37 + 11);
    for (size_t offset = 0; offset < ALIGNMENTS; offset++)
        for (size_t length = 0; length <= LONGEST; length++) {
            const uint8_t * x = a + offset;
            uint8_t * y = b + offset;
            if (words_differ(x, y, length) || words_differ_portable(x, y, length)) return false;
            for (size_t at = 0; at < length; at++) {
                y[at] ^= uint8_t(1u << (at % 8));
                const bool seen = words_differ(x, y, length) && words_differ_portable(x, y, length);
                y[at] ^= uint8_t(1u << (at % 8));
                if (!seen) return false;
            }
            y[length] ^= 0x80;   // not part of the block
            const bool leaked = words_differ(x, y, length);
            y[length] ^= 0x80;
            if (leaked) return false;
        }
    return true;
}

}  // namespace jet2::device
