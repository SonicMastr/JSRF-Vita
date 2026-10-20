// The CRT's heap front end and XAPI's virtual memory (spec M11 §4 items 8-9), over a process heap made by create_heap
// on the fake kernel.
#include <doctest/doctest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "crt/malloc.h"
#include "heap_fixture.h"
#include "xapi/virtual_memory.h"

namespace crt = game::crt;
namespace x = game::xapi;
using test_support::FakeKernel;
using test_support::HeapFixture;

namespace {

constexpr xmem::GuestAddr kProcess = 0x00600000;
constexpr xmem::GuestAddr kFirst = kProcess + 0x680;
constexpr xmem::GuestAddr kParameters = 0x00230000;

void make_process_heap(HeapFixture& f) {
    for (uint32_t i = 0; i < 0x30; i += 4) f.at<uint32_t>(kParameters + i) = 0;
    f.at<uint32_t>(kParameters) = 0x30;
    REQUIRE(x::create_heap(x::kHeapGrowable, 0, 0x100000, 0x1000, 0, kParameters) == kProcess);
    f.at<uint32_t>(x::kProcessHeap) = kProcess;
    f.kernel.calls.clear();
}

}  // namespace

TEST_CASE("crt: malloc rounds to 16 bytes, so _msize reports the rounded size; free ignores a null pointer") {
    HeapFixture f;
    make_process_heap(f);
    const xmem::GuestAddr p = crt::malloc(20);
    CHECK(p == kFirst + 0x10);
    CHECK(crt::msize(p) == 32u);              // 20 rounded to 32 by _heap_alloc
    CHECK(f.entry(kFirst).unused_bytes == 0x10);
    const xmem::GuestAddr empty = crt::malloc(0);   // 1 byte, rounded to 16
    CHECK(crt::msize(empty) == 16u);
    CHECK(crt::malloc(0xFFFFFFF0) == 0u);           // above 0xFFFFFFE0
    crt::free(0);
    crt::free(p);
    CHECK(x::list_at(x::free_list(kProcess, 3)).flink == kFirst + 8);
}

TEST_CASE("crt: realloc is malloc for a null pointer, free for a size of 0, and does not round") {
    HeapFixture f;
    make_process_heap(f);
    const xmem::GuestAddr p = crt::realloc(0, 20);
    CHECK(p == kFirst + 0x10);
    CHECK(crt::msize(p) == 32u);
    const xmem::GuestAddr q = crt::realloc(p, 100);   // grows in place into the free block after it
    CHECK(q == p);
    CHECK(crt::msize(q) == 100u);                     // not rounded
    CHECK(crt::realloc(q, 0) == 0u);
    CHECK(f.entry(kFirst).flags == x::kEntryLastEntry);   // freed and merged back
}

TEST_CASE("crt: _calloc_crt zeroes count * size bytes, unrounded") {
    HeapFixture f;
    make_process_heap(f);
    f.at<uint32_t>(kFirst + 0x10) = 0xDEADBEEF;
    const xmem::GuestAddr p = crt::calloc_crt(3, 10);
    CHECK(p == kFirst + 0x10);
    CHECK(crt::msize(p) == 30u);
    CHECK(f.at<uint32_t>(p) == 0u);
    CHECK(crt::calloc_crt(0x10000, 0x10000) != 0u);   // the product wraps to 0, which counts as 1
}

TEST_CASE("xapi: VirtualAlloc and VirtualFree over the kernel, with XAPI's last error on failure") {
    HeapFixture f;
    const xmem::GuestAddr base = x::virtual_alloc(0, 0x10000, 0x3000, 4);
    CHECK(base == HeapFixture::kKernelLow);
    CHECK(f.kernel.committed(base + 0xF000));
    CHECK(x::virtual_free(base, 0x1000, 0x8000) == 0u);   // MEM_RELEASE with a size: refused first
    CHECK(f.kernel.last_error == 87u);                     // ERROR_INVALID_PARAMETER
    CHECK(f.kernel.calls.back() == "set_last_nt_error 0xC000000D");
    CHECK(x::virtual_free(base, 0, 0x8000) == 1u);
    CHECK(f.kernel.reservations().empty());
    f.kernel.fail_next_allocate = FakeKernel::kNoMemory;
    CHECK(x::virtual_alloc(0, 0x10000, 0x3000, 4) == 0u);
    CHECK(f.kernel.last_error == 8u);                      // ERROR_NOT_ENOUGH_MEMORY
}

TEST_CASE("crt: the small-block heap and the new handler stop the program (spec M11-D4)") {
    using test_support::stop_message;
    HeapFixture f;
    make_process_heap(f);
    const xmem::GuestAddr p = crt::malloc(0x20);
    f.at<uint32_t>(crt::kActiveHeap) = 3;   // __active_heap: the small-block heap
    CHECK(stop_message([&] { crt::free(p); }).find("_free: the small-block heap") != std::string::npos);
    CHECK(stop_message([&] { crt::realloc(p, 0x40); }).find("_realloc: the small-block heap") != std::string::npos);
    CHECK(stop_message([&] { crt::msize(p); }).find("_msize: the small-block heap") != std::string::npos);
    f.at<uint32_t>(crt::kActiveHeap) = 0;
    // A failed allocation with a new-handler mode: 0x100000 bytes is a virtual block, which the kernel refuses.
    f.kernel.fail_next_allocate = FakeKernel::kNoMemory;
    CHECK(stop_message([&] { crt::nh_malloc(0x100000, 1); }).find("__nh_malloc: the new handler") !=
          std::string::npos);
}

namespace {
std::vector<xmem::GuestAddr> g_kept;
bool keep_every_block(xmem::GuestAddr pointer) {
    g_kept.push_back(pointer);
    return true;
}
}  // namespace

TEST_CASE("M19-D4: with a free filter set, free hands the block to it and leaves it allocated; unset, free frees") {
    HeapFixture f;
    make_process_heap(f);
    const xmem::GuestAddr p = crt::malloc(20);
    REQUIRE(p == kFirst + 0x10);
    g_kept.clear();
    crt::set_free_filter(&keep_every_block);
    crt::free(p);
    crt::free(0);   // a null pointer is still ignored before the filter
    crt::set_free_filter(nullptr);
    CHECK(g_kept == std::vector<xmem::GuestAddr>{p});
    CHECK(crt::msize(p) == 32u);                   // still allocated
    CHECK(f.entry(kFirst).flags != x::kEntryLastEntry);
    crt::free(p);                                  // the host frees it later, with no filter in the way
    CHECK(f.entry(kFirst).flags == x::kEntryLastEntry);   // freed and merged back
}
