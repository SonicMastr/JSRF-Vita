// The NEON form of vertex_layout.h's packing, for the Cortex-A9. Built only for ARM with NEON (and, on the PC, against
// tests/mem/neon_shim).
#include "vertex_layout.h"

#if defined(__ARM_NEON) || defined(JET2GXM_NEON_SHIM)

#include <arm_neon.h>

namespace jet2gxm::neon {

namespace {

// A colour's four bytes: value * 255 + 0.5 truncated (VCVT rounds toward zero, gives 0 for negatives and NaN) and
// saturated to 255 by the two narrows.
inline uint32x2_t colour_bytes(float32x4_t value) {
    const uint32x4_t wide = vcvtq_u32_f32(vaddq_f32(vmulq_n_f32(value, 255.0f), vdupq_n_f32(0.5f)));
    const uint16x4_t half = vqmovn_u32(wide);
    return vreinterpret_u32_u8(vqmovn_u16(vcombine_u16(half, half)));
}

}  // namespace

void pack_vertices(const VertexLayout& layout, const float* vertices, uint32_t count, uint8_t* dst) {
    PackRun runs[kVertexAttributes];
    const uint32_t attributes = pack_runs(layout, runs);
    const uint32_t floats = layout.source_stride / 4u;
    for (uint32_t vertex = 0; vertex < count; ++vertex, vertices += floats, dst += layout.stride) {
        for (uint32_t i = 0; i < attributes; ++i) {
            const float32x4_t value = vld1q_f32(vertices + runs[i].from);
            float* to = reinterpret_cast<float*>(dst + runs[i].to);   // every offset is a multiple of 4
            switch (runs[i].form) {
                case 1: vst1q_lane_f32(to, value, 0); break;
                case 2: vst1_f32(to, vget_low_f32(value)); break;
                case 3:
                    vst1_f32(to, vget_low_f32(value));
                    vst1q_lane_f32(to + 2, value, 2);
                    break;
                case 4: vst1q_f32(to, value); break;
                default: vst1_lane_u32(reinterpret_cast<uint32_t*>(to), colour_bytes(value), 0); break;
            }
        }
    }
}

}  // namespace jet2gxm::neon

#endif
