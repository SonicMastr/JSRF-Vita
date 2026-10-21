// The device slot helpers (game/src/stage/device_slots.cpp) and the id table's reference functions
// (id_table.cpp: release_id, acquire_ids, release_ids): the calls they make on the render device wrapper (recorded by the
// fixture), the counts and links they keep, and the heap blocks they allocate and free.
#include <doctest/doctest.h>

#include <cstdint>
#include <vector>

#include "crt/malloc.h"
#include "stage/device_slots.h"
#include "stage/id_table.h"
#include "stage_fixture.h"

namespace st = game::stage;
using test_support::RecordedCall;
using test_support::StageFixture;
using test_support::StageHeapFixture;

namespace {
constexpr uint32_t kW = StageFixture::kWrapperTarget, kD = StageFixture::kWrapper;
}  // namespace

TEST_CASE("stage slots: acquire_slot asks the device for the first free slot and counts the one it returns") {
    StageFixture f;
    for (uint32_t i = 0; i < 3; ++i) f.at<uint32_t>(st::kSlotCounts + i * 4) = 1;
    f.on_call = [](const RecordedCall&) { return 7u; };
    CHECK(st::acquire_slot(0xAA) == 7);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == kW + 0x40);
    CHECK(f.calls[0].convention == game::guest::Convention::Stdcall);
    CHECK(f.calls[0].args == std::vector<uint32_t>{kD, 3, 0xAA, 0});
    CHECK(f.at<uint32_t>(st::kSlotCounts + 7 * 4) == 1);
    CHECK(f.at<uint32_t>(st::kSlotCounts + 3 * 4) == 0);   // the free slot it asked about is not the one counted
    f.on_call = [](const RecordedCall&) { return 0xFFFFFFF0u; };   // a failure
    CHECK(st::acquire_slot(1) == 0xFFFFFFFFu);
    CHECK(f.at<uint32_t>(st::kSlotCounts + 3 * 4) == 0);
}

TEST_CASE("stage slots: with every slot used there is nothing to ask") {
    StageFixture f;
    for (uint32_t i = 0; i < st::kSlotCount; ++i) f.at<uint32_t>(st::kSlotCounts + i * 4) = 1;
    CHECK(st::acquire_slot(1) == 0xFFFFFFFFu);
    CHECK(f.calls.empty());
}

TEST_CASE("stage slots: release_slot drops one reference and gives the slot back to the device at the last") {
    StageFixture f;
    f.at<uint32_t>(st::kSlotCounts + 5 * 4) = 2;
    st::release_slot(5);
    CHECK(f.at<uint32_t>(st::kSlotCounts + 5 * 4) == 1);
    CHECK(f.calls.empty());
    st::release_slot(5);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == kW + 0x44);
    CHECK(f.calls[0].args == std::vector<uint32_t>{kD, 5});
    CHECK(f.at<uint32_t>(st::kSlotCounts + 5 * 4) == 0);
    f.calls.clear();
    st::release_slot(5);          // already 0
    st::release_slot(0x1000);     // out of range
    CHECK(f.calls.empty());
    CHECK(f.at<uint32_t>(st::kSlotCounts + 5 * 4) == 0);
}

TEST_CASE("stage slots: the aligned allocator rounds up to 16 bytes and remembers the real block before it") {
    StageHeapFixture f;
    const xmem::GuestAddr p = st::aligned_malloc(100);
    REQUIRE(p != 0);
    CHECK((p & 0xF) == 0);
    const xmem::GuestAddr real = f.at<uint32_t>(p - 4);
    CHECK(real != 0);
    CHECK(p >= real + 4);
    CHECK(p <= real + 0x13);
    st::aligned_free(p);
    CHECK(game::crt::malloc(100 + 0x14) == real);
}

