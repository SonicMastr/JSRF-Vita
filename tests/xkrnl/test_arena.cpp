// The guest arena (spec M4b-D2; plan rulings R1, R2): address-ordered first fit over one reserved range, per-page
// bookkeeping, and NtQueryVirtualMemory's view answered from that bookkeeping alone.
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "arena.h"

using namespace xkrnl::detail;

namespace {

constexpr int kReadWrite = XPLAT_VM_READ | XPLAT_VM_WRITE;

// 16 MB of reserved address space for one arena, released at the end of the test.
struct TestRange {
    static constexpr size_t kBytes = size_t(16) << 20;
    void* base = xplat_vm_reserve(nullptr, kBytes, 1);
    TestRange() { REQUIRE(base != nullptr); }
    ~TestRange() { xplat_vm_release(base); }
    TestRange(const TestRange&) = delete;
    TestRange& operator=(const TestRange&) = delete;
    uintptr_t at(size_t offset) const { return uintptr_t(base) + offset; }
};

void* ptr(uintptr_t address) {
    return reinterpret_cast<void*>(address);
}

}  // namespace

TEST_CASE("the arena hands out the lowest free range that fits, with the requested alignment (spec M4b-D2)") {
    TestRange r;
    GuestArena a(r.at(0), TestRange::kBytes);
    const auto v1 = a.reserve(0x3000, 0x10000, ArenaKind::Virtual, kReadWrite);
    REQUIRE(v1);
    CHECK(*v1 == r.at(0));
    const auto m1 = a.reserve(0x1000, 0x1000, ArenaKind::Mm, kReadWrite);   // page alignment: right behind v1
    REQUIRE(m1);
    CHECK(*m1 == r.at(0x3000));
    // 64 KB alignment skips the rest of the first granule; 0x1800 bytes are rounded up to two pages.
    const auto v2 = a.reserve(0x1800, 0x10000, ArenaKind::Virtual, kReadWrite);
    REQUIRE(v2);
    CHECK(*v2 == r.at(0x10000));
    size_t released = 0;
    REQUIRE(a.release(*v1, ArenaKind::Virtual, &released));
    CHECK(released == 0x3000);
    const auto m2 = a.reserve(0x2000, 0x1000, ArenaKind::Mm, kReadWrite);   // the freed range is the lowest fit again
    REQUIRE(m2);
    CHECK(*m2 == r.at(0));
    CHECK_FALSE(a.release(*m2, ArenaKind::Virtual));        // the kind must match
    CHECK_FALSE(a.release(*m2 + 0x1000, ArenaKind::Mm));    // not the start of a block
    CHECK_FALSE(a.reserve(TestRange::kBytes, 0x1000, ArenaKind::Mm, kReadWrite));   // more than is free
}

TEST_CASE("reserve_at takes an exact free range and refuses one that is taken or leaves the arena") {
    TestRange r;
    GuestArena a(r.at(0), TestRange::kBytes);
    CHECK(a.reserve_at(r.at(0x20000), 0x10000, ArenaKind::Virtual, kReadWrite));
    CHECK_FALSE(a.reserve_at(r.at(0x28000), 0x1000, ArenaKind::Mm, kReadWrite));    // overlaps it
    CHECK_FALSE(a.reserve_at(r.at(TestRange::kBytes - 0x1000), 0x2000, ArenaKind::Virtual, kReadWrite));   // past the end
    CHECK_FALSE(a.reserve_at(r.at(0) - 0x10000, 0x1000, ArenaKind::Virtual, kReadWrite));   // before the start
    // First fit now finds the free run below the block too small and takes the one above it.
    const auto v = a.reserve(0x30000, 0x10000, ArenaKind::Virtual, kReadWrite);
    REQUIRE(v);
    CHECK(*v == r.at(0x30000));
    CHECK(a.contains(ptr(r.at(0))));
    CHECK(a.contains(ptr(r.at(TestRange::kBytes - 1))));
    CHECK_FALSE(a.contains(ptr(r.at(TestRange::kBytes))));
}

