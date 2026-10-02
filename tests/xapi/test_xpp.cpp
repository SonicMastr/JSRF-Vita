#include <doctest/doctest.h>
#include <xapi/xpp.h>

#include <cstddef>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

namespace {
uint32_t g_last_error = 0;
void XBOXAPI record_last_error(uint32_t error) {
    g_last_error = error;
}
}  // namespace

TEST_CASE("XPP stubs report that nothing is attached (spec M2 §5)") {
    xapi::set_services(xapi::Services{&record_last_error});
    xapi::XInitDevices(0, nullptr);
    CHECK(xapi::XGetDevices(nullptr) == 0);
    uint32_t insertions = 7, removals = 7;
    CHECK(xapi::XGetDeviceChanges(nullptr, &insertions, &removals) == 0);   // FALSE: nothing changed
    CHECK(insertions == 0);
    CHECK(removals == 0);
    g_last_error = 0;
    CHECK(xapi::XInputOpen(nullptr, 0, 0, nullptr) == nullptr);
    CHECK(g_last_error == 1167);   // ERROR_DEVICE_NOT_CONNECTED, through the game's own SetLastError
    CHECK(xapi::XInputGetState(nullptr, nullptr) == 1167);
    char drive = 'X';   // the original clears *drive on entry (0x001BE7E7) and leaves it 0 on failure
    CHECK(xapi::XMountMUA(0, 0, &drive) == 1167);
    CHECK(drive == 0);
    CHECK(xapi::XMountMUA(0, 0, nullptr) == 1167);   // drive is optional in the original (TEST EAX,EAX at 0x001BE7EA)
    xapi::set_services(xapi::Services{});
}

TEST_CASE("every XPP stub matches a stdcall redirect=yes row of symbols/xdk.csv (spec M2 §3.3)") {
    std::ifstream f(std::string(JSRF_SOURCE_DIR) + "/symbols/xdk.csv", std::ios::binary);
    std::stringstream text;
    text << f.rdbuf();
    const std::string csv = text.str();
    REQUIRE_FALSE(csv.empty());
    // Each name must be bound to its own stub. A swapped pair would pop the wrong number of argument bytes off the
    // guest's stack, so compare the exact name -> function pair, not just that a function exists.
    struct Expected {
        const char* name;
        const void* function;
    };
    const Expected expected[] = {
        {"XInitDevices", reinterpret_cast<const void*>(&xapi::XInitDevices)},
        {"XGetDevices", reinterpret_cast<const void*>(&xapi::XGetDevices)},
        {"XGetDeviceChanges", reinterpret_cast<const void*>(&xapi::XGetDeviceChanges)},
        {"XInputOpen", reinterpret_cast<const void*>(&xapi::XInputOpen)},
        {"XInputGetState", reinterpret_cast<const void*>(&xapi::XInputGetState)},
        {"XMountMUA", reinterpret_cast<const void*>(&xapi::XMountMUA)},
    };
    const std::vector<xapi::XdkReplacement>& actual = xapi::xpp_replacements();
    REQUIRE(actual.size() == std::size(expected));
    for (size_t i = 0; i < actual.size(); ++i) {
        INFO(expected[i].name);
        CHECK(std::string(actual[i].name) == expected[i].name);
        CHECK(actual[i].function == expected[i].function);
        CHECK(actual[i].conv == xkrnl::CallConv::Stdcall);
        // Columns: address,name,library,callconv,redirect,prologue.
        CHECK(csv.find("," + std::string(expected[i].name) + ",XAPILIB,stdcall,yes,") != std::string::npos);
    }
}
