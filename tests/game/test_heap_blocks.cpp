// XAPILIB's heap, its first group (spec M11 §4 items 1-2): block sizes, the extra area, free-list insertion, the
// uncommitted-range records, a segment's release and GetProcessHeap, against hand-worked layouts.
#include <doctest/doctest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "heap_fixture.h"

namespace x = game::xapi;
using test_support::FakeKernel;
using test_support::HeapFixture;

namespace {

// A busy block of `units` units at `address`, `unused` of whose bytes the caller did not ask for.
void busy_block(HeapFixture& f, xmem::GuestAddr address, uint16_t units, uint8_t unused, uint8_t flags = x::kEntryBusy) {
    x::HeapEntry& e = f.entry(address);
    e.size = units;
    e.flags = flags;
    e.unused_bytes = unused;
}

}  // namespace

TEST_CASE("heap: block_size is what the caller asked for, or 0xFFFFFFFF for a block that is not busy") {
    HeapFixture f;
    const xmem::GuestAddr block = HeapFixture::kFirstBlock;
    busy_block(f, block, 3, 0x1C);   // malloc(20) through the CRT: 48 bytes, 0x1C of them unused
    CHECK(x::block_size(HeapFixture::kHeap, 0, block + 0x10) == 20u);
    f.entry(block).flags = 0;
    CHECK(x::block_size(HeapFixture::kHeap, 0, block + 0x10) == 0xFFFFFFFFu);

    // A virtual block (survey §4.4): its busy entry is at +0x20, its committed size at +0x18, and the entry's size field
    // holds the bytes left over, 0x11000 - 0x10010 = 0xFF0.
    const xmem::GuestAddr base = 0x00500000;
    f.at<uint32_t>(base + 0x18) = 0x11000;
    busy_block(f, base + 0x20, 0x0FF0, 0, x::kEntryBusy | x::kEntryExtraPresent | x::kEntryVirtualAlloc);
    CHECK(x::block_size(HeapFixture::kHeap, 0, base + 0x30) == 0x10010u);
}

TEST_CASE("heap: extra_stuff is a normal block's last 16 bytes, or 8 bytes into a virtual block's reservation") {
    HeapFixture f;
    busy_block(f, HeapFixture::kFirstBlock, 4, 0x10);
    CHECK(x::extra_stuff(HeapFixture::kFirstBlock) == HeapFixture::kFirstBlock + 0x30);
    busy_block(f, 0x00500020, 0x0FF0, 0, x::kEntryBusy | x::kEntryVirtualAlloc);
    CHECK(x::extra_stuff(0x00500020) == 0x00500008u);
}

TEST_CASE("heap: insert_free_block puts small blocks at the tail of their list, last in first out, and sets the bit") {
    HeapFixture f;
    const xmem::GuestAddr a = HeapFixture::kFirstBlock, b = a + 0x100, after_a = a + 5 * 16;
    f.entry(a).segment_index = 0;
    f.entry(a).previous_size = 7;
    f.entry(a).flags = x::kEntryBusy | x::kEntryExtraPresent | 0x20;   // a user flag survives, the rest go
    f.entry(after_a).previous_size = 0x1234;
    x::insert_free_block(HeapFixture::kHeap, a, 5);
    CHECK(f.entry(a).size == 5);
    CHECK(f.entry(a).previous_size == 7);
    CHECK(f.entry(a).flags == 0x20);
    CHECK(f.entry(after_a).previous_size == 5);   // the next block learns its new neighbour
    CHECK(f.heap().total_free_size == 5u);
    CHECK(f.in_use_bit(5));
    CHECK(f.heap().free_lists_in_use[0] == 0x20u);
    CHECK(f.free_blocks(5) == std::vector<xmem::GuestAddr>{a});

    f.entry(b).segment_index = 0;
    x::insert_free_block(HeapFixture::kHeap, b, 5);
    CHECK(f.free_blocks(5) == std::vector<xmem::GuestAddr>{a, b});   // b at the tail, where the allocator takes from
    CHECK(f.list(5).blink == b + 8);
    CHECK(f.entry(a).free_links.flink == b + 8);
    CHECK(f.entry(b).free_links.blink == a + 8);
    CHECK(f.heap().total_free_size == 10u);
}

