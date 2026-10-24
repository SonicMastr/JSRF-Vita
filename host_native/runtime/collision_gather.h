#pragma once
// The native collision gather: a hand-written body for 0x000163D0 (spec M16, native overrides; notes
// 2026-10-15-m16-native-collision-cost.md). The original walks a collision object's query list and, for each query,
// its mesh hierarchy (bounding boxes, then the packed triangles of each leaf, after transforming the leaf's vertices
// through the matrix helpers) and its 32x32 grid of object buckets, appending every overlapping triangle to a
// 0x108-byte result record and every overlapping grid object to a pointer list.
//
// The body is exact: every guest write (frame scratch included), every helper call with its original return
// address and input registers, the x87 status bits and the CRT's _ftol residue are what the translation of the
// original leaves. It reads every element from guest memory where the original does; what it adds is a check,
// qualified(), made before the first write, that the object's metadata is in guest memory, does not overlap the
// stack frame, the output or the vertex buffers, and uses no reserved triangle selector. An object that fails it runs
// the original (Bindings::original) instead, so either way the call completes.
//
// Writes go through the M13-D11 write hook when one is installed: an observer sees every guest write, in the original's
// order, before it happens, so the body needs no hook-free precondition (unlike the model walker's).
#include <game/recomp/cpu.h>
#include <game/recomp/runtime.h>

#include <cstdint>
#include <cstring>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace native::collision_gather {

// 0x000165EF..0x00016666 decode six two-bit vertex selectors from a triangle's flags, bits 16..27, and the value 3
// would pick the undefined frame slot +0x48 (the original never writes it). flags & (flags >> 1) has bit n set where
// bits n and n+1 are both set; 0x05550000 keeps bits 16, 18, ..., 26, the low bit of each selector, so the result is
// nonzero exactly when some selector is 3 (a pair straddling two selectors, or the mask or material bits, does not
// count). One test in place of six shifts: it was 58% of the measured qualification samples (note, run 281).
inline constexpr bool has_reserved_selector(uint32_t flags) {
    return (flags & (flags >> 1) & 0x05550000u) != 0;
}

// Whether any of `count` packed triangles at `triangles` (8 bytes each: the indices word, then the flags word) has a
// reserved selector: has_reserved_selector over every one. The qualification check scans every triangle of every mesh
// on every call (nothing may be cached: the game can rewrite them), and the Razor capture of the Dogenzaka stage put 60%
// of the gather's samples in that one-at-a-time loop, waiting on memory. On ARM it reads four triangles a step with
// NEON (two 16-byte loads, any alignment; VUZP keeps the odd words, the flags) with a prefetch 256 bytes ahead, which
// also warms the triangles for the body that reads them next; the answer is the same either way.
inline bool any_reserved_selector(const uint8_t* triangles, uint32_t count) {
    uint32_t t = 0;
#if defined(__ARM_NEON)
    const uint32x4_t low_bits = vdupq_n_u32(0x05550000u);
    uint32x4_t hits = vdupq_n_u32(0);
    for (; t + 4 <= count; t += 4) {
        const uint8_t* at = triangles + size_t(t) * 8;
        __builtin_prefetch(at + 256);
        const uint32x4_t first = vreinterpretq_u32_u8(vld1q_u8(at));
        const uint32x4_t second = vreinterpretq_u32_u8(vld1q_u8(at + 16));
        const uint32x4_t flags = vuzpq_u32(first, second).val[1];   // words 1, 3, 5, 7: the four flags words
        hits = vorrq_u32(hits, vandq_u32(vandq_u32(flags, vshrq_n_u32(flags, 1)), low_bits));
    }
    const uint32x2_t folded = vorr_u32(vget_low_u32(hits), vget_high_u32(hits));
    if ((vget_lane_u32(folded, 0) | vget_lane_u32(folded, 1)) != 0) return true;
#endif
    for (; t < count; ++t) {
        uint32_t flags;
        std::memcpy(&flags, triangles + size_t(t) * 8 + 4, sizeof flags);
        if (has_reserved_selector(flags)) return true;
    }
    return false;
}

// What the body calls outside itself.
struct Bindings {
    // A helper call: push `return_address`, then run the code at `target` (its current translation slot on a native
    // host). The targets are the matrix helpers 0x001BA9C0, 0x001BA8F0, 0x001BABA0, 0x001BAA50 and the CRT's floor
    // and ceil, 0x0017C61D and 0x0017C54F.
    void (*call)(game::recomp::Cpu&, uint32_t target, uint32_t return_address);
    // The whole original 0x000163D0, run when the object does not qualify. Entered with the caller's return address
    // at ESP, as the body is.
    game::recomp::Function original;
    // Guest memory is [0, guest_bytes): the XBE image and the kernel's arena (spec M14-D1), 0x0A000000 on the PC; the binding sets it from the layout. Metadata
    // outside it does not qualify.
    uint32_t guest_bytes = 0x0A000000u;
};

// Runs 0x000163D0 on `cpu`: thiscall-like, the object in ECX, no stack arguments, RET 0 (0x000169C2; called from
// 0x0001D923). True when the native body ran, false when it ran the original instead.
bool run(game::recomp::Cpu& cpu, const Bindings& bindings);

}  // namespace native::collision_gather
