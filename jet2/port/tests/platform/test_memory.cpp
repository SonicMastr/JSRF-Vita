// VirtualAlloc's reserve/commit bookkeeping, the heap calls and the memory report.
#include <windows.h>

#include <cstring>
#include <thread>
#include <vector>

#include "doctest.h"
#include "os.h"
#include "pc/os_std.h"

namespace {

constexpr SIZE_T kPage = 4096;

MEMORY_BASIC_INFORMATION query(const void* address) {
    MEMORY_BASIC_INFORMATION info;
    CHECK(VirtualQuery(address, &info, sizeof info) == sizeof info);
    return info;
}

bool all_zero(const void* data, size_t bytes) {
    const unsigned char* p = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < bytes; ++i)
        if (p[i]) return false;
    return true;
}

}  // namespace

TEST_CASE("an allocation is zeroed, page aligned and committed") {
    void* p = VirtualAlloc(nullptr, 100, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    REQUIRE(p != nullptr);
    CHECK((uintptr_t)p % kPage == 0);
    CHECK(all_zero(p, kPage));
    const MEMORY_BASIC_INFORMATION info = query(p);
    CHECK(info.State == MEM_COMMIT);
    CHECK(info.AllocationBase == p);
    CHECK(info.BaseAddress == p);
    CHECK(info.RegionSize == kPage);
    CHECK(info.Protect == PAGE_READWRITE);
    CHECK(VirtualFree(p, 0, MEM_RELEASE) == TRUE);
    CHECK(query(p).State == MEM_FREE);
}

TEST_CASE("large and small allocations are both usable and released") {
    for (SIZE_T size : {(SIZE_T)1, (SIZE_T)8 * 1024, (SIZE_T)64 * 1024, (SIZE_T)3 * 1024 * 1024}) {
        CAPTURE(size);
        unsigned char* p = static_cast<unsigned char*>(VirtualAlloc(nullptr, size, MEM_COMMIT, PAGE_READWRITE));
        REQUIRE(p != nullptr);
        CHECK(all_zero(p, size));
        memset(p, 0x5a, size);
        CHECK(query(p + size - 1).AllocationBase == p);
        CHECK(VirtualFree(p, 0, MEM_RELEASE) == TRUE);
    }
}

TEST_CASE("write watching is refused, so the host keeps its own copies") {
    CHECK(VirtualAlloc(nullptr, kPage, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE) == nullptr);
    CHECK(GetLastError() == ERROR_NOT_SUPPORTED);
}

TEST_CASE("reserved pages are committed and decommitted one range at a time") {
    unsigned char* p = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4 * kPage, MEM_RESERVE, PAGE_NOACCESS));
    REQUIRE(p != nullptr);
    CHECK(query(p).State == MEM_RESERVE);
    CHECK(query(p).RegionSize == 4 * kPage);
    CHECK(VirtualAlloc(p + kPage + 5, kPage, MEM_COMMIT, PAGE_READWRITE) == p + kPage);
    CHECK(query(p).State == MEM_RESERVE);
    CHECK(query(p).RegionSize == kPage);
    CHECK(query(p + kPage).State == MEM_COMMIT);
    CHECK(query(p + kPage).RegionSize == 2 * kPage);  // the unaligned request covered two pages
    p[kPage] = 1;
    CHECK(VirtualFree(p + kPage, kPage, MEM_DECOMMIT) == TRUE);
    CHECK(query(p + kPage).State == MEM_RESERVE);
    CHECK(VirtualAlloc(p + kPage, kPage, MEM_COMMIT, PAGE_READWRITE) == p + kPage);
    CHECK(p[kPage] == 0);
    // Past the reservation.
    CHECK(VirtualAlloc(p + 3 * kPage, 2 * kPage, MEM_COMMIT, PAGE_READWRITE) == nullptr);
    CHECK(GetLastError() == ERROR_INVALID_ADDRESS);
    CHECK(VirtualFree(p, 0, MEM_RELEASE) == TRUE);
}

TEST_CASE("bad calls are refused") {
    unsigned char* p = static_cast<unsigned char*>(VirtualAlloc(nullptr, 2 * kPage, MEM_COMMIT, PAGE_READWRITE));
    CHECK(VirtualAlloc((void*)0x10000, kPage, MEM_COMMIT, PAGE_READWRITE) == nullptr);
    CHECK(GetLastError() == ERROR_INVALID_ADDRESS);
    CHECK(VirtualAlloc(nullptr, 0, MEM_COMMIT, PAGE_READWRITE) == nullptr);
    CHECK(GetLastError() == ERROR_INVALID_PARAMETER);
    CHECK(VirtualFree(p + kPage, 0, MEM_RELEASE) == FALSE);
    CHECK(VirtualFree(p, kPage, MEM_RELEASE) == FALSE);
    CHECK(GetLastError() == ERROR_INVALID_PARAMETER);
    CHECK(VirtualFree(p, 0, MEM_RELEASE) == TRUE);
    CHECK(VirtualFree(p, 0, MEM_RELEASE) == FALSE);
}

