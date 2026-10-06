// XAPILIB's heap, its entry points (spec M11 §4 items 5-6): a process heap made by create_heap on the fake kernel, as
// XapiInitProcess makes it, then allocations, frees, extension, virtual blocks and destruction, worked by hand.
#include <doctest/doctest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "heap_fixture.h"

namespace x = game::xapi;
using test_support::FakeKernel;
using test_support::HeapFixture;

namespace {

// The process heap, as XapiInitProcess makes it: growable, a 1 MB reserve, one committed page, a lock of its own.
// The fake kernel's first reservation is at 0x00600000.
constexpr xmem::GuestAddr kProcess = 0x00600000;
constexpr xmem::GuestAddr kLock = kProcess + 0x610;
constexpr xmem::GuestAddr kSegment0 = kProcess + 0x630;
constexpr xmem::GuestAddr kFirst = kProcess + 0x680;

// The RTL_HEAP_PARAMETERS XapiInitProcess (0x0014AE08) passes: length 0x30, every setting 0.
constexpr xmem::GuestAddr kParameters = 0x00230000;

xmem::GuestAddr process_parameters(HeapFixture& f) {
    for (uint32_t i = 0; i < 0x30; i += 4) f.at<uint32_t>(kParameters + i) = 0;
    f.at<uint32_t>(kParameters) = 0x30;
    return kParameters;
}

xmem::GuestAddr make_process_heap(HeapFixture& f) {
    const xmem::GuestAddr heap = x::create_heap(x::kHeapGrowable, 0, 0x100000, 0x1000, 0, process_parameters(f));
    REQUIRE(heap == kProcess);
    f.kernel.calls.clear();
    return heap;
}

std::vector<xmem::GuestAddr> list_blocks(xmem::GuestAddr heap, uint32_t index) {
    std::vector<xmem::GuestAddr> out;
    const xmem::GuestAddr head = x::free_list(heap, index);
    for (xmem::GuestAddr link = x::list_at(head).flink; link != head; link = x::list_at(link).flink)
        out.push_back(link - 8);
    return out;
}

}  // namespace

TEST_CASE("heap: create_heap lays out the process heap: header, records, lock, segment 0 and one free block") {
    HeapFixture f;
    const xmem::GuestAddr heap = x::create_heap(x::kHeapGrowable, 0, 0x100000, 0x1000, 0, process_parameters(f));
    CHECK(heap == kProcess);
    CHECK(f.kernel.calls == std::vector<std::string>{"allocate 0x00000000 0x00100000 0x00002000 0x00000004",
                                                     "allocate 0x00600000 0x00001000 0x00001000 0x00000004",
                                                     "initialize 0x00600610"});
    const x::Heap& h = x::heap_at(heap);
    CHECK(h.entry.size == 0x63);                 // 0x630 bytes up to segment 0
    CHECK(h.entry.flags == x::kEntryBusy);
    CHECK(h.signature == 0xEEFFEEFFu);
    CHECK(h.flags == 2u);
    CHECK(h.force_flags == 0u);                  // 2 & 0x6001007D
    CHECK(h.free_lists_in_use_terminate == 0xFFFF);
    CHECK(h.header_validate_length == 0x610);
    CHECK(h.lock_variable == kLock);
    CHECK(f.at<int32_t>(kLock + 0x10) == -1);    // the critical section, free
    CHECK(h.segment_reserve == 0x100000u);
    CHECK(h.segment_commit == 0x2000u);
    CHECK(h.decommit_free_block_threshold == 0x100u);
    CHECK(h.decommit_total_free_threshold == 0x1000u);
    CHECK(h.maximum_allocation_size == 0x7FFDEFFFu);
    CHECK(h.virtual_memory_threshold == 0xFF00u);
    CHECK(h.align_round == 0x1Fu);
    CHECK(h.align_mask == 0xFFFFFFF0u);
    CHECK(h.virtual_allocd_blocks.flink == kProcess + 0x58);
    // Eight records after the header: segment 0's uncommitted range took the first.
    CHECK(h.unused_uncommitted_ranges == kProcess + 0x5A0);
    CHECK(f.at<uint32_t>(kProcess + 0x5F0) == kProcess + 0x600);
    CHECK(f.at<uint32_t>(kProcess + 0x600) == 0u);

    const x::HeapSegment& s = x::segment_at(kSegment0);
    CHECK(h.segments[0] == kSegment0);
    CHECK(s.entry.size == 5);
    CHECK(s.entry.previous_size == 0x63);        // at the heap's base: after the heap's own entry
    CHECK(s.first_entry == kFirst);
    CHECK(s.last_valid_entry == kProcess + 0x100000);
    CHECK(s.number_of_uncommitted_pages == 0xFFu);
    CHECK(x::range_at(s.uncommitted_ranges).address == kProcess + 0x1000);
    CHECK(x::range_at(s.uncommitted_ranges).size == 0xFF000u);
    CHECK(f.entry(kFirst).size == 0x98);         // the rest of the first page
    CHECK(f.entry(kFirst).previous_size == 5);
    CHECK(f.entry(kFirst).flags == x::kEntryLastEntry);
    CHECK(list_blocks(heap, 0) == std::vector<xmem::GuestAddr>{kFirst});
    CHECK(h.total_free_size == 0x98u);
}

