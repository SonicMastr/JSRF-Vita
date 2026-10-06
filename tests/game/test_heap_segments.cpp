// XAPILIB's heap, its second group (spec M11 §4 items 3-4): uncommitted ranges, coalescing, page commits, segments,
// decommits and growing a block in place, against hand-worked layouts on the fake kernel.
#include <doctest/doctest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "heap_fixture.h"

namespace x = game::xapi;
using test_support::FakeKernel;
using test_support::HeapFixture;

namespace {

constexpr xmem::GuestAddr kSegment = 0x00700000;   // a second segment, in fake-kernel memory

// A block's header fields.
void block(HeapFixture& f, xmem::GuestAddr address, uint16_t size, uint16_t previous, uint8_t flags,
           uint8_t unused = 0x10, uint8_t segment_index = 0) {
    x::HeapEntry& e = f.entry(address);
    e.size = size;
    e.previous_size = previous;
    e.flags = flags;
    e.unused_bytes = unused;
    e.segment_index = segment_index;
}

// A free block, linked into its list and counted.
void free_block(HeapFixture& f, xmem::GuestAddr address, uint16_t size, uint16_t previous, uint8_t flags = 0) {
    block(f, address, size, previous, flags, 0);
    x::link_free_block(HeapFixture::kHeap, address);
    f.heap().total_free_size += size;
}

// Reserves [base, base + size) in the fake kernel, committing the first `committed` bytes.
void reserve(xmem::GuestAddr base, uint32_t size, uint32_t committed) {
    xmem::GuestAddr b = base;
    uint32_t s = size;
    REQUIRE(game::kernel::allocate_virtual_memory(&b, 0, &s, x::kMemReserve, 4) == 0);
    if (committed == 0) return;
    uint32_t c = committed;
    REQUIRE(game::kernel::allocate_virtual_memory(&b, 0, &c, x::kMemCommit, 4) == 0);
}

// A second segment at kSegment: 64 KB, its first page committed, as initialize_heap_segment builds it. Its one free
// block, at kSegment + 0x50, is 0xFB units long and LAST_ENTRY.
void second_segment(HeapFixture& f) {
    reserve(kSegment, 0x10000, 0x1000);
    REQUIRE(x::initialize_heap_segment(HeapFixture::kHeap, kSegment, 1, 0, kSegment, kSegment + 0x1000,
                                       kSegment + 0x10000) == 1);
    f.kernel.calls.clear();
}

}  // namespace

TEST_CASE("heap: insert_uncommitted_pages merges with the range before and after, or links a record in order") {
    HeapFixture f;
    x::HeapSegment& s = f.segment();
    x::insert_uncommitted_pages(HeapFixture::kSegment, 0x00500000, 0x2000);
    REQUIRE(s.uncommitted_ranges != 0u);
    const xmem::GuestAddr first = s.uncommitted_ranges;   // a record from the fake's record segment
    CHECK(x::range_at(first).address == 0x00500000u);
    CHECK(x::range_at(first).size == 0x2000u);
    CHECK(s.number_of_uncommitted_ranges == 1u);
    CHECK(s.largest_uncommitted_range == 0x2000u);

    // Pages right after it: the range is unlinked, its record returned, and a record (the same one, the head of the
    // unused list) covers both.
    x::insert_uncommitted_pages(HeapFixture::kSegment, 0x00502000, 0x1000);
    CHECK(s.uncommitted_ranges == first);
    CHECK(x::range_at(first).address == 0x00500000u);
    CHECK(x::range_at(first).size == 0x3000u);
    CHECK(s.number_of_uncommitted_ranges == 1u);
    CHECK(s.largest_uncommitted_range == 0x3000u);

    // Pages right before a range: it grows backwards.
    x::insert_uncommitted_pages(HeapFixture::kSegment, 0x004FE000, 0x2000);
    CHECK(x::range_at(first).address == 0x004FE000u);
    CHECK(x::range_at(first).size == 0x5000u);
    CHECK(s.largest_uncommitted_range == 0x5000u);

    // Pages apart from it, before and after: records of their own, in address order.
    x::insert_uncommitted_pages(HeapFixture::kSegment, 0x00510000, 0x1000);
    x::insert_uncommitted_pages(HeapFixture::kSegment, 0x00480000, 0x1000);
    std::vector<xmem::GuestAddr> starts;
    for (xmem::GuestAddr r = s.uncommitted_ranges; r != 0; r = x::range_at(r).next) starts.push_back(x::range_at(r).address);
    CHECK(starts == std::vector<xmem::GuestAddr>{0x00480000, 0x004FE000, 0x00510000});
    CHECK(s.number_of_uncommitted_ranges == 3u);
    CHECK(s.largest_uncommitted_range == 0x5000u);
}

