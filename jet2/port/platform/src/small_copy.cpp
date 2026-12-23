// The self-check of small_copy.h.
#include "small_copy.h"

namespace jet2 {

namespace {

constexpr size_t kGuard = 8;
constexpr size_t kArea = kGuard + 3 + kSmallCopyBytes + 20 + kGuard;   // offsets, the largest size and distance
constexpr unsigned char kUntouched = 0xEE;

// Byte loops the compiler may not turn into calls of memcpy or memset, which on the Vita are the functions under
// test: each byte goes through a volatile.
void plain_fill(unsigned char* to, unsigned char value, size_t bytes) {
    for (size_t i = 0; i < bytes; i++) {
        volatile unsigned char byte = value;
        to[i] = byte;
    }
}

void plain_count(unsigned char* to, size_t bytes) {
    for (size_t i = 0; i < bytes; i++) {
        volatile unsigned char byte = static_cast<unsigned char>(i + 1);
        to[i] = byte;
    }
}

bool plain_equal(const unsigned char* a, const unsigned char* b, size_t bytes) {
    volatile unsigned char differs = 0;
    for (size_t i = 0; i < bytes; i++) differs = differs | (a[i] ^ b[i]);
    return differs == 0;
}

// A copy of `bytes` from one area to another at the given offsets, guards on both sides.
bool copies(size_t bytes, size_t from_offset, size_t to_offset) {
    unsigned char source[kArea], target[kArea], expected[kArea];
    plain_count(source, kArea);
    plain_fill(target, kUntouched, kArea);
    plain_fill(expected, kUntouched, kArea);
    for (size_t i = 0; i < bytes; i++) {
        volatile unsigned char byte = source[from_offset + i];
        expected[kGuard + to_offset + i] = byte;
    }
    small_copy(target + kGuard + to_offset, source + from_offset, bytes);
    return plain_equal(target, expected, kArea);
}

// A copy inside one area, `distance` bytes up (or down): what a byte loop in the safe direction gives.
bool moves(size_t bytes, size_t distance, bool up) {
    unsigned char area[kArea], expected[kArea];
    plain_count(area, kArea);
    plain_count(expected, kArea);
    const size_t from = kGuard + (up ? 0 : distance), to = kGuard + (up ? distance : 0);
    for (size_t i = 0; i < bytes; i++) {
        const size_t at = up ? bytes - 1 - i : i;   // up: from the last byte, so none is read after it was written
        volatile unsigned char byte = expected[from + at];
        expected[to + at] = byte;
    }
    small_copy(area + to, area + from, bytes);
    return plain_equal(area, expected, kArea);
}

bool fills(size_t bytes, size_t to_offset) {
    unsigned char target[kArea], expected[kArea];
    plain_fill(target, kUntouched, kArea);
    plain_fill(expected, kUntouched, kArea);
    plain_fill(expected + kGuard + to_offset, 0x5A, bytes);
    small_fill(target + kGuard + to_offset, 0x35A, bytes);
    return plain_equal(target, expected, kArea);
}

}  // namespace

bool small_copy_self_check() {
    bool good = true;
    for (size_t bytes = 0; bytes <= kSmallCopyBytes; bytes++) {
        for (size_t offset = 0; offset < 4; offset++) {
            good = good && copies(bytes, offset, 0) && copies(bytes, 0, offset) && fills(bytes, offset);
        }
        for (size_t distance = 1; distance <= 20; distance += 3) {
            good = good && moves(bytes, distance, true) && moves(bytes, distance, false);
        }
    }
    return good;
}

}  // namespace jet2
