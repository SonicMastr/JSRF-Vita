#pragma once
// The smallest and largest of a draw's 16-bit indices: the front's vertex range (spec M18-D4.1, "the draw's vertex
// range: the index minimum and maximum"), which bounds the run it copies and decides the range skip. Every indexed draw
// scans every index, about 0.5 MiB a heavy frame that no cache of the game's core holds yet: a plain loop reads one
// index at a time with no read ahead, and S6 measured a word-at-a-time read of a cold cached source at 8.08 ms/MiB
// against 2.24 with a PLD 256 bytes ahead (M18 facts §5). On ARMv7 the scan reads 16 indices a step with NEON and
// prefetches 256 bytes ahead; the index copy into the ring then reads the same lines from the cache.
//
// Header only, and the C++17 standard library only (NEON intrinsics on little-endian ARM, as rhi's index_bounds.h), so
// the portable check builds its test for every target. It lives with the back's portable parts although only the front
// calls it.
#include <cstddef>
#include <cstdint>
#include <cstring>

#if defined(__ARM_NEON) && defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
#include <arm_neon.h>
#define JSRF_XD3D8_NEON_INDEX_RANGE 1
#endif

namespace xd3d8::detail {

// How far ahead of the indices the scan prefetches (S6's best distance for cached reads, M18 facts §5).
constexpr size_t kIndexPrefetchBytes = 256;

// The block scan: 16 indices a step as two loads of eight lanes, folded into running minimum and maximum lanes, then
// the last (fewer than 16) one at a time. `Lanes` supplies:
//   using V                                  eight 16-bit lanes
//   static V load(const uint8_t* p)          the 8 indices at p, of any alignment
//   static V min(V a, V b), max(V a, V b)    lane by lane
//   static uint16_t smallest(V v)            the least lane, and largest(V v) the greatest
//   static void prefetch(uintptr_t address)  a hint only: it never faults, whatever the address
// NeonIndexLanes below on ARMv7; PortableIndexLanes in the tests, which check the block logic on any host. `n` > 0.
template <typename Lanes>
void index_range_blocks(const uint16_t* indices, uint32_t n, uint16_t& lo, uint16_t& hi) {
    const uint8_t* bytes = reinterpret_cast<const uint8_t*>(indices);
    uint32_t k = 0;
    uint16_t first;
    std::memcpy(&first, bytes, sizeof first);
    uint16_t low = first, high = first;
    if (n >= 16) {
        typename Lanes::V lows = Lanes::load(bytes);
        typename Lanes::V highs = lows;
        for (; k + 16 <= n; k += 16) {
            const uint8_t* at = bytes + size_t(k) * 2;
            Lanes::prefetch(reinterpret_cast<uintptr_t>(at) + kIndexPrefetchBytes);   // an integer: no pointer past the end
            const typename Lanes::V a = Lanes::load(at);
            const typename Lanes::V b = Lanes::load(at + 16);
            lows = Lanes::min(lows, Lanes::min(a, b));
            highs = Lanes::max(highs, Lanes::max(a, b));
        }
        low = Lanes::smallest(lows);
        high = Lanes::largest(highs);
    }
    for (; k < n; ++k) {
        uint16_t index;
        std::memcpy(&index, bytes + size_t(k) * 2, sizeof index);
        if (index < low) low = index;
        if (index > high) high = index;
    }
    lo = low;
    hi = high;
}

// Eight lanes in a plain array: the block scan's lanes on any host.
struct PortableIndexLanes {
    struct V {
        uint16_t lane[8];
    };
    static V load(const uint8_t* p) {
        V v;
        std::memcpy(v.lane, p, sizeof v.lane);
        return v;
    }
    static V min(V a, V b) {
        for (int i = 0; i < 8; ++i) a.lane[i] = b.lane[i] < a.lane[i] ? b.lane[i] : a.lane[i];
        return a;
    }
    static V max(V a, V b) {
        for (int i = 0; i < 8; ++i) a.lane[i] = b.lane[i] > a.lane[i] ? b.lane[i] : a.lane[i];
        return a;
    }
    static uint16_t smallest(V v) {
        uint16_t s = v.lane[0];
        for (int i = 1; i < 8; ++i) s = v.lane[i] < s ? v.lane[i] : s;
        return s;
    }
    static uint16_t largest(V v) {
        uint16_t s = v.lane[0];
        for (int i = 1; i < 8; ++i) s = v.lane[i] > s ? v.lane[i] : s;
        return s;
    }
    static void prefetch(uintptr_t) {}
};

#if defined(JSRF_XD3D8_NEON_INDEX_RANGE)
// The lanes on ARMv7: vld1q_u8 takes any alignment (the guest's index pointers are only 2-byte aligned), and the
// pairwise folds reduce eight lanes to one in three steps.
struct NeonIndexLanes {
    using V = uint16x8_t;
    static V load(const uint8_t* p) { return vreinterpretq_u16_u8(vld1q_u8(p)); }
    static V min(V a, V b) { return vminq_u16(a, b); }
    static V max(V a, V b) { return vmaxq_u16(a, b); }
    static uint16_t smallest(V v) {
        uint16x4_t r = vmin_u16(vget_low_u16(v), vget_high_u16(v));
        r = vpmin_u16(r, r);
        r = vpmin_u16(r, r);
        return vget_lane_u16(r, 0);
    }
    static uint16_t largest(V v) {
        uint16x4_t r = vmax_u16(vget_low_u16(v), vget_high_u16(v));
        r = vpmax_u16(r, r);
        r = vpmax_u16(r, r);
        return vget_lane_u16(r, 0);
    }
    static void prefetch(uintptr_t address) { __builtin_prefetch(reinterpret_cast<const void*>(address)); }
};
#endif

// The A9's L1 data-cache line: 32 bytes (Cortex-A9 TRM, "Level 1 memory system").
constexpr size_t kCacheLineBytes = 32;

// Hints the lines of the first kIndexPrefetchBytes of a draw's index list (n > 0), from the line holding its first
// byte. index_range_blocks prefetches 256 bytes ahead of each step but nothing ahead of its first load, and the game
// wrote its index buffers long before, so that load missed on almost every draw: 68% of plan_draw's samples on the
// device sat on the instruction after it (the w3 heavy Razor capture, 2026-10-19). The front calls this before its
// other per-draw work (the snapshot, the pipeline and pixel keys), which then hides the miss.
template <typename Lanes>
void prefetch_index_head_blocks(const uint16_t* indices, uint32_t n) {
    const uintptr_t start = reinterpret_cast<uintptr_t>(indices);
    const size_t list_bytes = size_t(n) * 2;
    const uintptr_t end = start + (list_bytes < kIndexPrefetchBytes ? list_bytes : kIndexPrefetchBytes);
    for (uintptr_t line = start & ~uintptr_t(kCacheLineBytes - 1); line < end; line += kCacheLineBytes)
        Lanes::prefetch(line);
}

// The head prefetch on ARMv7; nothing elsewhere (the desktops' hardware prefetchers already stream the indices).
inline void prefetch_index_head(const uint16_t* indices, uint32_t n) {
#if defined(JSRF_XD3D8_NEON_INDEX_RANGE)
    prefetch_index_head_blocks<NeonIndexLanes>(indices, n);
#else
    (void)indices;
    (void)n;
#endif
}

// The smallest and largest of `n` indices (n > 0): the NEON block scan on ARMv7, a plain loop elsewhere (the desktops'
// hardware prefetchers already stream the indices).
inline void index_range(const uint16_t* indices, uint32_t n, uint16_t& lo, uint16_t& hi) {
#if defined(JSRF_XD3D8_NEON_INDEX_RANGE)
    index_range_blocks<NeonIndexLanes>(indices, n, lo, hi);
#else
    lo = hi = indices[0];
    for (uint32_t k = 1; k < n; ++k) {
        if (indices[k] < lo) lo = indices[k];
        if (indices[k] > hi) hi = indices[k];
    }
#endif
}

}  // namespace xd3d8::detail
