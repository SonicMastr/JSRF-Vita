// The XPP input replacements (spec M4a §4.3) over a fake input source, with Xbox-layout structures. Expected bytes and
// results are worked out by hand from the XDK layouts (libs/xapi/include/xapi/xinput_types.h) and the originals'
// behaviour cited there.
#include <doctest/doctest.h>
#include <xapi/input.h>
#include <xapi/xinput_types.h>
#include <xapi/xpp.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#include "../xkrnl/kernel_fixture.h"
#include "kernel_state.h"

namespace {

// A source the test sets by hand, and that remembers what the replacements asked of it.
struct FakeSource : xapi::InputSource {
    uint32_t mask = 0;
    std::array<uint32_t, 4> generation{};
    std::array<xapi::GamepadState, 4> states{};
    std::vector<std::pair<int, uint32_t>> polls;       // (port, poll index) of every state() call
    std::vector<std::array<int, 3>> rumbles;           // (port, left, right) of every rumble() call
    uint32_t connected_mask() override { return mask; }
    uint32_t port_generation(int port) override { return generation[size_t(port)]; }
    xapi::GamepadState state(int port, uint32_t poll_index) override {
        polls.emplace_back(port, poll_index);
        return states[size_t(port)];
    }
    void rumble(int port, uint16_t left, uint16_t right) override { rumbles.push_back({port, left, right}); }
};

// The device types are compared by guest address and never read (input.h), so no guest memory is needed for them.
xmem::GuestAddr gamepad_type() {
    return xapi::kGamepadDeviceType;
}
xmem::GuestAddr memory_unit_type() {
    return xapi::kMemoryUnitDeviceType;
}

uint32_t g_last_error = 0;
void XBOXAPI record_last_error(uint32_t error) {
    g_last_error = error;
}

std::vector<std::string> logged_lines() {
    std::lock_guard<std::mutex> guard(g_log_lock);
    return g_log;
}

// Sets the source for one test case and clears it (and the SetLastError service) afterwards.
struct SourceScope {
    explicit SourceScope(xapi::InputSource* source) {
        xapi::set_input_source(source);
        xapi::set_services(xapi::Services{test_support::routine<&record_last_error>()});
    }
    ~SourceScope() {
        xapi::set_input_source(nullptr);
        xapi::set_services(xapi::Services{});
    }
};

}  // namespace

TEST_CASE("XINPUT structures have the XDK layout (xbox.h; offsets checked against 0x001C3E14, 0x001C3C22, 0x00166CD0)") {
    CHECK(sizeof(xapi::XINPUT_GAMEPAD) == 18);
    CHECK(sizeof(xapi::XINPUT_STATE) == 22);
    CHECK(offsetof(xapi::XINPUT_STATE, Gamepad) == 4);
    CHECK(sizeof(xapi::XINPUT_CAPABILITIES) == 25);
    CHECK(offsetof(xapi::XINPUT_CAPABILITIES, In) == 3);    // wButtons at caps+3, where the game reads it
    CHECK(offsetof(xapi::XINPUT_CAPABILITIES, Out) == 21);
    CHECK(offsetof(xapi::XINPUT_FEEDBACK, Rumble) == 0x42);
    CHECK(sizeof(xapi::XINPUT_FEEDBACK) == 0x46);
    CHECK(sizeof(xapi::XDEVICE_PREALLOC_TYPE) == 8);
}

TEST_CASE("XGetDevices reports the source's gamepad ports and no memory unit") {
    FakeSource fake;
    SourceScope scope(&fake);
    CHECK(xapi::XGetDevices(gamepad_type()) == 0);
    fake.mask = 0b0101;
    CHECK(xapi::XGetDevices(gamepad_type()) == 0b0101);
    fake.mask = 0x13;   // only ports 0-3 exist
    CHECK(xapi::XGetDevices(gamepad_type()) == 0x3);
    CHECK(xapi::XGetDevices(memory_unit_type()) == 0);
    xapi::set_input_source(nullptr);
    CHECK(xapi::XGetDevices(gamepad_type()) == 0);   // no source: no controller, as the M2 stub
}

