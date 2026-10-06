// Making and removing spots (game/src/graffiti/spots.cpp): 0x0003EE90 and 0x0003F280.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "graffiti/graffiti.h"
#include "graffiti_world_fixture.h"
#include "math_fixture.h"
#include "xapi/heap.h"

namespace g = game::graffiti;
using test_support::bits_of;
using test_support::GraffitiWorldFixture;

namespace {

constexpr xmem::GuestAddr kDefinition = GraffitiWorldFixture::kData;
constexpr xmem::GuestAddr kSlotDefinitions = kDefinition + 0x100;   // two, 0xA8 apart
constexpr xmem::GuestAddr kPoints = kDefinition + 0x300;
constexpr xmem::GuestAddr kPlanes = kDefinition + 0x400;
constexpr xmem::GuestAddr kMatrix = kDefinition + 0x500;

// Every byte of the definition and its parts numbered, so a copy shows which bytes it took; the current matrix moves by
// (100, 0, 0), so a placed spot shows it was placed.
struct World {
    GraffitiWorldFixture f;
    g::SpotDefinition& definition;
    uint32_t stage;

    explicit World(bool parts) : definition(f.at<g::SpotDefinition>(kDefinition)), stage(f.stage_id(3, 4, 6)) {
        for (uint32_t i = 0; i < 0x600; i += 4) f.at<uint32_t>(kDefinition + i) = 0x3F800000 + i;   // 1.0f and up
        definition.slots = kSlotDefinitions;
        definition.slot_count = 2;
        definition.points = parts ? kPoints : 0;
        definition.planes = parts ? kPlanes : 0;
        definition.matrix = parts ? kMatrix : 0;
        game::matrix::Matrix& m = f.current();
        std::memset(&m, 0, sizeof m);
        m.m[0][0] = m.m[1][1] = m.m[2][2] = m.m[3][3] = 1.0f;
        m.m[3][0] = 100.0f;
    }

    uint32_t make(uint32_t stage_id, uint32_t index, float time = 0.1f) {
        return g::make_spot(&f.registry(), &definition, stage_id, index, 0x5A5A, time, 0xD0D0, 0xE8E8, 0xE0E0);
    }
    g::Spot& spot(uint32_t key) { return *g::find_spot(&f.registry(), key); }
};

}  // namespace

