// The address register check (address_check.h): which programs it runs, what it counts and the line it logs.
#include "doctest.h"

#include <string>

#include "address_check.h"
#include "options.h"

using namespace jet2::device;

TEST_CASE("address check: a program reads through a0 when an instruction up to its last one says so") {
    const uint32_t plain[8] = {0, 0, 0, 0, 0, 0, 0, 1};        // two instructions, the second ends the program
    const uint32_t relative[8] = {0, 0, 0, 0, 0, 0, 0, 3};     // the last one reads through a0
    const uint32_t after_end[8] = {0, 0, 0, 1, 0, 0, 0, 2};    // what follows the end is not part of the program
    CHECK_FALSE(reads_through_address(plain, 2));
    CHECK(reads_through_address(relative, 2));
    CHECK_FALSE(reads_through_address(after_end, 2));
}

TEST_CASE("address check: draws with a negative a0 and with a read below c96 are counted since the start") {
    AddressCheck check;
    check.begin_draw();
    check.read(0, 107);
    check.read(57, 164);
    check.end_draw(100);
    check.begin_draw();
    check.read(-60, 58);   // c58 is copied in any case
    check.end_draw(4);
    check.begin_draw();
    check.read(-3, 93);
    check.end_draw(6);
    char line[200];
    REQUIRE(check.line(2000000, line, sizeof line));
    CHECK(std::string(line) ==
          "address register: 3 draws (110 vertices) read constants through a0, 2 with a0 < 0, 1 below c96; "
          "lowest a0 -60");
    CHECK_FALSE(check.line(2500000, line, sizeof line));   // once a second
    CHECK(check.line(3000000, line, sizeof line));
}

TEST_CASE("address check: its option") {
    Options options;
    CHECK_FALSE(options.check_address);
    CHECK(apply_option(options, "--check-address", "1"));
    CHECK(options.check_address);
    CHECK(apply_option(options, "--check-address", "0"));
    CHECK_FALSE(options.check_address);
}
