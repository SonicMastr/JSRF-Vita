#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <algorithm>
#include <cstring>
#include <string>

#include "kernel_fixture.h"
#include "kernel_state.h"
#include "mm_constants.h"

using namespace xkrnl;

namespace {
bool below_2gb(PVOID p, size_t size) {
    return uint64_t(p) + size <= 0x80000000u;
}
}  // namespace

TEST_CASE("NtAllocateVirtualMemory reserves and commits below 2 GB, and NtFreeVirtualMemory releases it") {
    KernelFixture f;
    PVOID base = 0;
    SIZE_T size = 100000;
    REQUIRE(NtAllocateVirtualMemory(g(&base), 0, g(&size), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    REQUIRE(base != 0);
    CHECK(size == 102400);   // rounded up to whole 4 KB pages
    CHECK(below_2gb(base, size));
    std::memset(xmem::host<void>(base), 0xAB, size);   // committed and writable

    MEMORY_BASIC_INFORMATION info{};
    REQUIRE(NtQueryVirtualMemory(base, g(&info)) == STATUS_SUCCESS);
    CHECK(info.BaseAddress == base);
    CHECK(info.AllocationBase == base);
    CHECK(info.State == MEM_COMMIT);
    CHECK(info.Protect == PAGE_READWRITE);
    CHECK(info.Type == MEM_PRIVATE);
    CHECK(info.RegionSize == 102400);

    PVOID release = base;
    SIZE_T release_size = 0;
    REQUIRE(NtFreeVirtualMemory(g(&release), g(&release_size), MEM_RELEASE) == STATUS_SUCCESS);
    CHECK(release_size == 102400);
    REQUIRE(NtQueryVirtualMemory(base, g(&info)) == STATUS_SUCCESS);
    CHECK(info.State == MEM_FREE);
}

TEST_CASE("arena budget: kernel peaks include the fixed pool and report the exclusive guest end") {
    KernelFixture f;
    auto usage = f.kernel->arena_usage();
    CHECK(usage.peak_reserved_bytes == size_t(32) << 20);
    CHECK(usage.peak_committed_bytes == size_t(32) << 20);
    CHECK(usage.peak_end == 0x04000000);
    // Reserve above a hole so the high-water address differs from the sum, at a non-zero xmem base.
    PVOID base = 0x05000000;
    SIZE_T size = 0x2000;
    REQUIRE(NtAllocateVirtualMemory(g(&base), 0, g(&size), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    usage = f.kernel->arena_usage();
    CHECK(usage.peak_reserved_bytes == (size_t(32) << 20) + 0x2000);
    CHECK(usage.peak_committed_bytes == (size_t(32) << 20) + 0x2000);
    CHECK(usage.peak_end == 0x05002000);
    size = 0;
    REQUIRE(NtFreeVirtualMemory(g(&base), g(&size), MEM_RELEASE) == STATUS_SUCCESS);
    usage = f.kernel->arena_usage();
    CHECK(usage.peak_reserved_bytes == (size_t(32) << 20) + 0x2000);
    CHECK(usage.peak_committed_bytes == (size_t(32) << 20) + 0x2000);
    CHECK(usage.peak_end == 0x05002000);
}

TEST_CASE("the kernel reports committed virtual memory by guest address (lockstep's heap region, spec M14-D2)") {
    KernelFixture f;
    PVOID base = 0;
    SIZE_T size = 0x3000;
    REQUIRE(NtAllocateVirtualMemory(g(&base), 0, g(&size), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    bool found = false;
    for (const MemoryRun& run : f.kernel->committed_virtual_memory())
        found = found || (run.base == base && run.size == 0x3000);
    CHECK(found);   // the guest address the game holds, not the host one (above 4 GB on x64)
}

TEST_CASE("reservations follow the Xbox's 64 KB granularity, whatever the host's (spec M14-D1, D4)") {
    KernelFixture f;
    PVOID base = 0;
    SIZE_T size = 0x1000;
    REQUIRE(NtAllocateVirtualMemory(g(&base), 0, g(&size), MEM_RESERVE, PAGE_READWRITE) == STATUS_SUCCESS);
    CHECK(base % 0x10000 == 0);
    // An address inside a reservation request is rounded down to 64 KB, as on the Xbox.
    PVOID free_base = base;
    SIZE_T free_size = 0;
    REQUIRE(NtFreeVirtualMemory(g(&free_base), g(&free_size), MEM_RELEASE) == STATUS_SUCCESS);
    PVOID at = base + 0x1234;
    SIZE_T at_size = 0x1000;
    REQUIRE(NtAllocateVirtualMemory(g(&at), 0, g(&at_size), MEM_RESERVE, PAGE_READWRITE) == STATUS_SUCCESS);
    CHECK(at == base);
}

TEST_CASE("a kernel on committed arena memory zeroes what it commits and takes access away from what it frees") {
    // jsrf.exe's arena is image memory, committed before the kernel starts (spec M14-D1, ArenaBacking::Committed).
    test_support::GuestBlock block;
    GuestArenaRange arena = block.arena();
    REQUIRE(xplat_vm_commit(arena.base, arena.size, XPLAT_VM_READ | XPLAT_VM_WRITE));
    std::memset(arena.base, 0xCD, arena.size);   // stale bytes: a commit must still read as zeros
    arena.committed = true;
    Config config;
    config.arena = arena;
    Kernel kernel(std::move(config), HostHooks{});
    kernel.make_current();

    PVOID base = 0;
    SIZE_T size = 0x2000;
    REQUIRE(NtAllocateVirtualMemory(g(&base), 0, g(&size), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    const auto* bytes = xmem::host<const uint8_t>(base);
    CHECK(std::all_of(bytes, bytes + 0x2000, [](uint8_t b) { return b == 0; }));
    std::memset(xmem::host<void>(base), 0x5A, 0x2000);   // writable

    PVOID release = base;
    SIZE_T release_size = 0;
    REQUIRE(NtFreeVirtualMemory(g(&release), g(&release_size), MEM_RELEASE) == STATUS_SUCCESS);
    xplat_vm_region region{};
    REQUIRE(xplat_vm_query(bytes, &region));
    CHECK(region.prot == XPLAT_VM_NOACCESS);   // freed: a stray access faults, as on reserved memory

    PVOID again = 0;
    SIZE_T again_size = 0x2000;
    REQUIRE(NtAllocateVirtualMemory(g(&again), 0, g(&again_size), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) ==
            STATUS_SUCCESS);
    const auto* fresh = xmem::host<const uint8_t>(again);
    CHECK(std::all_of(fresh, fresh + 0x2000, [](uint8_t b) { return b == 0; }));   // the 0x5A bytes are gone
}

TEST_CASE("pages are committed inside a reservation and decommitted again") {
    KernelFixture f;
    PVOID base = 0;
    SIZE_T size = 0x100000;
    REQUIRE(NtAllocateVirtualMemory(g(&base), 0, g(&size), MEM_RESERVE, PAGE_NOACCESS) == STATUS_SUCCESS);
    PVOID commit = base + 0x3456;
    SIZE_T commit_size = 0x1000;
    REQUIRE(NtAllocateVirtualMemory(g(&commit), 0, g(&commit_size), MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    CHECK(commit == base + 0x3000);   // rounded down to its page
    CHECK(commit_size == 0x2000);                            // 0x3456 + 0x1000 ends inside the second page
    xmem::host<uint8_t>(commit)[0] = 1;

    PVOID decommit = commit;
    SIZE_T decommit_size = commit_size;
    REQUIRE(NtFreeVirtualMemory(g(&decommit), g(&decommit_size), MEM_DECOMMIT) == STATUS_SUCCESS);
    MEMORY_BASIC_INFORMATION info{};
    REQUIRE(NtQueryVirtualMemory(commit, g(&info)) == STATUS_SUCCESS);
    CHECK(info.State == MEM_RESERVE);

    PVOID middle = base + 0x10000;
    SIZE_T zero = 0;
    CHECK(NtFreeVirtualMemory(g(&middle), g(&zero), MEM_RELEASE) == STATUS_FREE_VM_NOT_AT_BASE);
    PVOID start = base;
    CHECK(NtFreeVirtualMemory(g(&start), g(&zero), MEM_RELEASE) == STATUS_SUCCESS);
    CHECK(zero == 0x100000);   // the whole reservation, reported back
}

TEST_CASE("NtProtectVirtualMemory returns the old protection; unsupported protections are refused") {
    KernelFixture f;
    PVOID base = 0;
    SIZE_T size = 0x2000;
    REQUIRE(NtAllocateVirtualMemory(g(&base), 0, g(&size), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    PVOID at = base;
    SIZE_T length = 0x1000;
    ULONG old = 0;
    REQUIRE(NtProtectVirtualMemory(g(&at), g(&length), PAGE_READONLY, g(&old)) == STATUS_SUCCESS);
    CHECK(old == PAGE_READWRITE);
    MEMORY_BASIC_INFORMATION info{};
    REQUIRE(NtQueryVirtualMemory(base, g(&info)) == STATUS_SUCCESS);
    CHECK(info.Protect == PAGE_READONLY);
    CHECK(info.RegionSize == 0x1000);   // only the first page changed

    PVOID more = 0;
    SIZE_T more_size = 0x1000;
    CHECK(NtAllocateVirtualMemory(g(&more), 0, g(&more_size), MEM_RESERVE | MEM_COMMIT, 0x08 /* PAGE_WRITECOPY */) ==
          STATUS_INVALID_PAGE_PROTECTION);
    PVOID release = base;
    SIZE_T zero = 0;
    CHECK(NtFreeVirtualMemory(g(&release), g(&zero), MEM_RELEASE) == STATUS_SUCCESS);
}

TEST_CASE("contiguous memory is aligned, sized in pages, identity-mapped and freed") {
    KernelFixture f;
    PVOID p = MmAllocateContiguousMemoryEx(5000, 0, 0xFFFFFFFF, 0x10000, PAGE_READWRITE | PAGE_WRITECOMBINE);
    REQUIRE(p != 0);
    CHECK(uintptr_t(p) % 0x10000 == 0);
    CHECK(below_2gb(p, 5000));
    CHECK(MmQueryAllocationSize(p) == 0x2000);
    CHECK(MmGetPhysicalAddress(p) == uintptr_t(p));
    std::memset(xmem::host<void>(p), 1, 5000);
    MmLockUnlockBufferPages(p, 5000, FALSE);   // no-ops: the host never pages memory out
    MmPersistContiguousMemory(p, 5000, TRUE);
    MmLockUnlockPhysicalPage(MmGetPhysicalAddress(p), FALSE);   // a no-op too: the allocation is unchanged
    CHECK(MmQueryAllocationSize(p) == 0x2000);
    CHECK(xmem::host<unsigned char>(p)[4999] == 1);
    MmFreeContiguousMemory(p);
    CHECK(MmQueryAllocationSize(p) == 0);

    PVOID q = MmAllocateContiguousMemory(100);
    REQUIRE(q != 0);
    CHECK(MmQueryAllocationSize(q) == 0x1000);
    MmFreeContiguousMemory(q);
}

TEST_CASE("the arena's block generation moves with every block made or freed, and only then") {
    // Spec M18-D4.1: xd3d8 remembers MmQueryAllocationSize's answers while this stays the same, so it must move with
    // every change that could change an answer, and may stay put across commits and protection changes.
    KernelFixture f;
    uint64_t seen = arena_block_generation();
    auto moved = [&seen] {
        const uint64_t now = arena_block_generation();
        const bool changed = now != seen;
        seen = now;
        return changed;
    };
    PVOID p = MmAllocateContiguousMemory(0x3000);
    REQUIRE(p != 0);
    CHECK(moved());
    CHECK(MmQueryAllocationSize(p) == 0x3000);
    CHECK_FALSE(moved());   // a query changes nothing
    MmSetAddressProtect(p, 0x1000, PAGE_READONLY);
    CHECK_FALSE(moved());   // nor does a protection change
    MmFreeContiguousMemory(p);
    CHECK(moved());
    PVOID base = 0;
    SIZE_T size = 0x10000;
    REQUIRE(NtAllocateVirtualMemory(g(&base), 0, g(&size), MEM_RESERVE, PAGE_READWRITE) == STATUS_SUCCESS);
    CHECK(moved());   // a reservation is a block too
    PVOID commit = base;
    SIZE_T commit_size = 0x1000;
    REQUIRE(NtAllocateVirtualMemory(g(&commit), 0, g(&commit_size), MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    CHECK_FALSE(moved());   // a commit inside it is not
    PVOID release = base;
    SIZE_T zero = 0;
    REQUIRE(NtFreeVirtualMemory(g(&release), g(&zero), MEM_RELEASE) == STATUS_SUCCESS);
    CHECK(moved());
    // A block freed and another made at the same address with another size: the generation has moved twice, so an
    // answer remembered with the first generation is never reused.
    PVOID a = MmAllocateContiguousMemory(0x1000);
    REQUIRE(a != 0);
    const uint64_t with_a = arena_block_generation();
    MmFreeContiguousMemory(a);
    PVOID b = MmAllocateContiguousMemory(0x5000);
    REQUIRE(b != 0);
    CHECK(arena_block_generation() != with_a);
    CHECK(MmQueryAllocationSize(b) == 0x5000);
    MmFreeContiguousMemory(b);
}

TEST_CASE("system memory and address protection") {
    KernelFixture f;
    PVOID p = MmAllocateSystemMemory(0x3000, PAGE_READWRITE);
    REQUIRE(p != 0);
    CHECK(below_2gb(p, 0x3000));
    CHECK(MmQueryAddressProtect(p) == PAGE_READWRITE);
    MmSetAddressProtect(p, 0x3000, PAGE_READONLY);
    CHECK(MmQueryAddressProtect(p) == PAGE_READONLY);
    CHECK(MmFreeSystemMemory(p, 0x3000) == 3);   // pages freed
}

TEST_CASE("pool blocks come from the low pool and remember their size") {
    KernelFixture f;
    PVOID p = ExAllocatePoolWithTag(100, 0x74736574);   // 'test'
    REQUIRE(p != 0);
    CHECK(below_2gb(p, 100));
    CHECK(ExQueryPoolBlockSize(p) == 100);
    PVOID q = ExAllocatePool(32);
    REQUIRE(q != 0);
    CHECK(q != p);
    ExFreePool(p);
    ExFreePool(q);
}

// ---- Fix round 1 -----------------------------------------------------------------------------------------------

TEST_CASE("MEM_COMMIT with a NULL base reserves and commits, as the game's heap relies on (0x00149E4A)") {
    KernelFixture f;
    PVOID base = 0;
    SIZE_T size = 0x80020;
    REQUIRE(NtAllocateVirtualMemory(g(&base), 0, g(&size), MEM_COMMIT | MEM_NOZERO, PAGE_READWRITE) == STATUS_SUCCESS);
    REQUIRE(base != 0);
    CHECK(size == 0x81000);
    CHECK(below_2gb(base, size));
    MEMORY_BASIC_INFORMATION info{};
    REQUIRE(NtQueryVirtualMemory(base, g(&info)) == STATUS_SUCCESS);
    CHECK(info.State == MEM_COMMIT);
    std::memset(xmem::host<void>(base), 0x5A, size);
    SIZE_T zero = 0;
    CHECK(NtFreeVirtualMemory(g(&base), g(&zero), MEM_RELEASE) == STATUS_SUCCESS);
}

TEST_CASE("page protections: cache modifiers are dropped, PAGE_GUARD is not implemented, other bits are invalid") {
    KernelFixture f;
    PVOID base = 0;
    SIZE_T size = 0x2000;
    REQUIRE(NtAllocateVirtualMemory(g(&base), 0, g(&size), MEM_RESERVE | MEM_COMMIT,
                                    PAGE_READWRITE | PAGE_NOCACHE | PAGE_WRITECOMBINE) == STATUS_SUCCESS);
    MEMORY_BASIC_INFORMATION info{};
    REQUIRE(NtQueryVirtualMemory(base, g(&info)) == STATUS_SUCCESS);
    CHECK(info.Protect == PAGE_READWRITE);

    PVOID refused = 0;
    SIZE_T refused_size = 0x1000;
    CHECK(NtAllocateVirtualMemory(g(&refused), 0, g(&refused_size), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE | PAGE_GUARD) ==
          STATUS_NOT_IMPLEMENTED);
    CHECK(NtAllocateVirtualMemory(g(&refused), 0, g(&refused_size), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE | 0x10000000) ==
          STATUS_INVALID_PAGE_PROTECTION);
    CHECK(refused == 0);

    PVOID at = base;
    SIZE_T length = 0x1000;
    ULONG old = 0;
    CHECK(NtProtectVirtualMemory(g(&at), g(&length), PAGE_READONLY | PAGE_GUARD, g(&old)) == STATUS_NOT_IMPLEMENTED);
    CHECK(NtProtectVirtualMemory(g(&at), g(&length), PAGE_READONLY | 0x10000000, g(&old)) == STATUS_INVALID_PAGE_PROTECTION);
    REQUIRE(NtQueryVirtualMemory(base, g(&info)) == STATUS_SUCCESS);
    CHECK(info.Protect == PAGE_READWRITE);   // untouched by the refused calls

    CHECK(MmAllocateSystemMemory(0x1000, PAGE_READWRITE | PAGE_GUARD) == 0);
    CHECK(MmAllocateContiguousMemoryEx(0x1000, 0, 0xFFFFFFFF, 0, PAGE_READWRITE | PAGE_GUARD) == 0);
    PVOID p = MmAllocateSystemMemory(0x1000, PAGE_READWRITE);
    REQUIRE(p != 0);
    MmSetAddressProtect(p, 0x1000, PAGE_READONLY | PAGE_GUARD);   // no-op
    CHECK(MmQueryAddressProtect(p) == PAGE_READWRITE);
    CHECK(MmFreeSystemMemory(p, 0x1000) == 1);

    SIZE_T zero = 0;
    CHECK(NtFreeVirtualMemory(g(&base), g(&zero), MEM_RELEASE) == STATUS_SUCCESS);
}

TEST_CASE("ZeroBits above 1 is not implemented; 0 and 1 are satisfied because everything is below 2 GB") {
    KernelFixture f;
    for (ULONG_PTR zero_bits : {ULONG_PTR(0), ULONG_PTR(1)}) {
        PVOID base = 0;
        SIZE_T size = 0x1000;
        REQUIRE(NtAllocateVirtualMemory(g(&base), zero_bits, g(&size), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) ==
                STATUS_SUCCESS);
        CHECK(below_2gb(base, size));
        SIZE_T release_size = 0;
        CHECK(NtFreeVirtualMemory(g(&base), g(&release_size), MEM_RELEASE) == STATUS_SUCCESS);
    }
    PVOID base = 0;
    SIZE_T size = 0x1000;
    CHECK(NtAllocateVirtualMemory(g(&base), 2, g(&size), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_NOT_IMPLEMENTED);
    CHECK(base == 0);
}

TEST_CASE("MEM_RELEASE of part of an allocation decommits those pages; the reservation stays until released whole") {
    KernelFixture f;
    PVOID base = 0;
    SIZE_T size = 0x10000;
    REQUIRE(NtAllocateVirtualMemory(g(&base), 0, g(&size), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);

    // What the game's realloc does (0x0014A2D6): release the tail of a block.
    PVOID tail = base + 0x8000;
    SIZE_T tail_size = 0x8000;
    CHECK(NtFreeVirtualMemory(g(&tail), g(&tail_size), MEM_RELEASE) == STATUS_SUCCESS);
    CHECK(tail == base + 0x8000);
    CHECK(tail_size == 0x8000);
    MEMORY_BASIC_INFORMATION info{};
    REQUIRE(NtQueryVirtualMemory(base + 0x8000, g(&info)) == STATUS_SUCCESS);
    CHECK(info.State == MEM_RESERVE);   // address space stays reserved
    REQUIRE(NtQueryVirtualMemory(base, g(&info)) == STATUS_SUCCESS);
    CHECK(info.State == MEM_COMMIT);
    CHECK(info.RegionSize == 0x8000);

    // A range that leaves the allocation is refused; size 0 away from the base is not a full release.
    PVOID outside = base + 0x8000;
    SIZE_T outside_size = 0x10000;
    CHECK(NtFreeVirtualMemory(g(&outside), g(&outside_size), MEM_RELEASE) == STATUS_MEMORY_NOT_ALLOCATED);
    PVOID middle = base + 0x2000;
    SIZE_T zero = 0;
    CHECK(NtFreeVirtualMemory(g(&middle), g(&zero), MEM_RELEASE) == STATUS_FREE_VM_NOT_AT_BASE);

    CHECK(NtFreeVirtualMemory(g(&base), g(&zero), MEM_RELEASE) == STATUS_SUCCESS);
    CHECK(zero == 0x10000);
}

TEST_CASE("MEM_DECOMMIT with size 0 decommits from the base to the end of the reservation") {
    KernelFixture f;
    PVOID base = 0;
    SIZE_T size = 0x10000;
    REQUIRE(NtAllocateVirtualMemory(g(&base), 0, g(&size), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    PVOID at = base + 0x4123;
    SIZE_T zero = 0;
    REQUIRE(NtFreeVirtualMemory(g(&at), g(&zero), MEM_DECOMMIT) == STATUS_SUCCESS);
    CHECK(at == base + 0x4000);
    CHECK(zero == 0xC000);
    MEMORY_BASIC_INFORMATION info{};
    REQUIRE(NtQueryVirtualMemory(base + 0x4000, g(&info)) == STATUS_SUCCESS);
    CHECK(info.State == MEM_RESERVE);
    REQUIRE(NtQueryVirtualMemory(base, g(&info)) == STATUS_SUCCESS);
    CHECK(info.State == MEM_COMMIT);
    CHECK(info.RegionSize == 0x4000);
    zero = 0;
    CHECK(NtFreeVirtualMemory(g(&base), g(&zero), MEM_RELEASE) == STATUS_SUCCESS);
}

TEST_CASE("ranges that reach 2 GB or wrap around 32 bits are refused") {
    KernelFixture f;
    PVOID base = PVOID(0x00400800);
    SIZE_T huge = 0xFFFFFFFF;
    CHECK(NtAllocateVirtualMemory(g(&base), 0, g(&huge), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_INVALID_PARAMETER);
    huge = 0xFFFFFFFF;
    CHECK(NtAllocateVirtualMemory(g(&base), 0, g(&huge), MEM_COMMIT, PAGE_READWRITE) == STATUS_INVALID_PARAMETER);
    huge = 0xFFFFFFFF;
    CHECK(NtFreeVirtualMemory(g(&base), g(&huge), MEM_DECOMMIT) == STATUS_INVALID_PARAMETER);
    huge = 0xFFFFFFFF;
    CHECK(NtFreeVirtualMemory(g(&base), g(&huge), MEM_RELEASE) == STATUS_INVALID_PARAMETER);
    ULONG old = 0;
    huge = 0xFFFFFFFF;
    CHECK(NtProtectVirtualMemory(g(&base), g(&huge), PAGE_READONLY, g(&old)) == STATUS_INVALID_PARAMETER);
    PVOID anywhere = 0;
    huge = 0xFFFFF001;   // would round up to 0 in 32 bits
    CHECK(NtAllocateVirtualMemory(g(&anywhere), 0, g(&huge), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) ==
          STATUS_INVALID_PARAMETER);
    CHECK(MmAllocateSystemMemory(0xFFFFF001, PAGE_READWRITE) == 0);
    CHECK(MmAllocateContiguousMemory(0xFFFFFFFF) == 0);

    // Addresses at or above 2 GB are kernel addresses on the Xbox: no allocation, release, decommit or protect there.
    PVOID high = PVOID(0x80001000);
    SIZE_T length = 0x1000;
    CHECK(NtAllocateVirtualMemory(g(&high), 0, g(&length), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) ==
          STATUS_INVALID_PARAMETER);
    CHECK(NtFreeVirtualMemory(g(&high), g(&length), MEM_DECOMMIT) == STATUS_INVALID_PARAMETER);
    SIZE_T zero = 0;
    CHECK(NtFreeVirtualMemory(g(&high), g(&zero), MEM_RELEASE) == STATUS_INVALID_PARAMETER);
    CHECK(NtProtectVirtualMemory(g(&high), g(&length), PAGE_READONLY, g(&old)) == STATUS_INVALID_PARAMETER);
}

TEST_CASE("a reservation at an explicit base starts on the allocation granularity") {
    KernelFixture f;
    // Find a free, granularity-aligned spot by reserving and releasing one.
    PVOID spot = 0;
    SIZE_T size = 0x20000;
    REQUIRE(NtAllocateVirtualMemory(g(&spot), 0, g(&size), MEM_RESERVE, PAGE_NOACCESS) == STATUS_SUCCESS);
    CHECK(uintptr_t(spot) % xplat_vm_granularity() == 0);
    PVOID release = spot;
    SIZE_T zero = 0;
    REQUIRE(NtFreeVirtualMemory(g(&release), g(&zero), MEM_RELEASE) == STATUS_SUCCESS);

    PVOID base = spot + 0x2345;
    SIZE_T length = 0x1000;
    REQUIRE(NtAllocateVirtualMemory(g(&base), 0, g(&length), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    CHECK(base == spot);           // rounded down to the granularity
    CHECK(length == 0x4000);       // up to the end of the page that holds 0x2345 + 0x1000
    zero = 0;
    CHECK(NtFreeVirtualMemory(g(&base), g(&zero), MEM_RELEASE) == STATUS_SUCCESS);
}

TEST_CASE("Mm allocations are page allocations: alignment, limits and foreign pointers") {
    KernelFixture f;
    // Alignment beyond the allocation granularity cannot be promised.
    CHECK(MmAllocateContiguousMemoryEx(0x1000, 0, 0xFFFFFFFF, uint32_t(xplat_vm_granularity()) * 2, PAGE_READWRITE) == 0);

    // NtFreeVirtualMemory frees only NtAllocateVirtualMemory reservations; Mm* memory is another kind of arena block.
    PVOID p = MmAllocateContiguousMemory(0x2000);
    REQUIRE(p != 0);
    PVOID release = p;
    SIZE_T zero = 0;
    CHECK(NtFreeVirtualMemory(g(&release), g(&zero), MEM_RELEASE) == STATUS_MEMORY_NOT_ALLOCATED);
    PVOID inside = p + 0x1000;
    SIZE_T length = 0x1000;
    CHECK(NtFreeVirtualMemory(g(&inside), g(&length), MEM_DECOMMIT) == STATUS_MEMORY_NOT_ALLOCATED);
    CHECK(MmQueryAllocationSize(p) == 0x2000);
    MmFreeContiguousMemory(p);
    CHECK(MmQueryAllocationSize(p) == 0);

    // The same for the low pool's region.
    PVOID block = ExAllocatePool(64);
    REQUIRE(block != 0);
    PVOID pool_block = block;
    zero = 0;
    CHECK(NtFreeVirtualMemory(g(&pool_block), g(&zero), MEM_RELEASE) != STATUS_SUCCESS);

    // Freeing something that is not ours does nothing.
    CHECK(MmFreeSystemMemory(block, 64) == 0);
    MmFreeContiguousMemory(block);
    CHECK(ExQueryPoolBlockSize(block) == 64);
    ExFreePool(block);
}

namespace {
// Collects warnings, to see that an implemented function reports what it does not support (M2-D7).
struct WarningCapture {
    static std::string& text() {
        static std::string s;
        return s;
    }
    static void hook(LogLevel level, const char* message) {
        if (level == LogLevel::Warn) text() += std::string(message) + "\n";
    }
};
}  // namespace

TEST_CASE("NtQueryVirtualMemory refuses an address at or above 2 GB (spec M2 §4.4)") {
    KernelFixture f;
    MEMORY_BASIC_INFORMATION info{};
    CHECK(NtQueryVirtualMemory(PVOID(0x80000000), g(&info)) == STATUS_INVALID_PARAMETER);
    CHECK(NtQueryVirtualMemory(PVOID(0xFFFFFFFF), g(&info)) == STATUS_INVALID_PARAMETER);
}

TEST_CASE("MmSetAddressProtect leaves the kernel's pool and addresses at or above 2 GB alone (spec M2 §4.4)") {
    WarningCapture::text().clear();
    HostHooks hooks;
    hooks.log = &WarningCapture::hook;
    KernelFixture f(hooks);
    // A pool block is the kernel's own memory (below 2 GB only because of how the host is built): making it read-only
    // would break the kernel.
    PVOID block = ExAllocatePoolWithTag(64, 0x74736574);
    REQUIRE(block != 0);
    MmSetAddressProtect(block, 64, PAGE_READONLY);
    CHECK(MmQueryAddressProtect(block) == PAGE_READWRITE);
    ExFreePool(block);
    // A range that reaches 2 GB is a kernel address on the Xbox: refused with a warning, not passed to the host.
    MmSetAddressProtect(PVOID(0x7FFFF000), 0x2000, PAGE_READONLY);
    MmSetAddressProtect(PVOID(0x80000000), 0x1000, PAGE_READONLY);
    CHECK(WarningCapture::text().find("MmSetAddressProtect") != std::string::npos);
    CHECK(WarningCapture::text().find("2 GB") != std::string::npos);
}

TEST_CASE("NtAllocateVirtualMemory reports MEM_RESET as unsupported but other unknown bits as invalid (M2-D7)") {
    WarningCapture::text().clear();
    HostHooks hooks;
    hooks.log = &WarningCapture::hook;
    KernelFixture f(hooks);
    PVOID base = 0;
    SIZE_T size = 0x1000;
    CHECK(NtAllocateVirtualMemory(g(&base), 0, g(&size), MEM_RESET, PAGE_READWRITE) == STATUS_NOT_IMPLEMENTED);
    CHECK(WarningCapture::text().find("MEM_RESET") != std::string::npos);
    size = 0x1000;
    CHECK(NtAllocateVirtualMemory(g(&base), 0, g(&size), MEM_RESERVE | 0x00400000, PAGE_READWRITE) == STATUS_INVALID_PARAMETER);
}

TEST_CASE("NtQueryVirtualMemory answers from the arena: each reservation is its own allocation (spec M4b-D2)") {
    KernelFixture f;
    PVOID a = 0, b = 0;
    SIZE_T size_a = 0x10000, size_b = 0x10000;
    REQUIRE(NtAllocateVirtualMemory(g(&a), 0, g(&size_a), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    REQUIRE(NtAllocateVirtualMemory(g(&b), 0, g(&size_b), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    REQUIRE(uintptr_t(b) == uintptr_t(a) + 0x10000);   // first fit: back to back
    MEMORY_BASIC_INFORMATION info{};
    REQUIRE(NtQueryVirtualMemory(b + 0x10, g(&info)) == STATUS_SUCCESS);
    // The arena is one OS reservation, so VirtualQuery would name the arena's base here.
    CHECK(info.AllocationBase == b);
    CHECK(info.AllocationProtect == PAGE_READWRITE);   // the reservation's own protection, not the OS's NOACCESS
    CHECK(info.RegionSize == 0x10000);
    REQUIRE(NtQueryVirtualMemory(a, g(&info)) == STATUS_SUCCESS);
    CHECK(info.RegionSize == 0x10000);                 // stops at a's end, although b's pages look the same
    PVOID release = b;
    SIZE_T zero = 0;
    REQUIRE(NtFreeVirtualMemory(g(&release), g(&zero), MEM_RELEASE) == STATUS_SUCCESS);
    CHECK(zero == 0x10000);
    REQUIRE(NtQueryVirtualMemory(a, g(&info)) == STATUS_SUCCESS);
    CHECK(info.State == MEM_COMMIT);                   // a is untouched
    release = a;
    zero = 0;
    CHECK(NtFreeVirtualMemory(g(&release), g(&zero), MEM_RELEASE) == STATUS_SUCCESS);
}

TEST_CASE("Mm memory is page-aligned, honours a larger alignment, and shares the arena with the pool (amendment A7)") {
    KernelFixture f;
    PVOID p = MmAllocateContiguousMemory(0x1000);
    PVOID q = MmAllocateContiguousMemory(0x1000);
    REQUIRE(p != 0);
    REQUIRE(q != 0);
    CHECK(uintptr_t(q) == uintptr_t(p) + 0x1000);   // page alignment: no 64 KB granule per allocation any more
    PVOID aligned = MmAllocateContiguousMemoryEx(0x1000, 0, 0xFFFFFFFF, 0x10000, PAGE_READWRITE);
    REQUIRE(aligned != 0);
    CHECK(uintptr_t(aligned) % 0x10000 == 0);
    PVOID block = ExAllocatePool(16);
    REQUIRE(block != 0);
    const detail::GuestArena& arena = detail::state().arena;
    CHECK(arena.contains(xmem::host<const void>(p)));
    CHECK(arena.contains(xmem::host<const void>(block)));
    CHECK(uintptr_t(block) < uintptr_t(p));                // the pool is the arena's first 32 MB (ruling R1)
    CHECK(uintptr_t(xmem::host<void>(block)) - arena.base() < (size_t(32) << 20));
    MmFreeContiguousMemory(aligned);
    MmFreeContiguousMemory(q);
    MmFreeContiguousMemory(p);
    ExFreePool(block);
}

TEST_CASE("an explicit-base reservation must name free arena space (amendment A7)") {
    KernelFixture f;
    const detail::GuestArena& arena = detail::state().arena;
    // Just below the arena, or just past it when the arena starts too low (pre-flight P8: test arenas can sit anywhere
    // below 2 GB, including at the top, where "past the end" would leave the guest range).
    const uintptr_t outside = arena.base() >= 0x20000 ? arena.base() - 0x10000 : arena.base() + arena.size();
    PVOID base = xmem::guest(reinterpret_cast<const void*>(outside));
    SIZE_T size = 0x10000;
    CHECK(NtAllocateVirtualMemory(g(&base), 0, g(&size), MEM_RESERVE, PAGE_READWRITE) == STATUS_CONFLICTING_ADDRESSES);
}