TEST_CASE("heap: create_heap takes the parameters' non-zero settings") {
    HeapFixture f;
    process_parameters(f);
    f.at<uint32_t>(kParameters + 0x04) = 0x400000;   // segment reserve
    f.at<uint32_t>(kParameters + 0x18) = 0x200000;   // a virtual-memory threshold above the limit: 0xFF000
    REQUIRE(x::create_heap(x::kHeapGrowable, 0, 0x100000, 0x1000, 0, kParameters) == kProcess);
    CHECK(x::heap_at(kProcess).segment_reserve == 0x400000u);
    CHECK(x::heap_at(kProcess).virtual_memory_threshold == 0xFF00u);
}

TEST_CASE("heap: create_heap ignores parameters whose length is not 0x30") {
    HeapFixture g;
    process_parameters(g);
    g.at<uint32_t>(kParameters) = 0x2C;
    g.at<uint32_t>(kParameters + 0x04) = 0x400000;
    REQUIRE(x::create_heap(x::kHeapGrowable, 0, 0x100000, 0x1000, 0, kParameters) == kProcess);
    CHECK(x::heap_at(kProcess).segment_reserve == 0x100000u);   // the default
}

TEST_CASE("heap: allocate splits list 0's block, under the lock, and free puts a small block on its list") {
    HeapFixture f;
    const xmem::GuestAddr heap = make_process_heap(f);
    // malloc(20) asks for 20 bytes: 0x30 with the entry, 3 units.
    const xmem::GuestAddr p = x::allocate(heap, 0, 20);
    CHECK(p == kFirst + 0x10);
    CHECK(f.kernel.calls == std::vector<std::string>{"enter 0x00600610", "leave 0x00600610"});
    CHECK(f.entry(kFirst).size == 3);
    CHECK(f.entry(kFirst).flags == x::kEntryBusy);
    CHECK(f.entry(kFirst).unused_bytes == 0x1C);
    const xmem::GuestAddr rest = kFirst + 0x30;
    CHECK(f.entry(rest).size == 0x95);
    CHECK(f.entry(rest).previous_size == 3);
    CHECK(f.entry(rest).flags == x::kEntryLastEntry);
    CHECK(x::segment_at(kSegment0).last_entry_in_segment == rest);
    CHECK(list_blocks(heap, 0) == std::vector<xmem::GuestAddr>{rest});
    CHECK(x::heap_at(heap).total_free_size == 0x95u);
    CHECK(x::block_size(heap, 0, p) == 20u);

    // A second block after it, zeroed: 0x30 bytes, 0x40 with the entry, 4 units.
    f.at<uint32_t>(rest + 0x10) = 0xDEADBEEF;
    const xmem::GuestAddr q = x::allocate(heap, x::kHeapZeroMemory, 0x30);
    CHECK(q == rest + 0x10);
    CHECK(f.at<uint32_t>(q) == 0u);
    CHECK(f.entry(rest).size == 4);

    // Freeing the first: its neighbours are the segment header and a busy block, so it goes to list 3 alone.
    f.kernel.calls.clear();
    CHECK(x::free_block(heap, 0, p) == 1);
    CHECK(f.kernel.calls == std::vector<std::string>{"enter 0x00600610", "leave 0x00600610"});
    CHECK(list_blocks(heap, 3) == std::vector<xmem::GuestAddr>{kFirst});
    CHECK((x::heap_at(heap).free_lists_in_use[0] & 0x08) != 0);
    CHECK(f.entry(kFirst).flags == 0);

    // The same size again is an exact fit from list 3, whose bit then clears.
    CHECK(x::allocate(heap, 0, 24) == p);
    CHECK(f.entry(kFirst).unused_bytes == 0x18);
    CHECK((x::heap_at(heap).free_lists_in_use[0] & 0x08) == 0u);
    CHECK(x::free_block(heap, 0, 0) == 1);   // a null pointer is fine
}

