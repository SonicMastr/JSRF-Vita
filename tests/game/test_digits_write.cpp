// Decimal digits (0x001087D0) into dwords in guest memory.
#include <doctest/doctest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "digits/digits.h"
#include "guest_memory.h"
#include "kernel_fake.h"

using test_support::GuestMemory;

TEST_CASE("digits: write_digits fills, then writes the digits from the last dword back until the value runs out") {
    GuestMemory f(0x00230000, 0x00231000);
    test_support::FakeKernel kernel(f, 0x00230800, 0x00231000);
    uint32_t* d = &f.at<uint32_t>(0x00230000);
    auto run = [&](uint32_t value, uint32_t count, uint32_t fill) {
        for (uint32_t i = 0; i < 12; ++i) d[i] = 0xEEEEEEEE;
        CHECK(game::digits::write_digits(value, count, d, fill) == fill);
        return std::vector<uint32_t>(d, d + count + 1);   // and the dword after them, never written
    };
    CHECK(run(1234, 7, 0xFFFFFFFF) == std::vector<uint32_t>{0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 1, 2, 3, 4, 0xEEEEEEEE});
    CHECK(run(0, 3, 10) == std::vector<uint32_t>{10, 10, 0, 0xEEEEEEEE});
    CHECK(run(100, 4, 7) == std::vector<uint32_t>{7, 1, 0, 0, 0xEEEEEEEE});   // stops when the value runs out
    CHECK(run(98765, 3, 0) == std::vector<uint32_t>{7, 6, 5, 0xEEEEEEEE});    // or when the dwords do
    CHECK(run(0xFFFFFFFF, 10, 0) == std::vector<uint32_t>{4, 2, 9, 4, 9, 6, 7, 2, 9, 5, 0xEEEEEEEE});   // unsigned
    CHECK(run(5, 1, 3) == std::vector<uint32_t>{5, 0xEEEEEEEE});

    // A count of 0 would write before the dwords (the original's [EBX + ESI*4 - 4]); no caller passes one.
    const std::string message = test_support::stop_message([&] { game::digits::write_digits(5, 0, d, 0); });
    CHECK(message.find("0x001087D0") != std::string::npos);
}
