#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>

#include "low_pool.h"

using xkrnl::detail::LowPool;

TEST_CASE("LowPool hands out zeroed, 16-byte aligned blocks below 2 GB") {
    LowPool pool(1 << 20);
    auto* a = static_cast<uint8_t*>(pool.alloc(10));
    REQUIRE(a != nullptr);
    CHECK(uintptr_t(a) % 16 == 0);
    CHECK(uintptr_t(a) + 10 <= 0x80000000u);
    CHECK(std::all_of(a, a + 10, [](uint8_t b) { return b == 0; }));
    CHECK(pool.size_of(a) == 10);
    CHECK(pool.contains(a));
    CHECK(pool.bytes_in_use() == 16);   // 10 rounded up to the 16-byte alignment

    std::memset(a, 0xFF, 10);
    pool.free(a);
    CHECK(pool.bytes_in_use() == 0);
    auto* b = static_cast<uint8_t*>(pool.alloc(10));
    CHECK(b == a);       // first fit reuses the freed block
    CHECK(b[0] == 0);    // and zeroes it again
    CHECK(pool.alloc(0) == nullptr);
    pool.free(nullptr);  // ignored
}

TEST_CASE("LowPool refuses sizes that would wrap when rounded up") {
    LowPool pool(1 << 16);
    CHECK(pool.alloc(SIZE_MAX) == nullptr);
    CHECK(pool.alloc(SIZE_MAX - 7) == nullptr);
    CHECK(pool.alloc(size_t(0xFFFFFFF1u)) == nullptr);   // rounds to 0 in 32-bit arithmetic
    // The pool is unharmed: blocks are still distinct and nothing is recorded as in use.
    CHECK(pool.bytes_in_use() == 0);
    void* a = pool.alloc(16);
    void* b = pool.alloc(16);
    REQUIRE(a != nullptr);
    REQUIRE(b != nullptr);
    CHECK(a != b);
}

TEST_CASE("LowPool merges freed neighbours and reports exhaustion") {
    LowPool pool(1 << 16);   // rounded up to the allocation granularity (64 KB on Windows)
    void* a = pool.alloc(1000);
    void* b = pool.alloc(1000);
    void* c = pool.alloc(1000);
    REQUIRE(a != nullptr);
    REQUIRE(b != nullptr);
    REQUIRE(c != nullptr);
    pool.free(a);
    pool.free(b);
    // a and b are 1008 bytes each after rounding; merged, the 2016-byte block at a fits 2000 bytes.
    CHECK(pool.alloc(2000) == a);
    CHECK(pool.alloc(1 << 20) == nullptr);
    CHECK(pool.size_of(c) == 1000);
    CHECK(pool.size_of(static_cast<uint8_t*>(c) + 16) == 0);   // not the start of a block
    CHECK_FALSE(pool.contains(&pool));
}
