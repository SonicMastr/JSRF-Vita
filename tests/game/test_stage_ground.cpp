// The stage's ground geometry (game/src/stage/ground.cpp): the volume-set list and the ground world, over the CRT's
// heap. Checked: the lists' links as nodes are appended and removed, the quads turned into triangles, the pairs each set
// gets, and the probes' first-pass hit and second-pass tracking over strips of quads in the plane y = 0.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

#include "crt/malloc.h"
#include "stage/ground.h"
#include "stage_fixture.h"

namespace st = game::stage;
namespace crt = game::crt;
using game::Vector3;
using test_support::StageHeapFixture;
using test_support::write_box;

namespace {

constexpr xmem::GuestAddr kList = StageHeapFixture::kObjects;           // a VolumeSetList or a GroundWorld
constexpr xmem::GuestAddr kSource = StageHeapFixture::kObjects + 0x1000;   // sources and scratch geometry

struct GroundFixture : StageHeapFixture {
    GroundFixture() {
        at<uint32_t>(0x0022E57C) = 0x7FFFFFFFu;   // the absolute-value mask of point_in_triangle
        // Both classes keep their tail links pointing at the list's own head slots when empty.
        at<uint32_t>(kList + 8) = kList + 4;
        at<uint32_t>(kList + 0x10) = kList + 0xC;
    }
    st::VolumeSetList* set_list() { return xmem::host<st::VolumeSetList>(kList); }
    st::GroundWorld* world() { return xmem::host<st::GroundWorld>(kList); }
    template <typename T>
    T* node(xmem::GuestAddr a) { return xmem::host<T>(a); }
};

}  // namespace

TEST_CASE("stage volume sets: appended at the tail with a copy of the volumes, removed with their links mended") {
    GroundFixture f;
    game::draw::Volume volumes[2];
    write_box(volumes[0], {0, 0, 0}, {1, 1, 1});
    write_box(volumes[1], {2, 2, 2}, {3, 3, 3});
    f.write(kSource, volumes, sizeof volumes);
    const st::VolumeSetSource two = {kSource, 2};
    f.write(kSource + 0x400, &two, sizeof two);
    const st::VolumeSetSource one = {kSource, 1};
    f.write(kSource + 0x410, &one, sizeof one);

    const xmem::GuestAddr first = st::append_volume_set(f.set_list(), xmem::host<st::VolumeSetSource>(kSource + 0x400));
    CHECK(first != 0);
    CHECK(f.node<st::VolumeSet>(first)->count == 2);
    CHECK(f.node<st::VolumeSet>(first)->volumes != kSource);   // a copy
    CHECK(std::memcmp(xmem::host<uint8_t>(f.node<st::VolumeSet>(first)->volumes), volumes, sizeof volumes) == 0);
    CHECK(f.node<st::VolumeSet>(first)->next == 0);
    CHECK(f.node<st::VolumeSet>(first)->prev_link == kList + 4);
    CHECK(f.set_list()->first_set == first);
    CHECK(f.set_list()->set_tail_link == first + 0xC);

    const xmem::GuestAddr second = st::append_volume_set(f.set_list(), xmem::host<st::VolumeSetSource>(kSource + 0x410));
    CHECK(f.node<st::VolumeSet>(first)->next == second);
    CHECK(f.node<st::VolumeSet>(second)->prev_link == first + 0xC);
    CHECK(f.set_list()->set_tail_link == second + 0xC);

    st::remove_volume_set(f.set_list(), first);   // the first of two
    CHECK(f.set_list()->first_set == second);
    CHECK(f.node<st::VolumeSet>(second)->prev_link == kList + 4);
    CHECK(f.set_list()->set_tail_link == second + 0xC);
    st::remove_volume_set(f.set_list(), second);   // the last one
    CHECK(f.set_list()->first_set == 0);
    CHECK(f.set_list()->set_tail_link == kList + 4);
}

TEST_CASE("stage volume sets: removing the last of two sets moves the tail back") {
    GroundFixture f;
    game::draw::Volume volume;
    write_box(volume, {0, 0, 0}, {1, 1, 1});
    f.write(kSource, &volume, sizeof volume);
    const st::VolumeSetSource one = {kSource, 1};
    f.write(kSource + 0x400, &one, sizeof one);
    const xmem::GuestAddr first = st::append_volume_set(f.set_list(), xmem::host<st::VolumeSetSource>(kSource + 0x400));
    const xmem::GuestAddr second = st::append_volume_set(f.set_list(), xmem::host<st::VolumeSetSource>(kSource + 0x400));
    st::remove_volume_set(f.set_list(), second);
    CHECK(f.node<st::VolumeSet>(first)->next == 0);
    CHECK(f.set_list()->set_tail_link == first + 0xC);
}