TEST_CASE("graffiti: a new spot holds a copy of its definition, its slots and parts, in one block from malloc") {
    World w(true);
    w.f.stage_slot(6, 9, 0) = 0x00012345;
    w.f.stage_slot(6, 9, 1) = 0x00067890;
    const uint32_t key = w.make(w.stage, 9);
    CHECK(key == 0x10u);   // serial 1, times 16
    CHECK(w.f.registry().next_serial == 2u);
    g::Spot& spot = w.spot(key);
    const xmem::GuestAddr s = xmem::guest(&spot);

    // The block: 0x118 + 0xB8 + 2 * (0xA8 + 0xB8) + 2 * (0x50 + 0x90 + 0x40) bytes.
    const game::xapi::HeapEntry& entry = game::xapi::entry_at(s - 0x10);
    CHECK(entry.size * 16u - entry.unused_bytes == 0x1D0u + 2 * 0x160u + 0xA0u + 0x120u + 0x80u);

    // The definition's copy at +0x118: its header (but +0xA8), its slots at +0xB8, then its parts.
    const xmem::GuestAddr copy = s + 0x118;
    CHECK(spot.definition == copy);
    for (uint32_t i = 0; i < 0x9C; i += 4) CHECK(w.f.dword(copy + i) == 0x3F800000u + i);
    CHECK(w.f.dword(copy + 0x9C) == copy + 0xB8);
    CHECK(w.f.dword(copy + 0xA0) == 2u);
    CHECK(w.f.dword(copy + 0xA4) == 0x3F8000A4u);
    CHECK(w.f.dword(copy + 0xA8) == 0u);   // not copied
    for (uint32_t i = 0; i < 2 * 0xA8; i += 4) CHECK(w.f.dword(copy + 0xB8 + i) == 0x3F800100u + i);
    const xmem::GuestAddr copy_parts = copy + 0xB8 + 2 * 0xA8;
    CHECK(w.f.dword(copy + 0xAC) == copy_parts);
    CHECK(w.f.dword(copy + 0xB0) == copy_parts + 0x50);
    CHECK(w.f.dword(copy + 0xB4) == copy_parts + 0xE0);
    CHECK(w.f.dword(copy_parts) == 0x3F800300u);
    CHECK(w.f.dword(copy_parts + 0x4C) == 0x3F80034Cu);
    CHECK(w.f.dword(copy_parts + 0x50) == 0x3F800400u);
    CHECK(w.f.dword(copy_parts + 0xDC) == 0x3F80048Cu);
    CHECK(w.f.dword(copy_parts + 0xE0) == 0x3F800500u);
    CHECK(w.f.dword(copy_parts + 0x11C) == 0x3F80053Cu);

    // The spot's slots and parts after the copy.
    const xmem::GuestAddr slots = copy_parts + 0x120;
    CHECK(spot.slots == slots);
    CHECK(spot.slot_count == 2u);
    CHECK(spot.points == slots + 2 * 0xB8);
    CHECK(spot.planes == slots + 2 * 0xB8 + 0x50);
    CHECK(spot.matrix == slots + 2 * 0xB8 + 0xE0);
    for (uint32_t i = 0; i < 2; ++i) {
        const g::SpotSlot& slot = w.f.at<g::SpotSlot>(slots + i * 0xB8);
        CHECK(slot.value_0x90 == 0u);
        CHECK(slot.value_0xac == 0u);
        CHECK(slot.value_0xb0 == 0u);
        CHECK(slot.value_0xb4 == 0u);
    }

    // The fields.
    CHECK(spot.key == key);
    CHECK(spot.active == 1u);
    CHECK(spot.stage == w.stage);
    CHECK(spot.index_in_stage == 9u);
    CHECK(spot.marks == 0x00012345u);
    CHECK(spot.marks_2 == 0x00067890u);
    CHECK(spot.marks_at_creation == 0x00012345u);
    CHECK(spot.marks_2_at_creation == 0x00067890u);
    CHECK(spot.value_0xb4 == 0xFFFFFFFFu);
    CHECK(spot.definition_value == 0x3F8000A4u);
    CHECK(spot.uncounted == 0x5A5Au);
    // 0.1f * 60 on the x87 (53 bits), stored as a float: float(double(0.1f) * 60.0).
    CHECK(bits_of(spot.scaled_time[0]) == bits_of(float(double(0.1f) * 60.0)));
    CHECK(bits_of(spot.scaled_time[1]) == bits_of(float(double(0.1f) * 60.0)));
    CHECK(spot.value_0xd0 == 0xD0D0u);
    CHECK(spot.owner_id == 0xE8E8u);
    CHECK(spot.value_0xe0 == 0xE0E0u);
    CHECK(spot.part_answers == 0u);
    CHECK(spot.owner == 0xFFFFFFFFu);
    CHECK(spot.owner_team == 0xFFFFFFFFu);

    // Linked at the end of its bucket and of both lists.
    const g::Registry& r = w.f.registry();
    CHECK(r.bucket_first[0x10] == s);
    CHECK(r.bucket_last_link[0x10] == s + 0x104);
    CHECK(spot.bucket_link == g::kRegistry + 8 + 0x10 * 4);
    CHECK(spot.next_in_bucket == 0u);
    CHECK(r.spots.first == s);
    CHECK(r.spots.last_link == s + 0x10C);
    CHECK(spot.spots_link == g::kRegistry + 0x808);
    CHECK(r.second_list.first == s);
    CHECK(r.second_list.last_link == s + 0x114);
    CHECK(spot.second_link == g::kRegistry + 0x810);

    // Placed by the current matrix: the bounds' first point moved by 100 in x, its first normal unchanged.
    CHECK(spot.bounds.points[0].x == w.definition.bounds.points[0].x + 100.0f);
    CHECK(bits_of(spot.bounds.normals[0].x) == bits_of(w.definition.bounds.normals[0].x));
    CHECK(w.f.at<float>(spot.points) == w.f.at<float>(kPoints) + 100.0f);
}

TEST_CASE("graffiti: a spot with no stage or no index gets no saved marks, and spots append after each other") {
    World w(false);
    w.f.stage_slot(6, 9, 0) = 0x00012345;
    const uint32_t first = w.make(0xFFFFFFFF, 9);
    const uint32_t second = w.make(w.stage, 0xFFFFFFFF);
    CHECK(first == 0x10u);
    CHECK(second == 0x20u);
    for (uint32_t key : {first, second}) {
        g::Spot& spot = w.spot(key);
        CHECK(spot.marks == 0xFFFFFFFFu);
        CHECK(spot.marks_2 == 0xFFFFFFFFu);
        CHECK(spot.marks_at_creation == 0xFFFFFFFFu);
        CHECK(spot.marks_2_at_creation == 0xFFFFFFFFu);
        CHECK(spot.points == 0u);
        CHECK(spot.planes == 0u);
        CHECK(spot.matrix == 0u);
    }
    const xmem::GuestAddr a = xmem::guest(&w.spot(first));
    const xmem::GuestAddr b = xmem::guest(&w.spot(second));
    // The block without parts: 0x1D0 + 2 * 0x160 bytes; the copy's slots end it before the spot's.
    const game::xapi::HeapEntry& entry = game::xapi::entry_at(b - 0x10);
    CHECK(entry.size * 16u - entry.unused_bytes == 0x1D0u + 2 * 0x160u);
    CHECK(w.spot(second).slots == b + 0x118 + 0xB8 + 2 * 0xA8);
    CHECK(w.f.registry().spots.first == a);
    CHECK(w.spot(first).next_spot == b);
    CHECK(w.spot(second).spots_link == a + 0x10C);
    CHECK(w.spot(first).second_next == b);
    CHECK(w.f.registry().next_serial == 3u);
}