TEST_CASE("heap: allocate absorbs a one-unit remainder and keeps LAST_ENTRY") {
    HeapFixture f;
    const xmem::GuestAddr heap = make_process_heap(f);
    // 0x960 bytes: 0x970 with the entry, 0x97 units, out of 0x98.
    CHECK(x::allocate(heap, 0, 0x960) == kFirst + 0x10);
    CHECK(f.entry(kFirst).size == 0x98);
    CHECK(f.entry(kFirst).unused_bytes == 0x20);   // 0x10 rounding plus the absorbed unit
    CHECK(f.entry(kFirst).flags == (x::kEntryBusy | x::kEntryLastEntry));
    CHECK(list_blocks(heap, 0).empty());
    CHECK(x::heap_at(heap).total_free_size == 0u);
}

// A heap whose whole reserve is committed at creation: its free space is one run longer than 0xFF00 units, which
// insert_free_block leaves as adjacent free blocks (no game run reaches the merge below; game/src/xapi/README.md).
TEST_CASE("heap: allocate merges the split's remainder with the free block after it") {
    HeapFixture f;
    const xmem::GuestAddr heap = x::create_heap(x::kHeapGrowable, 0, 0x100000, 0x100000, 0, process_parameters(f));
    REQUIRE(heap == kProcess);
    // 0xFF98 units after the first block's address: 0xFF00, then 0x98 that is the segment's last.
    const xmem::GuestAddr second = kFirst + 0xFF000;
    REQUIRE(f.entry(kFirst).size == 0xFF00);
    REQUIRE(f.entry(second).size == 0x98);
    REQUIRE(f.entry(second).flags == x::kEntryLastEntry);
    REQUIRE(list_blocks(heap, 0) == std::vector<xmem::GuestAddr>{second, kFirst});

    // 0x1000 bytes: 0x1010 with the entry, 0x101 units, too many for the 0x98 block: the 0xFF00 block is split.
    CHECK(x::allocate(heap, 0, 0x1000) == kFirst + 0x10);
    CHECK(f.entry(kFirst).size == 0x101);
    CHECK(f.entry(kFirst).flags == x::kEntryBusy);
    CHECK(f.entry(kFirst).unused_bytes == 0x10);
    // The remainder (0xFDFF units) takes in the 0x98 block and its LAST_ENTRY.
    const xmem::GuestAddr rest = kFirst + 0x1010;
    CHECK(f.entry(rest).size == 0xFE97);
    CHECK(f.entry(rest).previous_size == 0x101);
    CHECK(f.entry(rest).flags == x::kEntryLastEntry);
    CHECK(list_blocks(heap, 0) == std::vector<xmem::GuestAddr>{rest});
    CHECK(x::heap_at(heap).total_free_size == 0xFE97u);
    CHECK(x::segment_at(kSegment0).last_entry_in_segment == rest);
}