TEST_CASE("heap: coalesce_free_blocks merges with free neighbours and fixes sizes, lists, bits and counts") {
    HeapFixture f;
    const xmem::GuestAddr before = HeapFixture::kFirstBlock + 0x40, freed = before + 3 * 16, after = freed + 5 * 16,
                          busy = after + 2 * 16;
    block(f, HeapFixture::kFirstBlock, 4, 0x63, x::kEntryBusy);
    free_block(f, before, 3, 4);
    block(f, freed, 5, 3, x::kEntryBusy);   // being freed: busy until now, not on a list
    free_block(f, after, 2, 5);
    block(f, busy, 4, 2, x::kEntryBusy);
    CHECK(f.heap().total_free_size == 5u);

    uint32_t size = 5;
    CHECK(x::coalesce_free_blocks(HeapFixture::kHeap, freed, &size, 0) == before);
    CHECK(size == 10u);
    CHECK(f.entry(before).size == 10);
    CHECK(f.entry(before).flags == 0);
    CHECK(f.entry(busy).previous_size == 10);
    CHECK(f.heap().total_free_size == 0u);   // both neighbours left their lists; the merged block is not on one yet
    CHECK(f.free_blocks(3).empty());
    CHECK(f.free_blocks(2).empty());
    CHECK_FALSE(f.in_use_bit(3));
    CHECK_FALSE(f.in_use_bit(2));
}

TEST_CASE("heap: coalesce_free_blocks unlinks a listed block first, carries LAST_ENTRY, and stops at 0xFF00 units") {
    HeapFixture f;
    const xmem::GuestAddr freed = HeapFixture::kFirstBlock + 0x10, after = freed + 6 * 16;
    block(f, HeapFixture::kFirstBlock, 1, 0, x::kEntryBusy);   // a busy block before
    free_block(f, freed, 6, 1);                                 // already on list 6
    free_block(f, after, 4, 6, x::kEntryLastEntry);
    uint32_t size = 6;
    CHECK(x::coalesce_free_blocks(HeapFixture::kHeap, freed, &size, 1) == freed);
    CHECK(size == 10u);
    CHECK(f.entry(freed).flags == x::kEntryLastEntry);
    CHECK(f.segment().last_entry_in_segment == freed);
    CHECK(f.heap().total_free_size == 0u);
    CHECK(f.free_blocks(6).empty());
}

TEST_CASE("heap: coalesce_free_blocks leaves blocks that would pass 0xFF00 units together") {
    HeapFixture g;
    const xmem::GuestAddr big = HeapFixture::kFirstBlock, next = big + 0xFF00 * 16;
    block(g, big, 0xFF00, 0, x::kEntryBusy);
    free_block(g, next, 1, 0xFF00);
    uint32_t big_size = 0xFF00;
    CHECK(x::coalesce_free_blocks(HeapFixture::kHeap, big, &big_size, 0) == big);
    CHECK(big_size == 0xFF00u);
    CHECK(g.free_blocks(1) == std::vector<xmem::GuestAddr>{next});
}

TEST_CASE("heap: initialize_heap_segment fills the header and frees its committed space as one LAST block") {
    HeapFixture f;
    second_segment(f);
    const x::HeapSegment& s = x::segment_at(kSegment);
    CHECK(s.entry.size == 5);              // 0x50 bytes of header
    CHECK(s.entry.previous_size == 0);     // not at the heap's base
    CHECK(s.entry.flags == x::kEntryBusy);
    CHECK(s.entry.segment_index == 1);
    CHECK(s.signature == 0xFFEEFFEEu);
    CHECK(s.heap == HeapFixture::kHeap);
    CHECK(s.base_address == kSegment);
    CHECK(s.number_of_pages == 16u);
    CHECK(s.first_entry == kSegment + 0x50);
    CHECK(s.last_valid_entry == kSegment + 0x10000);
    CHECK(s.number_of_uncommitted_pages == 15u);
    CHECK(s.number_of_uncommitted_ranges == 1u);
    CHECK(x::range_at(s.uncommitted_ranges).address == kSegment + 0x1000);
    CHECK(x::range_at(s.uncommitted_ranges).size == 0xF000u);
    CHECK(f.heap().segments[1] == kSegment);
    const x::HeapEntry& first = f.entry(kSegment + 0x50);
    CHECK(first.size == 0xFB);
    CHECK(first.previous_size == 5);
    CHECK(first.flags == x::kEntryLastEntry);
    CHECK(s.last_entry_in_segment == kSegment + 0x50);
    CHECK(f.free_blocks(0) == std::vector<xmem::GuestAddr>{kSegment + 0x50});
    CHECK(f.heap().total_free_size == 0xFBu);
}

