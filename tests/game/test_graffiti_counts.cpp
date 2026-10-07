// The registry's counts over its spot list (game/src/graffiti/counts.cpp): which spots count, which are marked in
// every slot, and which one player or team owns.
#include <doctest/doctest.h>

#include <cstdint>
#include <initializer_list>

#include "graffiti/graffiti.h"
#include "graffiti_fixture.h"

namespace g = game::graffiti;
using test_support::GraffitiFixture;

namespace {

// A marks dword with slot i's 3 bits at 3i, over all-ones bits, so a slot past the spot's count reads as kNoMark (7).
uint32_t marks(std::initializer_list<uint32_t> slots) {
    uint32_t value = 0xFFFFFFFF;
    uint32_t shift = 0;
    for (uint32_t mark : slots) {
        value = (value & ~(7u << shift)) | (mark << shift);
        shift += 3;
    }
    return value;
}

// A spot with `slots` slots, the given current marks and the marks at creation.
g::Spot& add(GraffitiFixture& f, uint32_t index, uint32_t slots, uint32_t current, uint32_t at_creation) {
    g::Spot& s = f.add_spot(index, 0x10 * (index + 1));
    s.slot_count = slots;
    s.marks = current;
    s.marks_at_creation = at_creation;
    return s;
}

}  // namespace

TEST_CASE("graffiti: only spots with uncounted 0 and an index in the stage of at least 3 (unsigned) count") {
    GraffitiFixture f;
    f.empty_registry();
    CHECK(g::count_spots(&f.registry()) == 0u);
    f.add_spot(0, 0x10).index_in_stage = 3;            // counts: the first counted index
    f.add_spot(1, 0x20).index_in_stage = 2;            // below 3
    f.add_spot(2, 0x30).index_in_stage = 0xFFFFFFFF;   // -1 is above 3 unsigned: counts
    g::Spot& skipped = f.add_spot(3, 0x40);
    skipped.uncounted = 1;
    f.add_spot(4, 0x50).index_in_stage = 0;
    CHECK(g::count_spots(&f.registry()) == 2u);
}

TEST_CASE("graffiti: a spot is marked when no slot below its count holds 7, in the marks the flag selects") {
    GraffitiFixture f;
    f.empty_registry();
    add(f, 0, 2, marks({1, 2}), marks({1, 7}));       // marked now, not at creation
    add(f, 1, 3, marks({0, 7, 6}), marks({0, 5, 6}));   // the middle slot empty now
    add(f, 2, 0, marks({}), marks({}));               // no slots: marked in both
    add(f, 3, 1, marks({6}), marks({6})).uncounted = 1;   // marked, but not counted
    add(f, 4, 1, marks({3}), marks({3})).index_in_stage = 1;   // the same
    CHECK(g::count_marked_spots(&f.registry(), 0) == 2u);   // spots 0 and 2
    CHECK(g::count_marked_spots(&f.registry(), 1) == 2u);   // spots 1 and 2
    CHECK(g::count_marked_spots(&f.registry(), 0x100) == 2u);   // any nonzero flag selects the marks at creation
}

TEST_CASE("graffiti: a slot's shift is masked to 5 bits, as SHR by CL is, so slot 11 reads bits 1 to 3") {
    GraffitiFixture f;
    f.empty_registry();
    // Slots 0 to 9 marked 6, 1, 0, 0, ...: bits 1-3 are 1 (6 = 110b in bits 0-2, 1 in bit 3), so slot 11 (shift
    // 33 & 31 = 1) reads 7; slot 10 (shift 30) reads the top two bits, never 7.
    const uint32_t spread = marks({6, 1, 0, 0, 0, 0, 0, 0, 0, 0});
    add(f, 0, 11, spread, spread);   // slots 0-10: marked
    add(f, 1, 12, spread, spread);   // slot 11 reads 7: not marked
    CHECK(g::count_marked_spots(&f.registry(), 0) == 1u);
    CHECK(g::all_spots_marked(&f.registry(), 0) == 0u);
}

TEST_CASE("graffiti: all spots are marked unless a counted spot has an empty slot") {
    GraffitiFixture f;
    f.empty_registry();
    CHECK(g::all_spots_marked(&f.registry(), 0) == 1u);   // no spots
    add(f, 0, 2, marks({1, 2}), marks({1, 7}));
    add(f, 1, 1, marks({7}), marks({7})).uncounted = 1;     // empty, but not counted
    add(f, 2, 1, marks({7}), marks({7})).index_in_stage = 2;
    CHECK(g::all_spots_marked(&f.registry(), 0) == 1u);
    CHECK(g::all_spots_marked(&f.registry(), 1) == 0u);     // spot 0's second slot at creation
    add(f, 3, 0, marks({}), marks({}));
    add(f, 4, 3, marks({0, 0, 7}), marks({0, 0, 0}));
    CHECK(g::all_spots_marked(&f.registry(), 0) == 0u);     // spot 4's last slot now
    f.spot(0).marks_at_creation = marks({1, 1});
    CHECK(g::all_spots_marked(&f.registry(), 2) == 1u);
}

TEST_CASE("graffiti: the spots one player owns, and the spots one team owns, among the counted ones") {
    GraffitiFixture f;
    f.empty_registry();
    g::Spot& a = f.add_spot(0, 0x10);
    a.owner = 5;
    a.owner_team = 1;
    g::Spot& b = f.add_spot(1, 0x20);
    b.owner = 5;
    b.owner_team = 2;
    g::Spot& c = f.add_spot(2, 0x30);
    c.owner = 6;
    c.owner_team = 1;
    g::Spot& d = f.add_spot(3, 0x40);   // owned by 5 and team 1, but not counted
    d.owner = 5;
    d.owner_team = 1;
    d.uncounted = 1;
    g::Spot& e = f.add_spot(4, 0x50);
    e.owner = 0xFFFFFFFF;
    e.owner_team = 0xFFFFFFFF;
    CHECK(g::count_owned_spots(&f.registry(), 5, 0) == 2u);
    CHECK(g::count_owned_spots(&f.registry(), 6, 0x1234) == 1u);   // the second argument is not read
    CHECK(g::count_owned_spots(&f.registry(), 1, 0) == 0u);        // 1 is a team, not an owner
    CHECK(g::count_owned_spots(&f.registry(), 0xFFFFFFFF, 0) == 1u);
    CHECK(g::count_team_spots(&f.registry(), 1) == 2u);
    CHECK(g::count_team_spots(&f.registry(), 2) == 1u);
    CHECK(g::count_team_spots(&f.registry(), 5) == 0u);
    CHECK(g::count_team_spots(&f.registry(), 0xFFFFFFFF) == 1u);
    f.empty_registry();
    CHECK(g::count_owned_spots(&f.registry(), 5, 0) == 0u);
    CHECK(g::count_team_spots(&f.registry(), 1) == 0u);
}