TEST_CASE("heap: allocate re-splits a merged remainder longer than 0xFF00 units") {
    HeapFixture f;
    const xmem::GuestAddr heap = x::create_heap(x::kHeapGrowable, 0, 0x200000, 0x200000, 0, process_parameters(f));
    REQUIRE(heap == kProcess);
    // 0x1FF98 units: 0xFF00 at kFirst, 0xFF00 after it, then 0x198, the segment's last. List 0 holds them smallest
    // first, the second 0xFF00 block before the first (each goes before the first block of equal or larger size).
    const xmem::GuestAddr second = kFirst + 0xFF000;
    const xmem::GuestAddr third = kFirst + 0x1FE000;
    REQUIRE(f.entry(third).size == 0x198);
    REQUIRE(list_blocks(heap, 0) == std::vector<xmem::GuestAddr>{third, second, kFirst});
    // A history in which kFirst's block went back on list 0 after the second puts it first among the 0xFF00 blocks.
    x::unlink_free_block(heap, kFirst);
    x::link_free_block(heap, kFirst);
    REQUIRE(list_blocks(heap, 0) == std::vector<xmem::GuestAddr>{third, kFirst, second});

    // 0x2000 bytes: 0x201 units, more than the 0x198 block holds.
    CHECK(x::allocate(heap, 0, 0x2000) == kFirst + 0x10);
    CHECK(f.entry(kFirst).size == 0x201);
    // The remainder (0xFCFF units) and the second block make 0x1FBFF units, re-inserted as 0xFF00 + 0xFCFF.
    const xmem::GuestAddr rest = kFirst + 0x2010;
    const xmem::GuestAddr rest_end = rest + 0xFF000;
    CHECK(f.entry(rest).size == 0xFF00);
    CHECK(f.entry(rest).previous_size == 0x201);
    CHECK(f.entry(rest).flags == 0);
    CHECK(f.entry(rest_end).size == 0xFCFF);
    CHECK(f.entry(rest_end).previous_size == 0xFF00);
    CHECK(f.entry(rest_end).flags == 0);
    CHECK(f.entry(third).previous_size == 0xFCFF);
    CHECK(f.entry(third).flags == x::kEntryLastEntry);
    CHECK(list_blocks(heap, 0) == std::vector<xmem::GuestAddr>{third, rest_end, rest});
    CHECK(x::heap_at(heap).total_free_size == 0x1FD97u);   // 0x198 + 0xFF00 + 0xFCFF
}

TEST_CASE("heap: allocate extends the heap within segment 0, merging the new pages with the free block before") {
    HeapFixture f;
    const xmem::GuestAddr heap = make_process_heap(f);
    // 0x2000 bytes: 0x2010, 0x201 units, more than the 0x98 left: three pages are committed after the first.
    CHECK(x::allocate(heap, 0, 0x2000) == kFirst + 0x10);
    CHECK(f.kernel.calls == std::vector<std::string>{"enter 0x00600610",
                                                     "allocate 0x00601000 0x00003000 0x00001000 0x00000004",
                                                     "leave 0x00600610"});
    CHECK(f.entry(kFirst).size == 0x201);
    const xmem::GuestAddr rest = kFirst + 0x2010;   // 0x98 + 0x300 - 0x201 = 0x197 units left
    CHECK(f.entry(rest).size == 0x197);
    CHECK(f.entry(rest).flags == x::kEntryLastEntry);
    CHECK(x::heap_at(heap).total_free_size == 0x197u);
    const x::HeapSegment& s = x::segment_at(kSegment0);
    CHECK(s.number_of_uncommitted_pages == 0xFCu);
    CHECK(x::range_at(s.uncommitted_ranges).address == kProcess + 0x4000);
}

TEST_CASE("heap: allocate makes a new segment when segment 0 cannot hold the request") {
    HeapFixture f;
    const xmem::GuestAddr heap = make_process_heap(f);
    REQUIRE(x::allocate(heap, 0, 0x80000) == kFirst + 0x10);   // segment 0 keeps 0x7E uncommitted pages
    f.kernel.calls.clear();
    // 0xC0000 bytes: 0xC1 pages, more than segment 0 has. A new segment in slot 1: reserve max(0xC1010, 1 MB),
    // commit 0xC1010 (0xC2000 in pages), its free block split.
    const xmem::GuestAddr p = x::allocate(heap, 0, 0xC0000);
    CHECK(p == 0x00700060u);
    CHECK(f.kernel.calls == std::vector<std::string>{"enter 0x00600610",
                                                     "allocate 0x00000000 0x00100000 0x00002000 0x00000004",
                                                     "allocate 0x00700000 0x000C1010 0x00001000 0x00000004",
                                                     "leave 0x00600610"});
    const x::Heap& h = x::heap_at(heap);
    CHECK(h.segments[1] == 0x00700000u);
    CHECK(h.segment_reserve == 0x200000u);
    const x::HeapSegment& s = x::segment_at(0x00700000);
    CHECK(s.entry.segment_index == 1);
    CHECK(s.number_of_uncommitted_pages == 0x3Eu);
    CHECK(f.entry(0x00700050).size == 0xC001);
    const xmem::GuestAddr rest = 0x00700050 + 0xC0010;
    CHECK(f.entry(rest).size == 0x1FA);   // 0xC1FB - 0xC001
    CHECK(s.last_entry_in_segment == rest);
}

