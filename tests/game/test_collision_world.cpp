// The collision world's seven list appends (0x00016200-0x00016320) and block release (0x00019760), on guest memory at
// the world's own address (0x0022FCE8) and a process heap on the fake kernel.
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

TEST_CASE("collision: add_entry's twins append to the lists at +0x30 and +0x34 (last links +0x24, +0x28)") {
    namespace c = game::collision;
    GuestMemory f(0x0022F000, 0x00240000);
    constexpr xmem::GuestAddr kHead5 = c::kWorld + 0x30, kHead6 = c::kWorld + 0x34;
    constexpr xmem::GuestAddr kA = 0x00238000, kB = 0x00238100, kC = 0x00238200;
    c::World& world = f.at<c::World>(c::kWorld);
    world.first_list_last_link = c::kWorld + 0x2C;
    world.second_list_last_link = kHead5;
    world.third_list_last_link = kHead6;
    for (xmem::GuestAddr a : {kA, kB, kC}) std::memset(&f.at<uint8_t>(a), 0xAA, 0x30);

    c::Entry* a = &f.at<c::Entry>(kA);
    CHECK(c::add_entry_to_list_5(&world, a) == a);
    CHECK(f.dword(kHead5) == kA);
    CHECK(world.second_list_last_link == kA + 0x20);
    CHECK(a->own_last_link == kA + 0x0C);
    CHECK(a->value_0x1C == 0u);
    CHECK(f.dword(kA + 0x08) == 0xAAAAAAAAu);

    c::Entry* b = &f.at<c::Entry>(kB);
    c::Entry* cc = &f.at<c::Entry>(kC);
    CHECK(c::add_entry_to_list_6(&world, b) == b);
    CHECK(c::add_entry_to_list_6(&world, cc) == cc);
    CHECK(f.dword(kHead6) == kB);
    CHECK(b->next.address() == kC);
    CHECK(cc->next.address() == 0u);
    CHECK(world.third_list_last_link == kC + 0x20);
    CHECK(world.second_list_last_link == kA + 0x20);   // each list keeps its own last link
    CHECK(world.first_list_last_link == c::kWorld + 0x2C);
}

TEST_CASE("collision: the node appends link at +4 and return the next link's address; the record append clears its "
          "block") {
    namespace c = game::collision;
    GuestMemory f(0x0022F000, 0x00240000);
    constexpr xmem::GuestAddr kN0 = 0x00238000, kN1 = 0x00238010, kN2 = 0x00238020, kN3 = 0x00238030;
    constexpr xmem::GuestAddr kR = 0x00238100;
    c::World& world = f.at<c::World>(c::kWorld);
    for (uint32_t i = 0; i < 4; ++i) world.node_list_last_links[i] = c::kWorld + 0x10 + 4 * i;   // empty lists
    std::memset(&f.at<uint8_t>(kN0), 0xAA, 0x200);

    CHECK(c::add_node_to_list_0(&world, &f.at<c::Node>(kN0)) == kN0 + 4);
    CHECK(c::add_node_to_list_1(&world, &f.at<c::Node>(kN1)) == kN1 + 4);
    CHECK(c::add_node_to_list_2(&world, &f.at<c::Node>(kN2)) == kN2 + 4);
    CHECK(c::add_node_to_list_2(&world, &f.at<c::Node>(kN3)) == kN3 + 4);
    CHECK(f.dword(c::kWorld + 0x10) == kN0);
    CHECK(f.dword(c::kWorld + 0x14) == kN1);
    CHECK(f.dword(c::kWorld + 0x18) == kN2);
    CHECK(f.dword(kN2 + 4) == kN3);                       // the second node of list 2 follows the first
    CHECK(f.dword(kN3 + 4) == 0u);
    CHECK(world.node_list_last_links[0] == kN0 + 4);
    CHECK(world.node_list_last_links[2] == kN3 + 4);
    CHECK(f.dword(kN0) == 0xAAAAAAAAu);                   // +0 is not written

    CHECK(c::add_record_to_list_3(&world, &f.at<c::Record>(kR), 0x12345678u) == kR + 0x40);
    CHECK(f.dword(c::kWorld + 0x1C) == kR);
    CHECK(f.dword(kR + 4) == 0x12345678u);
    for (uint32_t off = 0x20; off <= 0x40; off += 4) CHECK(f.dword(kR + off) == 0u);
    CHECK(f.dword(kR) == 0xAAAAAAAAu);                    // +0, +0x08..+0x1F and +0x44 are not written
    CHECK(f.dword(kR + 0x08) == 0xAAAAAAAAu);
    CHECK(f.dword(kR + 0x1C) == 0xAAAAAAAAu);
    CHECK(f.dword(kR + 0x44) == 0xAAAAAAAAu);
    CHECK(world.node_list_last_links[3] == kR + 0x40);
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