TEST_CASE("stage points: appended with only the next cleared, removed like the sets") {
    GroundFixture f;
    const xmem::GuestAddr a = st::append_point(f.set_list());
    const xmem::GuestAddr b = st::append_point(f.set_list());
    CHECK(f.set_list()->first_point == a);
    CHECK(f.node<st::SetPoint>(a)->prev_link == kList + 0xC);
    CHECK(f.node<st::SetPoint>(a)->next == b);
    CHECK(f.node<st::SetPoint>(b)->prev_link == a + 0x18);
    CHECK(f.node<st::SetPoint>(b)->next == 0);
    CHECK(f.set_list()->point_tail_link == b + 0x18);
    st::remove_point(f.set_list(), a);
    CHECK(f.set_list()->first_point == b);
    CHECK(f.node<st::SetPoint>(b)->prev_link == kList + 0xC);
    st::remove_point(f.set_list(), b);
    CHECK(f.set_list()->first_point == 0);
    CHECK(f.set_list()->point_tail_link == kList + 0xC);
}

TEST_CASE("stage points: each set gets the pairs of the points inside one of its volumes, in point order") {
    GroundFixture f;
    game::draw::Volume volumes[2];
    write_box(volumes[0], {0, 0, 0}, {10, 10, 10});
    write_box(volumes[1], {20, 20, 20}, {30, 30, 30});
    f.write(kSource, &volumes[0], sizeof volumes[0]);
    f.write(kSource + 0x100, &volumes[1], sizeof volumes[1]);
    const st::VolumeSetSource a = {kSource, 1}, b = {kSource + 0x100, 1};
    f.write(kSource + 0x400, &a, sizeof a);
    f.write(kSource + 0x410, &b, sizeof b);
    const xmem::GuestAddr set_a = st::append_volume_set(f.set_list(), xmem::host<st::VolumeSetSource>(kSource + 0x400));
    const xmem::GuestAddr set_b = st::append_volume_set(f.set_list(), xmem::host<st::VolumeSetSource>(kSource + 0x410));
    const Vector3 positions[3] = {{5, 5, 5}, {25, 25, 25}, {5, 6, 7}};
    const uint32_t values[3][2] = {{1, 2}, {3, 4}, {5, 6}};
    for (int i = 0; i < 3; ++i) {
        const xmem::GuestAddr p = st::append_point(f.set_list());
        f.node<st::SetPoint>(p)->position = positions[i];
        f.node<st::SetPoint>(p)->value_a = values[i][0];
        f.node<st::SetPoint>(p)->value_b = values[i][1];
    }
    constexpr xmem::GuestAddr kPairs = kSource + 0x800;
    f.set_list()->pairs = kPairs;
    f.set_list()->pair_count = 99;
    st::assign_points_to_sets(f.set_list());
    CHECK(f.set_list()->pair_count == 3);
    CHECK(f.node<st::VolumeSet>(set_a)->pairs == kPairs);
    CHECK(f.node<st::VolumeSet>(set_a)->pair_count == 2);
    CHECK(f.node<st::VolumeSet>(set_b)->pairs == kPairs + 16);
    CHECK(f.node<st::VolumeSet>(set_b)->pair_count == 1);
    const uint32_t* pairs = xmem::host<uint32_t>(kPairs);
    CHECK(std::vector<uint32_t>(pairs, pairs + 6) == std::vector<uint32_t>{1, 2, 5, 6, 3, 4});
}

TEST_CASE("stage volume set list: the destructor frees the pairs, and the list when bit 0 is set") {
    GroundFixture f;
    const xmem::GuestAddr list = crt::malloc(0x20);
    const xmem::GuestAddr pairs = crt::malloc(0x20);
    xmem::host<st::VolumeSetList>(list)->pairs = pairs;
    st::VolumeSetList* result = st::destroy_volume_set_list(xmem::host<st::VolumeSetList>(list), 0);
    CHECK(result == xmem::host<st::VolumeSetList>(list));
    CHECK(result->vtable == st::kVolumeSetListVtable);
    CHECK(crt::malloc(0x20) == pairs);   // the pairs' block was freed, the list's was not
    st::destroy_volume_set_list(xmem::host<st::VolumeSetList>(list), 1);
    CHECK(crt::malloc(0x20) == list);
    // No pair array: nothing to free, and the list alone with bit 0.
    const xmem::GuestAddr bare = crt::malloc(0x20);
    xmem::host<st::VolumeSetList>(bare)->pairs = 0;
    st::destroy_volume_set_list(xmem::host<st::VolumeSetList>(bare), 3);
    CHECK(crt::malloc(0x20) == bare);
}