TEST_CASE("set_device_type_addresses moves the device types the functions compare with") {
    FakeSource fake;
    SourceScope scope(&fake);
    fake.mask = 0b0011;
    const xmem::GuestAddr gamepad = 0x00400010, memory_unit = 0x00400020;
    xapi::set_device_type_addresses(gamepad, memory_unit);
    CHECK(xapi::XGetDevices(gamepad) == 0b0011);
    CHECK(xapi::XGetDevices(memory_unit) == 0);
    CHECK(xapi::XGetDevices(gamepad_type()) == 0);   // the XBE's address is an unknown type now
    xapi::set_device_type_addresses(xapi::kGamepadDeviceType, xapi::kMemoryUnitDeviceType);
    CHECK(xapi::XGetDevices(gamepad_type()) == 0b0011);
}

TEST_CASE("XGetDeviceChanges reports insertions and removals since the last report, and logs them") {
    KernelFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    {
        std::lock_guard<std::mutex> guard(g_log_lock);
        g_log.clear();
    }
    FakeSource fake;
    SourceScope scope(&fake);
    uint32_t ins = 99, rem = 99;

    fake.mask = 0b01;
    CHECK(xapi::XGetDevices(gamepad_type()) == 0b01);   // the baseline (0x001BD5FF sets previous = current)
    CHECK(xapi::XGetDeviceChanges(gamepad_type(), g(&ins), g(&rem)) == 0);
    CHECK(ins == 0);
    CHECK(rem == 0);

    fake.mask = 0b11;   // a pad on port 1
    CHECK(xapi::XGetDeviceChanges(gamepad_type(), g(&ins), g(&rem)) == 1);
    CHECK(ins == 0b10);
    CHECK(rem == 0);
    CHECK(xapi::XGetDeviceChanges(gamepad_type(), g(&ins), g(&rem)) == 0);   // reported once

    fake.mask = 0b01;   // port 1 unplugged
    CHECK(xapi::XGetDeviceChanges(gamepad_type(), g(&ins), g(&rem)) == 1);
    CHECK(ins == 0);
    CHECK(rem == 0b10);

    fake.generation[0] = 1;   // port 0's device replaced without the port ever reading empty (ruling R2)
    CHECK(xapi::XGetDeviceChanges(gamepad_type(), g(&ins), g(&rem)) == 1);
    CHECK(ins == 0b01);       // as 0x001BD621: both a removal and an insertion
    CHECK(rem == 0b01);

    CHECK(xapi::XGetDeviceChanges(memory_unit_type(), g(&ins), g(&rem)) == 0);
    CHECK(ins == 0);
    CHECK(rem == 0);

    fake.mask = 0b11;
    CHECK(xapi::XGetDevices(gamepad_type()) == 0b11);

    const std::vector<std::string> expected = {"input: port 0 connected",    "input: port 1 connected",
                                               "input: port 1 disconnected", "input: port 0 disconnected",
                                               "input: port 0 connected",    "input: port 1 connected"};
    CHECK(logged_lines() == expected);
}

TEST_CASE("XGetDeviceChanges before any XGetDevices reports the connected ports as inserted") {
    test_support::GuestBlock block;
    FakeSource fake;
    SourceScope scope(&fake);
    fake.mask = 0b01;
    uint32_t ins = 0, rem = 0;
    CHECK(xapi::XGetDeviceChanges(gamepad_type(), g(&ins), g(&rem)) == 1);
    CHECK(ins == 0b01);
    CHECK(rem == 0);
}

