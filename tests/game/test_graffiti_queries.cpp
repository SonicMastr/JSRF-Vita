// Saving the spots' marks (game/src/graffiti/marks.cpp, 0x0003E930) and answering the position queries
// (game/src/graffiti/queries.cpp, 0x0003E9C0).
#include <doctest/doctest.h>

#include <cstdint>

#include "graffiti/graffiti.h"
#include "graffiti_world_fixture.h"

namespace g = game::graffiti;
using test_support::GraffitiWorldFixture;
using test_support::set_box;

namespace {

constexpr xmem::GuestAddr kSpotA = GraffitiWorldFixture::kData;
constexpr xmem::GuestAddr kSpotB = GraffitiWorldFixture::kData + 0x200;
constexpr xmem::GuestAddr kSpotC = GraffitiWorldFixture::kData + 0x400;
constexpr xmem::GuestAddr kPlanes = GraffitiWorldFixture::kData + 0x800;   // planes parts, 0x100 apart
constexpr xmem::GuestAddr kQuery1 = GraffitiWorldFixture::kData + 0x1000;
constexpr xmem::GuestAddr kQuery2 = GraffitiWorldFixture::kData + 0x1040;

}  // namespace

TEST_CASE("graffiti: saving the marks hands each spot's two dwords to the progress object, skipping -1 stages and indexes") {
    GraffitiWorldFixture f;
    const uint32_t stage = f.stage_id(1, 2, 5);
    g::Spot& a = f.add_spot(kSpotA, 0x10);
    a.stage = stage;
    a.index_in_stage = 7;
    a.marks = 0x11111111;
    a.marks_2 = 0x22222222;
    g::Spot& b = f.add_spot(kSpotB, 0x20);   // no stage: skipped
    b.stage = 0xFFFFFFFF;
    b.index_in_stage = 8;
    b.marks = 0x33333333;
    g::Spot& c = f.add_spot(kSpotC, 0x30);   // no index: skipped
    c.stage = stage;
    c.index_in_stage = 0xFFFFFFFF;
    c.marks = 0x44444444;
    for (uint32_t slot : {7u, 8u}) f.stage_slot(5, slot, 0) = f.stage_slot(5, slot, 1) = 0xABABABAB;

    g::save_marks(&f.registry());
    CHECK(f.stage_slot(5, 7, 0) == 0x11111111u);
    CHECK(f.stage_slot(5, 7, 1) == 0x22222222u);
    CHECK(f.stage_slot(5, 8, 0) == 0xABABABABu);
    CHECK(f.stage_slot(5, 8, 1) == 0xABABABABu);
}

TEST_CASE("graffiti: saving the marks of an empty registry writes nothing") {
    GraffitiWorldFixture f;
    f.stage_id(0, 0, 0);
    g::save_marks(&f.registry());
    CHECK(f.stage_slot(0, 0, 0) == 0u);
}

namespace {

// Queries 1 and 2, queued by hand, with ids 1 and 2.
void queue(GraffitiWorldFixture& f, xmem::GuestAddr address, game::Vector3 position, uint32_t id) {
    g::PositionQuery& q = f.at<g::PositionQuery>(address);
    q.position = position;
    q.id = id;
    q.found_key = 0;
    q.found = 0;
    g::queue_query(&f.registry(), &q);
}

}  // namespace

TEST_CASE("graffiti: an active spot whose bounds hold the point answers its query, and the first one ends the search") {
    GraffitiWorldFixture f;
    g::Spot& a = f.add_spot(kSpotA, 0x10);   // holds the point, but is the query's own spot
    a.active = 1;
    a.owner_id = 1;
    set_box(a.bounds, {0, 0, 0}, {4, 4, 4});
    g::Spot& b = f.add_spot(kSpotB, 0x20);   // does not hold the point
    b.active = 1;
    set_box(b.bounds, {5, 5, 5}, {6, 6, 6});
    g::Spot& c = f.add_spot(kSpotC, 0x30);   // holds it
    c.active = 1;
    set_box(c.bounds, {1, 1, 1}, {2, 2, 2});
    queue(f, kQuery1, {1.5f, 1.5f, 1.5f}, 1);
    queue(f, kQuery2, {5.5f, 5.5f, 5.5f}, 9);
    g::answer_queries(&f.registry());
    const g::PositionQuery& q1 = f.at<g::PositionQuery>(kQuery1);
    const g::PositionQuery& q2 = f.at<g::PositionQuery>(kQuery2);
    CHECK(q1.found_key == 0x30u);
    CHECK(q1.found == 0u);   // only a planes part sets it
    CHECK(q2.found_key == 0x20u);
    CHECK(q2.found == 0u);
}