TEST_CASE("heap: a request above the threshold gets a reservation of its own, which free releases") {
    HeapFixture f;
    const xmem::GuestAddr heap = make_process_heap(f);
    const xmem::GuestAddr p = x::allocate(heap, 0, 0x100000);   // 0x10001 units: above 0xFF00
    CHECK(p == 0x00700030u);
    CHECK(f.kernel.calls == std::vector<std::string>{"enter 0x00600610",
                                                     "allocate 0x00000000 0x00100030 0x00801000 0x00000004",
                                                     "leave 0x00600610"});
    CHECK(f.at<uint32_t>(0x00700018) == 0x101000u);   // committed
    CHECK(f.at<uint32_t>(0x0070001C) == 0x101000u);   // reserved
    CHECK(f.entry(0x00700020).size == 0x1000);         // bytes past the request
    CHECK(f.entry(0x00700020).flags == 0x0B);          // BUSY | EXTRA_PRESENT | VIRTUAL_ALLOC
    CHECK(x::heap_at(heap).virtual_allocd_blocks.flink == 0x00700000u);
    CHECK(x::block_size(heap, 0, p) == 0x100000u);

    f.kernel.calls.clear();
    CHECK(x::free_block(heap, 0, p) == 1);
    CHECK(f.kernel.calls == std::vector<std::string>{"enter 0x00600610", "leave 0x00600610",
                                                     "free 0x00700000 0x00000000 0x00008000"});
    CHECK(x::heap_at(heap).virtual_allocd_blocks.flink == kProcess + 0x58);
    CHECK(f.kernel.reservations().count(0x00700000) == 0);
}

TEST_CASE("heap: destroy_heap releases the virtual blocks and the segments, segment 0 last") {
    HeapFixture f;
    const xmem::GuestAddr heap = make_process_heap(f);
    REQUIRE(x::allocate(heap, 0, 0x100000) == 0x00700030u);
    f.kernel.calls.clear();
    CHECK(x::destroy_heap(heap) == 0u);
    CHECK(f.kernel.calls == std::vector<std::string>{"free 0x00700000 0x00000000 0x00008000",
                                                     "free 0x00600000 0x00000000 0x00008000"});
    CHECK(f.kernel.reservations().empty());
}

TEST_CASE("heap: allocate takes a larger small list through the in-use bitmap and splits it") {
    HeapFixture f;
    const xmem::GuestAddr heap = make_process_heap(f);
    // A 6-unit block between busy ones: 0x50 bytes (0x60 with the entry), then a 2-unit block.
    const xmem::GuestAddr a = x::allocate(heap, 0, 0x50);
    const xmem::GuestAddr b = x::allocate(heap, 0, 0x10);
    REQUIRE(a == kFirst + 0x10);
    REQUIRE(b == kFirst + 0x70);
    REQUIRE(x::free_block(heap, 0, a) == 1);   // its neighbours are busy: it goes to list 6
    REQUIRE(list_blocks(heap, 6) == std::vector<xmem::GuestAddr>{kFirst});
    REQUIRE(x::heap_at(heap).free_lists_in_use[0] == (1u << 6));
    REQUIRE(x::heap_at(heap).total_free_size == 0x96u);   // 0x90 after b, and the 6

    // 0x20 bytes: 3 units. List 3 is empty, so the bitmap names list 6, whose block is split.
    CHECK(x::allocate(heap, 0, 0x20) == kFirst + 0x10);
    CHECK(f.entry(kFirst).size == 3);
    CHECK(f.entry(kFirst).flags == x::kEntryBusy);
    CHECK(f.entry(kFirst).unused_bytes == 0x10);
    const xmem::GuestAddr rest = kFirst + 0x30;
    CHECK(f.entry(rest).size == 3);
    CHECK(f.entry(rest).previous_size == 3);
    CHECK(f.entry(rest).flags == 0);
    CHECK(f.entry(b - 0x10).previous_size == 3);
    CHECK(list_blocks(heap, 6).empty());
    CHECK(list_blocks(heap, 3) == std::vector<xmem::GuestAddr>{rest});
    CHECK(x::heap_at(heap).free_lists_in_use[0] == (1u << 3));   // list 6's bit cleared, list 3's set
    CHECK(x::heap_at(heap).total_free_size == 0x93u);
}

