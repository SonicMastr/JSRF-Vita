// The comparison behind the program's memcmp on the Vita (vita/libc_copy_vita.cpp).
//
// newlib's memcmp compares a word a turn and goes back over the first unequal word byte by byte; from an odd address it
// is a loop of bytes throughout. The game and the port compare matrices, material records and state blocks of 16 to 64
// bytes thousands of times a frame: 1.12 ms of a frame at 99th Street in all threads (CPU capture m3316-street, 0.27 of
// it in the byte loop). Here four words are compared a turn, and the first unequal byte is found from the two words.
//
// The words are loaded into the core's registers, not NEON's: the answer is a branch, and a value goes from NEON to the
// core only after a stall on the Cortex-A9.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace jet2 {

namespace compare_detail {

typedef uint32_t Word __attribute__((aligned(1), may_alias));

// A word at any address. The empty asm keeps clang from gathering neighbouring loads into NEON registers, and from
// taking the comparisons for a memcmp, which this is.
__attribute__((always_inline)) inline uint32_t word(const unsigned char* at) {
    uint32_t value = *reinterpret_cast<const Word*>(at);
    asm("" : "+r"(value));
    return value;
}

// The first unequal byte of two unequal words (little endian: the lowest), as memcmp answers it.
__attribute__((always_inline)) inline int difference(uint32_t a, uint32_t b) {
    const int shift = __builtin_ctz(a ^ b) & ~7;
    return static_cast<int>((a >> shift) & 0xFF) - static_cast<int>((b >> shift) & 0xFF);
}

}  // namespace compare_detail

// memcmp: 0, or the difference of the first two bytes that are not the same. In line: memcmp may not call a function that
// the compiler could give the same body.
__attribute__((always_inline)) inline int small_compare(const void* a_address, const void* b_address, size_t bytes) {
    using namespace compare_detail;
    const unsigned char* a = static_cast<const unsigned char*>(a_address);
    const unsigned char* b = static_cast<const unsigned char*>(b_address);
    while (bytes >= 16) {
        const uint32_t a0 = word(a), a1 = word(a + 4), b0 = word(b), b1 = word(b + 4);
        if ((a0 ^ b0) | (a1 ^ b1)) return a0 != b0 ? difference(a0, b0) : difference(a1, b1);
        const uint32_t a2 = word(a + 8), a3 = word(a + 12), b2 = word(b + 8), b3 = word(b + 12);
        if ((a2 ^ b2) | (a3 ^ b3)) return a2 != b2 ? difference(a2, b2) : difference(a3, b3);
        a += 16;
        b += 16;
        bytes -= 16;
    }
    while (bytes >= 4) {
        const uint32_t x = word(a), y = word(b);
        if (x != y) return difference(x, y);
        a += 4;
        b += 4;
        bytes -= 4;
    }
    for (; bytes; a++, b++, bytes--) {
        if (*a != *b) return *a - *b;
    }
    return 0;
}

// Every size to 80, each alignment and each place of an unequal byte against a byte loop. The Vita's instructions for
// it are run by no PC test, so a boot makes this check once and logs its result (vita/libc_copy_vita.cpp).
bool small_compare_self_check();

}  // namespace jet2