TEST_CASE("pages are committed and decommitted inside one block, and the query reports runs of equal pages") {
    TestRange r;
    GuestArena a(r.at(0), TestRange::kBytes);
    const auto v = a.reserve(0x10000, 0x10000, ArenaKind::Virtual, kReadWrite);
    REQUIRE(v);
    REQUIRE(a.commit(*v + 0x1000, 0x2000, kReadWrite, ArenaKind::Virtual));
    auto* bytes = static_cast<uint8_t*>(ptr(*v + 0x1000));
    bytes[0] = 7;        // committed and writable
    bytes[0x1FFF] = 9;

    xplat_vm_region q = a.query(ptr(*v + 0x10));
    CHECK(q.state == XPLAT_VM_RESERVED);
    CHECK(q.base == ptr(*v));
    CHECK(q.allocation_base == ptr(*v));
    CHECK(q.size == 0x1000);
    CHECK(q.allocation_prot == kReadWrite);
    q = a.query(ptr(*v + 0x1800));
    CHECK(q.state == XPLAT_VM_COMMITTED);
    CHECK(q.base == ptr(*v + 0x1000));
    CHECK(q.allocation_base == ptr(*v));
    CHECK(q.size == 0x2000);
    CHECK(q.prot == kReadWrite);
    q = a.query(ptr(*v + 0x3000));
    CHECK(q.state == XPLAT_VM_RESERVED);
    CHECK(q.size == 0xD000);   // to the end of the block, not beyond
    q = a.query(ptr(*v + 0x10000));   // free space behind the block, up to the end of the arena
    CHECK(q.state == XPLAT_VM_FREE);
    CHECK(q.allocation_base == nullptr);
    CHECK(q.base == ptr(*v + 0x10000));
    CHECK(q.size == TestRange::kBytes - 0x10000);

    REQUIRE(a.decommit(*v + 0x1000, 0x1000, ArenaKind::Virtual));
    CHECK(a.query(ptr(*v + 0x1000)).state == XPLAT_VM_RESERVED);
    REQUIRE(a.commit(*v + 0x1000, 0x1000, kReadWrite, ArenaKind::Virtual));
    CHECK(bytes[0] == 0);        // a decommitted page reads as zero when committed again
    CHECK(bytes[0x1FFF] == 9);   // the second page stayed committed
    CHECK_FALSE(a.commit(*v + 0xF000, 0x2000, kReadWrite, ArenaKind::Virtual));   // runs out of the block
    CHECK_FALSE(a.commit(*v, 0x1000, kReadWrite, ArenaKind::Mm));                 // the wrong kind
    CHECK_FALSE(a.commit(*v + 0x10000, 0x1000, kReadWrite, ArenaKind::Virtual));  // free space
}

TEST_CASE("protect changes committed pages only and reports the old protection") {
    TestRange r;
    GuestArena a(r.at(0), TestRange::kBytes);
    const auto v = a.reserve(0x4000, 0x10000, ArenaKind::Virtual, kReadWrite);
    REQUIRE(v);
    REQUIRE(a.commit(*v, 0x3000, kReadWrite, ArenaKind::Virtual));
    int old = -1;
    REQUIRE(a.protect(*v, 0x1000, XPLAT_VM_READ, &old));
    CHECK(old == kReadWrite);
    CHECK(a.page_protection(ptr(*v)) == XPLAT_VM_READ);
    CHECK(a.query(ptr(*v)).size == 0x1000);              // the run splits at the changed page
    CHECK(a.query(ptr(*v + 0x1000)).prot == kReadWrite);
    CHECK_FALSE(a.protect(*v + 0x2000, 0x2000, kReadWrite, nullptr));   // the fourth page is only reserved
    CHECK(a.page_protection(ptr(*v + 0x3000)) == -1);
}

TEST_CASE("a committed NOACCESS page splits a committed run (pre-flight P11)") {
    TestRange r;
    GuestArena a(r.at(0), TestRange::kBytes);
    const auto v = a.reserve(0x3000, 0x10000, ArenaKind::Virtual, kReadWrite);
    REQUIRE(v);
    REQUIRE(a.commit(*v, 0x3000, kReadWrite, ArenaKind::Virtual));
    REQUIRE(a.protect(*v + 0x1000, 0x1000, XPLAT_VM_NOACCESS, nullptr));
    const std::vector<ArenaRun> runs = a.committed_runs(ArenaKind::Virtual);
    REQUIRE(runs.size() == 2);
    CHECK(runs[0].base == *v);
    CHECK(runs[0].size == 0x1000);
    CHECK(runs[1].base == *v + 0x2000);
    CHECK(runs[1].size == 0x1000);
    CHECK(a.stats().committed == 0x3000);   // still committed, only not hashed
}