TEST_CASE("XInitDevices makes the ports connected at that moment the baseline, so they are not changes") {
    // The game's DirectInput shim fails EnumDevices when XGetDeviceChanges is TRUE (0x001669D7, survey §1.2) and its
    // input init then stops at the failed call at 0x0005F40B, leaving the 2D device at 0x00251D74 null. Pads present at
    // XInitDevices are treated as already enumerated and absorbed into the baseline; on hardware they would surface
    // later through the change bit, but here that report would be fatal (see the comment above XInitDevices in
    // libs/xapi/src/input.cpp).
    test_support::GuestBlock block;
    FakeSource fake;
    SourceScope scope(&fake);
    fake.mask = 0b01;
    fake.generation[0] = 3;   // xplat bumps a port's generation when a pad arrives, so port 0 starts above 0 (ruling R2)
    xapi::XInitDevices(0, nullptr);
    uint32_t ins = 99, rem = 99;
    CHECK(xapi::XGetDeviceChanges(gamepad_type(), g(&ins), g(&rem)) == 0);
    CHECK(ins == 0);
    CHECK(rem == 0);
    fake.mask = 0b11;   // a pad plugged in after the game started is a change
    CHECK(xapi::XGetDeviceChanges(gamepad_type(), g(&ins), g(&rem)) == 1);
    CHECK(ins == 0b10);
    CHECK(rem == 0);
}

TEST_CASE("XGetDevices with an unknown device type warns and reports none") {
    KernelFixture f;
    FakeSource fake;
    SourceScope scope(&fake);
    fake.mask = 1;
    // 0x001BC86C is the third XDEVICE_TYPE XInputOpen knows (0x001C3BB6); the game never passes it.
    CHECK(xapi::XGetDevices(0x001BC86C) == 0);
}

TEST_CASE("XInputOpen opens a connected gamepad port and fails otherwise through SetLastError") {
    KernelFixture f;
    FakeSource fake;
    SourceScope scope(&fake);
    fake.mask = 0b01;
    const xmem::GuestAddr handle = xapi::XInputOpen(gamepad_type(), 0, 0, 0);
    REQUIRE(handle != 0);
    // The guest address of an 8-byte record in the kernel pool, the same size on every host (spec M14-D4).
    CHECK(xkrnl::detail::state().pool.size_of(xmem::host<void>(handle)) == 8);

    g_last_error = 0;
    CHECK(xapi::XInputOpen(gamepad_type(), 1, 0, 0) == 0);
    CHECK(g_last_error == 1167);   // ERROR_DEVICE_NOT_CONNECTED
    g_last_error = 0;
    CHECK(xapi::XInputOpen(memory_unit_type(), 0, 0, 0) == 0);
    CHECK(g_last_error == 87);     // ERROR_INVALID_PARAMETER, as 0x001C3C09 for a type it does not open
    g_last_error = 0;
    CHECK(xapi::XInputOpen(gamepad_type(), 4, 0, 0) == 0);
    CHECK(g_last_error == 87);
    xapi::XInputClose(handle);
}

TEST_CASE("XInputGetCapabilities describes a standard gamepad with every button, axis and motor") {
    KernelFixture f;
    FakeSource fake;
    SourceScope scope(&fake);
    fake.mask = 0b01;
    const xmem::GuestAddr handle = xapi::XInputOpen(gamepad_type(), 0, 0, 0);
    REQUIRE(handle);
    xapi::XINPUT_CAPABILITIES caps;
    std::memset(&caps, 0x5A, sizeof caps);
    CHECK(xapi::XInputGetCapabilities(handle, g(&caps)) == 0);
    uint8_t bytes[25];
    std::memcpy(bytes, &caps, sizeof bytes);
    // SubType 1 (XINPUT_DEVSUBTYPE_GC_GAMEPAD), Reserved 0, then 22 bytes of 0xFF: wButtons 0xFFFF, the 8 analog
    // bytes, the 4 thumbs (0xFFFF each) and the two motors.
    CHECK(bytes[0] == 1);
    CHECK(bytes[1] == 0);
    CHECK(bytes[2] == 0);
    for (size_t i = 3; i < 25; ++i) {
        CAPTURE(i);
        CHECK(bytes[i] == 0xFF);
    }
    fake.mask = 0;
    CHECK(xapi::XInputGetCapabilities(handle, g(&caps)) == 1167);
    xapi::XInputClose(handle);
}