TEST_CASE("VirtualProtect records the protection the game sets and gives back the old one") {
    unsigned char* p = static_cast<unsigned char*>(VirtualAlloc(nullptr, 2 * kPage, MEM_COMMIT, PAGE_READWRITE));
    DWORD old = 0;
    CHECK(VirtualProtect(p, kPage, PAGE_READONLY, &old) == TRUE);
    CHECK(old == PAGE_READWRITE);
    CHECK(query(p).Protect == PAGE_READONLY);
    CHECK(query(p).RegionSize == kPage);
    CHECK(VirtualProtect(p, kPage, PAGE_READWRITE, &old) == TRUE);
    CHECK(old == PAGE_READONLY);
    // Memory the layer did not give out (the game's own data) is accepted as read-write.
    static char data[64];
    CHECK(VirtualProtect(data, sizeof data, PAGE_READONLY, &old) == TRUE);
    CHECK(old == PAGE_READWRITE);
    VirtualFree(p, 0, MEM_RELEASE);
}

TEST_CASE("running out of memory fails cleanly and is counted in the report") {
    jet2::os::set_memory_headroom(16 * 1024 * 1024);
    MEMORYSTATUS before{};
    before.dwLength = sizeof before;
    GlobalMemoryStatus(&before);
    CHECK(before.dwTotalPhys >= before.dwAvailPhys);
    void* big = VirtualAlloc(nullptr, 8 * 1024 * 1024, MEM_COMMIT, PAGE_READWRITE);
    REQUIRE(big != nullptr);
    MEMORYSTATUS after{};
    GlobalMemoryStatus(&after);
    CHECK(after.dwAvailPhys + 8 * 1024 * 1024 <= before.dwAvailPhys);
    CHECK(VirtualAlloc(nullptr, 64 * 1024 * 1024, MEM_COMMIT, PAGE_READWRITE) == nullptr);
    CHECK(GetLastError() == ERROR_NOT_ENOUGH_MEMORY);
    VirtualFree(big, 0, MEM_RELEASE);
    jet2::os::set_memory_headroom(0);
}

TEST_CASE("the least memory that was free is remembered when the block is given back") {
    size_t total = 0, before = 0, after = 0, free_now = 0;
    jet2::os::memory_low(&total, &before);
    jet2::os::memory_info(&total, &free_now);
    CHECK(before <= free_now);
    void* big = jet2::os::block_alloc(free_now - before + 8 * 1024 * 1024);
    REQUIRE(big != nullptr);
    jet2::os::block_free(big);
    jet2::os::memory_low(&total, &after);
    CHECK(before - after == 8 * 1024 * 1024);
}

TEST_CASE("the heap calls") {
    HANDLE heap = GetProcessHeap();
    REQUIRE(heap != nullptr);
    unsigned char* p = static_cast<unsigned char*>(HeapAlloc(heap, HEAP_ZERO_MEMORY, 1000));
    REQUIRE(p != nullptr);
    CHECK(all_zero(p, 1000));
    CHECK(HeapFree(heap, 0, p) == TRUE);
    void* q = HeapAlloc(heap, 0, 0);
    CHECK(q != nullptr);  // Windows gives a zero-size block its own address
    HeapFree(heap, 0, q);
    CHECK(HeapFree(heap, 0, nullptr) == TRUE);
    CHECK(HeapDestroy(GetProcessHeap()) == TRUE);
}

TEST_CASE("the system report and pointer checks") {
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    CHECK(info.dwPageSize == kPage);
    CHECK(info.dwAllocationGranularity == 65536);
    CHECK(info.dwNumberOfProcessors >= 3);
    CHECK(IsBadReadPtr(nullptr, 1) == TRUE);
    int x = 0;
    CHECK(IsBadReadPtr(&x, sizeof x) == FALSE);
}

TEST_CASE("allocations from several threads do not disturb each other") {
    std::vector<std::thread> threads;
    for (int t = 0; t < 3; ++t) {
        threads.emplace_back([] {
            for (int i = 0; i < 100; ++i) {
                void* p = VirtualAlloc(nullptr, 4096 + (i % 3) * 65536, MEM_COMMIT, PAGE_READWRITE);
                CHECK(p != nullptr);
                CHECK(VirtualFree(p, 0, MEM_RELEASE) == TRUE);
            }
        });
    }
    for (std::thread& thread : threads) thread.join();
}
