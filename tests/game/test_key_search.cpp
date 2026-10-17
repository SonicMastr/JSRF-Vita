#include <doctest/doctest.h>
#include "common/key_search.h"
#include "guest_memory.h"
#include <xmem/guest.h>
#include <array>
#include <cerrno>
#include <cfenv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace {
constexpr uint32_t kTable = 0x1000;
constexpr uint32_t kHalf = 0x001C4550;
constexpr uint32_t kUnsigned = 0x001C4558;
struct KeyFixture {
    test_support::GuestMemory memory{0, 0x210000};
    KeyFixture() {
        std::memset(xmem::host<uint8_t>(0), 0xA5, 0x210000);
        constant(kHalf, 0.5f);
        constant(kUnsigned, 4294967296.0f);
    }
    std::vector<uint8_t> snapshot() const {
        return {xmem::host<uint8_t>(0), xmem::host<uint8_t>(0x210000)};
    }
    void constant(uint32_t address, float value) {
        std::memcpy(xmem::host<uint8_t>(address), &value, 4);
    }
    void key(uint32_t index, uint32_t value, uint32_t table = kTable) {
        const uint32_t address = table + (index << 4);
        std::memcpy(xmem::host<uint8_t>(address), &value, 4);
    }
    void keys(std::initializer_list<uint32_t> values, uint32_t table = kTable) {
        uint32_t index = 0;
        for (uint32_t value : values) key(index++, value, table);
    }
    uint32_t run(float query, uint32_t first, uint32_t last, uint32_t table = kTable) {
        return game::find_key_interval(xmem::host<uint8_t>(table), query, first, last);
    }
};
float float_bits(uint32_t bits) {
    float value;
    std::memcpy(&value, &bits, 4);
    return value;
}
}  // namespace

TEST_CASE("key search includes endpoints and selects the following interval at an equal key") {
    KeyFixture f;
    f.keys({0, 10, 20, 30, 40, 50});
    CHECK(f.run(-1.0f, 0, 5) == 0xFFFFFFFFu);
    CHECK(f.run(0.0f, 0, 5) == 0);
    CHECK(f.run(9.5f, 0, 5) == 0);
    CHECK(f.run(10.0f, 0, 5) == 1);
    CHECK(f.run(29.0f, 0, 5) == 2);
    CHECK(f.run(30.0f, 0, 5) == 3);
    CHECK(f.run(50.0f, 0, 5) == 5);
    CHECK(f.run(51.0f, 0, 5) == 0xFFFFFFFFu);
}
TEST_CASE("key search rejects unordered queries and infinities with finite keys") {
    KeyFixture f;
    f.keys({0, 10, 20, 30});
    for (uint32_t bits : {0x7FC12345u, 0xFFC12345u, 0x7F800001u, 0xFF800001u,
                          0x7F800000u, 0xFF800000u}) {
        CHECK(f.run(float_bits(bits), 0, 3) == 0xFFFFFFFFu);
    }
    CHECK(f.run(-0.0f, 0, 3) == 0);
    CHECK(f.run(0.0f, 0, 3) == 0);
}
TEST_CASE("key search keeps lower keys exact but rounds the upper key to float") {
    KeyFixture f;
    f.keys({16777216, 16777217, 16777219});
    CHECK(f.run(16777216.0f, 1, 2) == 0xFFFFFFFFu);
    CHECK(f.run(16777216.0f, 0, 2) == 0);
    CHECK(f.run(16777218.0f, 1, 2) == 1);
    CHECK(f.run(16777220.0f, 1, 2) == 2);
    f.keys({0, 2147483648u, 0xFFFFFFFFu});
    CHECK(f.run(2147483648.0f, 0, 2) == 1);
    CHECK(f.run(4294967296.0f, 0, 2) == 2);
}
TEST_CASE("key search keeps the original duplicate and narrow range behavior") {
    KeyFixture f;
    f.keys({5, 5, 5, 10, 10, 20});
    CHECK(f.run(5.0f, 0, 5) == 2);
    CHECK(f.run(10.0f, 0, 5) == 4);
    CHECK(f.run(20.0f, 5, 5) == 5);
    CHECK(f.run(19.0f, 5, 5) == 0xFFFFFFFFu);
    CHECK(f.run(10.0f, 4, 3) == 4);  // The next-key early return precedes the upper endpoint.
}
TEST_CASE("key search tolerates unaligned and aliased input without writing it") {
    KeyFixture f;
    constexpr uint32_t unaligned = kTable + 3;
    f.keys({0, 10, 20, 30}, unaligned);
    const auto before = f.snapshot();
    CHECK(f.run(15.0f, 0, 3, unaligned) == 1);
    CHECK(f.snapshot() == before);
    // The first key aliases the live midpoint constant. No midpoint is needed.
    f.key(1, 0x40000000u, kHalf);
    const auto aliased_before = f.snapshot();
    CHECK(f.run(1060000000.0f, 0, 1, kHalf) == 0);
    CHECK(f.snapshot() == aliased_before);
}
TEST_CASE("key search wraps the guest index shift and preserves extreme result bits") {
    KeyFixture f;
    f.key(0x80000000u, 5);
    f.key(0x80000001u, 10);
    CHECK(f.run(7.0f, 0x80000000u, 0x80000001u) == 0x80000000u);
    f.key(0xFFFFFFFEu, 5);
    f.key(0xFFFFFFFFu, 10);
    CHECK(f.run(7.0f, 0xFFFFFFFEu, 0xFFFFFFFFu) == 0xFFFFFFFEu);
    CHECK(f.run(10.0f, 0xFFFFFFFEu, 0xFFFFFFFFu) == 0xFFFFFFFFu);
    f.key(0u, 10);
    CHECK(f.run(7.0f, 0xFFFFFFFFu, 0u) == 0xFFFFFFFFu);
}
TEST_CASE("key search reads the unsigned correction constant instead of assuming a cast") {
    KeyFixture f;
    f.constant(kUnsigned, 0.0f);
    f.keys({0xFFFFFFF6u, 0xFFFFFFFBu, 0});
    CHECK(f.run(-7.0f, 0, 2) == 0);
    CHECK(f.run(-5.0f, 0, 2) == 1);
    CHECK(f.run(0.0f, 0, 2) == 2);
}
TEST_CASE("key search rejects a NaN correction and retains ordered infinity comparisons") {
    KeyFixture f;
    f.keys({0x80000000u, 0x80000001u, 0xFFFFFFFFu});
    f.constant(kUnsigned, float_bits(0x7FC00001u));
    CHECK(f.run(0.0f, 0, 2) == 0xFFFFFFFFu);
    f.constant(kUnsigned, std::numeric_limits<float>::infinity());
    CHECK(f.run(0.0f, 0, 2) == 0xFFFFFFFFu);
    CHECK(f.run(std::numeric_limits<float>::infinity(), 0, 2) == 2);
}
TEST_CASE("key search preserves errno and rounding control through midpoint calls") {
    KeyFixture f;
    f.keys({0, 10, 20, 30, 40, 50});
    const int rounding = std::fegetround();
    errno = E2BIG;
    CHECK(f.run(35.0f, 0, 5) == 3);
    CHECK(errno == E2BIG);
    CHECK(std::fegetround() == rounding);
}