TEST_CASE("heap: insert_free_block keeps list 0 ascending, a block going before the first of equal or larger size") {
    HeapFixture f;
    const xmem::GuestAddr big = HeapFixture::kFirstBlock, small = big + 0x2000, same = big + 0x4000;
    x::insert_free_block(HeapFixture::kHeap, big, 0x100);
    x::insert_free_block(HeapFixture::kHeap, small, 0x90);
    x::insert_free_block(HeapFixture::kHeap, same, 0x100);
    CHECK(f.free_blocks(0) == std::vector<xmem::GuestAddr>{small, same, big});
    CHECK(f.heap().free_lists_in_use[0] == 0u);   // list 0 has no bit
    CHECK(f.heap().total_free_size == 0x290u);
}

TEST_CASE("heap: insert_free_block splits a run longer than 0xFF00 units, 0xFF01 as 0xFEF0 + 0x11") {
    HeapFixture f;
    const xmem::GuestAddr run = HeapFixture::kFirstBlock;
    f.entry(run).flags = x::kEntryBusy | 0x40;
    f.entry(run).previous_size = 3;
    x::insert_free_block(HeapFixture::kHeap, run, 0xFF01);
    const xmem::GuestAddr second = run + 0xFEF0 * 16, after = run + 0xFF01 * 16;
    CHECK(f.entry(run).size == 0xFEF0);
    CHECK(f.entry(run).flags == 0);   // pieces before the last have no flags
    CHECK(f.entry(run).previous_size == 3);
    CHECK(f.entry(second).size == 0x11);
    CHECK(f.entry(second).flags == 0x40);   // the last keeps the run's flags, without BUSY
    CHECK(f.entry(second).previous_size == 0xFEF0);
    CHECK(f.entry(after).previous_size == 0x11);
    CHECK(f.free_blocks(0) == std::vector<xmem::GuestAddr>{run});
    CHECK(f.free_blocks(0x11) == std::vector<xmem::GuestAddr>{second});
    CHECK(f.heap().total_free_size == 0xFF01u);
}

TEST_CASE("heap: insert_free_block splits 0xFF02 units as 0xFF00 + 2") {
    HeapFixture f;
    const xmem::GuestAddr run = HeapFixture::kFirstBlock;
    x::insert_free_block(HeapFixture::kHeap, run, 0xFF02);
    CHECK(f.entry(run).size == 0xFF00);
    CHECK(f.entry(run + 0xFF00 * 16).size == 2);
    CHECK(f.entry(run + 0xFF00 * 16).previous_size == 0xFF00);
}

TEST_CASE("heap: insert_free_block stops at the segment's end, and a LAST_ENTRY run leaves the next block alone") {
    HeapFixture f;
    // The run ends exactly at the last valid entry: nothing past it is touched.
    const xmem::GuestAddr end_run = HeapFixture::kLastValid - 4 * 16;
    x::insert_free_block(HeapFixture::kHeap, end_run, 4);
    CHECK(f.entry(end_run).size == 4);
    CHECK(f.free_blocks(4) == std::vector<xmem::GuestAddr>{end_run});

    const xmem::GuestAddr last = HeapFixture::kFirstBlock, next = last + 6 * 16;
    f.entry(last).flags = x::kEntryLastEntry;
    f.entry(next).previous_size = 0x7777;
    x::insert_free_block(HeapFixture::kHeap, last, 6);
    CHECK(f.entry(last).flags == x::kEntryLastEntry);
    CHECK(f.entry(next).previous_size == 0x7777);

    // No units: only the counter's addition of 0 and the block's own previous size written back.
    const xmem::GuestAddr empty = last + 0x1000;
    f.entry(empty).previous_size = 9;
    x::insert_free_block(HeapFixture::kHeap, empty, 0);
    CHECK(f.entry(empty).previous_size == 9);
    CHECK(f.heap().total_free_size == 10u);
}

