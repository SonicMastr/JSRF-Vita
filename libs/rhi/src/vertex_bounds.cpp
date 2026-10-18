#include "rhi/vertex_bounds.h"
#include <xshader/gpu_vertex.h>
#include <cstring>

// NEON on little-endian ARM, the same guard as index_bounds.h; any other target takes the plain 32-bit code, which
// decides identically (both compute the maximum of the sign-cleared float lane words).
#if defined(__ARM_NEON) && defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
#include <arm_neon.h>
#define JSRF_VERTEX_BOUNDS_NEON 1
#else
#define JSRF_VERTEX_BOUNDS_NEON 0
#endif

namespace rhi {
namespace {
constexpr uint32_t kMagnitudeMask = 0x7FFFFFFFu; // clears the float32 sign bit
#if JSRF_VERTEX_BOUNDS_NEON
// How far ahead of its loads a copy asks for the source (PLD, a hint). The frame arena a run comes from was written by
// the game thread on another core and is mostly not in this core's caches, so without the hint every 32-byte line is a
// stall; the device measured the copies at 9 to 13 ms per MiB (spikes note, "Render-thread cost per draw"). 256 bytes is
// eight Cortex-A9 cache lines, four 64-byte steps. Only lines inside the source are asked for: a line past its end is
// memory bandwidth the game thread could have used.
constexpr size_t kPrefetchAhead = 256;
// The two lines kPrefetchAhead past `at`, when the 64-byte step there lies within the `bytes` of `source`.
inline void prefetch_step(const uint8_t* source, size_t at, size_t bytes) {
    if (at + kPrefetchAhead + 64 > bytes) return;
    __builtin_prefetch(source + at + kPrefetchAhead);
    __builtin_prefetch(source + at + kPrefetchAhead + 32);
}
#endif

// A 32-bit word of a vertex. Offsets need not be aligned; the compiler turns this into one load.
inline uint32_t load_word(const uint8_t* at) {
    uint32_t word;
    std::memcpy(&word, at, sizeof word);
    return word;
}
inline uint32_t larger(uint32_t a, uint32_t b) { return b > a ? b : a; }
} // namespace

VertexBoundsScan::VertexBoundsScan(const VertexLayout& layout) : stride_(layout.stride) {
    // The float attributes, as byte runs. Normalized bytes (UByte4Norm) are within [0, 1] and never read.
    bool eligible = layout.stride % 4 == 0 && layout.stride <= kMaxWords * 4;
    bool word_is_float[kMaxWords] = {};
    for (size_t i = 0; i < layout.count && i < kMaxAttributes; ++i) {
        const auto& attribute = layout.attributes[i];
        if (attribute.type == AttribType::UByte4Norm) continue;
        const size_t lanes = size_t(attribute.type) + 1;   // Float1..Float4 read 1..4 floats
        runs_[run_count_++] = {attribute.offset, uint8_t(lanes)};
        if (attribute.offset % 4 != 0 || size_t(attribute.offset) + lanes * 4 > layout.stride) {
            eligible = false;                              // unaligned, or reads into the next vertex: exact run path
        } else if (eligible) {
            for (size_t lane = 0; lane < lanes; ++lane) word_is_float[attribute.offset / 4 + lane] = true;
        }
    }
    if (run_count_ == 0) { word_masked_ = true; return; }  // nothing to read: always bounded
    if (!eligible) return;
    word_masked_ = true;
    const size_t words = layout.stride / 4;
    for (size_t word = 0; word < words; ++word)
        if (word_is_float[word]) float_words_ |= uint32_t(1) << word;
    const size_t whole_groups = words / 4;
    for (size_t group = 0; group < whole_groups; ++group) {
        bool any = false;
        for (size_t k = 0; k < 4; ++k) any |= word_is_float[group * 4 + k];
        if (!any) continue;                                // a group with no float lane is not loaded at all
        detail::LaneGroup& entry = groups_[group_count_++];
        entry.byte_offset = uint16_t(group * 16);
        for (size_t k = 0; k < 4; ++k) entry.mask[k] = word_is_float[group * 4 + k] ? kMagnitudeMask : 0u;
    }
    // Words after the last whole group of four (the stride is not a multiple of 16 bytes): loaded one by one, so no
    // load ever reaches past this vertex's stride.
    for (size_t word = whole_groups * 4; word < words; ++word)
        if (word_is_float[word]) tail_offsets_[tail_count_++] = uint16_t(word * 4);
}

namespace {
using detail::LaneGroup;

#if JSRF_VERTEX_BOUNDS_NEON
// The largest sign-cleared float lane word of `count` vertices, for a word-path layout with exactly N groups. N is a
// constant, so the group loop unrolls: every mask and accumulator lives in a register for the whole draw, and each
// vertex costs N loads, N ANDs and N maxes (one accumulator per group, so no dependency chain between groups).
template <size_t N, typename VertexAt>
inline uint32_t largest_in_groups(const LaneGroup* groups, size_t count, VertexAt vertex_at) {
    uint32x4_t masks[N], largest[N];
    uint16_t offsets[N];
    for (size_t g = 0; g < N; ++g) {
        masks[g] = vld1q_u32(groups[g].mask);
        largest[g] = vdupq_n_u32(0);
        offsets[g] = groups[g].byte_offset;
    }
    for (size_t i = 0; i < count; ++i) {
        const uint8_t* vertex = vertex_at(i);
        for (size_t g = 0; g < N; ++g) {
            // Byte loads: a vertex's address has no alignment promise (the arena, or guest memory).
            const uint32x4_t words = vreinterpretq_u32_u8(vld1q_u8(vertex + offsets[g]));
            largest[g] = vmaxq_u32(largest[g], vandq_u32(words, masks[g]));
        }
    }
    uint32x4_t all = largest[0];
    for (size_t g = 1; g < N; ++g) all = vmaxq_u32(all, largest[g]);
    uint32x2_t reduced = vmax_u32(vget_low_u32(all), vget_high_u32(all));
    reduced = vpmax_u32(reduced, reduced);
    return vget_lane_u32(reduced, 0);
}
template <typename VertexAt>
inline uint32_t largest_in_all_groups(const LaneGroup* groups, size_t group_count, size_t count, VertexAt vertex_at) {
    switch (group_count) {
        case 0: return 0;
        case 1: return largest_in_groups<1>(groups, count, vertex_at);
        case 2: return largest_in_groups<2>(groups, count, vertex_at);
        case 3: return largest_in_groups<3>(groups, count, vertex_at);
        case 4: return largest_in_groups<4>(groups, count, vertex_at);
        case 5: return largest_in_groups<5>(groups, count, vertex_at);
        case 6: return largest_in_groups<6>(groups, count, vertex_at);
        case 7: return largest_in_groups<7>(groups, count, vertex_at);
        default: return largest_in_groups<8>(groups, count, vertex_at);
    }
}
#else
template <typename VertexAt>
inline uint32_t largest_in_all_groups(const LaneGroup* groups, size_t group_count, size_t count, VertexAt vertex_at) {
    uint32_t largest = 0;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t* vertex = vertex_at(i);
        for (size_t g = 0; g < group_count; ++g)
            for (size_t k = 0; k < 4; ++k)
                largest = larger(largest, load_word(vertex + groups[g].byte_offset + k * 4) & groups[g].mask[k]);
    }
    return largest;
}
#endif
} // namespace