TEST_CASE("graffiti: an inactive spot answers through its planes part only when part_answers is set, and the search goes on") {
    GraffitiWorldFixture f;
    g::Spot& a = f.add_spot(kSpotA, 0x10);   // inactive, part_answers, planes hold the point: found
    a.part_answers = 1;
    a.planes = kPlanes;
    set_box(f.at<game::draw::Volume>(kPlanes), {0, 0, 0}, {2, 2, 2});
    set_box(a.bounds, {0, 0, 0}, {2, 2, 2});   // the bounds are not tested while inactive
    g::Spot& b = f.add_spot(kSpotB, 0x20);   // inactive, no part_answers: skipped although its planes hold the point
    b.planes = kPlanes;
    queue(f, kQuery1, {1, 1, 1}, 1);
    g::answer_queries(&f.registry());
    const g::PositionQuery& q1 = f.at<g::PositionQuery>(kQuery1);
    CHECK(q1.found == 1u);
    CHECK(q1.found_key == 0x10u);

    // A later active spot that holds the point takes the key over (the planes part does not end the search).
    g::Spot& c = f.add_spot(kSpotC, 0x30);
    c.active = 1;
    set_box(c.bounds, {0, 0, 0}, {3, 3, 3});
    f.at<g::PositionQuery>(kQuery1).found = 0;
    f.at<g::PositionQuery>(kQuery1).found_key = 0;
    g::answer_queries(&f.registry());
    CHECK(q1.found == 1u);
    CHECK(q1.found_key == 0x30u);
}

TEST_CASE("graffiti: a planes part that does not hold the point, or no planes part, answers nothing") {
    GraffitiWorldFixture f;
    g::Spot& a = f.add_spot(kSpotA, 0x10);   // inactive, part_answers, planes elsewhere
    a.part_answers = 1;
    a.planes = kPlanes;
    set_box(f.at<game::draw::Volume>(kPlanes), {5, 5, 5}, {6, 6, 6});
    g::Spot& b = f.add_spot(kSpotB, 0x20);   // inactive, part_answers, no planes part
    b.part_answers = 1;
    queue(f, kQuery1, {1, 1, 1}, 1);
    g::answer_queries(&f.registry());
    CHECK(f.at<g::PositionQuery>(kQuery1).found == 0u);
    CHECK(f.at<g::PositionQuery>(kQuery1).found_key == 0u);
}

TEST_CASE("graffiti: an active spot with part_answers is tested by its bounds, not its planes part") {
    GraffitiWorldFixture f;
    g::Spot& a = f.add_spot(kSpotA, 0x10);
    a.active = 1;
    a.part_answers = 1;
    a.planes = kPlanes;
    set_box(f.at<game::draw::Volume>(kPlanes), {0, 0, 0}, {2, 2, 2});   // holds the point
    set_box(a.bounds, {5, 5, 5}, {6, 6, 6});                            // does not
    queue(f, kQuery1, {1, 1, 1}, 1);
    g::answer_queries(&f.registry());
    CHECK(f.at<g::PositionQuery>(kQuery1).found == 0u);
    CHECK(f.at<g::PositionQuery>(kQuery1).found_key == 0u);
}

TEST_CASE("graffiti: queries with no spots, and spots with no queries, change nothing") {
    GraffitiWorldFixture f;
    queue(f, kQuery1, {1, 1, 1}, 1);
    f.at<uint32_t>(kQuery1 + 0xC) = 0x5555;
    g::answer_queries(&f.registry());
    CHECK(f.at<g::PositionQuery>(kQuery1).found_key == 0x5555u);
    g::clear_queries(&f.registry());
    g::Spot& a = f.add_spot(kSpotA, 0x10);
    a.active = 1;
    set_box(a.bounds, {0, 0, 0}, {2, 2, 2});
    g::answer_queries(&f.registry());
    CHECK(f.at<g::PositionQuery>(kQuery1).found_key == 0x5555u);
}