namespace {

// A strip of `quads` unit quads in the plane y = 0 along x (quad k covers x in [k, k + 1], z in [0, 1]), as the
// source of a ground set: corners v0 (x0, z0), v1 (x1, z0), v2 (x1, z1), v3 (x0, z1), then a vector.
void write_strip(test_support::StageHeapFixture& f, xmem::GuestAddr at, uint32_t quads) {
    for (uint32_t k = 0; k < quads; ++k) {
        const float x0 = float(k), x1 = float(k + 1);
        const Vector3 corners[5] = {{x0, 0, 0}, {x1, 0, 0}, {x1, 0, 1}, {x0, 0, 1}, {0.5f, 0.25f, 0.125f}};
        f.write(at + k * st::kGroundQuadBytes, corners, sizeof corners);
    }
}

}  // namespace

TEST_CASE("stage ground set: each quad becomes two triangles (v0, v3, v2) and (v0, v2, v1) and a copied vector") {
    GroundFixture f;
    write_strip(f, kSource, 2);
    const st::GroundSource source = {kSource, 2};
    f.write(kSource + 0x400, &source, sizeof source);
    const xmem::GuestAddr set = st::append_ground_set(f.world(), xmem::host<st::GroundSource>(kSource + 0x400), 7);
    const st::GroundSet* s = f.node<st::GroundSet>(set);
    CHECK(s->count == 2);
    CHECK(s->arg == 7);
    CHECK(s->next == 0);
    CHECK(s->prev_link == kList + 4);
    CHECK(f.world()->first_set == set);
    CHECK(f.world()->set_tail_link == set + 0x10);
    const st::GroundRecord* records = f.node<st::GroundRecord>(s->records);
    for (uint32_t k = 0; k < 2; ++k) {
        Vector3* quad = xmem::host<Vector3>(kSource + k * st::kGroundQuadBytes);
        game::math::Triangle first, second;
        game::math::make_triangle_with_vertices(&first, &quad[0], &quad[3], &quad[2]);
        game::math::make_triangle_with_vertices(&second, &quad[0], &quad[2], &quad[1]);
        const std::pair<const game::math::Triangle*, const game::math::Triangle*> pairs[] = {
            {&records[k].first, &first}, {&records[k].second, &second}};
        for (const auto& pair : pairs) {
            const game::math::Triangle& got = *pair.first;
            const game::math::Triangle& want = *pair.second;   // (the unused dword at +0x1C is never written)
            CHECK(std::memcmp(&got.p0, &want.p0, 12) == 0);
            CHECK(std::memcmp(&got.d, &want.d, 4) == 0);
            CHECK(std::memcmp(&got.normal, &want.normal, 12) == 0);
            CHECK(got.vertex1 == want.vertex1);
            CHECK(got.vertex2 == want.vertex2);
        }
        CHECK(std::memcmp(records[k].vector, &quad[4], 12) == 0);
        CHECK(records[k].first.vertex1 == kSource + k * st::kGroundQuadBytes + 0x24);   // v3's address
        CHECK(records[k].first.normal.y > 0.99f);
    }
    st::remove_ground_set(f.world(), set);
    CHECK(f.world()->first_set == 0);
    CHECK(f.world()->set_tail_link == kList + 4);
}

TEST_CASE("stage ground set: first_marked_set_count is the count of the first set whose arg is not 0, else -1") {
    GroundFixture f;
    write_strip(f, kSource, 3);
    CHECK(st::first_marked_set_count(f.world()) == 0xFFFFFFFFu);
    const st::GroundSource two = {kSource, 2}, three = {kSource, 3};
    f.write(kSource + 0x400, &two, sizeof two);
    f.write(kSource + 0x410, &three, sizeof three);
    st::append_ground_set(f.world(), xmem::host<st::GroundSource>(kSource + 0x400), 0);
    CHECK(st::first_marked_set_count(f.world()) == 0xFFFFFFFFu);
    st::append_ground_set(f.world(), xmem::host<st::GroundSource>(kSource + 0x410), 5);
    CHECK(st::first_marked_set_count(f.world()) == 3);
    st::append_ground_set(f.world(), xmem::host<st::GroundSource>(kSource + 0x400), 1);
    CHECK(st::first_marked_set_count(f.world()) == 3);   // the first one marked
}

