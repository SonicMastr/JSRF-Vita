// Shared by the assembly tests (spec M28-D6): each test runs an original x86 assembly function of the decompilation
// and its C++ version (namespace engine_under_test) on the same random inputs and compares what they write, bit for
// bit. Built for 32-bit x86 only, by run.sh.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace asm_diff {

inline int g_failures = 0;
inline uint32_t g_state = 0x12345678u;

// A xorshift generator: the same inputs on every run.
inline uint32_t next_bits() {
    g_state ^= g_state << 13;
    g_state ^= g_state >> 17;
    g_state ^= g_state << 5;
    return g_state;
}

// A float in [-range, range], with fraction bits all over the mantissa so that a different order of operations
// rounds differently.
inline float next_float(float range = 100.0f) {
    return ((float)(int32_t)next_bits() / 2147483648.0f) * range;
}

inline void fill(float * values, int count, float range = 100.0f) {
    for (int i = 0; i < count; i++) values[i] = next_float(range);
}

// Fails the test when the two results differ in any bit.
inline void expect_same(const char * what, const void * original, const void * rewritten, size_t size, int trial) {
    if (memcmp(original, rewritten, size) == 0) return;
    if (g_failures++ < 10) {
        printf("FAIL %s (trial %d):", what, trial);
        for (size_t i = 0; i < size && i < 32; i += 4) {
            uint32_t a, b;
            memcpy(&a, (const char *)original + i, 4);
            memcpy(&b, (const char *)rewritten + i, 4);
            printf(" %08X/%08X", a, b);
        }
        printf("\n");
    }
}

// Fails when two floats are further apart than `ulps` units in the last place: only for functions whose original
// uses an x87 transcendental (FSIN, FYL2X, FPATAN), which no C library reproduces to the bit. Say why at the call.
inline void expect_close(const char * what, float original, float rewritten, int ulps, int trial) {
    int32_t a, b;
    memcpy(&a, &original, 4);
    memcpy(&b, &rewritten, 4);
    if (a < 0) a = (int32_t)0x80000000 - a;
    if (b < 0) b = (int32_t)0x80000000 - b;
    const int64_t apart = (int64_t)a - b;
    if (apart >= -ulps && apart <= ulps) return;
    if (std::isnan(original) && std::isnan(rewritten)) return;
    if (g_failures++ < 10) printf("FAIL %s (trial %d): %.9g against %.9g\n", what, trial, original, rewritten);
}

inline int finish(const char * unit) {
    printf(g_failures == 0 ? "PASS %s\n" : "FAILED %s: %d differences\n", unit, g_failures);
    return g_failures == 0 ? 0 : 1;
}

}  // namespace asm_diff
