#include <doctest/doctest.h>

#include <memory>

#include "runtime/crash.h"

TEST_CASE("walk_ebp_chain follows saved frame pointers until null or non-increasing") {
    auto frames = std::make_unique<uint32_t[]>(8);
    const uint32_t base = uint32_t(uintptr_t(frames.get()));
    frames[0] = base + 8;   // saved EBP -> frame at [2]
    frames[1] = 0x1111;     // return address
    frames[2] = base + 16;  // -> frame at [4]
    frames[3] = 0x2222;
    frames[4] = 0;          // end of chain
    frames[5] = 0x3333;
    const auto rets = host::runtime::walk_ebp_chain(base, 32);
    CHECK(rets == std::vector<uint32_t>{0x1111, 0x2222, 0x3333});
    CHECK(host::runtime::walk_ebp_chain(base, 2).size() == 2);
    CHECK(host::runtime::walk_ebp_chain(0, 32).empty());
    CHECK(host::runtime::walk_ebp_chain(0x10, 32).empty());   // unreadable
}
