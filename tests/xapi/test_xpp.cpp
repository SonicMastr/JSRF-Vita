#include <doctest/doctest.h>
#include <xapi/xpp.h>

#include <fstream>
#include <sstream>
#include <string>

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
    char drive = 0;
    CHECK(xapi::XMountMUA(0, 0, &drive) == 1167);
    xapi::set_services(xapi::Services{});
}

TEST_CASE("every XPP stub matches a stdcall redirect=yes row of symbols/xdk.csv (spec M2 §3.3)") {
    std::ifstream f(std::string(JSRF_SOURCE_DIR) + "/symbols/xdk.csv", std::ios::binary);
    std::stringstream text;
    text << f.rdbuf();
    const std::string csv = text.str();
    REQUIRE_FALSE(csv.empty());
    CHECK(xapi::xpp_replacements().size() == 6);
    for (const xapi::XdkReplacement& r : xapi::xpp_replacements()) {
        INFO(r.name);
        // Columns: address,name,library,callconv,redirect,prologue.
        CHECK(csv.find("," + std::string(r.name) + ",XAPILIB,stdcall,yes,") != std::string::npos);
        CHECK(r.conv == xkrnl::CallConv::Stdcall);
        CHECK(r.function != nullptr);
    }
}