TEST_CASE("stage ground probes: appended with the mode and zeroed index, distance and laps; removed like the sets") {
    GroundFixture f;
    const xmem::GuestAddr a = st::append_probe(f.world(), 1);
    const xmem::GuestAddr b = st::append_probe(f.world(), 0);
    const st::GroundProbe* pa = f.node<st::GroundProbe>(a);
    CHECK(pa->mode == 1);
    CHECK(pa->index == 0);
    CHECK(pa->laps == 0);
    CHECK(pa->distance == 0.0f);
    CHECK(pa->next == b);
    CHECK(pa->prev_link == kList + 0xC);
    CHECK(f.world()->first_probe == a);
    CHECK(f.world()->probe_tail_link == b + 0x54);
    st::remove_probe(f.world(), a);
    CHECK(f.world()->first_probe == b);
    CHECK(f.node<st::GroundProbe>(b)->prev_link == kList + 0xC);
    st::remove_probe(f.world(), b);
    CHECK(f.world()->first_probe == 0);
    CHECK(f.world()->probe_tail_link == kList + 0xC);
}

TEST_CASE("stage ground world: the destructor stores the vtable and frees the world only when bit 0 is set") {
    GroundFixture f;
    const xmem::GuestAddr w = crt::malloc(0x20);
    st::GroundWorld* world = xmem::host<st::GroundWorld>(w);
    CHECK(st::destroy_ground_world(world, 0) == world);
    CHECK(world->vtable == st::kGroundWorldVtable);
    CHECK(crt::malloc(0x20) != w);
    st::destroy_ground_world(world, 1);
    CHECK(crt::malloc(0x20) == w);
}

namespace {

// A probe whose segment runs from `a` to `b`.
xmem::GuestAddr add_probe(GroundFixture& f, uint32_t mode, Vector3 a, Vector3 b) {
    const xmem::GuestAddr p = st::append_probe(f.world(), mode);
    st::GroundProbe* probe = f.node<st::GroundProbe>(p);
    game::math::make_segment(&probe->segment, &a, &b);
    probe->hit = 0xAAAAAAAAu;
    return p;
}

xmem::GuestAddr add_set(GroundFixture& f, uint32_t quads, uint32_t arg) {
    static xmem::GuestAddr strips = kSource + 0x2000;
    write_strip(f, strips, quads);
    const st::GroundSource source = {strips, quads};
    f.write(strips + 0x300, &source, sizeof source);
    const xmem::GuestAddr set = st::append_ground_set(f.world(), xmem::host<st::GroundSource>(strips + 0x300), arg);
    strips += 0x400;
    return set;
}

}  // namespace

TEST_CASE("stage ground probes: the first pass records a hit and the crossed triangle's normal, else 0") {
    GroundFixture f;
    const xmem::GuestAddr set = add_set(f, 1, 0);
    const st::GroundRecord* record = f.node<st::GroundRecord>(f.node<st::GroundSet>(set)->records);
    // Straight down through the first triangle (z > x), through the second (x > z), and a miss.
    const xmem::GuestAddr in_first = add_probe(f, 0, {0.25f, 1, 0.75f}, {0.25f, -1, 0.75f});
    const xmem::GuestAddr in_second = add_probe(f, 0, {0.75f, 1, 0.25f}, {0.75f, -1, 0.25f});
    const xmem::GuestAddr missing = add_probe(f, 0, {5, 1, 5}, {5, -1, 5});
    const xmem::GuestAddr too_short = add_probe(f, 0, {0.25f, 3, 0.75f}, {0.25f, 2, 0.75f});   // ends above the plane
    st::update_probes(f.world());
    CHECK(f.node<st::GroundProbe>(in_first)->hit == 1);
    CHECK(std::memcmp(f.node<st::GroundProbe>(in_first)->normal, &record->first.normal, 12) == 0);
    CHECK(f.node<st::GroundProbe>(in_second)->hit == 1);
    CHECK(std::memcmp(f.node<st::GroundProbe>(in_second)->normal, &record->second.normal, 12) == 0);
    CHECK(f.node<st::GroundProbe>(missing)->hit == 0);
    CHECK(f.node<st::GroundProbe>(too_short)->hit == 0);
}