template <typename VertexAt>
bool VertexBoundsScan::scan(size_t count, VertexAt vertex_at) const {
    uint32_t largest = 0;
    if (word_masked_) {
        largest = largest_in_all_groups(groups_, group_count_, count, vertex_at);
        // Words after the last whole group of four (a stride that is not a multiple of 16 bytes) are loaded one by one.
        if (tail_count_) {
            for (size_t i = 0; i < count; ++i) {
                const uint8_t* vertex = vertex_at(i);
                for (size_t t = 0; t < tail_count_; ++t)
                    largest = larger(largest, load_word(vertex + tail_offsets_[t]) & kMagnitudeMask);
            }
        }
    } else {
        for (size_t i = 0; i < count; ++i) {
            const uint8_t* vertex = vertex_at(i);
            for (size_t r = 0; r < run_count_; ++r)
                for (size_t lane = 0; lane < runs_[r].lanes; ++lane)
                    largest = larger(largest, load_word(vertex + runs_[r].byte_offset + lane * 4) & kMagnitudeMask);
        }
    }
    return largest <= xshader::kBoundedMagnitudeBits;
}

bool VertexBoundsScan::bounded(const uint8_t* vertices, size_t count) const {
    const size_t stride = stride_;
    return scan(count, [=](size_t i) { return vertices + i * stride; });
}

bool VertexBoundsScan::bounded(const uint8_t* vertices, const uint16_t* order, size_t count) const {
    const size_t stride = stride_;
    return scan(count, [=](size_t i) { return vertices + size_t(order[i]) * stride; });
}

namespace {
inline void store_word(uint8_t* at, uint32_t word) { std::memcpy(at, &word, sizeof word); }
} // namespace

void copy_run(uint8_t* destination, const uint8_t* source, size_t bytes) {
    size_t at = 0;
#if JSRF_VERTEX_BOUNDS_NEON
    for (; at + 64 <= bytes; at += 64) {
        prefetch_step(source, at, bytes);
        const uint8x16_t a = vld1q_u8(source + at), b = vld1q_u8(source + at + 16);
        const uint8x16_t c = vld1q_u8(source + at + 32), d = vld1q_u8(source + at + 48);
        vst1q_u8(destination + at, a);
        vst1q_u8(destination + at + 16, b);
        vst1q_u8(destination + at + 32, c);
        vst1q_u8(destination + at + 48, d);
    }
    for (; at + 16 <= bytes; at += 16) vst1q_u8(destination + at, vld1q_u8(source + at));
#endif
    if (at < bytes) std::memcpy(destination + at, source + at, bytes - at);
}

