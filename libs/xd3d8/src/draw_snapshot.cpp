#include "draw_snapshot.h"

#include <cstring>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace xd3d8::detail {
namespace {

#if defined(__ARM_NEON)
// Spec M18-D4a item 2: snapshot_blocks_equal's lanes as NEON registers (vld1q_u8 loads 16 bytes of any alignment).
// `any` folds the 128 bits to two 32-bit words in a D register before it moves them to the core registers.
struct NeonLanes {
    using V = uint8x16_t;
    static V difference(const uint8_t* a, const uint8_t* b) { return veorq_u8(vld1q_u8(a), vld1q_u8(b)); }
    static V either(V x, V y) { return vorrq_u8(x, y); }
    static bool any(V v) {
        const uint32x4_t words = vreinterpretq_u32_u8(v);
        const uint32x2_t folded = vorr_u32(vget_low_u32(words), vget_high_u32(words));
        return (vget_lane_u32(folded, 0) | vget_lane_u32(folded, 1)) != 0;
    }
};
#else
uint64_t load64(const uint8_t* p) {
    uint64_t v;
    std::memcpy(&v, p, sizeof v);   // memcpy: neither buffer is known to be 8-byte aligned
    return v;
}
#endif

}  // namespace

bool snapshot_bytes_equal(const uint8_t* a, const uint8_t* b) {
#if defined(__ARM_NEON)
    return snapshot_blocks_equal<NeonLanes>(a, b);
#else
    // 32 bytes per branch (four 8-byte XORs ORed together) where a byte-wise memcmp, as some C libraries implement
    // it, would branch per byte.
    static_assert(kSnapshotBytes % 8 == 0, "the tail loop compares whole 8-byte words");
    size_t i = 0;
    for (; i + 32 <= kSnapshotBytes; i += 32) {
        const uint64_t diff = (load64(a + i) ^ load64(b + i)) | (load64(a + i + 8) ^ load64(b + i + 8)) |
                              (load64(a + i + 16) ^ load64(b + i + 16)) | (load64(a + i + 24) ^ load64(b + i + 24));
        if (diff != 0) return false;
    }
    for (; i < kSnapshotBytes; i += 8)
        if (load64(a + i) != load64(b + i)) return false;
    return true;
#endif
}

uint32_t snapshot_host_inputs(bool pixel_shader_set, const bool (&stage_has_texture)[4]) {
    uint32_t host = pixel_shader_set ? 1u : 0u;
    for (int n = 0; n < 4; ++n)
        if (stage_has_texture[n]) host |= 2u << n;
    return host;
}

bool DrawStateCache::same_inputs(const uint8_t* guarded, uint32_t host) {
    if (primed_ && host == host_ && snapshot_bytes_equal(guarded, guarded_)) return true;
    std::memcpy(guarded_, guarded, kSnapshotBytes);
    host_ = host;
    primed_ = true;
    forget_values();
    return false;
}

void DrawStateCache::forget_values() {
    has_pipeline = false;
    has_pixel = false;
    has_sampler = 0;
}

}  // namespace xd3d8::detail
