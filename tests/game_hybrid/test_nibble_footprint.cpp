#include <doctest/doctest.h>
#include "footprints.h"

namespace {
game::Footprint decode_footprint(uint32_t count) {
    const uint32_t args[] = {0x02001000, count, 0x02002001, 0x02003001,
                             0x02004003, 0x02005003, 0, 0};
    game::Footprint out;
    game::footprints::nibble_decoder_outputs({0, 0, args, 8}, out);
    return out;
}
}

TEST_CASE("nibble decoder footprint covers both PCM runs and history words") {
    for (uint32_t count : {2u, 3u, 4u, 5u}) {
        const auto out = decode_footprint(count);
        REQUIRE(out.count == 4);
        CHECK_FALSE(out.overflowed);
        CHECK(out.regions[0].address == 0x02002001);
        CHECK(out.regions[0].size == (count / 2) * 64);
        CHECK(out.regions[1].address == 0x02004003);
        CHECK(out.regions[1].size == (count / 2) * 64);
        CHECK(out.regions[2].address == 0x02003001);
        CHECK(out.regions[2].size == 4);
        CHECK(out.regions[3].address == 0x02005003);
        CHECK(out.regions[3].size == 4);
    }
}

TEST_CASE("nibble decoder footprint retains history for nonpositive and odd counts") {
    for (uint32_t count : {0u, 1u, 0xFFFFFFFFu, 0x80000000u}) {
        const auto out = decode_footprint(count);
        REQUIRE(out.count == 2);
        CHECK_FALSE(out.overflowed);
        CHECK(out.regions[0].address == 0x02003001);
        CHECK(out.regions[0].size == 4);
        CHECK(out.regions[1].address == 0x02005003);
        CHECK(out.regions[1].size == 4);
    }
}

TEST_CASE("nibble decoder footprint refuses truncated arguments and overflowing spans") {
    const uint32_t args[] = {0x02001000, 2, 0xFFFFFFE0, 0x02003001,
                             0x02004003, 0x02005003, 0, 0};
    game::Footprint out;
    game::footprints::nibble_decoder_outputs({0, 0, args, 7}, out);
    CHECK(out.overflowed);
    out = {};
    game::footprints::nibble_decoder_outputs({0, 0, args, 8}, out);
    CHECK(out.overflowed);
    CHECK(decode_footprint(0x7FFFFFFF).overflowed);
}
