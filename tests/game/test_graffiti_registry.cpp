// The graffiti-spot registry at 0x002314B0 (game/src/graffiti/registry.cpp): building and destroying it, the query
// list, and finding a spot by key.
#include <doctest/doctest.h>

#include <cstdint>

#include "crt/malloc.h"
#include "graffiti/graffiti.h"
#include "graffiti_fixture.h"
#include "heap_fixture.h"
#include "xapi/heap.h"

namespace g = game::graffiti;
using test_support::GraffitiFixture;

namespace {

constexpr xmem::GuestAddr kRegistry = g::kRegistry;

}  // namespace

TEST_CASE("graffiti: the constructor sets the vtable, the serial, every bucket and the two spot lists") {
    GraffitiFixture f;
    for (uint32_t offset = 0; offset < 0x820; offset += 4) f.at<uint32_t>(kRegistry + offset) = 0xCDCDCDCD;
    g::construct_registry(&f.registry());
    CHECK(f.dword(kRegistry) == 0x001CA508u);
    CHECK(f.dword(kRegistry + 4) == 1u);
    for (uint32_t i : {0u, 1u, 0x80u, 0xFFu}) {
        CHECK(f.dword(kRegistry + 8 + i * 4) == 0u);                      // the bucket is empty
        CHECK(f.dword(kRegistry + 0x408 + i * 4) == kRegistry + 8 + i * 4);   // its last link is its head
    }
    CHECK(f.dword(kRegistry + 0x808) == 0u);
    CHECK(f.dword(kRegistry + 0x80C) == kRegistry + 0x808);
    CHECK(f.dword(kRegistry + 0x810) == 0u);
    CHECK(f.dword(kRegistry + 0x814) == kRegistry + 0x810);
    CHECK(f.dword(kRegistry + 0x818) == 0xCDCDCDCDu);   // the query list is 0x0003E9A0's
    CHECK(f.dword(kRegistry + 0x81C) == 0xCDCDCDCDu);
}

TEST_CASE("graffiti: the scalar deleting destructor resets the vtable and frees only with flag bit 0") {
    test_support::HeapFixture f;
    for (uint32_t i = 0; i < 0x30; i += 4) f.at<uint32_t>(0x00230000 + i) = 0;
    f.at<uint32_t>(0x00230000) = 0x30;
    REQUIRE(game::xapi::create_heap(game::xapi::kHeapGrowable, 0, 0x100000, 0x1000, 0, 0x00230000) == 0x00600000u);
    f.at<uint32_t>(game::xapi::kProcessHeap) = 0x00600000;

    const xmem::GuestAddr object = game::crt::malloc(0x820);
    REQUIRE(object != 0u);
    g::Registry* registry = xmem::host<g::Registry>(object);
    registry->vtable = 0x12345678;
    registry->next_serial = 7;
    CHECK(g::destroy_registry(registry, 2) == registry);   // bit 0 clear: not freed
    CHECK(registry->vtable == 0x001CA508u);
    CHECK(registry->next_serial == 7u);
    CHECK(game::crt::msize(object) == 0x820u);              // still allocated

    registry->vtable = 0x12345678;
    CHECK(g::destroy_registry(registry, 1) == registry);
    // Freed: the block (entry at object - 0x10) is back in the heap's one free block, which starts there again.
    CHECK(game::crt::malloc(0x820) == object);
}

TEST_CASE("graffiti: queries are appended through the last link, with their result fields cleared") {
    GraffitiFixture f;
    f.empty_registry();
    const xmem::GuestAddr a = GraffitiFixture::kSpare, b = GraffitiFixture::kSpare + 0x40;
    for (uint32_t offset = 0; offset < 0x1C; offset += 4) {
        f.at<uint32_t>(a + offset) = 0xAAAAAAAA;
        f.at<uint32_t>(b + offset) = 0xBBBBBBBB;
    }
    g::PositionQuery* qa = xmem::host<g::PositionQuery>(a);
    g::PositionQuery* qb = xmem::host<g::PositionQuery>(b);
    CHECK(g::queue_query(&f.registry(), qa) == qa);
    CHECK(f.dword(kRegistry + 0x818) == a);
    CHECK(f.dword(kRegistry + 0x81C) == a + 0x18);
    CHECK(f.dword(a + 0xC) == 0u);
    CHECK(f.dword(a + 0x10) == 0u);
    CHECK(f.dword(a + 0x18) == 0u);
    CHECK(f.dword(a + 0x14) == 0xAAAAAAAAu);   // the id and the position are the caller's
    CHECK(f.dword(a) == 0xAAAAAAAAu);
    CHECK(g::queue_query(&f.registry(), qb) == qb);
    CHECK(f.dword(kRegistry + 0x818) == a);
    CHECK(f.dword(a + 0x18) == b);              // linked after a
    CHECK(f.dword(kRegistry + 0x81C) == b + 0x18);
    CHECK(f.dword(b + 0x18) == 0u);
    CHECK(f.dword(b + 0xC) == 0u);
    CHECK(f.dword(b + 0x10) == 0u);

    g::clear_queries(&f.registry());
    CHECK(f.dword(kRegistry + 0x818) == 0u);
    CHECK(f.dword(kRegistry + 0x81C) == kRegistry + 0x818);
    CHECK(f.dword(a + 0x18) == b);              // the queries themselves are left as they were
}

