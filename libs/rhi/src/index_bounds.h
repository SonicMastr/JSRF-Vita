#pragma once

#include <cstdint>
#include <cstring>

#if defined(__ARM_NEON) && defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
#include <arm_neon.h>
#endif

namespace rhi::detail {

// M16 index-validation spec: the caller has already checked the arena range
// and selected draw subrange. Only these count * 2 bytes may be read.
inline bool indices_fit_vertices(const uint8_t* bytes, uint32_t count, uint32_t vertices) {
    if (count == 0 || vertices > UINT16_MAX) return true;

#if defined(__ARM_NEON) && defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    if (count >= 8) {
        uint16x8_t maximum = vdupq_n_u16(0);
        do {
            // FrameList allocation/first-index offsets do not guarantee 16-byte
            // alignment. Byte loads also support odd addresses without forming
            // a misaligned uint16_t pointer. Reduce once for the whole draw.
            maximum = vmaxq_u16(maximum, vreinterpretq_u16_u8(vld1q_u8(bytes)));
            bytes += 16;
            count -= 8;
        } while (count >= 8);
        uint16x4_t reduced = vmax_u16(vget_low_u16(maximum), vget_high_u16(maximum));
        reduced = vpmax_u16(reduced, reduced);
        reduced = vpmax_u16(reduced, reduced);
        if (vget_lane_u16(reduced, 0) >= vertices) return false;
    }
#endif

    while (count != 0) {
        uint16_t index;
        std::memcpy(&index, bytes, sizeof(index));
        if (index >= vertices) return false;
        bytes += 2;
        --count;
    }
    return true;
}

}  // namespace rhi::detail
