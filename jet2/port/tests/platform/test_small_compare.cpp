// The program's own memcmp on the Vita (platform/src/small_compare.h).
#include "small_compare.h"

#include <cstring>
#include <random>
#include <vector>

#include "doctest.h"

namespace {

int sign(int value) { return (value > 0) - (value < 0); }

}  // namespace

TEST_CASE("a comparison says what the C library's says, for every size, alignment and place of the first difference") {
    std::mt19937 random(48);
    for (size_t bytes = 0; bytes <= 80; bytes++) {
        for (size_t a_offset = 0; a_offset < 4; a_offset++) {
            for (size_t b_offset = 0; b_offset < 4; b_offset++) {
                std::vector<unsigned char> a(a_offset + bytes + 1), b(b_offset + bytes + 1);
                for (size_t i = 0; i < bytes; i++) a[a_offset + i] = b[b_offset + i] = static_cast<unsigned char>(random());
                a[a_offset + bytes] = 1;   // the byte behind the range is not looked at
                b[b_offset + bytes] = 2;
                INFO("bytes " << bytes << " a +" << a_offset << " b +" << b_offset);
                CHECK(jet2::small_compare(a.data() + a_offset, b.data() + b_offset, bytes) == 0);
                for (size_t at = 0; at < bytes; at++) {
                    std::vector<unsigned char> other = b;
                    // what follows the first difference is arbitrary
                    for (size_t i = at; i < bytes; i++) other[b_offset + i] = static_cast<unsigned char>(random());
                    if (other[b_offset + at] == a[a_offset + at]) other[b_offset + at] ^= 0x81;
                    const int wanted = sign(std::memcmp(a.data() + a_offset, other.data() + b_offset, bytes));
                    if (sign(jet2::small_compare(a.data() + a_offset, other.data() + b_offset, bytes)) != wanted) {
                        FAIL_CHECK("first difference at " << at);
                    }
                }
            }
        }
    }
}

TEST_CASE("bytes compare as unsigned values") {
    const unsigned char high[4] = {0x80, 0, 0, 0}, low[4] = {0x7F, 0xFF, 0xFF, 0xFF};
    CHECK(jet2::small_compare(high, low, 4) > 0);
    CHECK(jet2::small_compare(low, high, 4) < 0);
    CHECK(jet2::small_compare(high, low, 1) > 0);
}

TEST_CASE("the comparison's self-check that a Vita boot logs passes here too") {
    CHECK(jet2::small_compare_self_check());
}
