#include <doctest/doctest.h>
#include "stack_ranges.h"

#if defined(_WIN32)
#include <windows.h>

TEST_CASE("host stack budget: exited stacks retain their peak when the OS reuses the address") {
    auto* block = static_cast<unsigned char*>(VirtualAlloc(nullptr, 0x10000, MEM_RESERVE, PAGE_NOACCESS));
    REQUIRE(block != nullptr);
    struct Release { void* p; ~Release() { VirtualFree(p, 0, MEM_RELEASE); } } release{block};
    REQUIRE(VirtualAlloc(block, 0x2000, MEM_COMMIT, PAGE_READWRITE) != nullptr);
    const auto low = reinterpret_cast<uintptr_t>(block);
    xkrnl::detail::HostStacks stacks;
    stacks.record(8, low, low + 0x10000);
    REQUIRE(VirtualAlloc(block + 0x2000, 0x3000, MEM_COMMIT, PAGE_READWRITE) != nullptr);
    stacks.finish(8);
    // An exited thread's address can be reused with fewer or more committed pages.
    REQUIRE(VirtualFree(block, 0x10000, MEM_DECOMMIT));
    REQUIRE(VirtualAlloc(block, 0x8000, MEM_COMMIT, PAGE_READWRITE) != nullptr);
    stacks.record(12, low, low + 0x10000);
    const auto usage = stacks.snapshot();
    REQUIRE(usage.size() == 2);
    CHECK(usage[0].id == 8);
    CHECK(usage[0].reserved_bytes == 0x10000);
    CHECK(usage[0].committed_bytes == 0x5000);
    CHECK(usage[0].exited);
    CHECK(usage[1].id == 12);
    CHECK(usage[1].committed_bytes == 0x8000);
    CHECK_FALSE(usage[1].exited);
}
#else
TEST_CASE("host stack budget: platforms without committed scans produce no measurement") {
    xkrnl::detail::HostStacks stacks;
    stacks.record_current(8);
    CHECK(stacks.snapshot().empty());
}
#endif
