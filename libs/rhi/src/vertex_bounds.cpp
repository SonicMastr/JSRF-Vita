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
        Group& entry = groups_[group_count_++];
        entry.byte_offset = uint16_t(group * 16);
        for (size_t k = 0; k < 4; ++k) entry.mask[k] = word_is_float[group * 4 + k] ? kMagnitudeMask : 0u;
    }
    // Words after the last whole group of four (the stride is not a multiple of 16 bytes): loaded one by one, so no
    // load ever reaches past this vertex's stride.
    for (size_t word = whole_groups * 4; word < words; ++word)
        if (word_is_float[word]) tail_offsets_[tail_count_++] = uint16_t(word * 4);
}

template <typename VertexAt>
bool VertexBoundsScan::scan(size_t count, VertexAt vertex_at) const {
    uint32_t largest = 0;
#if JSRF_VERTEX_BOUNDS_NEON
    uint32x4_t largest_lanes = vdupq_n_u32(0);
#endif
    if (word_masked_) {
        for (size_t i = 0; i < count; ++i) {
            const uint8_t* vertex = vertex_at(i);
            for (size_t g = 0; g < group_count_; ++g) {
                const Group& group = groups_[g];
#if JSRF_VERTEX_BOUNDS_NEON
                // Byte loads: a vertex's address has no alignment promise (the arena, or guest memory).
                const uint32x4_t words = vreinterpretq_u32_u8(vld1q_u8(vertex + group.byte_offset));
                largest_lanes = vmaxq_u32(largest_lanes, vandq_u32(words, vld1q_u32(group.mask)));
#else
                for (size_t k = 0; k < 4; ++k)
                    largest = larger(largest, load_word(vertex + group.byte_offset + k * 4) & group.mask[k]);
#endif
            }
            for (size_t t = 0; t < tail_count_; ++t)
                largest = larger(largest, load_word(vertex + tail_offsets_[t]) & kMagnitudeMask);
        }
    } else {
        for (size_t i = 0; i < count; ++i) {
            const uint8_t* vertex = vertex_at(i);
            for (size_t r = 0; r < run_count_; ++r)
                for (size_t lane = 0; lane < runs_[r].lanes; ++lane)
                    largest = larger(largest, load_word(vertex + runs_[r].byte_offset + lane * 4) & kMagnitudeMask);
        }
    }
#if JSRF_VERTEX_BOUNDS_NEON
    uint32x2_t reduced = vmax_u32(vget_low_u32(largest_lanes), vget_high_u32(largest_lanes));
    reduced = vpmax_u32(reduced, reduced);
    largest = larger(largest, vget_lane_u32(reduced, 0));
#endif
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

bool VertexBytesToProve::bounded() const {
    const VertexBoundsScan scan(*layout);
    return order ? scan.bounded(vertices, order, count) : scan.bounded(vertices, count);
}

} // namespace rhi