TEST_CASE("heap: the bitmap search goes on into the next dword") {
    HeapFixture f;
    const xmem::GuestAddr heap = make_process_heap(f);
    // A 0x21-unit block (0x200 bytes) between busy ones; the 0x75 units after them stay on list 0x75.
    const xmem::GuestAddr a = x::allocate(heap, 0, 0x200);
    const xmem::GuestAddr b = x::allocate(heap, 0, 0x10);
    REQUIRE(b == kFirst + 0x220);
    REQUIRE(x::free_block(heap, 0, a) == 1);
    REQUIRE(x::heap_at(heap).free_lists_in_use[1] == (1u << 1));   // list 0x21
    REQUIRE(x::heap_at(heap).total_free_size == 0x96u);

    // 0x1D0 bytes: 0x1E units. Lists 0x1E and 0x1F (the rest of dword 0) are empty; dword 1 names list 0x21.
    CHECK(x::allocate(heap, 0, 0x1D0) == kFirst + 0x10);
    CHECK(f.entry(kFirst).size == 0x1E);
    const xmem::GuestAddr rest = kFirst + 0x1E0;
    CHECK(f.entry(rest).size == 3);
    CHECK(f.entry(rest).previous_size == 0x1E);
    CHECK(f.entry(b - 0x10).previous_size == 3);
    CHECK(list_blocks(heap, 3) == std::vector<xmem::GuestAddr>{rest});
    CHECK(x::heap_at(heap).free_lists_in_use[0] == (1u << 3));
    CHECK(x::heap_at(heap).free_lists_in_use[1] == 0u);
    CHECK(x::heap_at(heap).total_free_size == 0x78u);
}

TEST_CASE("heap: free coalesces a block with the free blocks before and after it") {
    HeapFixture f;
    const xmem::GuestAddr heap = make_process_heap(f);
    const xmem::GuestAddr a = x::allocate(heap, 0, 0x20);   // 3 units each
    const xmem::GuestAddr b = x::allocate(heap, 0, 0x20);
    const xmem::GuestAddr c = x::allocate(heap, 0, 0x20);
    REQUIRE(c == kFirst + 0x70);
    REQUIRE(x::free_block(heap, 0, a) == 1);   // alone: list 3
    // c merges with the 0x8F units after it, which carry LAST_ENTRY: 0x92 units on list 0.
    REQUIRE(x::free_block(heap, 0, c) == 1);
    REQUIRE(f.entry(kFirst + 0x60).size == 0x92);
    REQUIRE(f.entry(kFirst + 0x60).flags == x::kEntryLastEntry);
    REQUIRE(x::heap_at(heap).total_free_size == 0x95u);

    // b merges with a before it, then with c's run after it: the heap's one block again.
    CHECK(x::free_block(heap, 0, b) == 1);
    CHECK(f.entry(kFirst).size == 0x98);
    CHECK(f.entry(kFirst).flags == x::kEntryLastEntry);
    CHECK(x::segment_at(kSegment0).last_entry_in_segment == kFirst);
    CHECK(list_blocks(heap, 0) == std::vector<xmem::GuestAddr>{kFirst});
    CHECK(list_blocks(heap, 3).empty());
    CHECK(x::heap_at(heap).free_lists_in_use[0] == 0u);
    CHECK(x::heap_at(heap).total_free_size == 0x98u);
}

