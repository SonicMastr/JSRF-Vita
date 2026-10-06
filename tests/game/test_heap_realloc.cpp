// XAPILIB's heap: RtlReAllocateHeap and the XAPI wrappers (spec M11 §4 item 7), on a process heap made by create_heap.
#include <doctest/doctest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "heap_fixture.h"

namespace x = game::xapi;
using test_support::FakeKernel;
using test_support::HeapFixture;

namespace {

constexpr xmem::GuestAddr kProcess = 0x00600000;
constexpr xmem::GuestAddr kFirst = kProcess + 0x680;
constexpr xmem::GuestAddr kParameters = 0x00230000;

xmem::GuestAddr make_process_heap(HeapFixture& f) {
    for (uint32_t i = 0; i < 0x30; i += 4) f.at<uint32_t>(kParameters + i) = 0;
    f.at<uint32_t>(kParameters) = 0x30;
    const xmem::GuestAddr heap = x::create_heap(x::kHeapGrowable, 0, 0x100000, 0x1000, 0, kParameters);
    REQUIRE(heap == kProcess);
    f.at<uint32_t>(x::kProcessHeap) = heap;   // as XapiInitProcess stores it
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

TEST_CASE("heap: reallocate shrinks in place, merging the cut tail with the free block after it") {
    HeapFixture f;
    const xmem::GuestAddr heap = make_process_heap(f);
    const xmem::GuestAddr p = x::allocate(heap, 0, 0x100);   // 0x11 units; 0x87 left after it
    REQUIRE(p == kFirst + 0x10);
    f.kernel.calls.clear();
    CHECK(x::reallocate(heap, 0, p, 0x40) == p);   // 5 units
    CHECK(f.kernel.calls == std::vector<std::string>{"enter 0x00600610", "leave 0x00600610"});
    CHECK(f.entry(kFirst).size == 5);
    CHECK(f.entry(kFirst).unused_bytes == 0x10);
    const xmem::GuestAddr split = kFirst + 0x50;
    CHECK(f.entry(split).size == 0x93);   // 0xC cut off, merged with the 0x87 after
    CHECK(f.entry(split).previous_size == 5);
    CHECK(f.entry(split).flags == x::kEntryLastEntry);
    CHECK(x::segment_at(kProcess + 0x630).last_entry_in_segment == split);
    CHECK(x::heap_at(heap).total_free_size == 0x93u);

    // The same number of units: only the unused bytes change.
    CHECK(x::reallocate(heap, 0, p, 0x38) == p);
    CHECK(f.entry(kFirst).unused_bytes == 0x18);

    // Growing back in place takes the free block after it.
    CHECK(x::reallocate(heap, 0, p, 0x100) == p);
    CHECK(f.entry(kFirst).size == 0x11);
    CHECK(f.entry(kFirst).flags == x::kEntryBusy);
    CHECK(f.entry(kFirst + 0x110).size == 0x87);
    CHECK(x::heap_at(heap).total_free_size == 0x87u);
}

TEST_CASE("heap: reallocate never shrinks by exactly one unit") {
    HeapFixture f;
    const xmem::GuestAddr heap = make_process_heap(f);
    const xmem::GuestAddr p = x::allocate(heap, 0, 0x30);   // 4 units
    CHECK(x::reallocate(heap, 0, p, 0x20) == p);            // 3 units asked: kept at 4
    CHECK(f.entry(kFirst).size == 4);
    CHECK(f.entry(kFirst).unused_bytes == 0x20);
}

TEST_CASE("heap: reallocate moves a block that cannot grow, copying its contents and freeing it") {
    HeapFixture f;
    const xmem::GuestAddr heap = make_process_heap(f);
    const xmem::GuestAddr p = x::allocate(heap, 0, 0x20);   // 3 units
    const xmem::GuestAddr q = x::allocate(heap, 0, 0x20);   // right after it: p cannot grow
    REQUIRE(q == p + 0x30);
    f.at<uint32_t>(p) = 0x11111111;
    f.at<uint32_t>(p + 0x1C) = 0x22222222;
    f.kernel.calls.clear();
    const xmem::GuestAddr moved = x::reallocate(heap, 0, p, 0x100);
    CHECK(moved == q + 0x30);
    CHECK(f.at<uint32_t>(moved) == 0x11111111u);
    CHECK(f.at<uint32_t>(moved + 0x1C) == 0x22222222u);
    // One lock for the whole move: the nested allocate and free get HEAP_NO_SERIALIZE.
    CHECK(f.kernel.calls == std::vector<std::string>{"enter 0x00600610", "leave 0x00600610"});
    const xmem::GuestAddr head = x::free_list(heap, 3);
    CHECK(x::list_at(head).flink == p - 0x10 + 8);   // the old block, on list 3
}

TEST_CASE("heap: reallocate gives a virtual block's tail pages back") {
    HeapFixture f;
    const xmem::GuestAddr heap = make_process_heap(f);
    const xmem::GuestAddr p = x::allocate(heap, 0, 0x100000);
    REQUIRE(p == 0x00700030u);
    f.kernel.calls.clear();
    CHECK(x::reallocate(heap, 0, p, 0x80000) == p);
    CHECK(f.kernel.calls == std::vector<std::string>{"enter 0x00600610", "free 0x00781000 0x00080000 0x00008000",
                                                     "leave 0x00600610"});
    CHECK(f.at<uint32_t>(0x00700018) == 0x81000u);   // committed
    CHECK(x::block_size(heap, 0, p) == 0x80000u);
}

TEST_CASE("heap: reallocate refuses a null pointer and a size past 0x7FFFFFFF, and returns a free block unchanged") {
    HeapFixture f;
    const xmem::GuestAddr heap = make_process_heap(f);
    CHECK(x::reallocate(heap, 0, 0, 0x10) == 0u);
    const xmem::GuestAddr p = x::allocate(heap, 0, 0x10);
    CHECK(x::reallocate(heap, 0, p, 0x80000000) == 0u);
    REQUIRE(x::free_block(heap, 0, p) == 1);
    CHECK(x::reallocate(heap, 0, p, 0x40) == p);
}

TEST_CASE("heap: the XAPI wrappers over the process heap") {
    HeapFixture f;
    const xmem::GuestAddr heap = make_process_heap(f);
    f.at<uint32_t>(kFirst + 0x10) = 0xDEADBEEF;
    const xmem::GuestAddr p = x::local_alloc(0x40, 0x10);   // LMEM_ZEROINIT
    CHECK(p == kFirst + 0x10);
    CHECK(f.at<uint32_t>(p) == 0u);
    CHECK(x::local_free(p) == 0u);                           // 0 when freed
    const xmem::GuestAddr q = x::local_alloc(0, 0x10);
    CHECK(x::heap_free(heap, 0, q) == 1u);
    // HeapDestroy of another heap releases its reservation; of the process heap, it stops (spec M11-D4).
    const xmem::GuestAddr other = x::create_heap(x::kHeapGrowable, 0, 0x10000, 0x1000, 0, kParameters);
    REQUIRE(other == 0x00700000u);
    CHECK(x::heap_destroy(other) == 1u);
    CHECK(f.kernel.reservations().size() == 1u);
    CHECK(test_support::stop_message([&] { x::heap_destroy(heap); }).find("RtlDestroyHeap: the process heap") !=
          std::string::npos);
}

TEST_CASE("heap: reallocate shrinking the segment's last block frees the tail as the new last block") {
    HeapFixture f;
    const xmem::GuestAddr heap = make_process_heap(f);
    const xmem::GuestAddr p = x::allocate(heap, 0, 0x960);   // all 0x98 units, LAST_ENTRY
    REQUIRE(f.entry(kFirst).flags == (x::kEntryBusy | x::kEntryLastEntry));
    CHECK(x::reallocate(heap, 0, p, 0x100) == p);   // 0x11 units
    CHECK(f.entry(kFirst).size == 0x11);
    CHECK(f.entry(kFirst).flags == x::kEntryBusy);
    CHECK(f.entry(kFirst).unused_bytes == 0x10);
    const xmem::GuestAddr split = kFirst + 0x110;
    CHECK(f.entry(split).size == 0x87);
    CHECK(f.entry(split).previous_size == 0x11);
    CHECK(f.entry(split).flags == x::kEntryLastEntry);
    CHECK(x::segment_at(kProcess + 0x630).last_entry_in_segment == split);
    CHECK(list_blocks(heap, 0) == std::vector<xmem::GuestAddr>{split});
    CHECK(x::heap_at(heap).total_free_size == 0x87u);
}

TEST_CASE("heap: reallocate frees a tail followed by a busy block on its own small list") {
    HeapFixture f;
    const xmem::GuestAddr heap = make_process_heap(f);
    const xmem::GuestAddr p = x::allocate(heap, 0, 0x100);   // 0x11 units
    const xmem::GuestAddr q = x::allocate(heap, 0, 0x10);    // right after it
    REQUIRE(q == kFirst + 0x120);
    CHECK(x::reallocate(heap, 0, p, 0x40) == p);   // 5 units: 0xC cut off
    const xmem::GuestAddr split = kFirst + 0x50;
    CHECK(f.entry(split).size == 0xC);
    CHECK(f.entry(split).previous_size == 5);
    CHECK(f.entry(split).flags == 0);
    CHECK(f.entry(q - 0x10).previous_size == 0xC);
    CHECK(list_blocks(heap, 0xC) == std::vector<xmem::GuestAddr>{split});
    CHECK(x::heap_at(heap).free_lists_in_use[0] == (1u << 0xC));
    CHECK(x::heap_at(heap).total_free_size == 0x91u);   // 0x85 after q, and the 0xC
}

TEST_CASE("heap: reallocate re-splits a tail merged past 0xFF00 units") {
    HeapFixture f;
    // A heap whose whole 2 MB reserve is committed: 0xFF00 units at kFirst, 0xFF00 after it, then 0x198, the last.
    const xmem::GuestAddr heap = x::create_heap(x::kHeapGrowable, 0, 0x200000, 0x200000, 0, kParameters);
    REQUIRE(heap == kProcess);
    const xmem::GuestAddr second = kFirst + 0xFF000, third = kFirst + 0x1FE000;
    // 0xFF00 units exactly: list 0's first block that big is the second one (it went in before kFirst's).
    const xmem::GuestAddr p = x::allocate(heap, 0, 0xFEFF0);
    REQUIRE(p == second + 0x10);
    REQUIRE(x::heap_at(heap).total_free_size == 0x10098u);

    // Down to 0x11 units: 0xFEEF are cut off and merged with the 0x198 after them, 0x10087 units, re-inserted as
    // 0xFF00 + 0x187; the second piece keeps the merged block's LAST_ENTRY.
    CHECK(x::reallocate(heap, 0, p, 0x100) == p);
    CHECK(f.entry(second).size == 0x11);
    const xmem::GuestAddr split = second + 0x110, piece = split + 0xFF000;
    CHECK(f.entry(split).size == 0xFF00);
    CHECK(f.entry(split).previous_size == 0x11);
    CHECK(f.entry(split).flags == 0);
    CHECK(f.entry(piece).size == 0x187);
    CHECK(f.entry(piece).previous_size == 0xFF00);
    CHECK(f.entry(piece).flags == x::kEntryLastEntry);
    CHECK(piece != third);
    CHECK(list_blocks(heap, 0) == std::vector<xmem::GuestAddr>{piece, split, kFirst});
    CHECK(x::heap_at(heap).total_free_size == 0x1FF87u);   // 0xFF00 + 0xFF00 + 0x187
}

TEST_CASE("heap: reallocate returns 0 and keeps the block when the new block cannot be had") {
    HeapFixture f;
    const xmem::GuestAddr heap = make_process_heap(f);
    const xmem::GuestAddr p = x::allocate(heap, 0, 0x20);
    x::allocate(heap, 0, 0x20);   // after it: p cannot grow in place
    f.kernel.calls.clear();
    // 0x100000 bytes is past the virtual-memory threshold: a virtual block, which the kernel refuses.
    f.kernel.fail_next_allocate = FakeKernel::kNoMemory;
    CHECK(x::reallocate(heap, 0, p, 0x100000) == 0u);
    CHECK(f.kernel.calls == std::vector<std::string>{"enter 0x00600610",
                                                     "allocate 0x00000000 0x00100030 0x00801000 0x00000004",
                                                     "leave 0x00600610"});
    CHECK(f.entry(kFirst).size == 3);
    CHECK(f.entry(kFirst).flags == x::kEntryBusy);
}

TEST_CASE("heap: reallocate with HEAP_REALLOC_IN_PLACE_ONLY fails rather than move") {
    HeapFixture f;
    const xmem::GuestAddr heap = make_process_heap(f);
    const xmem::GuestAddr p = x::allocate(heap, 0, 0x20);
    x::allocate(heap, 0, 0x20);
    f.kernel.calls.clear();
    CHECK(x::reallocate(heap, x::kHeapReallocInPlaceOnly, p, 0x100) == 0u);
    CHECK(f.kernel.calls == std::vector<std::string>{"enter 0x00600610", "leave 0x00600610"});
    CHECK(f.entry(kFirst).size == 3);
}

TEST_CASE("heap: reallocate moves a growing virtual block to a new one, with its settable value") {
    HeapFixture f;
    const xmem::GuestAddr heap = make_process_heap(f);
    const xmem::GuestAddr p = x::allocate(heap, 0, 0x100000);   // a reservation of 0x101000 at 0x00700000
    REQUIRE(p == 0x00700030u);
    f.at<uint32_t>(0x0070000C) = 0xFEEDF00D;   // the settable value, in the extra area at the reservation's +8
    f.at<uint32_t>(p) = 0x11111111;
    f.at<uint32_t>(p + 0xFFFFC) = 0x22222222;   // the old size's last dword
    f.kernel.calls.clear();
    // 0x180000 bytes: the next reservation is at the next 64 KB boundary, 0x00810000. The nested allocate gets
    // HEAP_SETTABLE_USER_VALUE (0x100) and the lock's HEAP_NO_SERIALIZE, so MEM_NOZERO.
    const xmem::GuestAddr moved = x::reallocate(heap, 0, p, 0x180000);
    CHECK(moved == 0x00810030u);
    CHECK(f.kernel.calls == std::vector<std::string>{"enter 0x00600610",
                                                     "allocate 0x00000000 0x00180030 0x00801000 0x00000004",
                                                     "free 0x00700000 0x00000000 0x00008000", "leave 0x00600610"});
    CHECK(f.at<uint32_t>(0x0081000C) == 0xFEEDF00Du);
    CHECK(f.at<uint32_t>(moved) == 0x11111111u);
    CHECK(f.at<uint32_t>(moved + 0xFFFFC) == 0x22222222u);
    CHECK(x::block_size(heap, 0, moved) == 0x180000u);
    CHECK(x::heap_at(heap).virtual_allocd_blocks.flink == 0x00810000u);
}