TEST_CASE("graffiti: a spot is found by its whole key in the bucket of the key's low byte") {
    GraffitiFixture f;
    f.empty_registry();
    f.add_spot(0, 0x110);
    f.add_spot(1, 0x210);   // the same bucket, 0x10
    f.add_spot(2, 0x120);
    CHECK(g::find_spot(&f.registry(), 0x110) == &f.spot(0));
    CHECK(g::find_spot(&f.registry(), 0x210) == &f.spot(1));   // the second in its bucket
    CHECK(g::find_spot(&f.registry(), 0x120) == &f.spot(2));
    CHECK(g::find_spot(&f.registry(), 0x310) == nullptr);      // a non-empty bucket without it
    CHECK(g::find_spot(&f.registry(), 0x10) == nullptr);
    CHECK(g::find_spot(&f.registry(), 0x130) == nullptr);      // an empty bucket
}

TEST_CASE("graffiti: the first spot is the head of the spot list") {
    GraffitiFixture f;
    f.empty_registry();
    CHECK(g::first_spot(&f.registry()) == nullptr);
    f.add_spot(3, 0x40);
    f.add_spot(1, 0x50);
    CHECK(g::first_spot(&f.registry()) == &f.spot(3));
}

TEST_CASE("graffiti: a spot's active flag is set and read by key; a missing key reads 0 and writes nothing") {
    GraffitiFixture f;
    f.empty_registry();
    f.add_spot(0, 0x110).active = 1;
    f.add_spot(1, 0x210).active = 0x55;
    CHECK(g::spot_active(&f.registry(), 0x210) == 0x55u);
    CHECK(g::set_spot_active(&f.registry(), 0x210, 0xABCD) == &f.spot(1));
    CHECK(f.spot(1).active == 0xABCDu);
    CHECK(f.spot(0).active == 1u);
    CHECK(g::spot_active(&f.registry(), 0x210) == 0xABCDu);
    CHECK(g::spot_active(&f.registry(), 0x310) == 0u);
    CHECK(g::set_spot_active(&f.registry(), 0x310, 9) == nullptr);
    CHECK(f.spot(0).active == 1u);
    CHECK(f.spot(1).active == 0xABCDu);
}

TEST_CASE("graffiti: a spot's position is set by key as three dwords, bits unchanged") {
    GraffitiFixture f;
    f.empty_registry();
    f.add_spot(0, 0x20);
    const xmem::GuestAddr source = GraffitiFixture::kSpare;
    f.at<uint32_t>(source) = 0x7FC00001;       // a NaN with a payload: copied, not computed with
    f.at<uint32_t>(source + 4) = 0x80000000;   // -0
    f.at<uint32_t>(source + 8) = 0x3F800000;   // 1
    const game::Vector3* position = xmem::host<game::Vector3>(source);
    CHECK(g::set_spot_position(&f.registry(), 0x20, position) == &f.spot(0).position);
    CHECK(f.dword(GraffitiFixture::spot_address(0) + 0xD4) == 0x7FC00001u);
    CHECK(f.dword(GraffitiFixture::spot_address(0) + 0xD8) == 0x80000000u);
    CHECK(f.dword(GraffitiFixture::spot_address(0) + 0xDC) == 0x3F800000u);
    CHECK(f.dword(GraffitiFixture::spot_address(0) + 0xE0) == 0u);
    CHECK(g::set_spot_position(&f.registry(), 0x120, position) == nullptr);
}
