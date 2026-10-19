// The front's copy of a packet's views (capture_copy.h; spec M18-D4.2).
#include "xd3d8_back/capture_copy.h"

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace xd3d8::detail {
namespace {

#if defined(__ARM_NEON)
// prefetching_copy's blocks on ARMv7: PLD (GCC's __builtin_prefetch, a read prefetch to every cache level), then four
// 16-byte NEON loads and stores. vld1q_u8 and vst1q_u8 take any alignment; the ring's payload is 16-byte aligned, the
// guest's vertex runs often are not.
struct NeonBlocks {
    static void prefetch(uintptr_t address) { __builtin_prefetch(reinterpret_cast<const void*>(address)); }
    static void copy64(uint8_t* to, const uint8_t* from) {
        const uint8x16_t a = vld1q_u8(from);
        const uint8x16_t b = vld1q_u8(from + 16);
        const uint8x16_t c = vld1q_u8(from + 32);
        const uint8x16_t d = vld1q_u8(from + 48);
        vst1q_u8(to, a);
        vst1q_u8(to + 16, b);
        vst1q_u8(to + 32, c);
        vst1q_u8(to + 48, d);
    }
};
#endif

}  // namespace

void capture_copy(CaptureCopy kind, uint8_t* to, const uint8_t* from, size_t bytes) {
    if (bytes == 0) return;   // an empty view may have no bytes to point at
#if defined(__ARM_NEON)
    if (kind == CaptureCopy::Prefetch) {
        prefetching_copy<NeonBlocks>(to, from, bytes);
        return;
    }
#else
    (void)kind;   // capture_copy.h: memcpy for both kinds off ARMv7
#endif
    std::memcpy(to, from, bytes);
}

}  // namespace xd3d8::detail