TEST_CASE("heap: free decommits a run of at least DeCommitFreeBlockThreshold units once the free total is large") {
    HeapFixture f;
    // 0x20000 bytes committed: one free block of 0x1F98 units.
    const xmem::GuestAddr heap = x::create_heap(x::kHeapGrowable, 0, 0x100000, 0x20000, 0, process_parameters(f));
    REQUIRE(heap == kProcess);
    const xmem::GuestAddr a = x::allocate(heap, 0, 0x1FF0);   // 0x200 units
    const xmem::GuestAddr b = x::allocate(heap, 0, 0x10);     // after it, so a has no free neighbour
    REQUIRE(a == kFirst + 0x10);
    REQUIRE(b == kFirst + 0x2010);
    const uint32_t pages = x::segment_at(kSegment0).number_of_uncommitted_pages;
    f.kernel.calls.clear();

    // 0x200 units: at least the threshold 0x100, and 0x1D96 + 0x200 free units pass 0x1000. The run's whole page
    // (0x00601000) is decommitted; 0x98 units before it and 0x68 after it are freed.
    CHECK(x::free_block(heap, 0, a) == 1);
    CHECK(f.kernel.calls == std::vector<std::string>{"enter 0x00600610", "free 0x00601000 0x00001000 0x00004000",
                                                     "leave 0x00600610"});
    CHECK(f.entry(kFirst).size == 0x98);
    CHECK(f.entry(kFirst).flags == x::kEntryLastEntry);
    const xmem::GuestAddr tail = kProcess + 0x2000;
    CHECK(f.entry(tail).size == 0x68);
    CHECK(f.entry(tail).previous_size == 0);
    CHECK(f.entry(tail).flags == 0);
    CHECK(f.entry(b - 0x10).previous_size == 0x68);
    CHECK(list_blocks(heap, 0x68) == std::vector<xmem::GuestAddr>{tail});
    CHECK(x::segment_at(kSegment0).last_entry_in_segment == kFirst);
    CHECK(x::segment_at(kSegment0).number_of_uncommitted_pages == pages + 1);
    CHECK(x::range_at(x::segment_at(kSegment0).uncommitted_ranges).address == kProcess + 0x1000);
    CHECK(x::heap_at(heap).total_free_size == 0x1E96u);   // 0x1D96 + 0x98 + 0x68
}

TEST_CASE("heap: the dead paths of create, allocate and destroy stop the program (spec M11-D4)") {
    HeapFixture f;
    using test_support::stop_message;
    CHECK(stop_message([&] { x::create_heap(x::kHeapGrowable, 0x00650000, 0x100000, 0x1000, 0, process_parameters(f)); })
              .find("RtlCreateHeap: a caller-supplied base") != std::string::npos);
    f.at<uint8_t>(0x0027DCD9) = 8;   // the global flag byte's heap-tagging bit
    CHECK(stop_message([&] { x::create_heap(x::kHeapGrowable, 0, 0x100000, 0x1000, 0, process_parameters(f)); })
              .find("RtlCreateHeap: heap tagging") != std::string::npos);
    f.at<uint8_t>(0x0027DCD9) = 0;

    const xmem::GuestAddr heap = HeapFixture::kHeap;   // the process heap (0x0027DCD4)
    CHECK(stop_message([&] { x::allocate(heap, x::kHeapNoSerialize, 0xFFFFFFF0); })
              .find("RtlAllocateHeap: a size above 0xFFFFFFE0") != std::string::npos);
    f.heap().flags = x::kHeapGrowable;
    f.heap().virtual_memory_threshold = 0xFF00;
    f.kernel.fail_next_allocate = FakeKernel::kNoMemory;   // a virtual block that cannot be had
    CHECK(stop_message([&] { x::allocate(heap, x::kHeapNoSerialize | x::kHeapGenerateExceptions, 0x100000); })
              .find("RtlAllocateHeap: HEAP_GENERATE_EXCEPTIONS") != std::string::npos);
    CHECK(stop_message([&] { x::destroy_heap(heap); }).find("RtlDestroyHeap: the process heap") != std::string::npos);
}
