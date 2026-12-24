// The self-check of small_compare.h.
#include "small_compare.h"

namespace jet2 {

namespace {

constexpr size_t kLargest = 80;

// Bytes the compiler may not turn into calls of the C library: each goes through a volatile.
void count(unsigned char* to, size_t bytes) {
    for (size_t i = 0; i < bytes; i++) {
        volatile unsigned char byte = static_cast<unsigned char>(i * 7 + 1);
        to[i] = byte;
    }
}

int sign(int value) { return (value > 0) - (value < 0); }

}  // namespace

bool small_compare_self_check() {
    unsigned char a[kLargest + 4], b[kLargest + 4];
    for (size_t bytes = 0; bytes <= kLargest; bytes++) {
        for (size_t offset = 0; offset < 4; offset++) {
            count(a, bytes);
            count(b + offset, bytes);
            if (small_compare(a, b + offset, bytes) != 0) return false;
            // one unequal byte, larger and smaller, with bytes behind it that say the opposite
            for (size_t at = 0; at < bytes; at += 1 + bytes / 9) {
                const unsigned char kept = b[offset + at], last = b[offset + bytes - 1];
                b[offset + bytes - 1] = static_cast<unsigned char>(last ^ 0x80);
                b[offset + at] = static_cast<unsigned char>(kept ^ 0x80);
                const int wanted = a[at] < b[offset + at] ? -1 : 1;
                if (sign(small_compare(a, b + offset, bytes)) != wanted) return false;
                if (sign(small_compare(b + offset, a, bytes)) != -wanted) return false;
                b[offset + bytes - 1] = last;
                b[offset + at] = kept;
            }
        }
    }
    return true;
}

}  // namespace jet2
