#pragma once
// The XPP input functions (spec M4a §4.3, M4a-D2): XInitDevices, XGetDevices, XGetDeviceChanges, XInputOpen,
// XInputClose, XInputGetCapabilities, XInputPoll, XInputGetState and XInputSetState replace XAPI's USB input stack.
// Where the controllers come from is the host's choice (M4a-D3): it hands these functions an InputSource. Each function
// is stdcall like the original; its RET n is cited at its definition (src/input.cpp).
#include <cstdint>
#include <vector>

#include <xkrnl/callconv.h>
#include <xkrnl/xdk_replacement.h>
#include <xmem/guest.h>

#include "xapi/xinput_types.h"

namespace xapi {

// Guest addresses of the XDEVICE_TYPE objects the game passes (survey §1.1): XInputOpen compares its argument with
// 0x001BC860 (0x001C3BA9), and the save code passes 0x001BC7E0 to XGetDevices (0x00046FF8). The replacements compare
// the pointer and never read through it.
constexpr uint32_t kGamepadDeviceType = 0x001BC860;      // XDEVICE_TYPE_GAMEPAD
constexpr uint32_t kMemoryUnitDeviceType = 0x001BC7E0;   // XDEVICE_TYPE_MEMORY_UNIT

// Moves the two device types to other guest addresses: a build of the game from source (spec M28) has its own
// XDEVICE_TYPE objects, wherever the linker put them. Until it is called the XBE's addresses above are compared.
void set_device_type_addresses(xmem::GuestAddr gamepad, xmem::GuestAddr memory_unit);

constexpr int kInputPorts = 4;

// XINPUT_GAMEPAD.wButtons bits (XDK xbox.h XINPUT_GAMEPAD_DPAD_UP ...; the game tests 0x0F, 0x10, 0x20, 0x40 and 0x80 in
// the capabilities, 0x00166CD0).
constexpr uint16_t kButtonDpadUp = 0x0001;
constexpr uint16_t kButtonDpadDown = 0x0002;
constexpr uint16_t kButtonDpadLeft = 0x0004;
constexpr uint16_t kButtonDpadRight = 0x0008;
constexpr uint16_t kButtonStart = 0x0010;
constexpr uint16_t kButtonBack = 0x0020;
constexpr uint16_t kButtonLeftThumb = 0x0040;
constexpr uint16_t kButtonRightThumb = 0x0080;

// XINPUT_GAMEPAD.bAnalogButtons indexes (XDK xbox.h XINPUT_GAMEPAD_A ... XINPUT_GAMEPAD_RIGHT_TRIGGER; the game's
// DirectInput shim copies them in this order into rgbButtons[0..7], survey §1.2).
enum AnalogButton : int {
    kAnalogA = 0,
    kAnalogB = 1,
    kAnalogX = 2,
    kAnalogY = 3,
    kAnalogBlack = 4,
    kAnalogWhite = 5,
    kAnalogLeftTrigger = 6,
    kAnalogRightTrigger = 7,
};

// One controller's state in Xbox gamepad terms: what XINPUT_GAMEPAD carries, as a plain value.
struct GamepadState {
    uint16_t buttons = 0;     // kButton* bits
    uint8_t analog[8] = {};   // indexed by AnalogButton, 0-255
    int16_t thumb_lx = 0;     // -32768..32767, up positive (Xbox convention)
    int16_t thumb_ly = 0;
    int16_t thumb_rx = 0;
    int16_t thumb_ry = 0;
};

inline bool operator==(const GamepadState& a, const GamepadState& b) {
    for (int i = 0; i < 8; ++i)
        if (a.analog[i] != b.analog[i]) return false;
    return a.buttons == b.buttons && a.thumb_lx == b.thumb_lx && a.thumb_ly == b.thumb_ly &&
           a.thumb_rx == b.thumb_rx && a.thumb_ry == b.thumb_ry;
}
inline bool operator!=(const GamepadState& a, const GamepadState& b) {
    return !(a == b);
}

// Where the controllers come from (M4a-D3): live SDL input, a script, or a recorder wrapped around either
// (host_common/input/). The XPP functions call it on the game's main thread only (survey §1.3).
class InputSource {
public:
    virtual ~InputSource() = default;
    // Bit n set: a controller is plugged into port n (ports 0-3; higher bits are ignored).
    virtual uint32_t connected_mask() = 0;
    // Changes when the controller on a port is replaced without the port ever reading as empty (a gamepad taking port
    // 0 from the keyboard, M4a-D6). XGetDeviceChanges then reports the port as removed and inserted, as XAPI does
    // (0x001BD621; plan ruling R2). Sources that never swap devices keep this default.
    virtual uint32_t port_generation(int port) {
        (void)port;
        return 0;
    }
    // The controller's state on `port` at that port's poll `poll_index`: the number of XInputGetState calls for the
    // port before this one (M4a-D4). Called once per XInputGetState of a connected port, with 0, 1, 2, ...
    virtual GamepadState state(int port, uint32_t poll_index) = 0;
    // The motor speeds XInputSetState received for `port` (M4a-D8).
    virtual void rumble(int port, uint16_t left, uint16_t right) = 0;
};

// Sets the source for the rest of the run (nullptr: no controller, as the M2 stubs reported) and starts every port's
// poll index, packet number and change tracking from zero. The host calls it once, before any guest code runs.
void set_input_source(InputSource* source);

// The nine replacements, named as in symbols/xdk.csv; the host registers each row.
const std::vector<xkrnl::XdkReplacement>& input_replacements();

// They take and give guest addresses (spec M14-D3): a structure the function reads or fills is a GuestPtr (a 4-byte
// stack argument, as on the Xbox); a device type is compared by its guest address and never read; a device handle is
// the guest address of the record XInputOpen allocated.
void XBOXAPI XInitDevices(uint32_t preallocated_type_count,
                          xmem::GuestPtr<const XDEVICE_PREALLOC_TYPE> preallocated_types);
uint32_t XBOXAPI XGetDevices(xmem::GuestAddr device_type);
int32_t XBOXAPI XGetDeviceChanges(xmem::GuestAddr device_type, xmem::GuestPtr<uint32_t> insertions,
                                  xmem::GuestPtr<uint32_t> removals);
xmem::GuestAddr XBOXAPI XInputOpen(xmem::GuestAddr device_type, uint32_t port, uint32_t slot,
                                   xmem::GuestAddr polling_parameters);
void XBOXAPI XInputClose(xmem::GuestAddr device);
uint32_t XBOXAPI XInputGetCapabilities(xmem::GuestAddr device, xmem::GuestPtr<XINPUT_CAPABILITIES> capabilities);
uint32_t XBOXAPI XInputPoll(xmem::GuestAddr device);
uint32_t XBOXAPI XInputGetState(xmem::GuestAddr device, xmem::GuestPtr<XINPUT_STATE> state);
uint32_t XBOXAPI XInputSetState(xmem::GuestAddr device, xmem::GuestPtr<XINPUT_FEEDBACK> feedback);

}  // namespace xapi
