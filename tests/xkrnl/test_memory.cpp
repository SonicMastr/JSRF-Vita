#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <cstring>

#include "kernel_fixture.h"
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
    SIZE_T nonzero = 0x1000;
    CHECK(NtFreeVirtualMemory(&start, &nonzero, MEM_RELEASE) == STATUS_INVALID_PARAMETER);
    CHECK(NtFreeVirtualMemory(&start, &zero, MEM_RELEASE) == STATUS_SUCCESS);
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
    NtFreeVirtualMemory(&release, &zero, MEM_RELEASE);
}

TEST_CASE("contiguous memory is aligned, sized in pages, identity-mapped and freed") {
    KernelFixture f;
    void* p = MmAllocateContiguousMemoryEx(5000, 0, 0xFFFFFFFF, 0x1000, PAGE_READWRITE | PAGE_WRITECOMBINE);
    REQUIRE(p != nullptr);
    CHECK(uintptr_t(p) % 0x1000 == 0);
    CHECK(below_2gb(p, 5000));
    CHECK(MmQueryAllocationSize(p) == 0x2000);
    CHECK(MmGetPhysicalAddress(p) == uintptr_t(p));
    std::memset(p, 1, 5000);
    MmLockUnlockBufferPages(p, 5000, FALSE);   // no-ops: the host never pages memory out
    MmPersistContiguousMemory(p, 5000, TRUE);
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