TEST_CASE("committed runs and the statistics follow the bookkeeping") {
    TestRange r;
    GuestArena a(r.at(0), TestRange::kBytes);
    const auto v1 = a.reserve(0x10000, 0x10000, ArenaKind::Virtual, kReadWrite);   // at 0
    const auto m = a.reserve(0x1000, 0x1000, ArenaKind::Mm, kReadWrite);          // at 0x10000
    const auto v2 = a.reserve(0x10000, 0x10000, ArenaKind::Virtual, kReadWrite);  // at 0x20000
    REQUIRE(v1);
    REQUIRE(m);
    REQUIRE(v2);
    CHECK(a.take_peak_step(0x10000));         // the peak passed one step...
    CHECK_FALSE(a.take_peak_step(0x100000));  // ...but not a 1 MB one
    REQUIRE(a.commit(*v1, 0x2000, kReadWrite, ArenaKind::Virtual));
    REQUIRE(a.commit(*v1 + 0x3000, 0x1000, kReadWrite, ArenaKind::Virtual));
    REQUIRE(a.commit(*m, 0x1000, kReadWrite, ArenaKind::Mm));
    REQUIRE(a.commit(*v2 + 0x8000, 0x1000, XPLAT_VM_READ, ArenaKind::Virtual));
    const std::vector<ArenaRun> virtual_runs = a.committed_runs(ArenaKind::Virtual);
    REQUIRE(virtual_runs.size() == 3);
    CHECK(virtual_runs[0].base == *v1);
    CHECK(virtual_runs[0].size == 0x2000);
    CHECK(virtual_runs[1].base == *v1 + 0x3000);
    CHECK(virtual_runs[1].size == 0x1000);
    CHECK(virtual_runs[2].base == *v2 + 0x8000);
    CHECK(virtual_runs[2].size == 0x1000);
    REQUIRE(a.committed_runs(ArenaKind::Mm).size() == 1);
    ArenaStats s = a.stats();
    CHECK(s.reserved == 0x21000);
    CHECK(s.committed == 0x5000);
    CHECK(s.largest_request == 0x10000);
    REQUIRE(a.release(*v1, ArenaKind::Virtual));
    s = a.stats();
    CHECK(s.reserved == 0x11000);
    CHECK(s.committed == 0x2000);
    CHECK(s.peak_reserved == 0x21000);
    CHECK(s.peak_committed == 0x5000);
}

TEST_CASE("freed neighbours merge into one free run, and pages given back read as zero (spec M4b-D2)") {
    TestRange r;
    GuestArena a(r.at(0), TestRange::kBytes);
    const auto block_a = a.reserve(0x10000, 0x10000, ArenaKind::Virtual, kReadWrite);
    const auto block_b = a.reserve(0x10000, 0x10000, ArenaKind::Virtual, kReadWrite);
    const auto block_c = a.reserve(0x10000, 0x10000, ArenaKind::Virtual, kReadWrite);
    REQUIRE(block_a);
    REQUIRE(block_b);
    REQUIRE(block_c);
    REQUIRE(*block_b == *block_a + 0x10000);
    REQUIRE(*block_c == *block_b + 0x10000);
    REQUIRE(a.commit(*block_b, 0x10000, kReadWrite, ArenaKind::Virtual));
    std::memset(ptr(*block_b), 0xAB, 0x10000);

    // The free gap in front of B ends where B begins, and the one behind C runs to the end of the arena.
    REQUIRE(a.release(*block_a, ArenaKind::Virtual));
    REQUIRE(a.release(*block_c, ArenaKind::Virtual));
    xplat_vm_region gap = a.query(ptr(*block_a));
    CHECK(gap.state == XPLAT_VM_FREE);
    CHECK(gap.size == 0x10000);
    gap = a.query(ptr(*block_c));
    CHECK(gap.state == XPLAT_VM_FREE);
    CHECK(gap.size == TestRange::kBytes - 0x20000);

    // Releasing B joins both gaps with it: one free run again, so a request for all three blocks' space fits at A.
    REQUIRE(a.release(*block_b, ArenaKind::Virtual));
    CHECK(a.query(ptr(*block_a)).size == TestRange::kBytes);
    const auto again = a.reserve(0x30000, 0x10000, ArenaKind::Virtual, kReadWrite);
    REQUIRE(again);
    CHECK(*again == *block_a);

    // B's pages were decommitted when it was released, so they read as zero when committed again.
    REQUIRE(a.commit(*again, 0x30000, kReadWrite, ArenaKind::Virtual));
    const auto* bytes = static_cast<const uint8_t*>(ptr(*block_b));
    size_t nonzero = 0;
    for (size_t i = 0; i < 0x10000; ++i) nonzero += bytes[i] != 0;
    CHECK(nonzero == 0);
}