bool VertexBoundsScan::copy_bounded(uint8_t* destination, const uint8_t* source, size_t bytes, size_t count) const {
    // The run path, and a layout that reads no float, copy and then scan: exact by construction.
    if (!word_masked_ || float_words_ == 0) {
        copy_run(destination, source, bytes);
        return bounded(source, count);
    }
    // The word path. Word w of the run is word w mod k of vertex w / k, so its lane mask is bit (w mod k) of
    // float_words_. Each word the copy and the proof share is loaded once, stored, masked and maxed. The verdict is the
    // largest masked word of words [0, count * k): the words bounded() masks, vertex by vertex.
    const size_t k = stride_ / 4;
    const size_t scanned_words = count * k;
    const size_t shared_words = scanned_words < bytes / 4 ? scanned_words : bytes / 4;
    uint32_t largest = 0;
    size_t lane = 0;   // (the next word) mod k
#if JSRF_VERTEX_BOUNDS_NEON
    // 16-byte chunk c holds words 4c..4c+3. Their lanes repeat every `period` chunks, the smallest p with 4p a multiple
    // of k (k / gcd(k, 4)), at most 32. The table holds period + 3 chunks, so the four chunks of one 64-byte step never
    // wrap inside it; `chunk` (the next chunk's place in the period) advances by 4 mod period a step and wraps once.
    const size_t period = k % 4 == 0 ? k / 4 : k % 2 == 0 ? k / 2 : k;
    uint32_t masks[(kMaxWords + 3) * 4];
    for (size_t i = 0, l = 0; i < (period + 3) * 4; ++i) {
        masks[i] = (float_words_ >> l & 1) ? kMagnitudeMask : 0u;
        if (++l == k) l = 0;
    }
    const size_t step = 4 % period;
    const size_t shared_chunks = shared_words / 4;
    size_t chunk = 0, c = 0;
    uint32x4_t most0 = vdupq_n_u32(0), most1 = most0, most2 = most0, most3 = most0;
    for (; c + 4 <= shared_chunks; c += 4) {
        const uint8_t* from = source + c * 16;
        uint8_t* to = destination + c * 16;
        prefetch_step(source, c * 16, shared_chunks * 16);
        const uint8x16_t a = vld1q_u8(from), b = vld1q_u8(from + 16), d = vld1q_u8(from + 32), e = vld1q_u8(from + 48);
        vst1q_u8(to, a);
        vst1q_u8(to + 16, b);
        vst1q_u8(to + 32, d);
        vst1q_u8(to + 48, e);
        const uint32_t* m = masks + chunk * 4;
        most0 = vmaxq_u32(most0, vandq_u32(vreinterpretq_u32_u8(a), vld1q_u32(m)));
        most1 = vmaxq_u32(most1, vandq_u32(vreinterpretq_u32_u8(b), vld1q_u32(m + 4)));
        most2 = vmaxq_u32(most2, vandq_u32(vreinterpretq_u32_u8(d), vld1q_u32(m + 8)));
        most3 = vmaxq_u32(most3, vandq_u32(vreinterpretq_u32_u8(e), vld1q_u32(m + 12)));
        chunk += step;
        if (chunk >= period) chunk -= period;
    }
    for (; c < shared_chunks; ++c) {
        const uint8x16_t a = vld1q_u8(source + c * 16);
        vst1q_u8(destination + c * 16, a);
        most0 = vmaxq_u32(most0, vandq_u32(vreinterpretq_u32_u8(a), vld1q_u32(masks + chunk * 4)));
        if (++chunk == period) chunk = 0;
    }
    const uint32x4_t most = vmaxq_u32(vmaxq_u32(most0, most1), vmaxq_u32(most2, most3));
    uint32x2_t reduced = vmax_u32(vget_low_u32(most), vget_high_u32(most));
    reduced = vpmax_u32(reduced, reduced);
    largest = vget_lane_u32(reduced, 0);
    // The shared words after the last whole chunk: chunk `chunk` of the table holds their masks.
    for (size_t w = shared_chunks * 4, j = 0; w < shared_words; ++w, ++j) {
        const uint32_t word = load_word(source + w * 4);
        store_word(destination + w * 4, word);
        largest = larger(largest, word & masks[chunk * 4 + j]);
    }
    lane = shared_words % k;
#else
    for (size_t w = 0; w < shared_words; ++w) {
        const uint32_t word = load_word(source + w * 4);
        store_word(destination + w * 4, word);
        largest = larger(largest, word & ((float_words_ >> lane & 1) ? kMagnitudeMask : 0u));
        if (++lane == k) lane = 0;
    }
#endif
    // Copied bytes the proof does not cover: past the last vertex, or the part of a word at the end.
    copy_run(destination + shared_words * 4, source + shared_words * 4, bytes - shared_words * 4);
    // Proved words the copy does not cover, scanned where they are.
    for (size_t w = shared_words; w < scanned_words; ++w) {
        largest = larger(largest, load_word(source + w * 4) & ((float_words_ >> lane & 1) ? kMagnitudeMask : 0u));
        if (++lane == k) lane = 0;
    }
    return largest <= xshader::kBoundedMagnitudeBits;
}

} // namespace rhi