TEST_CASE("heap: find_and_commit_pages commits after the last block and moves LAST_ENTRY to the new block") {
    HeapFixture f;
    second_segment(f);
    x::HeapSegment& s = x::segment_at(kSegment);
    const xmem::GuestAddr last = kSegment + 0x50;
    uint32_t size = 0x2000;
    const xmem::GuestAddr made = x::find_and_commit_pages(HeapFixture::kHeap, kSegment, &size, 0);
    CHECK(made == kSegment + 0x1000);
    CHECK(f.kernel.calls == std::vector<std::string>{"allocate 0x00701000 0x00002000 0x00001000 0x00000004"});
    CHECK(f.entry(last).flags == 0);   // no longer the last
    const x::HeapEntry& m = f.entry(made);
    CHECK(m.size == 0x200);
    CHECK(m.previous_size == 0xFB);
    CHECK(m.flags == x::kEntryLastEntry);
    CHECK(m.segment_index == 1);
    CHECK(s.last_entry_in_segment == made);
    CHECK(s.number_of_uncommitted_pages == 13u);
    CHECK(x::range_at(s.uncommitted_ranges).address == kSegment + 0x3000);
    CHECK(x::range_at(s.uncommitted_ranges).size == 0xD000u);
    CHECK(s.largest_uncommitted_range == 0xD000u);   // it was the largest: recomputed

    // The rest of the range: it reaches the segment's end, so its record goes and the block stays LAST_ENTRY.
    uint32_t rest = 0xD000;
    const xmem::GuestAddr tail = x::find_and_commit_pages(HeapFixture::kHeap, kSegment, &rest, 0);
    CHECK(tail == kSegment + 0x3000);
    CHECK(f.entry(tail).flags == x::kEntryLastEntry);
    CHECK(f.entry(tail).previous_size == 0x200);
    CHECK(f.entry(made).flags == 0);
    CHECK(s.uncommitted_ranges == 0u);
    CHECK(s.number_of_uncommitted_ranges == 0u);
    CHECK(s.largest_uncommitted_range == 0u);

    uint32_t none = 0x1000;
    CHECK(x::find_and_commit_pages(HeapFixture::kHeap, kSegment, &none, 0) == 0u);   // no range left
}

TEST_CASE("heap: decommit_free_block decommits the whole pages and frees the parts on either side") {
    HeapFixture f;
    second_segment(f);
    x::HeapSegment& s = x::segment_at(kSegment);
    uint32_t more = 0x4000;
    REQUIRE(x::find_and_commit_pages(HeapFixture::kHeap, kSegment, &more, 0) == kSegment + 0x1000);
    // A run from 0x40 before the page at +0x2000 to 0x30 into the page at +0x4000 (0x207 units): 4 units, two pages,
    // 3 units.
    const xmem::GuestAddr run = kSegment + 0x2000 - 0x40, after = kSegment + 0x4000 + 0x30;
    block(f, run, 0x207, 0x10, 0, 0, 1);
    block(f, after, 0x2D, 0x207, x::kEntryBusy, 0x10, 1);
    f.kernel.calls.clear();
    const uint32_t free_before = f.heap().total_free_size;
    x::decommit_free_block(HeapFixture::kHeap, run, 0x207);
    CHECK(f.kernel.calls.back() == "free 0x00702000 0x00002000 0x00004000");
    CHECK_FALSE(f.kernel.committed(kSegment + 0x2000));
    CHECK(f.kernel.committed(kSegment + 0x4000));
    CHECK(f.entry(run).size == 4);
    CHECK(f.entry(run).flags == x::kEntryLastEntry);
    CHECK(s.last_entry_in_segment == run);
    CHECK(f.free_blocks(4) == std::vector<xmem::GuestAddr>{run});
    const xmem::GuestAddr trail = kSegment + 0x4000;
    CHECK(f.entry(trail).size == 3);
    CHECK(f.entry(trail).previous_size == 0);
    CHECK(f.entry(trail).flags == 0);
    CHECK(f.entry(trail).segment_index == 1);
    CHECK(f.entry(after).previous_size == 3);
    CHECK(f.free_blocks(3) == std::vector<xmem::GuestAddr>{trail});
    CHECK(f.heap().total_free_size == free_before + 7);
    std::vector<xmem::GuestAddr> starts;
    for (xmem::GuestAddr r = s.uncommitted_ranges; r != 0; r = x::range_at(r).next) starts.push_back(x::range_at(r).address);
    CHECK(starts == std::vector<xmem::GuestAddr>{kSegment + 0x2000, kSegment + 0x5000});   // and the rest of the segment
}