TEST_CASE("XInputGetState reads the source at each poll index and counts packets on change") {
    KernelFixture f;
    FakeSource fake;
    SourceScope scope(&fake);
    fake.mask = 0b01;
    const xmem::GuestAddr handle = xapi::XInputOpen(gamepad_type(), 0, 0, 0);
    REQUIRE(handle);

    xapi::GamepadState pressed;
    pressed.buttons = xapi::kButtonStart | xapi::kButtonDpadUp;   // 0x0011
    pressed.analog[xapi::kAnalogA] = 255;
    pressed.analog[xapi::kAnalogRightTrigger] = 200;
    pressed.thumb_lx = 1000;
    pressed.thumb_ly = -2;
    pressed.thumb_rx = -32768;
    pressed.thumb_ry = 32767;
    fake.states[0] = pressed;

    xapi::XINPUT_STATE s{};
    CHECK(xapi::XInputPoll(handle) == 0);   // XInputPoll does not read the source (spec M4a §4.3)
    CHECK(fake.polls.empty());
    CHECK(xapi::XInputGetState(handle, g(&s)) == 0);
    uint8_t bytes[22];
    std::memcpy(bytes, &s, sizeof bytes);
    const uint8_t expected[22] = {
        0x01, 0x00, 0x00, 0x00,                          // dwPacketNumber 1: the state changed from neutral
        0x11, 0x00,                                      // wButtons
        0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC8,  // bAnalogButtons: A 255, RT 200
        0xE8, 0x03,                                      // sThumbLX 1000
        0xFE, 0xFF,                                      // sThumbLY -2
        0x00, 0x80,                                      // sThumbRX -32768
        0xFF, 0x7F,                                      // sThumbRY 32767
    };
    CHECK(std::memcmp(bytes, expected, sizeof bytes) == 0);

    CHECK(xapi::XInputGetState(handle, g(&s)) == 0);   // same state: same packet
    CHECK(s.dwPacketNumber == 1);
    fake.states[0] = xapi::GamepadState{};
    CHECK(xapi::XInputGetState(handle, g(&s)) == 0);
    CHECK(s.dwPacketNumber == 2);
    CHECK(s.Gamepad.wButtons == 0);

    fake.mask = 0;   // unplugged (ruling R5): the last state, ERROR_DEVICE_NOT_CONNECTED, no poll consumed
    CHECK(xapi::XInputGetState(handle, g(&s)) == 1167);
    CHECK(s.dwPacketNumber == 2);
    CHECK(xapi::XInputPoll(handle) == 1167);
    fake.mask = 0b01;
    CHECK(xapi::XInputGetState(handle, g(&s)) == 0);

    const std::vector<std::pair<int, uint32_t>> polls = {{0, 0}, {0, 1}, {0, 2}, {0, 3}};
    CHECK(fake.polls == polls);
    xapi::XInputClose(handle);
}

TEST_CASE("XInputSetState hands the motors to the source, completes at once and signals the event") {
    KernelFixture f;
    FakeSource fake;
    SourceScope scope(&fake);
    fake.mask = 0b10;
    const xmem::GuestAddr handle = xapi::XInputOpen(gamepad_type(), 1, 0, 0);
    REQUIRE(handle);
    xkrnl::HANDLE event = 0;
    REQUIRE(xkrnl::NtCreateEvent(g(&event), nullptr, xkrnl::NotificationEvent, xkrnl::FALSE) == xkrnl::STATUS_SUCCESS);

    xapi::XINPUT_FEEDBACK feedback{};
    feedback.Header.dwStatus = 0x3E5;   // ERROR_IO_PENDING, what the original leaves until the transfer ends
    feedback.Header.hEvent = uint32_t(uintptr_t(event));
    feedback.Rumble.wLeftMotorSpeed = 0x1000;
    feedback.Rumble.wRightMotorSpeed = 0x2000;
    CHECK(xapi::XInputSetState(handle, g(&feedback)) == 0);
    CHECK(feedback.Header.dwStatus == 0);
    const std::vector<std::array<int, 3>> rumbles = {{1, 0x1000, 0x2000}};
    CHECK(fake.rumbles == rumbles);
    xkrnl::LARGE_INTEGER zero{0};
    CHECK(xkrnl::NtWaitForSingleObject(event, xkrnl::FALSE, g(&zero)) == xkrnl::STATUS_WAIT_0);   // signalled

    feedback.Header.hEvent = 0;   // no event: fine too
    CHECK(xapi::XInputSetState(handle, g(&feedback)) == 0);

    fake.mask = 0;
    CHECK(xapi::XInputSetState(handle, g(&feedback)) == 1167);
    CHECK(feedback.Header.dwStatus == 1167);
    xkrnl::NtClose(event);
    xapi::XInputClose(handle);
}

