// The front's index scan (spec M18-D4.1; xd3d8_back/index_range.h): the block logic over portable lanes on any host,
// and index_range itself (NEON blocks with PLD on ARMv7, a plain loop elsewhere), against std::minmax_element. The C++17
// standard library and doctest only, so the portable check builds it for every target.
#include <doctest/doctest.h>

#include <xd3d8_back/index_range.h>

#include <algorithm>
#include <cstdint>
#include <random>
#include <vector>

using xd3d8::detail::index_range;
using xd3d8::detail::index_range_blocks;
using xd3d8::detail::PortableIndexLanes;

TEST_CASE("M18-D4.1: the index scan finds the smallest and largest index of every length and start") {
    std::mt19937 random(2026);
    std::vector<uint16_t> indices(400);
    for (int round = 0; round < 4; ++round) {
        // Round 0: the whole 16-bit range; then narrower ranges, so the extremes sit in lanes, in the tail and at the
        // first index in turn.
        const uint32_t span = round == 0 ? 65536u : round == 1 ? 1000u : round == 2 ? 3u : 1u;
        for (uint16_t& index : indices) index = uint16_t(random() % span + (round == 3 ? 40000 : 0));
        for (uint32_t first = 0; first < 9; ++first) {
            for (uint32_t n = 1; n + first <= 300; ++n) {
                CAPTURE(round);
                CAPTURE(first);
                CAPTURE(n);
                const auto extremes = std::minmax_element(indices.begin() + first, indices.begin() + first + n);
                const uint16_t low = *extremes.first, high = *extremes.second;
                uint16_t lo = 1, hi = 1;
                index_range_blocks<PortableIndexLanes>(indices.data() + first, n, lo, hi);
                CHECK(lo == low);
                CHECK(hi == high);
                lo = hi = 1;
                index_range(indices.data() + first, n, lo, hi);
                CHECK(lo == low);
                CHECK(hi == high);
            }
        }
    }
}

TEST_CASE("M18-D4.1: the index scan sees an extreme in each lane, each block and the tail") {
    // 37 indices: two whole 16-index blocks and a tail of 5. The smallest and the largest move through every place.
    for (uint32_t at_low = 0; at_low < 37; ++at_low) {
        for (uint32_t at_high = 0; at_high < 37; at_high += 3) {
            if (at_high == at_low) continue;
            std::vector<uint16_t> indices(37, 500);
            indices[at_low] = 7;
            indices[at_high] = 65535;
            uint16_t lo = 0, hi = 0;
            index_range_blocks<PortableIndexLanes>(indices.data(), 37, lo, hi);
            CHECK(lo == 7);
            CHECK(hi == 65535);
            index_range(indices.data(), 37, lo, hi);
            CHECK(lo == 7);
            CHECK(hi == 65535);
        }
    }
}

namespace {
// Lanes that record every prefetch address: the head prefetch's choice of lines, on any host.
struct RecordingLanes : PortableIndexLanes {
    static std::vector<uintptr_t>& hinted() {
        static std::vector<uintptr_t> addresses;
        return addresses;
    }
    static void prefetch(uintptr_t address) { hinted().push_back(address); }
};
}  // namespace

TEST_CASE("M18: the head prefetch hints each 32-byte line of the first 256 index bytes, from the line holding the first") {
    using xd3d8::detail::prefetch_index_head_blocks;
    // A list starting 6 bytes into a line (the guest's index pointers are only 2-byte aligned): its first line is the
    // one at base - 6, and the last hinted line is the one holding byte 255 of the list.
    alignas(32) static uint16_t storage[400];
    const uint16_t* list = storage + 3;
    const uintptr_t line0 = reinterpret_cast<uintptr_t>(storage);
    struct Case {
        uint32_t n;
        std::vector<uintptr_t> lines;
    };
    const Case cases[] = {
        {1, {line0}},                                   // bytes 6-7: one line
        {13, {line0}},                                  // bytes 6-31
        {14, {line0, line0 + 32}},                      // bytes 6-33: into the second line
        {300, {line0, line0 + 32, line0 + 64, line0 + 96, line0 + 128, line0 + 160, line0 + 192, line0 + 224,
               line0 + 256}},                           // capped at the first 256 bytes: bytes 6-261
    };
    for (const Case& c : cases) {
        CAPTURE(c.n);
        RecordingLanes::hinted().clear();
        prefetch_index_head_blocks<RecordingLanes>(list, c.n);
        CHECK(RecordingLanes::hinted() == c.lines);
    }
}