TEST_CASE("heap: decommit_free_block moves a one-unit edge by a page, and frees a run with no whole page as it is") {
    HeapFixture f;
    second_segment(f);
    uint32_t more = 0x4000;
    REQUIRE(x::find_and_commit_pages(HeapFixture::kHeap, kSegment, &more, 0) == kSegment + 0x1000);
    // One unit before the page at +0x2000: the base moves to +0x3000 and the leading part is 0x101 units.
    const xmem::GuestAddr run = kSegment + 0x2000 - 0x10;
    block(f, run, 0x201, 0x10, 0, 0, 1);
    f.kernel.calls.clear();
    x::decommit_free_block(HeapFixture::kHeap, run, 0x201);
    CHECK(f.kernel.calls.back() == "free 0x00703000 0x00001000 0x00004000");
    CHECK(f.entry(run).size == 0x101);
    CHECK(f.free_blocks(0) == std::vector<xmem::GuestAddr>{kSegment + 0x50, run});
    CHECK(f.entry(kSegment + 0x4000).previous_size == 0);   // nothing trails: the block after learns of no neighbour
}

TEST_CASE("heap: decommit_free_block frees a run with no whole page as it is") {
    HeapFixture g;
    second_segment(g);
    const xmem::GuestAddr small = kSegment + 0x400;
    block(g, small, 0x20, 0x10, 0, 0, 1);
    g.kernel.calls.clear();
    x::decommit_free_block(HeapFixture::kHeap, small, 0x20);
    CHECK(g.kernel.calls.empty());
    CHECK(g.free_blocks(0x20) == std::vector<xmem::GuestAddr>{small});
}

TEST_CASE("heap: grow_block_in_place takes the free block after it, absorbing a remainder of up to 2 units") {
    HeapFixture f;
    const xmem::GuestAddr busy = HeapFixture::kFirstBlock, next = busy + 4 * 16, end = next + 6 * 16;
    f.heap().virtual_memory_threshold = 0xFF00;
    block(f, busy, 4, 0x63, x::kEntryBusy, 0x10);   // 0x30 bytes asked for
    f.at<uint32_t>(busy + 0x40 - 4) = 0xAAAAAAAA;   // its last dword
    free_block(f, next, 6, 4);
    block(f, end, 2, 6, x::kEntryBusy);
    f.at<uint32_t>(next + 0x10) = 0xBBBBBBBB;
    // To 8 units for 0x70 bytes: 10 available, 2 left over, absorbed.
    CHECK(x::grow_block_in_place(HeapFixture::kHeap, 0x8 | 0x200, busy, 0x70, 8) == 1);
    CHECK(f.entry(busy).size == 10);
    CHECK(f.entry(busy).unused_bytes == 0x30);   // 0xA0 - 0x70
    CHECK(f.entry(busy).flags == (x::kEntryBusy | 0x20));   // flags bit 9 is user flag 0x20
    CHECK(f.entry(end).previous_size == 10);
    CHECK(f.free_blocks(6).empty());
    CHECK(f.heap().total_free_size == 0u);
    // HEAP_ZERO_MEMORY zeroes from the old size (0x30) to the new (0x70).
    CHECK(f.at<uint32_t>(busy + 0x10 + 0x2C) == 0xAAAAAAAAu);
    CHECK(f.at<uint32_t>(next + 0x10) == 0u);
}

