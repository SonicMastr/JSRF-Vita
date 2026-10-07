// The memory-unit stubs left in xpp.cpp (spec M2 §5; M4a-D2): the game has no memory unit.
#include <doctest/doctest.h>
#include <xapi/xpp.h>

#include <cstddef>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>

#include "guest_block.h"

using test_support::g;
#include <vector>

TEST_CASE("XMountMUA fails and XUnmountMU reports the unit as not mounted (spec M4a-D2, plan ruling R6)") {
    test_support::GuestBlock block;   // the drive letter is written to guest memory (spec M14-D3)
    char drive = 'X';   // the original clears *drive on entry (0x001BE7E7) and leaves it 0 on failure
    CHECK(xapi::XMountMUA(0, 0, g(&drive)) == 1167);
    CHECK(drive == 0);
    CHECK(xapi::XMountMUA(0, 0, nullptr) == 1167);   // drive is optional in the original (TEST EAX,EAX at 0x001BE7EA)
    CHECK(xapi::XUnmountMU(0, 0) == 15);   // ERROR_INVALID_DRIVE: `PUSH 0xF; POP EAX` at 0x001BE912
    CHECK(xapi::XUnmountMU(3, 1) == 15);
}

TEST_CASE("every memory-unit stub matches a stdcall redirect=yes row of symbols/xdk.csv (spec M2 §3.3)") {
    std::ifstream f(std::string(JSRF_SOURCE_DIR) + "/symbols/xdk.csv", std::ios::binary);
    std::stringstream text;
    text << f.rdbuf();
    const std::string csv = text.str();
    REQUIRE_FALSE(csv.empty());
    struct Expected {
        const char* name;
        const void* function;
    };
    const Expected expected[] = {
        {"XMountMUA", reinterpret_cast<const void*>(&xapi::XMountMUA)},
        {"XUnmountMU", reinterpret_cast<const void*>(&xapi::XUnmountMU)},
    };
    const std::vector<xapi::XdkReplacement>& actual = xapi::xpp_replacements();
    REQUIRE(actual.size() == std::size(expected));
    for (size_t i = 0; i < actual.size(); ++i) {
        INFO(expected[i].name);
        CHECK(std::string(actual[i].name) == expected[i].name);
        CHECK(actual[i].function == expected[i].function);
        CHECK(actual[i].conv == xkrnl::CallConv::Stdcall);
        CHECK(csv.find("," + std::string(expected[i].name) + ",XAPILIB,stdcall,yes,") != std::string::npos);
    }
}
