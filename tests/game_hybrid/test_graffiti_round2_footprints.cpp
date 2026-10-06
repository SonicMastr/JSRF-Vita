// The A/B footprints of the graffiti area's second-round rows (game/hybrid/src/footprints_graffiti.cpp, spec M9-D7):
// the queries' answers, a placed spot's parts, and the group's spot tasks.
#include <doctest/doctest.h>

#include <cstdint>
#include <initializer_list>

#include "../game/graffiti_world_fixture.h"
#include "footprints.h"
#include "game/hybrid/replacements.h"

namespace g = game::graffiti;
using test_support::GraffitiWorldFixture;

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

constexpr xmem::GuestAddr kQueries = GraffitiWorldFixture::kData;   // query i at kQueries + i * 0x20

void queue_queries(GraffitiWorldFixture& f, uint32_t count) {
    for (uint32_t i = 0; i < count; ++i)
        g::queue_query(&f.registry(), &f.at<g::PositionQuery>(kQueries + i * 0x20));
}

}  // namespace

TEST_CASE("graffiti footprints: answering the queries writes each query's found_key and found") {
    GraffitiWorldFixture f;
    CHECK(footprint_of("graffiti::answer_queries", g::kRegistry, {}).count == 0);
    queue_queries(f, 2);
    const game::Footprint two = footprint_of("graffiti::answer_queries", g::kRegistry, {});
    CHECK(two.count == 2);
    check_region(two, 0, kQueries + 0xC, 8);
    check_region(two, 1, kQueries + 0x20 + 0xC, 8);
}

TEST_CASE("graffiti footprints: more queries than a footprint holds become one span") {
    GraffitiWorldFixture f;
    queue_queries(f, 9);
    const game::Footprint nine = footprint_of("graffiti::answer_queries", g::kRegistry, {});
    CHECK(!nine.overflowed);
    CHECK(nine.count == 1);
    check_region(nine, 0, kQueries + 0xC, 8 * 0x20 + 8);
}

namespace {

constexpr xmem::GuestAddr kSpot = GraffitiWorldFixture::kData + 0x1000;

g::Spot& spot_with_parts(GraffitiWorldFixture& f, bool parts) {
    g::Spot& spot = f.add_spot(kSpot, 0x230);
    spot.slots = kSpot + 0x200;
    spot.slot_count = 3;
    if (parts) {
        spot.points = kSpot + 0x500;
        spot.planes = kSpot + 0x600;
        spot.matrix = kSpot + 0x700;
    }
    return spot;
}

}  // namespace

TEST_CASE("graffiti footprints: placing a spot writes its bounds, slots and parts, and the matrix stack's next slot") {
    GraffitiWorldFixture f;
    spot_with_parts(f, true);
    const game::Footprint placed = footprint_of("graffiti::place_spot", g::kRegistry, {kSpot});
    CHECK(placed.count == 7);
    check_region(placed, 0, kSpot + 4, 0x90);
    check_region(placed, 1, kSpot + 0x200, 3 * 0xB8);
    check_region(placed, 2, kSpot + 0x500, 0x48);
    check_region(placed, 3, kSpot + 0x600, 0x90);
    check_region(placed, 4, kSpot + 0x700, 0x40);
    check_region(placed, 5, GraffitiWorldFixture::kFirstMatrix + 0x40, 0x40);
    check_region(placed, 6, game::matrix::kCurrentCell, 4);
    const game::Footprint by_key = footprint_of("graffiti::place_spot_by_key", g::kRegistry, {0x230});
    CHECK(by_key.count == 7);
    check_region(by_key, 1, kSpot + 0x200, 3 * 0xB8);
    CHECK(footprint_of("graffiti::place_spot_by_key", g::kRegistry, {0x330}).count == 0);
}

TEST_CASE("graffiti footprints: a spot with no parts and no slots names only its bounds") {
    GraffitiWorldFixture f;
    spot_with_parts(f, false).slot_count = 0;
    const game::Footprint placed = footprint_of("graffiti::place_spot", g::kRegistry, {kSpot});
    CHECK(placed.count == 1);
    check_region(placed, 0, kSpot + 4, 0x90);
}

TEST_CASE("graffiti footprints: a group's value names the group_value of each kind-0 member the manager finds") {
    GraffitiWorldFixture f;
    const xmem::GuestAddr group_address = f.register_task(0, 0x100);
    f.register_task(1, 0x101);
    f.register_task(2, 0x102);
    const g::GroupMember members[] = {{0, 0x101}, {1, 0x102}, {0, 0x103}, {0, 0x102}};
    for (uint32_t i = 0; i < 4; ++i) f.at<g::GroupMember>(GraffitiWorldFixture::kData + i * 8) = members[i];
    g::SpotGroup& group = f.at<g::SpotGroup>(group_address);
    group.members = GraffitiWorldFixture::kData;
    group.member_count = 4;
    const game::Footprint set = footprint_of("graffiti::set_group_value", group_address, {7});
    CHECK(set.count == 2);
    check_region(set, 0, GraffitiWorldFixture::task_address(1) + 0x60, 4);
    check_region(set, 1, GraffitiWorldFixture::task_address(2) + 0x60, 4);
    const game::Footprint by_id = footprint_of("graffiti::set_group_value_by_id", 0, {0x100, 7});
    CHECK(by_id.count == 2);
    check_region(by_id, 0, GraffitiWorldFixture::task_address(1) + 0x60, 4);
    CHECK(footprint_of("graffiti::set_group_value_by_id", 0, {0x104, 7}).count == 0);
}
