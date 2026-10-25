#pragma once
// A copy for the post's snapshots: on the Cortex-A9, 64-byte NEON bursts (vld1q/vst1q), which the device's s41 profile suggests the
// libc copy does not match on these cold, scattered sources (the copies' wall time was 0.22 ms a job for 45 KB, 4 times what the
// samples of their own functions showed). Elsewhere memcpy.
#include <cstddef>
#include <cstdint>
#include <cstring>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace native {

inline void fast_copy(void* destination, const void* source, size_t bytes) {
#if defined(__ARM_NEON)
    uint8_t* d = static_cast<uint8_t*>(destination);
    const uint8_t* s = static_cast<const uint8_t*>(source);
    while (bytes >= 64) {
        const uint8x16_t a = vld1q_u8(s), b = vld1q_u8(s + 16), c = vld1q_u8(s + 32), e = vld1q_u8(s + 48);
        vst1q_u8(d, a);
        vst1q_u8(d + 16, b);
        vst1q_u8(d + 32, c);
        vst1q_u8(d + 48, e);
        d += 64;
        s += 64;
        bytes -= 64;
    }
    while (bytes >= 16) {
        vst1q_u8(d, vld1q_u8(s));
        d += 16;
        s += 16;
        bytes -= 16;
    }
    while (bytes) {
        *d++ = *s++;
        --bytes;
    }
#else
    std::memcpy(destination, source, bytes);
#endif
}

}  // namespace native