TEST_CASE("the input functions reject a handle XInputOpen did not return") {
    KernelFixture f;
    FakeSource fake;
    SourceScope scope(&fake);
    fake.mask = 1;
    xapi::XINPUT_STATE s{};
    xapi::XINPUT_CAPABILITIES caps{};
    xapi::XINPUT_FEEDBACK feedback{};
    CHECK(xapi::XInputGetState(0, g(&s)) == 87);
    CHECK(xapi::XInputGetCapabilities(0, g(&caps)) == 87);
    CHECK(xapi::XInputSetState(0, g(&feedback)) == 87);
    CHECK(xapi::XInputPoll(0) == 87);
    // A record that looks like a handle (the tag, port 0) but that XInputOpen never gave out, and a handle after its
    // close: both are refused by their guest address, before anything is read through them.
    const uint32_t forged_record[2] = {0x58496E70, 0};
    const xmem::GuestAddr forged = test_support::GuestBlock::addr(f.block.make<uint32_t[2]>());
    std::memcpy(xmem::host<void>(forged), forged_record, sizeof forged_record);
    CHECK(xapi::XInputPoll(forged) == 87);
    const xmem::GuestAddr closed = xapi::XInputOpen(gamepad_type(), 0, 0, 0);
    REQUIRE(closed != 0);
    CHECK(xapi::XInputPoll(closed) == 0);
    xapi::XInputClose(closed);
    CHECK(xapi::XInputPoll(closed) == 87);
    xapi::XInitDevices(0, nullptr);   // the game's call (0x00166858): nothing to start
}

TEST_CASE("XInputClose ignores a handle XInputOpen did not return, with one warning (spec M4a section 4.3, M2-D7)") {
    g_log.clear();
    KernelFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    FakeSource fake;
    SourceScope scope(&fake);
    fake.mask = 1;
    xapi::XInputClose(0);
    xapi::XInputClose(0);   // the same bad handle again: no second warning
    CHECK(count_log_lines_starting_with("XInputClose") == 1);
    const xmem::GuestAddr handle = xapi::XInputOpen(gamepad_type(), 0, 0, 0);
    REQUIRE(handle != 0);
    xapi::XInputClose(handle);    // a real handle closes silently
    CHECK(count_log_lines_starting_with("XInputClose") == 1);
}

TEST_CASE("every input replacement matches a stdcall redirect=yes row of symbols/xdk.csv (spec M4a-D2)") {
    std::ifstream file(std::string(JSRF_SOURCE_DIR) + "/symbols/xdk.csv", std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    const std::string csv = text.str();
    REQUIRE_FALSE(csv.empty());
    // Each name must be bound to its own function: a swapped pair would pop the wrong number of argument bytes.
    struct Expected {
        const char* name;
        const void* function;
    };
    const Expected expected[] = {
        {"XInitDevices", reinterpret_cast<const void*>(&xapi::XInitDevices)},
        {"XGetDevices", reinterpret_cast<const void*>(&xapi::XGetDevices)},
        {"XGetDeviceChanges", reinterpret_cast<const void*>(&xapi::XGetDeviceChanges)},
        {"XInputOpen", reinterpret_cast<const void*>(&xapi::XInputOpen)},
        {"XInputClose", reinterpret_cast<const void*>(&xapi::XInputClose)},
        {"XInputGetCapabilities", reinterpret_cast<const void*>(&xapi::XInputGetCapabilities)},
        {"XInputPoll", reinterpret_cast<const void*>(&xapi::XInputPoll)},
        {"XInputGetState", reinterpret_cast<const void*>(&xapi::XInputGetState)},
        {"XInputSetState", reinterpret_cast<const void*>(&xapi::XInputSetState)},
    };
    const std::vector<xkrnl::XdkReplacement>& actual = xapi::input_replacements();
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