TEST_CASE("arena budget: the highest reserved end includes holes and survives release") {
    TestRange r;
    GuestArena arena(r.at(0), TestRange::kBytes);
    CHECK(arena.stats().peak_end_offset == 0);
    REQUIRE(arena.reserve_at(r.at(0), 0x10000, ArenaKind::Pool, kReadWrite));
    CHECK(arena.stats().peak_end_offset == 0x10000);
    REQUIRE(arena.reserve_at(r.at(0x500000), 0x3000, ArenaKind::Mm, kReadWrite));
    REQUIRE(arena.commit(r.at(0x501000), 0x1000, kReadWrite, ArenaKind::Mm));
    CHECK(arena.stats().peak_reserved == 0x3000);   // the existing counters exclude the fixed pool
    CHECK(arena.stats().peak_committed == 0x1000);
    CHECK(arena.stats().peak_end_offset == 0x503000);
    REQUIRE(arena.release(r.at(0x500000), ArenaKind::Mm));
    CHECK(arena.stats().reserved == 0);
    CHECK(arena.stats().committed == 0);
    CHECK(arena.stats().peak_end_offset == 0x503000);
}

TEST_CASE("over memory that is already committed, the arena commits for itself (jsrf.exe's image, spec M14-D1)") {
    // A committed range standing in for jsrf.exe's .arena section, holding stale bytes.
    TestRange r;
    REQUIRE(xplat_vm_commit(r.base, TestRange::kBytes, kReadWrite));
    std::memset(r.base, 0xAB, 0x30000);
    GuestArena a(r.at(0), TestRange::kBytes, ArenaBacking::Committed);

    // Pages no block has committed cannot be touched, as in a reservation.
    xplat_vm_region os{};
    REQUIRE(xplat_vm_query(r.base, &os));
    CHECK(os.prot == XPLAT_VM_NOACCESS);

    // Committed pages read as zero, whatever the memory held before.
    const auto block = a.reserve(0x20000, 0x10000, ArenaKind::Virtual, kReadWrite);
    REQUIRE(block);
    REQUIRE(a.commit(*block, 0x10000, kReadWrite, ArenaKind::Virtual));
    const auto* bytes = static_cast<const uint8_t*>(ptr(*block));
    size_t nonzero = 0;
    for (size_t i = 0; i < 0x10000; ++i) nonzero += bytes[i] != 0;
    CHECK(nonzero == 0);
    REQUIRE(xplat_vm_query(ptr(*block), &os));
    CHECK(os.prot == kReadWrite);
    CHECK(a.query(ptr(*block)).state == XPLAT_VM_COMMITTED);

    // Committing them again keeps what was written; a new protection takes effect.
    std::memset(ptr(*block), 0x5C, 0x1000);
    REQUIRE(a.commit(*block, 0x1000, XPLAT_VM_READ, ArenaKind::Virtual));
    CHECK(bytes[0] == 0x5C);
    REQUIRE(xplat_vm_query(ptr(*block), &os));
    CHECK(os.prot == XPLAT_VM_READ);

    // Decommitted pages lose access again and read as zero when committed next.
    REQUIRE(a.decommit(*block, 0x10000, ArenaKind::Virtual));
    REQUIRE(xplat_vm_query(ptr(*block), &os));
    CHECK(os.prot == XPLAT_VM_NOACCESS);
    CHECK(a.query(ptr(*block)).state == XPLAT_VM_RESERVED);
    REQUIRE(a.commit(*block, 0x1000, kReadWrite, ArenaKind::Virtual));
    CHECK(bytes[0] == 0);

    // A released block's committed pages lose access too.
    REQUIRE(a.release(*block, ArenaKind::Virtual));
    REQUIRE(xplat_vm_query(ptr(*block), &os));
    CHECK(os.prot == XPLAT_VM_NOACCESS);
}
