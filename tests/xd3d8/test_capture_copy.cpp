// The front's copy of a packet's views (spec M18-D4.2; xd3d8_back/capture_copy.h): the block logic over portable
// blocks on any host, and capture_copy itself in both kinds (NEON blocks with PLD on ARMv7, memcpy elsewhere). The
// C++17 standard library and doctest only, so the portable check builds it for every target.
#include <doctest/doctest.h>

#include <xd3d8_back/capture_copy.h>

#include <cstdint>
#include <vector>

using xd3d8::CaptureCopy;
using xd3d8::detail::capture_copy;
using xd3d8::detail::kCapturePrefetchBytes;
using xd3d8::detail::PortableBlocks;
using xd3d8::detail::prefetching_copy;

namespace {

uint8_t pattern(size_t i) {
    return uint8_t((i * 37 + 11) & 0xFF);
}

// Copies `bytes` bytes at source offset `from_offset` to destination offset `to_offset` with `copy`, between guard
// bytes, and checks every byte: the copied ones equal the source's, the guards untouched.
template <typename Copy>
void check_copy(Copy&& copy, size_t bytes, size_t from_offset, size_t to_offset) {
    std::vector<uint8_t> source(bytes + from_offset + 64);
    for (size_t i = 0; i < source.size(); ++i) source[i] = pattern(i);
    std::vector<uint8_t> destination(bytes + to_offset + 64, 0xA5);
    copy(destination.data() + to_offset, source.data() + from_offset, bytes);
    size_t wrong = 0;
    for (size_t i = 0; i < destination.size(); ++i) {
        const bool copied = i >= to_offset && i < to_offset + bytes;
        const uint8_t expected = copied ? source[from_offset + (i - to_offset)] : uint8_t(0xA5);
        wrong += destination[i] != expected;
    }
    CHECK(wrong == 0);
}

// Portable blocks that note every prefetch address, to check where the copy prefetches.
struct NotingBlocks {
    static std::vector<uintptr_t>& prefetches() {
        static std::vector<uintptr_t> addresses;
        return addresses;
    }
    static void prefetch(uintptr_t address) { prefetches().push_back(address); }
    static void copy64(uint8_t* to, const uint8_t* from) { PortableBlocks::copy64(to, from); }
};

}  // namespace

TEST_CASE("M18-D4.2: the prefetching block copy copies every size and alignment exactly, and nothing past it") {
    for (size_t bytes = 0; bytes <= 300; ++bytes) {
        for (size_t from_offset = 0; from_offset < 16; from_offset += 3) {
            for (size_t to_offset = 0; to_offset < 16; to_offset += 5) {
                CAPTURE(bytes);
                CAPTURE(from_offset);
                CAPTURE(to_offset);
                check_copy(prefetching_copy<PortableBlocks>, bytes, from_offset, to_offset);
            }
        }
    }
    check_copy(prefetching_copy<PortableBlocks>, 200000, 7, 0);   // a heavy draw's vertex run
}

TEST_CASE("M18-D4.2: the block copy prefetches 256 bytes ahead of every whole 64-byte block, and only those") {
    std::vector<uint8_t> source(1000), destination(1000);
    NotingBlocks::prefetches().clear();
    prefetching_copy<NotingBlocks>(destination.data(), source.data() + 3, 200);   // 3 whole blocks and an 8-byte tail
    const uintptr_t start = reinterpret_cast<uintptr_t>(source.data() + 3);
    REQUIRE(NotingBlocks::prefetches().size() == 3);
    for (size_t block = 0; block < 3; ++block)
        CHECK(NotingBlocks::prefetches()[block] == start + block * 64 + kCapturePrefetchBytes);
    NotingBlocks::prefetches().clear();
    prefetching_copy<NotingBlocks>(destination.data(), source.data(), 63);   // the tail alone
    CHECK(NotingBlocks::prefetches().empty());
}

TEST_CASE("M18-D4.2: capture_copy gives the same bytes in both kinds (NEON blocks with PLD on ARMv7)") {
    for (const CaptureCopy kind : {CaptureCopy::Prefetch, CaptureCopy::Plain}) {
        INFO(int(kind));
        auto copy = [kind](uint8_t* to, const uint8_t* from, size_t bytes) { capture_copy(kind, to, from, bytes); };
        for (size_t bytes = 0; bytes <= 300; ++bytes) {
            CAPTURE(bytes);
            check_copy(copy, bytes, bytes % 13, bytes % 16);
        }
        check_copy(copy, 200000, 5, 0);
        capture_copy(kind, nullptr, nullptr, 0);   // an empty view: nothing is read or written
    }
}
