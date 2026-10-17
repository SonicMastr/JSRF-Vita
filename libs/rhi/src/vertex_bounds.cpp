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

} // namespace rhi
