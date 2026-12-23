// The decoding of a resolved import stub (profile/import_targets.h).
#include <doctest.h>

#include "import_targets.h"

using jet2::profile::stub_target;

TEST_CASE("import targets: a resolved stub's address is read from its two moves") {
    // movw ip, #0x5678; movt ip, #0xE012; bx ip. An ARM move of 16 bits holds them as imm4 (bits 16-19) and imm12.
    const uint32_t stub[3] = {0xE305C678, 0xE34EC012, 0xE12FFF1C};
    CHECK(stub_target(stub) == 0xE0125678u);
}

TEST_CASE("import targets: words that are not a resolved stub give no address") {
    const uint32_t unresolved[3] = {0xE3E00102, 0xE12FFF1E, 0xE1A00000};   // mvn r0, #0x80000000; bx lr; nop
    CHECK(stub_target(unresolved) == 0);
    const uint32_t through_r0[3] = {0xE3050678, 0xE34E0012, 0xE12FFF10};   // the same moves and jump through r0
    CHECK(stub_target(through_r0) == 0);
    const uint32_t no_jump[3] = {0xE305C678, 0xE34EC012, 0xE1A00000};      // the two moves, then a nop
    CHECK(stub_target(no_jump) == 0);
}
