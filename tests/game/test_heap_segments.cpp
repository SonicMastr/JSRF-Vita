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