TEST_CASE("heap: grow_block_in_place leaves the rest free, and fails when it cannot grow") {
    HeapFixture f;
    const xmem::GuestAddr busy = HeapFixture::kFirstBlock, next = busy + 4 * 16, end = next + 10 * 16;
    f.heap().virtual_memory_threshold = 0xFF00;
    block(f, busy, 4, 0x63, x::kEntryBusy);
    free_block(f, next, 10, 4);
    block(f, end, 2, 10, x::kEntryBusy);
    CHECK(x::grow_block_in_place(HeapFixture::kHeap, 0, busy, 0x50, 6) == 1);
    const xmem::GuestAddr rest = busy + 6 * 16;
    CHECK(f.entry(busy).size == 6);
    CHECK(f.entry(rest).size == 8);
    CHECK(f.entry(rest).previous_size == 6);
    CHECK(f.entry(rest).flags == 0);
    CHECK(f.entry(end).previous_size == 8);
    CHECK(f.free_blocks(8) == std::vector<xmem::GuestAddr>{rest});
    CHECK(f.heap().total_free_size == 8u);

    CHECK(x::grow_block_in_place(HeapFixture::kHeap, 0, busy, 0x300, 0x30) == 0);   // too small together
    // A busy block after it.
    const xmem::GuestAddr a = HeapFixture::kFirstBlock + 0x1000, b = a + 2 * 16;
    block(f, a, 2, 0, x::kEntryBusy);
    block(f, b, 2, 2, x::kEntryBusy);
    CHECK(x::grow_block_in_place(HeapFixture::kHeap, 0, a, 0x20, 3) == 0);
    f.heap().virtual_memory_threshold = 4;
    CHECK(x::grow_block_in_place(HeapFixture::kHeap, 0, busy, 0x50, 7) == 0);   // past the threshold
    CHECK(f.entry(busy).size == 6);
}

TEST_CASE("heap: grow_block_in_place grows the last block into newly committed pages") {
    HeapFixture f;
    f.heap().virtual_memory_threshold = 0xFF00;
    second_segment(f);
    const xmem::GuestAddr busy = kSegment + 0x50;
    x::unlink_free_block(HeapFixture::kHeap, busy);
    f.heap().total_free_size -= 0xFB;
    f.entry(busy).flags = x::kEntryBusy | x::kEntryLastEntry;
    f.entry(busy).unused_bytes = 0x10;
    // 0x80 more units: one page is committed (0x100 units), and 0x80 are left over as the new last block.
    CHECK(x::grow_block_in_place(HeapFixture::kHeap, 0, busy, 0x17B0 - 0x20, 0x17B) == 1);
    CHECK(f.kernel.calls == std::vector<std::string>{"allocate 0x00701000 0x00001000 0x00001000 0x00000004"});
    CHECK(f.entry(busy).size == 0x17B);
    CHECK(f.entry(busy).flags == x::kEntryBusy);   // LAST_ENTRY moved on
    CHECK(f.entry(busy).unused_bytes == 0x20);
    const xmem::GuestAddr rest = busy + 0x17B * 16;
    CHECK(f.entry(rest).size == 0x80);
    CHECK(f.entry(rest).previous_size == 0x17B);
    CHECK(f.entry(rest).flags == x::kEntryLastEntry);
    CHECK(x::segment_at(kSegment).last_entry_in_segment == rest);
    CHECK(f.free_blocks(0) == std::vector<xmem::GuestAddr>{rest});
    CHECK(f.heap().total_free_size == 0x80u);
}

TEST_CASE("heap: grow_block_in_place fails, changing nothing, when the pages after the last block cannot be committed") {
    HeapFixture f;
    f.heap().virtual_memory_threshold = 0xFF00;
    second_segment(f);
    const xmem::GuestAddr busy = kSegment + 0x50;
    x::unlink_free_block(HeapFixture::kHeap, busy);
    f.heap().total_free_size -= 0xFB;
    f.entry(busy).flags = x::kEntryBusy | x::kEntryLastEntry;
    f.kernel.fail_next_allocate = FakeKernel::kNoMemory;
    CHECK(x::grow_block_in_place(HeapFixture::kHeap, 0, busy, 0x17B0 - 0x20, 0x17B) == 0);
    CHECK(f.entry(busy).size == 0xFB);
    CHECK(f.entry(busy).flags == (x::kEntryBusy | x::kEntryLastEntry));
    CHECK(x::segment_at(kSegment).number_of_uncommitted_pages == 0xFu);
    CHECK(f.heap().total_free_size == 0u);
}

