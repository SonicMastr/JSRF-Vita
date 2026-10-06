// XAPILIB's heap: RtlReAllocateHeap and the XAPI wrappers (spec M11 §4 item 7), on a process heap made by create_heap.
#include <doctest/doctest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "heap_fixture.h"

namespace x = game::xapi;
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
    CHECK(x::heap_destroy(heap) == 1u);
    CHECK(f.kernel.reservations().empty());
}
