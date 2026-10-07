// The virtual-memory bookkeeping of a platform that cannot reserve address space without memory behind it, the PS Vita
// (spec M13 §3, M15; libs/xplat/src/common/vm_book.h). It is pure bookkeeping over addresses, so it is tested here
// with made-up addresses and no memory at all.
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <vector>

#include "common/vm_book.h"

namespace {

constexpr size_t kPage = 4096;
constexpr uintptr_t kBase = 0x81000000;   // where the Vita's user memory blocks live, for realism only

xplat_vm_region query(const xplat::VmBook& book, uintptr_t address) {
    xplat_vm_region r{};
    REQUIRE(book.query(address, &r));
    return r;
}

}  // namespace

TEST_CASE("a reservation queries as one reserved run until pages are committed") {
    xplat::VmBook book(kPage);
    REQUIRE(book.add(kBase, 16 * kPage, XPLAT_VM_READ | XPLAT_VM_WRITE));
    const xplat_vm_region r = query(book, kBase + 3 * kPage + 12);
    CHECK(r.base == reinterpret_cast<void*>(kBase + 3 * kPage));   // from the queried page to the run's end
    CHECK(r.size == 13 * kPage);
    CHECK(r.allocation_base == reinterpret_cast<void*>(kBase));
    CHECK(r.state == XPLAT_VM_RESERVED);
    CHECK(r.prot == XPLAT_VM_NOACCESS);
    CHECK(r.allocation_prot == (XPLAT_VM_READ | XPLAT_VM_WRITE));
    CHECK_FALSE(book.add(kBase + 15 * kPage, 4 * kPage, 0));   // overlaps the last page
    CHECK(book.add(kBase + 16 * kPage, kPage, 0));            // touching is fine
}

TEST_CASE("commit rounds out to whole pages, reports the pages that were not committed, and splits the runs") {
    xplat::VmBook book(kPage);
    REQUIRE(book.add(kBase, 8 * kPage, 0));
    std::vector<xplat::VmRange> fresh;
    // Bytes 0x1800 to 0x2800: pages 1 and 2, as NT rounds a range out.
    REQUIRE(book.commit(kBase + 0x1800, 0x1000, XPLAT_VM_READ | XPLAT_VM_WRITE, &fresh));
    REQUIRE(fresh.size() == 1);
    CHECK(fresh[0].base == kBase + kPage);
    CHECK(fresh[0].size == 2 * kPage);

    CHECK(query(book, kBase).state == XPLAT_VM_RESERVED);
    CHECK(query(book, kBase).size == kPage);
    const xplat_vm_region committed = query(book, kBase + kPage);
    CHECK(committed.state == XPLAT_VM_COMMITTED);
    CHECK(committed.prot == (XPLAT_VM_READ | XPLAT_VM_WRITE));
    CHECK(committed.size == 2 * kPage);
    CHECK(query(book, kBase + 3 * kPage).size == 5 * kPage);

    // Committing pages 0-3 again: only 0 and 3 are new, in two runs. Committed pages keep their contents.
    fresh.clear();
    REQUIRE(book.commit(kBase, 4 * kPage, XPLAT_VM_READ | XPLAT_VM_WRITE, &fresh));
    REQUIRE(fresh.size() == 2);
    CHECK(fresh[0].base == kBase);
    CHECK(fresh[0].size == kPage);
    CHECK(fresh[1].base == kBase + 3 * kPage);
    CHECK(fresh[1].size == kPage);
}

TEST_CASE("commit, decommit and protect refuse ranges outside one reservation") {
    xplat::VmBook book(kPage);
    REQUIRE(book.add(kBase, 4 * kPage, 0));
    REQUIRE(book.add(kBase + 4 * kPage, 4 * kPage, 0));
    std::vector<xplat::VmRange> fresh;
    CHECK_FALSE(book.commit(kBase + 3 * kPage, 2 * kPage, XPLAT_VM_READ, &fresh));   // spans two reservations
    CHECK_FALSE(book.commit(kBase + 8 * kPage, kPage, XPLAT_VM_READ, &fresh));       // in none
    CHECK_FALSE(book.decommit(kBase - kPage, kPage));
    int old = -1;
    CHECK_FALSE(book.protect(kBase, kPage, XPLAT_VM_READ, &old));   // not committed: NT refuses too
    CHECK(fresh.empty());
}

TEST_CASE("decommit returns pages to reserved, and committing them again reports them fresh") {
    xplat::VmBook book(kPage);
    REQUIRE(book.add(kBase, 4 * kPage, 0));
    std::vector<xplat::VmRange> fresh;
    REQUIRE(book.commit(kBase, 4 * kPage, XPLAT_VM_READ | XPLAT_VM_WRITE, &fresh));
    REQUIRE(book.decommit(kBase + kPage, kPage));
    CHECK(query(book, kBase + kPage).state == XPLAT_VM_RESERVED);
    CHECK(query(book, kBase).size == kPage);
    fresh.clear();
    REQUIRE(book.commit(kBase, 4 * kPage, XPLAT_VM_READ | XPLAT_VM_WRITE, &fresh));
    REQUIRE(fresh.size() == 1);   // the decommitted page reads as zero again: the caller clears it
    CHECK(fresh[0].base == kBase + kPage);
}

TEST_CASE("protect changes committed pages and gives the first page's old protection") {
    xplat::VmBook book(kPage);
    REQUIRE(book.add(kBase, 4 * kPage, 0));
    std::vector<xplat::VmRange> fresh;
    REQUIRE(book.commit(kBase, 2 * kPage, XPLAT_VM_READ | XPLAT_VM_WRITE, &fresh));
    REQUIRE(book.commit(kBase + 2 * kPage, 2 * kPage, XPLAT_VM_READ | XPLAT_VM_EXEC, &fresh));
    int old = -1;
    REQUIRE(book.protect(kBase + kPage, 2 * kPage, XPLAT_VM_READ, &old));
    CHECK(old == (XPLAT_VM_READ | XPLAT_VM_WRITE));
    CHECK(query(book, kBase).size == kPage);
    const xplat_vm_region r = query(book, kBase + kPage);
    CHECK(r.prot == XPLAT_VM_READ);
    CHECK(r.size == 2 * kPage);
    CHECK(query(book, kBase + 3 * kPage).prot == (XPLAT_VM_READ | XPLAT_VM_EXEC));
    CHECK(book.protect(kBase, kPage, XPLAT_VM_NOACCESS, nullptr));   // old_prot may be null
}

TEST_CASE("memory outside every reservation queries as free up to the next reservation") {
    xplat::VmBook book(kPage);
    REQUIRE(book.add(kBase + 8 * kPage, kPage, 0));
    const xplat_vm_region below = query(book, kBase + 5);
    CHECK(below.state == XPLAT_VM_FREE);
    CHECK(below.base == reinterpret_cast<void*>(kBase));
    CHECK(below.size == 8 * kPage);
    CHECK(below.allocation_base == nullptr);
    const xplat_vm_region above = query(book, kBase + 9 * kPage);
    CHECK(above.state == XPLAT_VM_FREE);
    CHECK(above.size > 0);
}

TEST_CASE("remove forgets a whole reservation by its base only") {
    xplat::VmBook book(kPage);
    REQUIRE(book.add(kBase, 4 * kPage, 0));
    size_t size = 0;
    CHECK_FALSE(book.remove(kBase + kPage, &size));   // not a reservation's base
    REQUIRE(book.remove(kBase, &size));
    CHECK(size == 4 * kPage);
    CHECK(query(book, kBase).state == XPLAT_VM_FREE);
    CHECK_FALSE(book.remove(kBase, &size));
}
