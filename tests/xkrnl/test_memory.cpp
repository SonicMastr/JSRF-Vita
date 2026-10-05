#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <cstring>
#include <string>

#include "kernel_fixture.h"
#include "kernel_state.h"
#include "mm_constants.h"

using namespace xkrnl;

namespace {
bool below_2gb(const void* p, size_t size) {
    return uintptr_t(p) + size <= 0x80000000u;
}
}  // namespace

TEST_CASE("NtAllocateVirtualMemory reserves and commits below 2 GB, and NtFreeVirtualMemory releases it") {
    KernelFixture f;
    PVOID base = nullptr;
    SIZE_T size = 100000;
    REQUIRE(NtAllocateVirtualMemory(&base, 0, &size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    REQUIRE(base != nullptr);
    CHECK(size == 102400);   // rounded up to whole 4 KB pages
    CHECK(below_2gb(base, size));
    std::memset(base, 0xAB, size);   // committed and writable

    MEMORY_BASIC_INFORMATION info{};
    REQUIRE(NtQueryVirtualMemory(base, &info) == STATUS_SUCCESS);
    CHECK(info.BaseAddress == base);
    CHECK(info.AllocationBase == base);
    CHECK(info.State == MEM_COMMIT);
    CHECK(info.Protect == PAGE_READWRITE);
    CHECK(info.Type == MEM_PRIVATE);
    CHECK(info.RegionSize == 102400);

    PVOID release = base;
    SIZE_T release_size = 0;
    REQUIRE(NtFreeVirtualMemory(&release, &release_size, MEM_RELEASE) == STATUS_SUCCESS);
    CHECK(release_size == 102400);
    REQUIRE(NtQueryVirtualMemory(base, &info) == STATUS_SUCCESS);
    CHECK(info.State == MEM_FREE);
}

TEST_CASE("pages are committed inside a reservation and decommitted again") {
    KernelFixture f;
    PVOID base = nullptr;
    SIZE_T size = 0x100000;
    REQUIRE(NtAllocateVirtualMemory(&base, 0, &size, MEM_RESERVE, PAGE_NOACCESS) == STATUS_SUCCESS);
    PVOID commit = static_cast<uint8_t*>(base) + 0x3456;
    SIZE_T commit_size = 0x1000;
    REQUIRE(NtAllocateVirtualMemory(&commit, 0, &commit_size, MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    CHECK(commit == static_cast<uint8_t*>(base) + 0x3000);   // rounded down to its page
    CHECK(commit_size == 0x2000);                            // 0x3456 + 0x1000 ends inside the second page
    static_cast<uint8_t*>(commit)[0] = 1;

    PVOID decommit = commit;
    SIZE_T decommit_size = commit_size;
    REQUIRE(NtFreeVirtualMemory(&decommit, &decommit_size, MEM_DECOMMIT) == STATUS_SUCCESS);
    MEMORY_BASIC_INFORMATION info{};
    REQUIRE(NtQueryVirtualMemory(commit, &info) == STATUS_SUCCESS);
    CHECK(info.State == MEM_RESERVE);

    PVOID middle = static_cast<uint8_t*>(base) + 0x10000;
    SIZE_T zero = 0;
    CHECK(NtFreeVirtualMemory(&middle, &zero, MEM_RELEASE) == STATUS_FREE_VM_NOT_AT_BASE);
    PVOID start = base;
    CHECK(NtFreeVirtualMemory(&start, &zero, MEM_RELEASE) == STATUS_SUCCESS);
    CHECK(zero == 0x100000);   // the whole reservation, reported back
}

TEST_CASE("NtProtectVirtualMemory returns the old protection; unsupported protections are refused") {
    KernelFixture f;
    PVOID base = nullptr;
    SIZE_T size = 0x2000;
    REQUIRE(NtAllocateVirtualMemory(&base, 0, &size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    PVOID at = base;
    SIZE_T length = 0x1000;
    ULONG old = 0;
    REQUIRE(NtProtectVirtualMemory(&at, &length, PAGE_READONLY, &old) == STATUS_SUCCESS);
    CHECK(old == PAGE_READWRITE);
    MEMORY_BASIC_INFORMATION info{};
    REQUIRE(NtQueryVirtualMemory(base, &info) == STATUS_SUCCESS);
    CHECK(info.Protect == PAGE_READONLY);
    CHECK(info.RegionSize == 0x1000);   // only the first page changed

    PVOID more = nullptr;
    SIZE_T more_size = 0x1000;
    CHECK(NtAllocateVirtualMemory(&more, 0, &more_size, MEM_RESERVE | MEM_COMMIT, 0x08 /* PAGE_WRITECOPY */) ==
          STATUS_INVALID_PAGE_PROTECTION);
    PVOID release = base;
    SIZE_T zero = 0;
    CHECK(NtFreeVirtualMemory(&release, &zero, MEM_RELEASE) == STATUS_SUCCESS);
}

TEST_CASE("contiguous memory is aligned, sized in pages, identity-mapped and freed") {
    KernelFixture f;
    void* p = MmAllocateContiguousMemoryEx(5000, 0, 0xFFFFFFFF, 0x10000, PAGE_READWRITE | PAGE_WRITECOMBINE);
    REQUIRE(p != nullptr);
    CHECK(uintptr_t(p) % 0x10000 == 0);
    CHECK(below_2gb(p, 5000));
    CHECK(MmQueryAllocationSize(p) == 0x2000);
    CHECK(MmGetPhysicalAddress(p) == uintptr_t(p));
    std::memset(p, 1, 5000);
    MmLockUnlockBufferPages(p, 5000, FALSE);   // no-ops: the host never pages memory out
    MmPersistContiguousMemory(p, 5000, TRUE);
    MmLockUnlockPhysicalPage(MmGetPhysicalAddress(p), FALSE);   // a no-op too: the allocation is unchanged
    CHECK(MmQueryAllocationSize(p) == 0x2000);
    CHECK(static_cast<unsigned char*>(p)[4999] == 1);
    MmFreeContiguousMemory(p);
    CHECK(MmQueryAllocationSize(p) == 0);

    void* q = MmAllocateContiguousMemory(100);
    REQUIRE(q != nullptr);
    CHECK(MmQueryAllocationSize(q) == 0x1000);
    MmFreeContiguousMemory(q);
}

TEST_CASE("system memory and address protection") {
    KernelFixture f;
    void* p = MmAllocateSystemMemory(0x3000, PAGE_READWRITE);
    REQUIRE(p != nullptr);
    CHECK(below_2gb(p, 0x3000));
    CHECK(MmQueryAddressProtect(p) == PAGE_READWRITE);
    MmSetAddressProtect(p, 0x3000, PAGE_READONLY);
    CHECK(MmQueryAddressProtect(p) == PAGE_READONLY);
    CHECK(MmFreeSystemMemory(p, 0x3000) == 3);   // pages freed
}

TEST_CASE("pool blocks come from the low pool and remember their size") {
    KernelFixture f;
    void* p = ExAllocatePoolWithTag(100, 0x74736574);   // 'test'
    REQUIRE(p != nullptr);
    CHECK(below_2gb(p, 100));
    CHECK(ExQueryPoolBlockSize(p) == 100);
    void* q = ExAllocatePool(32);
    REQUIRE(q != nullptr);
    CHECK(q != p);
    ExFreePool(p);
    ExFreePool(q);
}

// ---- Fix round 1 -----------------------------------------------------------------------------------------------

TEST_CASE("MEM_COMMIT with a NULL base reserves and commits, as the game's heap relies on (0x00149E4A)") {
    KernelFixture f;
    PVOID base = nullptr;
    SIZE_T size = 0x80020;
    REQUIRE(NtAllocateVirtualMemory(&base, 0, &size, MEM_COMMIT | MEM_NOZERO, PAGE_READWRITE) == STATUS_SUCCESS);
    REQUIRE(base != nullptr);
    CHECK(size == 0x81000);
    CHECK(below_2gb(base, size));
    MEMORY_BASIC_INFORMATION info{};
    REQUIRE(NtQueryVirtualMemory(base, &info) == STATUS_SUCCESS);
    CHECK(info.State == MEM_COMMIT);
    std::memset(base, 0x5A, size);
    SIZE_T zero = 0;
    CHECK(NtFreeVirtualMemory(&base, &zero, MEM_RELEASE) == STATUS_SUCCESS);
}

TEST_CASE("page protections: cache modifiers are dropped, PAGE_GUARD is not implemented, other bits are invalid") {
    KernelFixture f;
    PVOID base = nullptr;
    SIZE_T size = 0x2000;
    REQUIRE(NtAllocateVirtualMemory(&base, 0, &size, MEM_RESERVE | MEM_COMMIT,
                                    PAGE_READWRITE | PAGE_NOCACHE | PAGE_WRITECOMBINE) == STATUS_SUCCESS);
    MEMORY_BASIC_INFORMATION info{};
    REQUIRE(NtQueryVirtualMemory(base, &info) == STATUS_SUCCESS);
    CHECK(info.Protect == PAGE_READWRITE);

    PVOID refused = nullptr;
    SIZE_T refused_size = 0x1000;
    CHECK(NtAllocateVirtualMemory(&refused, 0, &refused_size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE | PAGE_GUARD) ==
          STATUS_NOT_IMPLEMENTED);
    CHECK(NtAllocateVirtualMemory(&refused, 0, &refused_size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE | 0x10000000) ==
          STATUS_INVALID_PAGE_PROTECTION);
    CHECK(refused == nullptr);

    PVOID at = base;
    SIZE_T length = 0x1000;
    ULONG old = 0;
    CHECK(NtProtectVirtualMemory(&at, &length, PAGE_READONLY | PAGE_GUARD, &old) == STATUS_NOT_IMPLEMENTED);
    CHECK(NtProtectVirtualMemory(&at, &length, PAGE_READONLY | 0x10000000, &old) == STATUS_INVALID_PAGE_PROTECTION);
    REQUIRE(NtQueryVirtualMemory(base, &info) == STATUS_SUCCESS);
    CHECK(info.Protect == PAGE_READWRITE);   // untouched by the refused calls

    CHECK(MmAllocateSystemMemory(0x1000, PAGE_READWRITE | PAGE_GUARD) == nullptr);
    CHECK(MmAllocateContiguousMemoryEx(0x1000, 0, 0xFFFFFFFF, 0, PAGE_READWRITE | PAGE_GUARD) == nullptr);
    void* p = MmAllocateSystemMemory(0x1000, PAGE_READWRITE);
    REQUIRE(p != nullptr);
    MmSetAddressProtect(p, 0x1000, PAGE_READONLY | PAGE_GUARD);   // no-op
    CHECK(MmQueryAddressProtect(p) == PAGE_READWRITE);
    CHECK(MmFreeSystemMemory(p, 0x1000) == 1);

    SIZE_T zero = 0;
    CHECK(NtFreeVirtualMemory(&base, &zero, MEM_RELEASE) == STATUS_SUCCESS);
}

TEST_CASE("ZeroBits above 1 is not implemented; 0 and 1 are satisfied because everything is below 2 GB") {
    KernelFixture f;
    for (ULONG_PTR zero_bits : {ULONG_PTR(0), ULONG_PTR(1)}) {
        PVOID base = nullptr;
        SIZE_T size = 0x1000;
        REQUIRE(NtAllocateVirtualMemory(&base, zero_bits, &size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) ==
                STATUS_SUCCESS);
        CHECK(below_2gb(base, size));
        SIZE_T release_size = 0;
        CHECK(NtFreeVirtualMemory(&base, &release_size, MEM_RELEASE) == STATUS_SUCCESS);
    }
    PVOID base = nullptr;
    SIZE_T size = 0x1000;
    CHECK(NtAllocateVirtualMemory(&base, 2, &size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_NOT_IMPLEMENTED);
    CHECK(base == nullptr);
}

TEST_CASE("MEM_RELEASE of part of an allocation decommits those pages; the reservation stays until released whole") {
    KernelFixture f;
    PVOID base = nullptr;
    SIZE_T size = 0x10000;
    REQUIRE(NtAllocateVirtualMemory(&base, 0, &size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    auto* bytes = static_cast<uint8_t*>(base);

    // What the game's realloc does (0x0014A2D6): release the tail of a block.
    PVOID tail = bytes + 0x8000;
    SIZE_T tail_size = 0x8000;
    CHECK(NtFreeVirtualMemory(&tail, &tail_size, MEM_RELEASE) == STATUS_SUCCESS);
    CHECK(tail == bytes + 0x8000);
    CHECK(tail_size == 0x8000);
    MEMORY_BASIC_INFORMATION info{};
    REQUIRE(NtQueryVirtualMemory(bytes + 0x8000, &info) == STATUS_SUCCESS);
    CHECK(info.State == MEM_RESERVE);   // address space stays reserved
    REQUIRE(NtQueryVirtualMemory(base, &info) == STATUS_SUCCESS);
    CHECK(info.State == MEM_COMMIT);
    CHECK(info.RegionSize == 0x8000);

    // A range that leaves the allocation is refused; size 0 away from the base is not a full release.
    PVOID outside = bytes + 0x8000;
    SIZE_T outside_size = 0x10000;
    CHECK(NtFreeVirtualMemory(&outside, &outside_size, MEM_RELEASE) == STATUS_MEMORY_NOT_ALLOCATED);
    PVOID middle = bytes + 0x2000;
    SIZE_T zero = 0;
    CHECK(NtFreeVirtualMemory(&middle, &zero, MEM_RELEASE) == STATUS_FREE_VM_NOT_AT_BASE);

    CHECK(NtFreeVirtualMemory(&base, &zero, MEM_RELEASE) == STATUS_SUCCESS);
    CHECK(zero == 0x10000);
}

TEST_CASE("MEM_DECOMMIT with size 0 decommits from the base to the end of the reservation") {
    KernelFixture f;
    PVOID base = nullptr;
    SIZE_T size = 0x10000;
    REQUIRE(NtAllocateVirtualMemory(&base, 0, &size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    auto* bytes = static_cast<uint8_t*>(base);
    PVOID at = bytes + 0x4123;
    SIZE_T zero = 0;
    REQUIRE(NtFreeVirtualMemory(&at, &zero, MEM_DECOMMIT) == STATUS_SUCCESS);
    CHECK(at == bytes + 0x4000);
    CHECK(zero == 0xC000);
    MEMORY_BASIC_INFORMATION info{};
    REQUIRE(NtQueryVirtualMemory(bytes + 0x4000, &info) == STATUS_SUCCESS);
    CHECK(info.State == MEM_RESERVE);
    REQUIRE(NtQueryVirtualMemory(base, &info) == STATUS_SUCCESS);
    CHECK(info.State == MEM_COMMIT);
    CHECK(info.RegionSize == 0x4000);
    zero = 0;
    CHECK(NtFreeVirtualMemory(&base, &zero, MEM_RELEASE) == STATUS_SUCCESS);
}

TEST_CASE("ranges that reach 2 GB or wrap around 32 bits are refused") {
    KernelFixture f;
    PVOID base = reinterpret_cast<PVOID>(0x00400800);
    SIZE_T huge = 0xFFFFFFFF;
    CHECK(NtAllocateVirtualMemory(&base, 0, &huge, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_INVALID_PARAMETER);
    huge = 0xFFFFFFFF;
    CHECK(NtAllocateVirtualMemory(&base, 0, &huge, MEM_COMMIT, PAGE_READWRITE) == STATUS_INVALID_PARAMETER);
    huge = 0xFFFFFFFF;
    CHECK(NtFreeVirtualMemory(&base, &huge, MEM_DECOMMIT) == STATUS_INVALID_PARAMETER);
    huge = 0xFFFFFFFF;
    CHECK(NtFreeVirtualMemory(&base, &huge, MEM_RELEASE) == STATUS_INVALID_PARAMETER);
    ULONG old = 0;
    huge = 0xFFFFFFFF;
    CHECK(NtProtectVirtualMemory(&base, &huge, PAGE_READONLY, &old) == STATUS_INVALID_PARAMETER);
    PVOID anywhere = nullptr;
    huge = 0xFFFFF001;   // would round up to 0 in 32 bits
    CHECK(NtAllocateVirtualMemory(&anywhere, 0, &huge, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) ==
          STATUS_INVALID_PARAMETER);
    CHECK(MmAllocateSystemMemory(0xFFFFF001, PAGE_READWRITE) == nullptr);
    CHECK(MmAllocateContiguousMemory(0xFFFFFFFF) == nullptr);

    // Addresses at or above 2 GB are kernel addresses on the Xbox: no allocation, release, decommit or protect there.
    PVOID high = reinterpret_cast<PVOID>(uintptr_t(0x80001000));
    SIZE_T length = 0x1000;
    CHECK(NtAllocateVirtualMemory(&high, 0, &length, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) ==
          STATUS_INVALID_PARAMETER);
    CHECK(NtFreeVirtualMemory(&high, &length, MEM_DECOMMIT) == STATUS_INVALID_PARAMETER);
    SIZE_T zero = 0;
    CHECK(NtFreeVirtualMemory(&high, &zero, MEM_RELEASE) == STATUS_INVALID_PARAMETER);
    CHECK(NtProtectVirtualMemory(&high, &length, PAGE_READONLY, &old) == STATUS_INVALID_PARAMETER);
}

TEST_CASE("a reservation at an explicit base starts on the allocation granularity") {
    KernelFixture f;
    // Find a free, granularity-aligned spot by reserving and releasing one.
    PVOID spot = nullptr;
    SIZE_T size = 0x20000;
    REQUIRE(NtAllocateVirtualMemory(&spot, 0, &size, MEM_RESERVE, PAGE_NOACCESS) == STATUS_SUCCESS);
    CHECK(uintptr_t(spot) % xplat_vm_granularity() == 0);
    PVOID release = spot;
    SIZE_T zero = 0;
    REQUIRE(NtFreeVirtualMemory(&release, &zero, MEM_RELEASE) == STATUS_SUCCESS);

    PVOID base = static_cast<uint8_t*>(spot) + 0x2345;
    SIZE_T length = 0x1000;
    REQUIRE(NtAllocateVirtualMemory(&base, 0, &length, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    CHECK(base == spot);           // rounded down to the granularity
    CHECK(length == 0x4000);       // up to the end of the page that holds 0x2345 + 0x1000
    zero = 0;
    CHECK(NtFreeVirtualMemory(&base, &zero, MEM_RELEASE) == STATUS_SUCCESS);
}

TEST_CASE("Mm allocations are page allocations: alignment, limits and foreign pointers") {
    KernelFixture f;
    // Alignment beyond the allocation granularity cannot be promised.
    CHECK(MmAllocateContiguousMemoryEx(0x1000, 0, 0xFFFFFFFF, uint32_t(xplat_vm_granularity()) * 2, PAGE_READWRITE) ==
          nullptr);

    // NtFreeVirtualMemory frees only NtAllocateVirtualMemory reservations; Mm* memory is another kind of arena block.
    void* p = MmAllocateContiguousMemory(0x2000);
    REQUIRE(p != nullptr);
    PVOID release = p;
    SIZE_T zero = 0;
    CHECK(NtFreeVirtualMemory(&release, &zero, MEM_RELEASE) == STATUS_MEMORY_NOT_ALLOCATED);
    PVOID inside = static_cast<uint8_t*>(p) + 0x1000;
    SIZE_T length = 0x1000;
    CHECK(NtFreeVirtualMemory(&inside, &length, MEM_DECOMMIT) == STATUS_MEMORY_NOT_ALLOCATED);
    CHECK(MmQueryAllocationSize(p) == 0x2000);
    MmFreeContiguousMemory(p);
    CHECK(MmQueryAllocationSize(p) == 0);

    // The same for the low pool's region.
    void* block = ExAllocatePool(64);
    REQUIRE(block != nullptr);
    PVOID pool_block = block;
    zero = 0;
    CHECK(NtFreeVirtualMemory(&pool_block, &zero, MEM_RELEASE) != STATUS_SUCCESS);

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
    CHECK(NtQueryVirtualMemory(reinterpret_cast<PVOID>(uintptr_t(0x80000000)), &info) == STATUS_INVALID_PARAMETER);
    CHECK(NtQueryVirtualMemory(reinterpret_cast<PVOID>(uintptr_t(0xFFFFFFFF)), &info) == STATUS_INVALID_PARAMETER);
}

TEST_CASE("MmSetAddressProtect leaves the kernel's pool and addresses at or above 2 GB alone (spec M2 §4.4)") {
    WarningCapture::text().clear();
    HostHooks hooks;
    hooks.log = &WarningCapture::hook;
    KernelFixture f(hooks);
    // A pool block is the kernel's own memory (below 2 GB only because of how the host is built): making it read-only
    // would break the kernel.
    void* block = ExAllocatePoolWithTag(64, 0x74736574);
    REQUIRE(block != nullptr);
    MmSetAddressProtect(block, 64, PAGE_READONLY);
    CHECK(MmQueryAddressProtect(block) == PAGE_READWRITE);
    ExFreePool(block);
    // A range that reaches 2 GB is a kernel address on the Xbox: refused with a warning, not passed to the host.
    MmSetAddressProtect(reinterpret_cast<PVOID>(uintptr_t(0x7FFFF000)), 0x2000, PAGE_READONLY);
    MmSetAddressProtect(reinterpret_cast<PVOID>(uintptr_t(0x80000000)), 0x1000, PAGE_READONLY);
    CHECK(WarningCapture::text().find("MmSetAddressProtect") != std::string::npos);
    CHECK(WarningCapture::text().find("2 GB") != std::string::npos);
}

TEST_CASE("NtAllocateVirtualMemory reports MEM_RESET as unsupported but other unknown bits as invalid (M2-D7)") {
    WarningCapture::text().clear();
    HostHooks hooks;
    hooks.log = &WarningCapture::hook;
    KernelFixture f(hooks);
    PVOID base = nullptr;
    SIZE_T size = 0x1000;
    CHECK(NtAllocateVirtualMemory(&base, 0, &size, MEM_RESET, PAGE_READWRITE) == STATUS_NOT_IMPLEMENTED);
    CHECK(WarningCapture::text().find("MEM_RESET") != std::string::npos);
    size = 0x1000;
    CHECK(NtAllocateVirtualMemory(&base, 0, &size, MEM_RESERVE | 0x00400000, PAGE_READWRITE) == STATUS_INVALID_PARAMETER);
}

TEST_CASE("NtQueryVirtualMemory answers from the arena: each reservation is its own allocation (spec M4b-D2)") {
    KernelFixture f;
    PVOID a = nullptr, b = nullptr;
    SIZE_T size_a = 0x10000, size_b = 0x10000;
    REQUIRE(NtAllocateVirtualMemory(&a, 0, &size_a, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    REQUIRE(NtAllocateVirtualMemory(&b, 0, &size_b, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    REQUIRE(uintptr_t(b) == uintptr_t(a) + 0x10000);   // first fit: back to back
    MEMORY_BASIC_INFORMATION info{};
    REQUIRE(NtQueryVirtualMemory(static_cast<uint8_t*>(b) + 0x10, &info) == STATUS_SUCCESS);
    // The arena is one OS reservation, so VirtualQuery would name the arena's base here.
    CHECK(info.AllocationBase == b);
    CHECK(info.AllocationProtect == PAGE_READWRITE);   // the reservation's own protection, not the OS's NOACCESS
    CHECK(info.RegionSize == 0x10000);
    REQUIRE(NtQueryVirtualMemory(a, &info) == STATUS_SUCCESS);
    CHECK(info.RegionSize == 0x10000);                 // stops at a's end, although b's pages look the same
    PVOID release = b;
    SIZE_T zero = 0;
    REQUIRE(NtFreeVirtualMemory(&release, &zero, MEM_RELEASE) == STATUS_SUCCESS);
    CHECK(zero == 0x10000);
    REQUIRE(NtQueryVirtualMemory(a, &info) == STATUS_SUCCESS);
    CHECK(info.State == MEM_COMMIT);                   // a is untouched
    release = a;
    zero = 0;
    CHECK(NtFreeVirtualMemory(&release, &zero, MEM_RELEASE) == STATUS_SUCCESS);
}

TEST_CASE("Mm memory is page-aligned, honours a larger alignment, and shares the arena with the pool (amendment A7)") {
    KernelFixture f;
    void* p = MmAllocateContiguousMemory(0x1000);
    void* q = MmAllocateContiguousMemory(0x1000);
    REQUIRE(p != nullptr);
    REQUIRE(q != nullptr);
    CHECK(uintptr_t(q) == uintptr_t(p) + 0x1000);   // page alignment: no 64 KB granule per allocation any more
    void* aligned = MmAllocateContiguousMemoryEx(0x1000, 0, 0xFFFFFFFF, 0x10000, PAGE_READWRITE);
    REQUIRE(aligned != nullptr);
    CHECK(uintptr_t(aligned) % 0x10000 == 0);
    void* block = ExAllocatePool(16);
    REQUIRE(block != nullptr);
    const detail::GuestArena& arena = detail::state().arena;
    CHECK(arena.contains(p));
    CHECK(arena.contains(block));
    CHECK(uintptr_t(block) < uintptr_t(p));                // the pool is the arena's first 32 MB (ruling R1)
    CHECK(uintptr_t(block) - arena.base() < (size_t(32) << 20));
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
    PVOID base = reinterpret_cast<PVOID>(outside);
    SIZE_T size = 0x10000;
    CHECK(NtAllocateVirtualMemory(&base, 0, &size, MEM_RESERVE, PAGE_READWRITE) == STATUS_CONFLICTING_ADDRESSES);
}
