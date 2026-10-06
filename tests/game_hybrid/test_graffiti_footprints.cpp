// The graffiti rows' A/B footprints (game/hybrid/src/footprints_graffiti.cpp, spec M9-D7): the heap memory each
// writes, found from the registry and the call's arguments before the original runs.
#include <doctest/doctest.h>

#include <cstdint>
#include <initializer_list>

#include "../game/graffiti_fixture.h"
#include "footprints.h"
#include "game/hybrid/replacements.h"

namespace g = game::graffiti;
using test_support::GraffitiFixture;

namespace {

game::Footprint footprint_of(const char* name, uint32_t ecx, std::initializer_list<uint32_t> stack) {
    const game::Replacement* row = game::find_replacement(name);
    REQUIRE_MESSAGE(row, name);
    REQUIRE_MESSAGE(row->footprint, name, " has no footprint");
    game::Footprint out;
    row->footprint(game::FootprintCall{ecx, 0, stack.begin(), uint32_t(stack.size())}, out);
    return out;
}

void check_region(const game::Footprint& f, uint32_t index, uint32_t address, uint32_t size) {
    REQUIRE(f.count > index);
    CHECK(f.regions[index].address == address);
    CHECK(f.regions[index].size == size);
}

}  // namespace

TEST_CASE("graffiti footprints: a queued query writes the registry, the old last link and its own results") {
    GraffitiFixture f;
    f.empty_registry();
    const game::Footprint first = footprint_of("graffiti::queue_query", g::kRegistry, {GraffitiFixture::kSpare});
    CHECK(first.count == 3);
    check_region(first, 0, g::kRegistry, 0x820);
    check_region(first, 1, g::kRegistry + 0x818, 4);   // the empty list's head
    check_region(first, 2, GraffitiFixture::kSpare + 0xC, 0x10);
    f.at<uint32_t>(g::kRegistry + 0x81C) = 0x00318058;    // after a query at 0x00318040
    check_region(footprint_of("graffiti::queue_query", g::kRegistry, {GraffitiFixture::kSpare}), 1, 0x00318058, 4);
}

TEST_CASE("graffiti footprints: the spot a key finds, or nothing for a missing key") {
    GraffitiFixture f;
    f.empty_registry();
    f.add_spot(0, 0x110);
    f.add_spot(1, 0x210);
    const uint32_t spot1 = GraffitiFixture::spot_address(1);
    const game::Footprint active = footprint_of("graffiti::set_spot_active", g::kRegistry, {0x210, 1});
    CHECK(active.count == 1);
    check_region(active, 0, spot1 + 0xA0, 4);
    const game::Footprint position = footprint_of("graffiti::set_spot_position", g::kRegistry, {0x210, 0x00318000});
    CHECK(position.count == 1);
    check_region(position, 0, spot1 + 0xD4, 12);
    CHECK(footprint_of("graffiti::set_spot_active", g::kRegistry, {0x310, 1}).count == 0);
    CHECK(footprint_of("graffiti::set_spot_position", g::kRegistry, {0x310, 0x00318000}).count == 0);
}

TEST_CASE("graffiti footprints: a spot task's table, and a new entry's slots past it for a spot of 11 slots") {
    GraffitiFixture f;
    f.empty_registry();
    const xmem::GuestAddr task = GraffitiFixture::kSpare;
    f.at<uint32_t>(task + 0x58) = 0x40;    // the spot key
    f.at<uint32_t>(task + 0x184) = 3;      // the entry count
    const game::Footprint missing = footprint_of("graffiti::track_current_object", task, {});
    CHECK(missing.count == 1);
    check_region(missing, 0, task + 0x94, 0xF4);
    f.add_spot(0, 0x40).slot_count = 10;   // fits in its entry
    CHECK(footprint_of("graffiti::track_current_object", task, {}).count == 1);
    f.spot(0).slot_count = 11;
    const game::Footprint long_spot = footprint_of("graffiti::track_current_object", task, {});
    CHECK(long_spot.count == 2);
    check_region(long_spot, 1, task + 0xA8 + 3 * 0x3C, 11 * 4);
    f.at<uint32_t>(task + 0x184) = 4;      // a full table adds nothing
    CHECK(footprint_of("graffiti::track_current_object", task, {}).count == 1);
}

TEST_CASE("graffiti footprints: the constructor and the query reset name the registry; a definition its four parts") {
    GraffitiFixture f;
    check_region(footprint_of("graffiti::construct_registry", g::kRegistry, {}), 0, g::kRegistry, 0x820);
    check_region(footprint_of("graffiti::clear_queries", g::kRegistry, {}), 0, g::kRegistry, 0x820);
    check_region(footprint_of("graffiti::relocate_definition", 0, {0x00318000}), 0, 0x00318000 + 0x9C, 0x1C);
    CHECK(footprint_of("graffiti::count_marked_spots", g::kRegistry, {0}).count == 0);
}
