// The XPP input replacements (spec M4a §4.3). Every function runs on the game's main thread (survey §1.3: one
// XGetDeviceChanges, XGetDevices, XInputPoll and XInputGetState per tick from the DirectInput shim at 0x00166590-
// 0x00167E40), and the host sets the source before the game starts, so the tables below need no lock.
#include "xapi/input.h"

#include <xkrnl/functions.h>
#include <xkrnl/log.h>

#include <array>
#include <cstring>
#include <set>

#include "last_error.h"

namespace xapi {
namespace {

// Win32 error codes the XDK returns (winerror.h; 0x57 and 0x48F appear in 0x001C3BA1 and 0x001C3E14).
constexpr uint32_t kErrorNotEnoughMemory = 8;          // ERROR_NOT_ENOUGH_MEMORY
constexpr uint32_t kErrorInvalidParameter = 87;        // ERROR_INVALID_PARAMETER (0x57)
constexpr uint32_t kErrorDeviceNotConnected = 1167;    // ERROR_DEVICE_NOT_CONNECTED (0x48F)

// XINPUT_CAPABILITIES.SubType of the standard pad (XDK xbox.h XINPUT_DEVSUBTYPE_GC_GAMEPAD); the game names it
// "Microsoft Xbox Standard game pad" (0x00166CD0).
constexpr uint8_t kSubTypeGamepad = 1;

// What XInputOpen returns: the guest address of a small record in the kernel pool, 8 bytes on every host (spec
// M14-D4). The tag is an arbitrary value that marks a live handle.
constexpr uint32_t kHandleTag = 0x58496E70;
struct InputHandle {
    uint32_t tag;
    int32_t port;
};
static_assert(sizeof(InputHandle) == 8, "the handle record has the same size on every host (spec M14-D4)");

// Per-port state for the whole run (it survives the game closing and reopening a port after a hot-plug).
struct PortTable {
    uint32_t poll_index = 0;      // XInputGetState calls of a connected port so far (M4a-D4)
    uint32_t packet_number = 0;   // grows when the state changes (spec §4.3)
    GamepadState last_state;      // the state last reported
};

// The mask and per-port generations last reported to the game, the way XAPI keeps them in XDEVICE_TYPE (+0 current,
// +4 changed, +8 previous; 0x001BD5FF, 0x001BD621; plan ruling R2).
struct ReportedDevices {
    uint32_t mask = 0;
    std::array<uint32_t, kInputPorts> generation{};
};

InputSource* g_source = nullptr;
std::array<PortTable, kInputPorts> g_ports;
ReportedDevices g_reported;   // XGetDevices / XGetDeviceChanges baseline
ReportedDevices g_logged;     // what the `input: port N ...` lines last said (spec M4a §5)
// The handles XInputOpen gave out and XInputClose has not taken back, by guest address: a stray address is refused
// before it is read, since at a non-zero base an arbitrary guest address need not be mapped.
std::set<xmem::GuestAddr> g_open_handles;

// The device types' guest addresses: the XBE's, or the ones set_device_type_addresses gave.
xmem::GuestAddr g_gamepad_type = kGamepadDeviceType;
xmem::GuestAddr g_memory_unit_type = kMemoryUnitDeviceType;

uint32_t port_bit(int port) {
    return 1u << port;
}

bool is_device_type(xmem::GuestAddr device_type, uint32_t guest_address) {
    return device_type == guest_address;
}

uint32_t connected_mask() {
    return g_source ? g_source->connected_mask() & 0xFu : 0;
}

uint32_t generation_of(int port) {
    return g_source ? g_source->port_generation(port) : 0;
}

bool is_connected(int port) {
    return (connected_mask() & port_bit(port)) != 0;
}

// Logs each port whose controller appeared, disappeared or was replaced since the last call (spec M4a §5).
void log_connection_changes(uint32_t mask) {
    for (int port = 0; port < kInputPorts; ++port) {
        const bool was = (g_logged.mask & port_bit(port)) != 0;
        const bool is = (mask & port_bit(port)) != 0;
        const uint32_t generation = generation_of(port);
        const bool replaced = was && is && generation != g_logged.generation[size_t(port)];
        if (was && (!is || replaced)) xkrnl::log(xkrnl::LogLevel::Info, "input: port %d disconnected", port);
        if (is && (!was || replaced)) xkrnl::log(xkrnl::LogLevel::Info, "input: port %d connected", port);
        g_logged.generation[size_t(port)] = generation;
    }
    g_logged.mask = mask;
}

// The handle behind `device`, or null for anything XInputOpen did not return. A bad handle warns once (M2-D7).
InputHandle* handle_of(xmem::GuestAddr device, const char* function) {
    if (g_open_handles.count(device)) {
        auto* handle = xmem::host<InputHandle>(device);
        if (handle->tag == kHandleTag) return handle;
    }
    xkrnl::warn_once(function, device, "a handle XInputOpen did not return; ERROR_INVALID_PARAMETER");
    return nullptr;
}

XINPUT_GAMEPAD to_xinput(const GamepadState& state) {
    XINPUT_GAMEPAD pad{};
    pad.wButtons = state.buttons;
    std::memcpy(pad.bAnalogButtons, state.analog, sizeof pad.bAnalogButtons);
    pad.sThumbLX = state.thumb_lx;
    pad.sThumbLY = state.thumb_ly;
    pad.sThumbRX = state.thumb_rx;
    pad.sThumbRY = state.thumb_ry;
    return pad;
}

}  // namespace

void set_input_source(InputSource* source) {
    g_source = source;
    g_ports = {};
    g_reported = {};
    g_logged = {};
    g_open_handles.clear();
}

// Calling-convention evidence: the `RET n` at the end of each original in default.xbe (Ghidra; M4a plan Task 1 for
// the five that were `unknown`). stdcall, n/4 arguments.

// XInitDevices (0x001BD5FA): a 5-byte `JMP 0x001BCBCC`; the target ends in `RET 8`, so stdcall with 2 arguments. The
// game calls it once with (0, NULL) (0x00166858). There is no USB stack to start: ports and controllers come from
// the input source.
//
// Modelling choice: the pads the source already has at this call are treated as already enumerated and absorbed into
// the XGetDeviceChanges baseline (mask and per-port generations). On hardware they would surface later, through the
// change bit that a USB arrival sets (0x001BD5D8) and the next EnumDevices would report. Here that report would be
// fatal: the game's DirectInput shim fails EnumDevices on a change (0x001669D7 -> 0x00166B0D), its input init stops at
// the failed call at 0x0005F40B before creating the 2D device in global 0x00251D74, and the first Progress.dat load
// crashes on that null (0x00048226, found in the M4a Task 4 smoke boot). Controllers that arrive after this call are
// still changes.
void XBOXAPI XInitDevices(uint32_t, xmem::GuestPtr<const XDEVICE_PREALLOC_TYPE>) {
    g_reported.mask = connected_mask();
    for (int port = 0; port < kInputPorts; ++port) g_reported.generation[size_t(port)] = generation_of(port);
}

void set_device_type_addresses(xmem::GuestAddr gamepad, xmem::GuestAddr memory_unit) {
    g_gamepad_type = gamepad;
    g_memory_unit_type = memory_unit;
}

// XGetDevices (0x001BD5FF): `RET 4`, stdcall with 1 argument. Like the original it also makes the current mask the
// baseline for XGetDeviceChanges (it copies +0 to +8 and clears +4).
uint32_t XBOXAPI XGetDevices(xmem::GuestAddr device_type) {
    if (is_device_type(device_type, g_memory_unit_type)) return 0;   // no memory unit (spec M4a §1, out of scope)
    if (!is_device_type(device_type, g_gamepad_type)) {
        xkrnl::warn_once("XGetDevices", device_type,
                         "a device type other than gamepad or memory unit; reported as none");
        return 0;
    }
    const uint32_t mask = connected_mask();
    log_connection_changes(mask);
    g_reported.mask = mask;
    for (int port = 0; port < kInputPorts; ++port) g_reported.generation[size_t(port)] = generation_of(port);
    return mask;
}

// XGetDeviceChanges (0x001BD621): `RET 0xC`, stdcall with 3 arguments. TRUE when a port appeared or disappeared since
// the last report; the game's DirectInput shim then fails EnumDevices and the game re-creates its input layer
// (survey §1.2). A port that stayed connected while its device was replaced counts as both, as in the original.
int32_t XBOXAPI XGetDeviceChanges(xmem::GuestAddr device_type, xmem::GuestPtr<uint32_t> insertions,
                                  xmem::GuestPtr<uint32_t> removals) {
    *insertions = 0;
    *removals = 0;
    if (is_device_type(device_type, g_memory_unit_type)) return 0;
    if (!is_device_type(device_type, g_gamepad_type)) {
        xkrnl::warn_once("XGetDeviceChanges", device_type,
                         "a device type other than gamepad or memory unit; reported as unchanged");
        return 0;
    }
    const uint32_t mask = connected_mask();
    log_connection_changes(mask);
    uint32_t replaced = 0;
    for (int port = 0; port < kInputPorts; ++port) {
        const uint32_t generation = generation_of(port);
        if ((mask & g_reported.mask & port_bit(port)) && generation != g_reported.generation[size_t(port)])
            replaced |= port_bit(port);
        g_reported.generation[size_t(port)] = generation;
    }
    *insertions = (mask & ~g_reported.mask) | replaced;
    *removals = (g_reported.mask & ~mask) | replaced;
    g_reported.mask = mask;
    return (*insertions != 0 || *removals != 0) ? 1 : 0;
}

// XInputOpen (0x001C3BA1): `RET 0x10`, stdcall with 4 arguments. `slot` is XDEVICE_NO_SLOT for gamepads, and the
// polling parameters only tune the USB polling interval (0x001C3BCE), so neither matters here. Failures go through
// the game's SetLastError like the original's (0x001C3BFE, 0x001C3C09).
xmem::GuestAddr XBOXAPI XInputOpen(xmem::GuestAddr device_type, uint32_t port, uint32_t, xmem::GuestAddr) {
    if (!is_device_type(device_type, g_gamepad_type) || port >= uint32_t(kInputPorts)) {
        detail::report_last_error(kErrorInvalidParameter);
        return 0;
    }
    if (!is_connected(int(port))) {
        detail::report_last_error(kErrorDeviceNotConnected);
        return 0;
    }
    // The handle the game holds: the guest address of a pool record (spec M14-D4).
    const xkrnl::PVOID block = xkrnl::ExAllocatePool(sizeof(InputHandle));
    if (!block) {
        detail::report_last_error(kErrorNotEnoughMemory);
        return 0;
    }
    auto* handle = xmem::host<InputHandle>(block);
    handle->tag = kHandleTag;
    handle->port = int32_t(port);
    g_open_handles.insert(block);
    return block;
}

// XInputClose (0x001C3C16): `MOV ECX,[ESP+4]; CALL XID_fCloseDevice; RET 4`, stdcall with 1 argument.
void XBOXAPI XInputClose(xmem::GuestAddr device) {
    InputHandle* handle = handle_of(device, "XInputClose");
    if (!handle) return;   // nothing to free; the original's close returns no status either
    handle->tag = 0;
    g_open_handles.erase(device);
    xkrnl::ExFreePool(device);
}

// XInputGetCapabilities (0x001C3C22): `RET 8`, stdcall with 2 arguments. A standard pad with every button, analog
// byte, thumb and motor (spec §4.3); the game only counts what is present (0x00166CD0).
uint32_t XBOXAPI XInputGetCapabilities(xmem::GuestAddr device,
                                       xmem::GuestPtr<XINPUT_CAPABILITIES> capabilities_ptr) {
    InputHandle* handle = handle_of(device, "XInputGetCapabilities");
    if (!handle) return kErrorInvalidParameter;
    XINPUT_CAPABILITIES* capabilities = capabilities_ptr.get();
    std::memset(capabilities, 0, sizeof *capabilities);
    if (!is_connected(handle->port)) return kErrorDeviceNotConnected;
    capabilities->SubType = kSubTypeGamepad;
    capabilities->In.Gamepad.wButtons = 0xFFFF;
    std::memset(capabilities->In.Gamepad.bAnalogButtons, 0xFF, sizeof capabilities->In.Gamepad.bAnalogButtons);
    capabilities->In.Gamepad.sThumbLX = -1;   // 0xFFFF
    capabilities->In.Gamepad.sThumbLY = -1;
    capabilities->In.Gamepad.sThumbRX = -1;
    capabilities->In.Gamepad.sThumbRY = -1;
    capabilities->Out.Rumble.wLeftMotorSpeed = 0xFFFF;
    capabilities->Out.Rumble.wRightMotorSpeed = 0xFFFF;
    return 0;
}

// XInputPoll (0x001C3EBD): `RET 4`, stdcall with 1 argument. The source is read by XInputGetState, so there is
// nothing to start; a removed device returns 0x48F as in the original (plan ruling R5).
uint32_t XBOXAPI XInputPoll(xmem::GuestAddr device) {
    InputHandle* handle = handle_of(device, "XInputPoll");
    if (!handle) return kErrorInvalidParameter;
    return is_connected(handle->port) ? 0 : kErrorDeviceNotConnected;
}

// XInputGetState (0x001C3E14): `RET 8`, stdcall with 2 arguments. Reads the source at this port's poll index and
// advances it. Like the original, the state is copied even when the device is gone (the last one reported), with
// 0x48F; the poll index then stays where it is (plan ruling R5).
uint32_t XBOXAPI XInputGetState(xmem::GuestAddr device, xmem::GuestPtr<XINPUT_STATE> state) {
    InputHandle* handle = handle_of(device, "XInputGetState");
    if (!handle) return kErrorInvalidParameter;
    PortTable& port = g_ports[size_t(handle->port)];
    uint32_t result = kErrorDeviceNotConnected;
    if (is_connected(handle->port)) {
        const GamepadState now = g_source->state(handle->port, port.poll_index);
        ++port.poll_index;
        if (now != port.last_state) {
            ++port.packet_number;
            port.last_state = now;
        }
        result = 0;
    }
    state->dwPacketNumber = port.packet_number;
    state->Gamepad = to_xinput(port.last_state);
    return result;
}

// XInputSetState (0x001C3E85): `RET 8`, stdcall with 2 arguments. M4a-D8: the motor speeds go to the source (live
// input keeps them per port and rumbles the gamepad, ruling R7) and the request completes at once: dwStatus 0, the
// event signalled. The original queues a USB transfer and leaves dwStatus ERROR_IO_PENDING until it ends; the game
// sends a new request only when dwStatus is not pending (0x00167180, survey §1.2), so completing at once is safe.
uint32_t XBOXAPI XInputSetState(xmem::GuestAddr device, xmem::GuestPtr<XINPUT_FEEDBACK> feedback) {
    InputHandle* handle = handle_of(device, "XInputSetState");
    if (!handle) return kErrorInvalidParameter;
    if (!is_connected(handle->port)) {
        feedback->Header.dwStatus = kErrorDeviceNotConnected;   // as 0x001BE198 for a removed device
        return kErrorDeviceNotConnected;
    }
    g_source->rumble(handle->port, feedback->Rumble.wLeftMotorSpeed, feedback->Rumble.wRightMotorSpeed);
    feedback->Header.dwStatus = 0;
    if (feedback->Header.hEvent) {
        // hEvent is a 32-bit guest HANDLE (xinput_types.h); the kernel's handles are small numbers in every build.
        xkrnl::NtSetEvent(feedback->Header.hEvent, {});
    }
    return 0;
}

const std::vector<xkrnl::XdkReplacement>& input_replacements() {
    static const std::vector<xkrnl::XdkReplacement> list = {
        xkrnl::xdk_row<&XInitDevices, xkrnl::CallConv::Stdcall>("XInitDevices"),
        xkrnl::xdk_row<&XGetDevices, xkrnl::CallConv::Stdcall>("XGetDevices"),
        xkrnl::xdk_row<&XGetDeviceChanges, xkrnl::CallConv::Stdcall>("XGetDeviceChanges"),
        xkrnl::xdk_row<&XInputOpen, xkrnl::CallConv::Stdcall>("XInputOpen"),
        xkrnl::xdk_row<&XInputClose, xkrnl::CallConv::Stdcall>("XInputClose"),
        xkrnl::xdk_row<&XInputGetCapabilities, xkrnl::CallConv::Stdcall>("XInputGetCapabilities"),
        xkrnl::xdk_row<&XInputPoll, xkrnl::CallConv::Stdcall>("XInputPoll"),
        xkrnl::xdk_row<&XInputGetState, xkrnl::CallConv::Stdcall>("XInputGetState"),
        xkrnl::xdk_row<&XInputSetState, xkrnl::CallConv::Stdcall>("XInputSetState"),
    };
    return list;
}

}  // namespace xapi