TEST_CASE("stage slots: relocating a block adds the base to its offsets, and clears the entries marked none") {
    StageFixture f;
    constexpr xmem::GuestAddr kHeader = StageFixture::kObjects;
    constexpr xmem::GuestAddr kBase = StageFixture::kObjects + 0x1000;
    f.at<uint32_t>(kHeader + 4) = 2;
    // Record 0: all fields set; record 1: only +4 set.
    f.at<uint32_t>(kBase + 0x00) = 0x400;                       // names a structure at base + 0x400
    f.at<uint32_t>(kBase + 0x04) = 0x10;
    f.at<uint32_t>(kBase + 0x60) = 0x20;
    f.at<uint32_t>(kBase + 0x64) = 0x30;
    f.at<uint32_t>(kBase + 0x70) = 0x500;                       // an array of 3 entries at base + 0x500
    f.at<uint32_t>(kBase + 0x74) = 3;
    f.at<uint32_t>(kBase + 0x400) = 0x40;                       // the structure's +0 and +0x10
    f.at<uint32_t>(kBase + 0x410) = 0x50;
    f.at<uint32_t>(kBase + 0x500 + 0 * 0x20 + 0x1C) = 0x60;
    f.at<uint32_t>(kBase + 0x500 + 1 * 0x20 + 0x1C) = 0xFFFFFFFFu;
    f.at<uint32_t>(kBase + 0x500 + 2 * 0x20 + 0x1C) = 0xCDCDCDCDu;
    f.at<uint32_t>(kBase + 0x80 + 4) = 0x70;
    st::relocate_block(kHeader, kBase);
    CHECK(f.at<uint32_t>(kBase + 0x00) == 0x400 + kBase);
    CHECK(f.at<uint32_t>(kBase + 0x04) == 0x10 + kBase);
    CHECK(f.at<uint32_t>(kBase + 0x60) == 0x20 + kBase);
    CHECK(f.at<uint32_t>(kBase + 0x64) == 0x30 + kBase);
    CHECK(f.at<uint32_t>(kBase + 0x70) == 0x500 + kBase);
    CHECK(f.at<uint32_t>(kBase + 0x400) == 0x40 + kBase);
    CHECK(f.at<uint32_t>(kBase + 0x410) == 0x50 + kBase);
    CHECK(f.at<uint32_t>(kBase + 0x500 + 0x1C) == 0x60 + kBase);
    CHECK(f.at<uint32_t>(kBase + 0x500 + 0x20 + 0x1C) == 0);
    CHECK(f.at<uint32_t>(kBase + 0x500 + 0x40 + 0x1C) == 0);
    CHECK(f.at<uint32_t>(kBase + 0x80 + 4) == 0x70 + kBase);
    CHECK(f.at<uint32_t>(kBase + 0x80) == 0);                    // record 1's other fields stay 0
}

TEST_CASE("stage slots: the 0x001CC620 class's destructor stores the vtable and frees on bit 0") {
    StageHeapFixture f;
    const xmem::GuestAddr p = game::crt::malloc(0x20);
    CHECK(st::destroy_1cc620(p, 2) == p);
    CHECK(f.at<uint32_t>(p) == st::kClass1CC620Vtable);
    CHECK(game::crt::malloc(0x20) != p);
    st::destroy_1cc620(p, 1);
    CHECK(game::crt::malloc(0x20) == p);
}

namespace {

constexpr xmem::GuestAddr kTable = StageFixture::kObjects + 0x4000;
constexpr xmem::GuestAddr kNodes = StageFixture::kObjects + 0x8000;

struct IdFixture : StageHeapFixture {
    st::IdTable* table() { return xmem::host<st::IdTable>(kTable); }
    st::IdNode* node(uint32_t n) { return xmem::host<st::IdNode>(kNodes + n * 0x18); }
    IdFixture() {
        for (uint32_t b = 0; b < 256; ++b) table()->bucket_last_link[b] = xmem::guest(&table()->bucket_first[b]);
    }
    // Puts node n (key, count, slot) at the end of its bucket's chain.
    void put(uint32_t n, uint32_t key, uint32_t count, uint32_t slot) {
        node(n)->key = key;
        node(n)->count = count;
        node(n)->value = slot;
        node(n)->bucket_next = 0;
        const uint32_t bucket = key & 0xFF;
        *xmem::host<xmem::GuestAddr>(table()->bucket_last_link[bucket]) = kNodes + n * 0x18;
        node(n)->bucket_previous = table()->bucket_last_link[bucket];
        table()->bucket_last_link[bucket] = kNodes + n * 0x18 + 0x10;
        table()->slot_used[slot] = 1;
    }
};

}  // namespace