TEST_CASE("heap: grow_block_in_place absorbing all of a LAST_ENTRY free block makes the block the last") {
    HeapFixture f;
    f.heap().virtual_memory_threshold = 0xFF00;
    const xmem::GuestAddr busy = HeapFixture::kFirstBlock, next = busy + 4 * 16;
    block(f, busy, 4, 0x63, x::kEntryBusy);
    free_block(f, next, 6, 4, x::kEntryLastEntry);
    f.segment().last_entry_in_segment = next;
    // To 8 units: 10 available, the 2 left over are absorbed, and the block takes LAST_ENTRY.
    CHECK(x::grow_block_in_place(HeapFixture::kHeap, 0, busy, 0x80, 8) == 1);
    CHECK(f.entry(busy).size == 10);
    CHECK(f.entry(busy).unused_bytes == 0x20);
    CHECK(f.entry(busy).flags == (x::kEntryBusy | x::kEntryLastEntry));
    CHECK(f.segment().last_entry_in_segment == busy);
    CHECK(f.free_blocks(6).empty());
    CHECK_FALSE(f.in_use_bit(6));
    CHECK(f.heap().total_free_size == 0u);
}

TEST_CASE("heap: grow_block_in_place merges what is left with a free block after it") {
    HeapFixture f;
    f.heap().virtual_memory_threshold = 0xFF00;
    // busy (4) | free (10) | free (5) | busy (2): two free blocks side by side, as only a run past 0xFF00 leaves them.
    const xmem::GuestAddr busy = HeapFixture::kFirstBlock, next = busy + 4 * 16, after = next + 10 * 16,
                          end = after + 5 * 16;
    block(f, busy, 4, 0x63, x::kEntryBusy);
    free_block(f, next, 10, 4);
    free_block(f, after, 5, 10);
    block(f, end, 2, 5, x::kEntryBusy);
    // To 6 units: 8 left over, merged with the 5 after them into 13.
    CHECK(x::grow_block_in_place(HeapFixture::kHeap, 0, busy, 0x50, 6) == 1);
    const xmem::GuestAddr rest = busy + 6 * 16;
    CHECK(f.entry(busy).size == 6);
    CHECK(f.entry(rest).size == 13);
    CHECK(f.entry(rest).previous_size == 6);
    CHECK(f.entry(rest).flags == 0);
    CHECK(f.entry(end).previous_size == 13);
    CHECK(f.free_blocks(10).empty());
    CHECK(f.free_blocks(5).empty());
    CHECK(f.free_blocks(13) == std::vector<xmem::GuestAddr>{rest});
    CHECK(f.heap().total_free_size == 13u);
}

TEST_CASE("heap: grow_block_in_place re-inserts what is left past 0xFF00 units in pieces") {
    HeapFixture f;
    f.heap().virtual_memory_threshold = 0xFF00;
    // busy (4) | free (0xFF00) | free (0x80) | busy (2).
    const xmem::GuestAddr busy = HeapFixture::kFirstBlock, next = busy + 4 * 16, after = next + 0xFF000,
                          end = after + 0x80 * 16;
    block(f, busy, 4, 0x63, x::kEntryBusy);
    free_block(f, next, 0xFF00, 4);
    free_block(f, after, 0x80, 0xFF00);
    block(f, end, 2, 0x80, x::kEntryBusy);
    // To 6 units: 0xFEFE left over and the 0x80 after them make 0xFF7E, inserted as 0xFF00 + 0x7E.
    CHECK(x::grow_block_in_place(HeapFixture::kHeap, 0, busy, 0x50, 6) == 1);
    const xmem::GuestAddr rest = busy + 6 * 16, piece = rest + 0xFF000;
    CHECK(f.entry(busy).size == 6);
    CHECK(f.entry(rest).size == 0xFF00);
    CHECK(f.entry(rest).previous_size == 6);
    CHECK(f.entry(rest).flags == 0);
    CHECK(f.entry(piece).size == 0x7E);
    CHECK(f.entry(piece).previous_size == 0xFF00);
    CHECK(f.entry(piece).flags == 0);
    CHECK(piece + 0x7E * 16 == end);
    CHECK(f.entry(end).previous_size == 0x7E);
    CHECK(f.free_blocks(0) == std::vector<xmem::GuestAddr>{rest});
    CHECK(f.free_blocks(0x7E) == std::vector<xmem::GuestAddr>{piece});
    CHECK(f.heap().total_free_size == 0xFF7Eu);
}

