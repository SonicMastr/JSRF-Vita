#include <doctest/doctest.h>
#include <xplat/xplat.h>

#if defined(_WIN32)
#include <windows.h>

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
TEST_CASE("host stack budget: unavailable committed scans preserve outputs") {
    size_t bytes = 123;
    CHECK(xplat_stack_committed_bytes(0, 0, &bytes) == 0);
    CHECK(bytes == 123);
}
#endif