TEST_CASE("stage ground probes: the first pass takes the first set that is crossed, in set order") {
    GroundFixture f;
    const xmem::GuestAddr first_set = add_set(f, 1, 0);
    const xmem::GuestAddr second_set = add_set(f, 1, 0);
    const st::GroundRecord* record = f.node<st::GroundRecord>(f.node<st::GroundSet>(first_set)->records);
    // Make the second set's triangle point the other way (swap its normal's sign) so the two can be told apart.
    st::GroundRecord* other = f.node<st::GroundRecord>(f.node<st::GroundSet>(second_set)->records);
    other->first.normal.y = -other->first.normal.y;
    const xmem::GuestAddr p = add_probe(f, 0, {0.25f, 1, 0.75f}, {0.25f, -1, 0.75f});
    st::update_probes(f.world());
    CHECK(f.node<st::GroundProbe>(p)->hit == 1);
    CHECK(f.node<st::GroundProbe>(p)->normal[1] == record->first.normal.y);
}

TEST_CASE("stage ground probes: a probe with a mode tracks its record: a crossed record moves the index on") {
    GroundFixture f;
    const xmem::GuestAddr set = add_set(f, 3, 1);
    const st::GroundRecord* records = f.node<st::GroundRecord>(f.node<st::GroundSet>(set)->records);
    // Crossing quad 0's first triangle with the index at 0: the index goes to 1, which is not crossed, and stops there.
    const xmem::GuestAddr p = add_probe(f, 1, {0.25f, 1, 0.75f}, {0.25f, -1, 0.75f});
    st::update_probes(f.world());
    const st::GroundProbe* probe = f.node<st::GroundProbe>(p);
    CHECK(probe->hit == 1);
    CHECK(probe->index == 1);
    CHECK(probe->laps == 0);
    Vector3 end = probe->segment.end;
    CHECK(probe->distance == game::math::distance_to_plane(nullptr, &end, &records[1].first));
}

TEST_CASE("stage ground probes: a crossed record two before moves the index back, wrapping and counting a lap") {
    GroundFixture f;
    const xmem::GuestAddr set = add_set(f, 3, 1);
    const st::GroundRecord* records = f.node<st::GroundRecord>(f.node<st::GroundSet>(set)->records);
    // The probe crosses quad 2 only; its index starts at 1. Step 1 (index - 2 wraps to 2) is crossed: index 0; then the
    // same record again from index 0 (wrapping again): index back to 2 with one lap less; then record 0, not crossed.
    const xmem::GuestAddr p = add_probe(f, 1, {2.25f, 1, 0.75f}, {2.25f, -1, 0.75f});
    f.node<st::GroundProbe>(p)->index = 1;
    st::update_probes(f.world());
    const st::GroundProbe* probe = f.node<st::GroundProbe>(p);
    CHECK(probe->index == 2);
    CHECK(probe->laps == -1);
    Vector3 end = probe->segment.end;
    CHECK(probe->distance == game::math::distance_to_plane(nullptr, &end, &records[2].first));
}

TEST_CASE("stage ground probes: nothing crossed leaves the index and measures the plane of its record") {
    GroundFixture f;
    const xmem::GuestAddr set = add_set(f, 2, 1);
    const st::GroundRecord* records = f.node<st::GroundRecord>(f.node<st::GroundSet>(set)->records);
    const xmem::GuestAddr p = add_probe(f, 1, {9, 1, 9}, {9, -1, 9});
    f.node<st::GroundProbe>(p)->index = 1;
    st::update_probes(f.world());
    const st::GroundProbe* probe = f.node<st::GroundProbe>(p);
    CHECK(probe->hit == 0);
    CHECK(probe->index == 1);
    CHECK(probe->laps == 0);
    Vector3 end = probe->segment.end;
    CHECK(probe->distance == game::math::distance_to_plane(nullptr, &end, &records[1].first));
}

TEST_CASE("stage ground probes: a probe with mode 0, or a set with arg 0, is not tracked") {
    GroundFixture f;
    add_set(f, 2, 0);   // arg 0: never tracked
    const xmem::GuestAddr tracked_mode_0 = add_probe(f, 0, {0.25f, 1, 0.75f}, {0.25f, -1, 0.75f});
    const xmem::GuestAddr mode_1 = add_probe(f, 1, {0.25f, 1, 0.75f}, {0.25f, -1, 0.75f});
    f.node<st::GroundProbe>(tracked_mode_0)->index = 5;
    f.node<st::GroundProbe>(mode_1)->index = 5;
    st::update_probes(f.world());
    CHECK(f.node<st::GroundProbe>(tracked_mode_0)->index == 5);
    CHECK(f.node<st::GroundProbe>(mode_1)->index == 5);
    CHECK(f.node<st::GroundProbe>(mode_1)->hit == 1);
}
