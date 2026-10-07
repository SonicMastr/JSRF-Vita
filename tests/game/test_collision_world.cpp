// The collision world's entry list (0x000162A0) and block release (0x00019760), on guest memory at the world's own
// address (0x0022FCE8) and a process heap on the fake kernel.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "collision/collision.h"
#include "crt/malloc.h"
#include "guest_memory.h"
#include "heap_fixture.h"
#include "xapi/heap.h"

using test_support::GuestMemory;

TEST_CASE("collision: add_entry appends the entry to the world's list at +0x2C and empties its own list") {
    namespace c = game::collision;
    GuestMemory f(0x0022F000, 0x00240000);
    constexpr xmem::GuestAddr kHead = c::kWorld + 0x2C;
    constexpr xmem::GuestAddr kFirst = 0x00238000, kSecond = 0x00238100;
    c::World& world = f.at<c::World>(c::kWorld);
    world.first_list_last_link = kHead;   // as 0x000161B0 leaves it: the list is empty
    std::memset(&f.at<uint8_t>(kFirst), 0xAA, 0x30);
    std::memset(&f.at<uint8_t>(kSecond), 0xAA, 0x30);

    c::Entry* first = &f.at<c::Entry>(kFirst);
    CHECK(c::add_entry(&world, first) == first);
    CHECK(f.dword(kHead) == kFirst);
    CHECK(world.first_list_last_link == kFirst + 0x20);
    CHECK(first->next.address() == 0u);
    CHECK(first->own_first == 0u);
    CHECK(first->own_last_link == kFirst + 0x0C);
    CHECK(first->value_0x14 == 0u);
    CHECK(first->value_0x18 == 0u);
    CHECK(first->value_0x1C == 0u);
    CHECK(f.dword(kFirst) == 0xAAAAAAAAu);          // +0x00..+0x0B are not written
    CHECK(f.dword(kFirst + 0x08) == 0xAAAAAAAAu);
    CHECK(f.dword(kFirst + 0x24) == 0xAAAAAAAAu);   // nor anything after +0x20

    c::Entry* second = &f.at<c::Entry>(kSecond);
    CHECK(c::add_entry(&world, second) == second);
    CHECK(f.dword(kHead) == kFirst);                // the head stays
    CHECK(first->next.address() == kSecond);
    CHECK(world.first_list_last_link == kSecond + 0x20);
    CHECK(second->own_last_link == kSecond + 0x0C);
    CHECK(f.dword(c::kWorld + 0x24) == 0u);         // the other lists' last links are not touched
}

TEST_CASE("collision: free_block frees the block through the CRT's free") {
    test_support::HeapFixture f;
    namespace x = game::xapi;
    constexpr xmem::GuestAddr kProcess = 0x00600000, kParameters = 0x00230000;
    for (uint32_t i = 0; i < 0x30; i += 4) f.at<uint32_t>(kParameters + i) = 0;
    f.at<uint32_t>(kParameters) = 0x30;
    REQUIRE(x::create_heap(x::kHeapGrowable, 0, 0x100000, 0x1000, 0, kParameters) == kProcess);
    f.at<uint32_t>(x::kProcessHeap) = kProcess;
    const xmem::GuestAddr block = game::crt::malloc(20);
    REQUIRE(block == kProcess + 0x690);
    REQUIRE(game::crt::malloc(0) != 0u);   // a block after it, so the freed one is not merged with the free space
    game::collision::free_block(block);
    CHECK(x::list_at(x::free_list(kProcess, 3)).flink == kProcess + 0x688);   // its 3-unit entry, freed
    game::collision::free_block(0);   // free ignores a null pointer
}
