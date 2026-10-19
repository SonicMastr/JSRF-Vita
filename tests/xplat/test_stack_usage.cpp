#include <doctest/doctest.h>
#include <xplat/xplat.h>

#if defined(_WIN32)
#include <windows.h>

#include <thread>

TEST_CASE("host stack budget: full-width bounds contain the calling stack and have committed pages") {
    uintptr_t low = 0, high = 0;
    REQUIRE(xplat_thread_host_stack_range(&low, &high) == 1);
    const auto local = reinterpret_cast<uintptr_t>(&low);
    CHECK(low <= local);
    CHECK(local < high);
    size_t bytes = 0;
    REQUIRE(xplat_stack_committed_bytes(low, high, &bytes) == 1);
    CHECK(bytes > 0);
    CHECK(bytes <= high - low);
    // An OS thread's range is its whole reservation, the pages the stack may still grow into included, on the main
    // thread and on any other (the stack-block case is tests/xkrnl/test_stack_switch.cpp's).
    auto whole_reservation = [] {
        uintptr_t lo = 0, hi = 0;
        MEMORY_BASIC_INFORMATION info{};
        if (xplat_thread_host_stack_range(&lo, &hi) != 1 || !VirtualQuery(&info, &info, sizeof info)) return false;
        return lo == reinterpret_cast<uintptr_t>(info.AllocationBase) && reinterpret_cast<uintptr_t>(&info) < hi;
    };
    CHECK(whole_reservation());
    bool other = false;
    std::thread t([&] { other = whole_reservation(); });
    t.join();
    CHECK(other);
}

TEST_CASE("host stack budget: committed scan excludes holes and counts guard pages") {
    constexpr size_t size = 0x10000;
    auto* block = static_cast<unsigned char*>(VirtualAlloc(nullptr, size, MEM_RESERVE, PAGE_NOACCESS));
    REQUIRE(block != nullptr);
    struct Release { void* p; ~Release() { VirtualFree(p, 0, MEM_RELEASE); } } release{block};
    REQUIRE(VirtualAlloc(block + 0x3000, 0x2000, MEM_COMMIT, PAGE_READWRITE) != nullptr);
    DWORD old_protection = 0;
    REQUIRE(VirtualProtect(block + 0x4000, 0x1000, PAGE_READWRITE | PAGE_GUARD, &old_protection));
    const auto low = reinterpret_cast<uintptr_t>(block);
    size_t bytes = 123;
    REQUIRE(xplat_stack_committed_bytes(low, low + size, &bytes) == 1);
    CHECK(bytes == 0x2000);
    CHECK(xplat_stack_committed_bytes(low, low, &bytes) == 0);
    CHECK(bytes == 0x2000);
    CHECK(xplat_stack_committed_bytes(low, low + size, nullptr) == 0);
}
#else
#if defined(__linux__)
#include <thread>
#include <utility>

TEST_CASE("host stack range: on Linux the calling thread's bounds contain its stack, on every thread") {
    // Spec M18-D4.1's entry check compares a local's address with the front thread's range; without one on Linux the
    // check, and its must-be-zero count, would be off by construction.
    auto range = [] {
        uintptr_t low = 0, high = 0;
        const int ok = xplat_thread_host_stack_range(&low, &high);
        const auto local = reinterpret_cast<uintptr_t>(&low);
        return std::make_pair(ok == 1 && low < high && low <= local && local < high, std::make_pair(low, high));
    };
    const auto main_range = range();
    CHECK(main_range.first);
    std::pair<bool, std::pair<uintptr_t, uintptr_t>> other_range;
    std::thread other([&] { other_range = range(); });
    other.join();
    CHECK(other_range.first);
    // Two threads' stacks do not overlap, so a local of one is never inside the other's range.
    const auto a = main_range.second, b = other_range.second;
    CHECK((b.second <= a.first || b.first >= a.second));
}
#endif
TEST_CASE("host stack budget: unavailable committed scans preserve outputs") {
    size_t bytes = 123;
    CHECK(xplat_stack_committed_bytes(0, 0, &bytes) == 0);
    CHECK(bytes == 123);
}
#endif