TEST_CASE("stage id release: a node with references left only loses one, and the free count still goes up") {
    IdFixture f;
    f.table()->free_count = 10;
    f.put(0, 0x105, 3, 8);
    st::release_id(f.table(), 0x105);
    CHECK(f.node(0)->count == 2);
    CHECK(f.table()->free_count == 11);
    CHECK(f.table()->bucket_first[5] == kNodes);
    CHECK(f.calls.empty());
    st::release_id(f.table(), 0x999);   // no such key: nothing at all
    CHECK(f.table()->free_count == 11);
}

TEST_CASE("stage id release: the last reference unlinks the node, frees its slot with the device and queues it as free") {
    IdFixture f;
    f.table()->free_count = 10;
    f.put(0, 0x105, 1, 8);
    f.put(1, 0x205, 1, 9);   // the same bucket, after the first
    f.put(2, 0x007, 1, 4);
    st::release_id(f.table(), 0x105);
    CHECK(f.table()->bucket_first[5] == kNodes + 0x18);
    CHECK(f.node(1)->bucket_previous == xmem::guest(&f.table()->bucket_first[5]));
    CHECK(f.table()->slot_used[8] == 0);
    CHECK(f.table()->slot_used[9] == 1);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == kW + 0x3C);
    CHECK(f.calls[0].args == std::vector<uint32_t>{kD, 8});
    CHECK(f.table()->free_count == 11);
    CHECK(f.table()->free_first == kNodes);      // the free list was empty: the node is its only member
    CHECK(f.table()->free_last == kNodes);
    CHECK(f.node(0)->free_next == 0);
    // The second release: the free list now has a node, so the new one goes after it.
    st::release_id(f.table(), 0x007);
    CHECK(f.node(0)->free_next == kNodes + 2 * 0x18);
    CHECK(f.table()->free_last == kNodes + 2 * 0x18);
    // The last node of a bucket moves the bucket's last link back.
    st::release_id(f.table(), 0x205);
    CHECK(f.table()->bucket_first[5] == 0);
    CHECK(f.table()->bucket_last_link[5] == xmem::guest(&f.table()->bucket_first[5]));
}

TEST_CASE("stage id release: acquire_ids calls 0x0006E1C0 with each record's bytes; release_ids releases them and frees the block") {
    IdFixture f;
    constexpr xmem::GuestAddr kRecords = StageFixture::kObjects + 0x2000;
    // Records: length 8 + 8 bytes, length 4 + 4 bytes, length 0.
    f.at<uint32_t>(kRecords) = 8;
    f.at<uint32_t>(kRecords + 4) = 0x11;
    f.at<uint32_t>(kRecords + 12) = 4;
    f.at<uint32_t>(kRecords + 16) = 0x22;
    f.at<uint32_t>(kRecords + 20) = 0;
    uint32_t next = 0x105;
    f.on_call = [&](const RecordedCall&) { return next++; };
    const xmem::GuestAddr block = st::acquire_ids(f.table(), kRecords);
    REQUIRE(f.calls.size() == 2);
    CHECK(f.calls[0].target == st::kAcquireId);
    CHECK(f.calls[0].convention == game::guest::Convention::Thiscall);
    CHECK(f.calls[0].ecx == kTable);
    CHECK(f.calls[0].args == std::vector<uint32_t>{kRecords + 4});
    CHECK(f.calls[1].args == std::vector<uint32_t>{kRecords + 16});
    CHECK(f.at<uint32_t>(block) == 2);
    CHECK(f.at<uint32_t>(block + 4) == 0x105);
    CHECK(f.at<uint32_t>(block + 8) == 0x106);
    // Releasing: both ids exist with one reference.
    f.put(0, 0x105, 1, 8);
    f.put(1, 0x106, 1, 9);
    f.calls.clear();
    st::release_ids(f.table(), block);
    CHECK(f.calls.size() == 2);   // two device releases
    CHECK(f.table()->bucket_first[5] == 0);
    CHECK(f.table()->bucket_first[6] == 0);
    CHECK(game::crt::malloc(12) == block);   // the block was freed
    // An empty list: a block of one dword.
    f.at<uint32_t>(kRecords) = 0;
    const xmem::GuestAddr empty = st::acquire_ids(f.table(), kRecords);
    CHECK(f.at<uint32_t>(empty) == 0);
}