namespace {

// A second segment whose committed part has a hole: blocks at +0x1000 (0x100 units, LAST_ENTRY: the last before the
// hole), the hole +0x2000-+0x3000, then +0x3000 (0x100 units) and +0x4000 (`fourth` units), both busy, and the
// uncommitted range from +0x5000. The segment's last entry is the block before the hole, so a commit at +0x5000 must
// walk from the hole's end to find the block before it.
void segment_with_hole(HeapFixture& f, uint16_t fourth) {
    second_segment(f);
    uint32_t more = 0x4000;
    REQUIRE(x::find_and_commit_pages(HeapFixture::kHeap, kSegment, &more, 0) == kSegment + 0x1000);
    block(f, kSegment + 0x1000, 0x100, 0xFB, x::kEntryBusy | x::kEntryLastEntry, 0x10, 1);
    block(f, kSegment + 0x3000, 0x100, 0, x::kEntryBusy, 0x10, 1);
    block(f, kSegment + 0x4000, fourth, 0x100, x::kEntryBusy, 0x10, 1);
    x::insert_uncommitted_pages(kSegment, kSegment + 0x2000, 0x1000);
    x::segment_at(kSegment).last_entry_in_segment = kSegment + 0x1000;
    f.kernel.calls.clear();
}

}  // namespace

TEST_CASE("heap: find_and_commit_pages walks from the range before to the block before the pages") {
    HeapFixture f;
    segment_with_hole(f, 0x100);
    x::HeapSegment& s = x::segment_at(kSegment);
    uint32_t size = 0x1000;
    const xmem::GuestAddr made = x::find_and_commit_pages(HeapFixture::kHeap, kSegment, &size, kSegment + 0x5000);
    CHECK(made == kSegment + 0x5000);
    CHECK(f.kernel.calls == std::vector<std::string>{"allocate 0x00705000 0x00001000 0x00001000 0x00000004"});
    CHECK(f.entry(made).size == 0x100);
    CHECK(f.entry(made).previous_size == 0x100);   // the block at +0x4000, the walk's last
    CHECK(f.entry(made).flags == x::kEntryLastEntry);
    CHECK(f.entry(made).segment_index == 1);
    CHECK(s.last_entry_in_segment == made);
    const xmem::GuestAddr hole = s.uncommitted_ranges;
    CHECK(x::range_at(hole).address == kSegment + 0x2000);
    CHECK(x::range_at(x::range_at(hole).next).address == kSegment + 0x6000);
    CHECK(x::range_at(x::range_at(hole).next).size == 0xA000u);
    CHECK(s.largest_uncommitted_range == 0xA000u);
}

TEST_CASE("heap: find_and_commit_pages fails when the walk does not end at the pages") {
    HeapFixture f;
    segment_with_hole(f, 0x80);   // the walk ends at +0x4800, where no block starts
    x::HeapSegment& s = x::segment_at(kSegment);
    const uint32_t pages = s.number_of_uncommitted_pages;
    uint32_t size = 0x1000;
    CHECK(x::find_and_commit_pages(HeapFixture::kHeap, kSegment, &size, kSegment + 0x5000) == 0u);
    // The pages stay committed and counted, as in the original.
    CHECK(f.kernel.calls == std::vector<std::string>{"allocate 0x00705000 0x00001000 0x00001000 0x00000004"});
    CHECK(s.number_of_uncommitted_pages == pages - 1);
    CHECK(x::range_at(x::range_at(s.uncommitted_ranges).next).address == kSegment + 0x5000);
}

TEST_CASE("heap: decommit_free_block of a run on a page boundary makes the block before it the last") {
    HeapFixture f;
    second_segment(f);
    x::HeapSegment& s = x::segment_at(kSegment);
    uint32_t more = 0x4000;
    REQUIRE(x::find_and_commit_pages(HeapFixture::kHeap, kSegment, &more, 0) == kSegment + 0x1000);
    const xmem::GuestAddr before = kSegment + 0x1F00, run = kSegment + 0x2000, after = kSegment + 0x4100;
    block(f, before, 0x10, 0xF0, x::kEntryBusy, 0x10, 1);
    block(f, run, 0x210, 0x10, 0, 0, 1);
    block(f, after, 0x10, 0x210, x::kEntryBusy, 0x10, 1);
    f.kernel.calls.clear();
    const uint32_t free_before = f.heap().total_free_size;
    x::decommit_free_block(HeapFixture::kHeap, run, 0x210);
    CHECK(f.kernel.calls.back() == "free 0x00702000 0x00002000 0x00004000");
    CHECK(f.entry(before).flags == (x::kEntryBusy | x::kEntryLastEntry));
    CHECK(s.last_entry_in_segment == before);
    const xmem::GuestAddr trail = kSegment + 0x4000;
    CHECK(f.entry(trail).size == 0x10);
    CHECK(f.entry(trail).previous_size == 0);
    CHECK(f.entry(trail).segment_index == 1);
    CHECK(f.entry(after).previous_size == 0x10);
    CHECK(f.free_blocks(0x10) == std::vector<xmem::GuestAddr>{trail});
    CHECK(f.heap().total_free_size == free_before + 0x10);
    CHECK(x::range_at(s.uncommitted_ranges).address == kSegment + 0x2000);
}

