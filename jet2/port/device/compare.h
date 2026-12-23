// Comparing two state blocks, as host/device.cpp does for every draw (pixel keys of 192 bytes, pixel constant inputs
// of 256). newlib's memcmp takes a word at a time with a branch for each, and a byte at a time when unaligned; this
// takes sixteen bytes at a time (NEON, by clang) and looks at the answer once, as the blocks are mostly equal.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace jet2::device {

inline bool words_differ(const void * a, const void * b, size_t bytes) {
    const uint8_t * p = static_cast<const uint8_t *>(a);
    const uint8_t * q = static_cast<const uint8_t *>(b);
    uint32_t differences[4] = {};
    for (; bytes >= 16; bytes -= 16, p += 16, q += 16) {
        uint32_t x[4], y[4];
        memcpy(x, p, 16);
        memcpy(y, q, 16);
        for (int i = 0; i < 4; i++) differences[i] |= x[i] ^ y[i];
    }
    uint32_t rest = differences[0] | differences[1] | differences[2] | differences[3];
    for (; bytes; bytes--) rest |= uint32_t(*p++ ^ *q++);
    return rest != 0;
}

}  // namespace jet2::device