TEST_CASE("graffiti: a spot whose block malloc cannot give stops the program") {
    World w(false);
    // 0x160 * 0x01000000 wraps to 0x60000000 in 32 bits: malloc(0x600001D0) fails, and the original's REP STOSD
    // would write through the null pointer.
    w.definition.slot_count = 0x01000000;
    const std::string message = test_support::stop_message([&] { w.make(w.stage, 1); });
    CHECK(message.find("0x0003EE90") != std::string::npos);
}

TEST_CASE("graffiti: removing a spot saves its marks, unlinks it from the middle of its lists and frees it") {
    World w(false);
    const uint32_t k1 = w.make(0xFFFFFFFF, 1);
    const uint32_t k2 = w.make(w.stage, 9);
    const uint32_t k3 = w.make(0xFFFFFFFF, 3);
    const xmem::GuestAddr s1 = xmem::guest(&w.spot(k1)), s3 = xmem::guest(&w.spot(k3));
    w.spot(k2).marks = 0x0000AAAA;
    w.spot(k2).marks_2 = 0x0000BBBB;
    g::remove_spot(&w.f.registry(), k2);
    CHECK(w.f.stage_slot(6, 9, 0) == 0x0000AAAAu);
    CHECK(w.f.stage_slot(6, 9, 1) == 0x0000BBBBu);
    CHECK(g::find_spot(&w.f.registry(), k2) == nullptr);
    CHECK(w.spot(k1).next_spot == s3);
    CHECK(w.spot(k3).spots_link == s1 + 0x10C);
    CHECK(w.spot(k1).second_next == s3);
    CHECK(w.spot(k3).second_link == s1 + 0x114);
    CHECK(w.f.registry().bucket_first[0x20] == 0u);
    CHECK(w.f.registry().bucket_last_link[0x20] == g::kRegistry + 8 + 0x20 * 4);

    // The last spot: the lists' last links move back to spot 1.
    g::remove_spot(&w.f.registry(), k3);
    CHECK(w.f.registry().spots.last_link == s1 + 0x10C);
    CHECK(w.f.registry().second_list.last_link == s1 + 0x114);
    CHECK(w.spot(k1).next_spot == 0u);
    g::remove_spot(&w.f.registry(), k1);
    CHECK(w.f.registry().spots.first == 0u);
    CHECK(w.f.registry().spots.last_link == g::kRegistry + 0x808);
    CHECK(w.f.heap_empty());
}

TEST_CASE("graffiti: removing a spot fixes the back link of the next spot in its bucket") {
    World w(false);
    const uint32_t k1 = w.make(0xFFFFFFFF, 1);
    w.f.registry().next_serial = 0x11;   // key 0x110: the same bucket as 0x10
    const uint32_t k2 = w.make(0xFFFFFFFF, 2);
    CHECK(k2 == 0x110u);
    const xmem::GuestAddr s2 = xmem::guest(&w.spot(k2));
    g::remove_spot(&w.f.registry(), k1);
    CHECK(w.f.registry().bucket_first[0x10] == s2);
    CHECK(w.spot(k2).bucket_link == g::kRegistry + 8 + 0x10 * 4);
    CHECK(w.f.registry().bucket_last_link[0x10] == s2 + 0x104);
    g::remove_spot(&w.f.registry(), k2);
    CHECK(w.f.heap_empty());
}

TEST_CASE("graffiti: removing a missing key does nothing, and a spot with no back links is only freed") {
    World w(false);
    const uint32_t k1 = w.make(0xFFFFFFFF, 1);
    g::remove_spot(&w.f.registry(), 0x20);    // an empty bucket
    g::remove_spot(&w.f.registry(), 0x110);   // spot 1's bucket, another key
    CHECK(g::find_spot(&w.f.registry(), k1) != nullptr);
    g::Spot& spot = w.spot(k1);
    spot.bucket_link = 0;
    spot.spots_link = 0;
    spot.second_link = 0;
    g::remove_spot(&w.f.registry(), k1);
    CHECK(w.f.heap_empty());
    // The lists still name the freed spot: nothing unlinked it.
    CHECK(w.f.registry().bucket_first[0x10] != 0u);
    CHECK(w.f.registry().spots.first != 0u);
}