TEST_CASE("heap: take_uncommitted_range makes a record segment of 64 KB and threads the records of its first page") {
    HeapFixture f;
    const xmem::GuestAddr record = x::take_uncommitted_range(HeapFixture::kSegment);
    const xmem::GuestAddr ucr = HeapFixture::kKernelLow;   // the fake's first reservation
    CHECK(f.kernel.calls == std::vector<std::string>{"allocate 0x00000000 0x00010000 0x00002000 0x00000004",
                                                     "allocate 0x00600000 0x00001000 0x00001000 0x00000004"});
    CHECK(f.heap().ucr_segments == ucr);
    CHECK(f.at<uint32_t>(ucr + 4) == 0x10000u);   // reserved
    CHECK(f.at<uint32_t>(ucr + 8) == 0x1000u);    // committed
    CHECK(record == ucr + 0x10);                  // the first record is taken
    CHECK(f.heap().unused_uncommitted_ranges == ucr + 0x20);
    CHECK(f.at<uint32_t>(ucr + 0x20) == ucr + 0x30);
    CHECK(f.at<uint32_t>(ucr + 0xFF0) == 0u);     // the page's last record ends the list

    // Once the unused ones run out, the next page of the same segment is committed.
    f.heap().unused_uncommitted_ranges = 0;
    f.kernel.calls.clear();
    const xmem::GuestAddr next = x::take_uncommitted_range(HeapFixture::kSegment);
    CHECK(f.kernel.calls == std::vector<std::string>{"allocate 0x00601000 0x00001000 0x00001000 0x00000004"});
    CHECK(f.at<uint32_t>(ucr + 8) == 0x2000u);
    CHECK(next == ucr + 0x1000);
    CHECK(f.heap().unused_uncommitted_ranges == ucr + 0x1010);
    CHECK(f.at<uint32_t>(ucr + 0x1FF0) == 0u);

    // With unused records, no kernel call.
    f.kernel.calls.clear();
    CHECK(x::take_uncommitted_range(HeapFixture::kSegment) == ucr + 0x1010);
    CHECK(f.kernel.calls.empty());
}

TEST_CASE("heap: take_uncommitted_range returns 0 when the kernel refuses, releasing a reservation it made") {
    HeapFixture f;
    f.kernel.fail_next_allocate = FakeKernel::kNoMemory;
    CHECK(x::take_uncommitted_range(HeapFixture::kSegment) == 0u);
    CHECK(f.heap().ucr_segments == 0u);

    // The reserve works and the commit fails: the reservation goes, with the size the reserve wrote back.
    f.kernel.calls.clear();
    struct FailSecond {
        static game::kernel::NtStatus allocate(xmem::GuestAddr* base, uint32_t, uint32_t* size, uint32_t type, uint32_t) {
            if (type == 0x1000) return FakeKernel::kNoMemory;
            *base = 0x00700000;
            *size = 0x10000;
            return 0;
        }
    };
    game::kernel::Services services = *game::kernel::services();
    services.allocate_virtual_memory = FailSecond::allocate;
    game::kernel::set_services(&services);
    CHECK(x::take_uncommitted_range(HeapFixture::kSegment) == 0u);
    CHECK(f.kernel.calls == std::vector<std::string>{"free 0x00700000 0x00010000 0x00008000"});
    CHECK(f.heap().ucr_segments == 0u);
}

TEST_CASE("heap: return_uncommitted_range puts the record at the head, cleared; destroy_heap_segment releases") {
    HeapFixture f;
    const xmem::GuestAddr record = 0x00410000;
    f.heap().unused_uncommitted_ranges = 0x00410100;
    f.at<uint32_t>(record + 4) = 0x00450000;
    f.at<uint32_t>(record + 8) = 0x3000;
    x::return_uncommitted_range(HeapFixture::kSegment, record);
    CHECK(f.heap().unused_uncommitted_ranges == record);
    CHECK(f.at<uint32_t>(record) == 0x00410100u);
    CHECK(f.at<uint32_t>(record + 4) == 0u);
    CHECK(f.at<uint32_t>(record + 8) == 0u);

    // A segment the caller supplied (flag bit 0) is not released.
    f.segment().flags = 1;
    CHECK(x::destroy_heap_segment(HeapFixture::kSegment) == 0);
    CHECK(f.kernel.calls.empty());
    // Otherwise its reservation is, from its base with size 0. The fake has none at the heap's address.
    f.segment().flags = 0;
    CHECK(x::destroy_heap_segment(HeapFixture::kSegment) == FakeKernel::kMemoryNotAllocated);
    CHECK(f.kernel.calls == std::vector<std::string>{"free 0x00400000 0x00000000 0x00008000"});
}

TEST_CASE("heap: process_heap reads the heap XapiInitProcess stored at 0x0027DCD4") {
    HeapFixture f;
    CHECK(x::process_heap() == HeapFixture::kHeap);
}