TEST_CASE("heap: decommit_free_block moves a last entry it decommitted back to the segment's first block") {
    HeapFixture f;
    second_segment(f);
    x::HeapSegment& s = x::segment_at(kSegment);
    uint32_t more = 0x4000;
    REQUIRE(x::find_and_commit_pages(HeapFixture::kHeap, kSegment, &more, 0) == kSegment + 0x1000);
    // A run on a page boundary with no block before it (previous size 0), and the last entry inside its pages.
    const xmem::GuestAddr run = kSegment + 0x2000, after = kSegment + 0x4100;
    block(f, run, 0x210, 0, 0, 0, 1);
    block(f, after, 0x10, 0x210, x::kEntryBusy, 0x10, 1);
    s.last_entry_in_segment = run + 0x100;
    x::decommit_free_block(HeapFixture::kHeap, run, 0x210);
    CHECK(s.last_entry_in_segment == kSegment + 0x50);
}

TEST_CASE("heap: decommit_free_block moves a one-unit trailing edge back by a page") {
    HeapFixture f;
    second_segment(f);
    uint32_t more = 0x4000;
    REQUIRE(x::find_and_commit_pages(HeapFixture::kHeap, kSegment, &more, 0) == kSegment + 0x1000);
    // 4 units before the page at +0x2000, and the run ends one unit into the page at +0x4000: the decommit ends at
    // +0x3000, and 0x101 units trail.
    const xmem::GuestAddr run = kSegment + 0x2000 - 0x40, after = kSegment + 0x4010;
    block(f, run, 0x205, 0x10, 0, 0, 1);
    block(f, after, 0x10, 0x205, x::kEntryBusy, 0x10, 1);
    f.kernel.calls.clear();
    const uint32_t free_before = f.heap().total_free_size;
    x::decommit_free_block(HeapFixture::kHeap, run, 0x205);
    CHECK(f.kernel.calls.back() == "free 0x00702000 0x00001000 0x00004000");
    CHECK(f.entry(run).size == 4);
    CHECK(f.entry(run).flags == x::kEntryLastEntry);
    const xmem::GuestAddr trail = kSegment + 0x3000;
    CHECK(f.entry(trail).size == 0x101);
    CHECK(f.entry(trail).previous_size == 0);
    CHECK(f.entry(after).previous_size == 0x101);
    CHECK(f.free_blocks(4) == std::vector<xmem::GuestAddr>{run});
    CHECK(f.free_blocks(0) == std::vector<xmem::GuestAddr>{kSegment + 0x50, trail});
    CHECK(f.heap().total_free_size == free_before + 4 + 0x101);
}

TEST_CASE("heap: a commit routine and a FILL_PATTERN block stop the program (spec M11-D4)") {
    using test_support::stop_message;
    HeapFixture f;
    second_segment(f);
    f.heap().commit_routine = 0x00123456;
    uint32_t size = 0x1000;
    CHECK(stop_message([&] { x::find_and_commit_pages(HeapFixture::kHeap, kSegment, &size, 0); })
              .find("RtlpFindAndCommitPages: a heap with a commit routine") != std::string::npos);
    const xmem::GuestAddr run = kSegment + 0x400;
    block(f, run, 0x20, 0x10, 0, 0, 1);
    CHECK(stop_message([&] { x::decommit_free_block(HeapFixture::kHeap, run, 0x20); })
              .find("RtlpDeCommitFreeBlock: a heap with a commit routine") != std::string::npos);
    f.heap().commit_routine = 0;
    const xmem::GuestAddr filled = HeapFixture::kFirstBlock;
    free_block(f, filled, 6, 0x63, x::kEntryFillPattern);
    CHECK(stop_message([&] { x::unlink_free_block(HeapFixture::kHeap, filled); }).find("FILL_PATTERN") !=
          std::string::npos);
}
