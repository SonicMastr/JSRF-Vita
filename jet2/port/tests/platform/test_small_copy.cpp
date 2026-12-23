// The copies and fills of at most 64 bytes that the C library's functions make in the program itself on the Vita
// (platform/src/small_copy.h).
#include "small_copy.h"

#include <cstdint>
#include <cstring>
#include <vector>

#include "doctest.h"

namespace {

constexpr size_t kGuard = 24;   // bytes kept on each side of a copy's target, which it must leave alone
constexpr unsigned char kUntouched = 0xEE;

// 0, 1, 2 ... with no value repeated inside any copy the tests make, so a byte from the wrong place is seen.
std::vector<unsigned char> counted(size_t bytes, unsigned char first) {
    std::vector<unsigned char> out(bytes);
    for (size_t i = 0; i < bytes; i++) out[i] = static_cast<unsigned char>(first + i);
    return out;
}

}  // namespace

TEST_CASE("a small copy copies every size up to the limit, from and to any alignment, and nothing else") {
    REQUIRE(jet2::kSmallCopyBytes == 64);
    for (size_t bytes = 0; bytes <= jet2::kSmallCopyBytes; bytes++) {
        for (size_t from_offset = 0; from_offset < 4; from_offset++) {
            for (size_t to_offset = 0; to_offset < 4; to_offset++) {
                const std::vector<unsigned char> source = counted(from_offset + bytes, 1);
                std::vector<unsigned char> target(kGuard + to_offset + bytes + kGuard, kUntouched);
                std::vector<unsigned char> expected = target;
                for (size_t i = 0; i < bytes; i++) expected[kGuard + to_offset + i] = source[from_offset + i];
                jet2::small_copy(target.data() + kGuard + to_offset, source.data() + from_offset, bytes);
                INFO("bytes " << bytes << " from +" << from_offset << " to +" << to_offset);
                CHECK(target == expected);
            }
        }
    }
}

TEST_CASE("a small copy between overlapping ranges moves the bytes as memmove does") {
    // The game's code was built by a compiler whose memcpy tolerates overlap, and the kernel library's (which made
    // these copies before) is not known to refuse it: every byte is read before any is written.
    for (size_t bytes = 1; bytes <= jet2::kSmallCopyBytes; bytes++) {
        for (size_t distance = 1; distance <= 20; distance++) {
            std::vector<unsigned char> up = counted(bytes + distance, 3), up_expected = up;
            std::memmove(up_expected.data() + distance, up_expected.data(), bytes);
            jet2::small_copy(up.data() + distance, up.data(), bytes);
            std::vector<unsigned char> down = counted(bytes + distance, 3), down_expected = down;
            std::memmove(down_expected.data(), down_expected.data() + distance, bytes);
            jet2::small_copy(down.data(), down.data() + distance, bytes);
            INFO("bytes " << bytes << " distance " << distance);
            CHECK(up == up_expected);
            CHECK(down == down_expected);
        }
    }
}

TEST_CASE("a small fill writes the value's low byte to every size up to the limit, and nothing else") {
    for (size_t bytes = 0; bytes <= jet2::kSmallCopyBytes; bytes++) {
        for (size_t to_offset = 0; to_offset < 4; to_offset++) {
            std::vector<unsigned char> target(kGuard + to_offset + bytes + kGuard, kUntouched);
            std::vector<unsigned char> expected = target;
            for (size_t i = 0; i < bytes; i++) expected[kGuard + to_offset + i] = 0x5A;
            jet2::small_fill(target.data() + kGuard + to_offset, 0x1235A, bytes);   // memset takes an int
            INFO("bytes " << bytes << " to +" << to_offset);
            CHECK(target == expected);
        }
    }
}

TEST_CASE("the copy self-check that a Vita boot logs passes here too") {
    // The same source is compiled to other instructions for the Vita, where no test of this suite runs: the boot
    // makes this check and logs its result.
    CHECK(jet2::small_copy_self_check());
}
