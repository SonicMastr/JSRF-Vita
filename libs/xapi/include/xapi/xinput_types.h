#pragma once
// Xbox XInput structures in their XDK layout (xbox.h), packed as the XDK packs them. Checked against default.xbe:
// - XINPUT_STATE: XInputGetState (0x001C3E14) writes the 4-byte packet number, then copies the 18-byte gamepad report.
// - XINPUT_CAPABILITIES: XInputGetCapabilities (0x001C3C22) zeroes 25 bytes, puts SubType at +0, reads the input
//   report into +1 (a 2-byte report header over Reserved, so In.Gamepad starts at +3) and the output report into +0x13
//   (Out.Rumble at +0x15). The game reads wButtons at caps+3, the analog bytes at +5..+0xC and the thumbs at
//   +0xD/+0xF/+0x11/+0x13 (0x00166CD0).
// - XINPUT_FEEDBACK: XInputSetState (0x001C3E85, 0x001BE198) writes dwStatus at +0 and opens hEvent from +4; the game
//   keeps a feedback at device+0x3F4 and compares its rumble at device+0x436 (survey §1.2), so Rumble is at +0x42.
// Guest pointers and handles are 32 bits, so they are uint32_t here: the layout must hold on the x64 test build too.
#include <cstddef>
#include <cstdint>

namespace xapi {

#pragma pack(push, 1)

// XINPUT_GAMEPAD: one report of a standard pad.
struct XINPUT_GAMEPAD {
    uint16_t wButtons;            // XINPUT_GAMEPAD_DPAD_UP 0x0001 ... XINPUT_GAMEPAD_RIGHT_THUMB 0x0080
    uint8_t bAnalogButtons[8];    // A, B, X, Y, BLACK, WHITE, LEFT_TRIGGER, RIGHT_TRIGGER: 0-255
    int16_t sThumbLX;
    int16_t sThumbLY;             // up is positive
    int16_t sThumbRX;
    int16_t sThumbRY;
};

// XINPUT_STATE: what XInputGetState fills.
struct XINPUT_STATE {
    uint32_t dwPacketNumber;      // the game never reads it (survey §1.2)
    XINPUT_GAMEPAD Gamepad;
};

// XINPUT_RUMBLE: the two motor speeds.
struct XINPUT_RUMBLE {
    uint16_t wLeftMotorSpeed;
    uint16_t wRightMotorSpeed;
};

// XINPUT_CAPABILITIES: what a device can report; a nonzero field means "present" (0x00166CD0 counts buttons with an
// analog capability above 30 and axes with a nonzero thumb capability).
struct XINPUT_CAPABILITIES {
    uint8_t SubType;              // XINPUT_DEVSUBTYPE_GC_GAMEPAD = 1
    uint16_t Reserved;
    union {
        XINPUT_GAMEPAD Gamepad;
    } In;
    union {
        XINPUT_RUMBLE Rumble;
    } Out;
};

// XINPUT_FEEDBACK_HEADER: the asynchronous request header of an output report.
struct XINPUT_FEEDBACK_HEADER {
    uint32_t dwStatus;            // ERROR_IO_PENDING (0x3E5) while queued, then the result
    uint32_t hEvent;              // an optional event HANDLE, signalled on completion
    uint8_t Reserved[58];         // the XDK's internal request block
};

// XINPUT_FEEDBACK: XInputSetState's argument. The XDK wraps Rumble in a one-member anonymous union.
struct XINPUT_FEEDBACK {
    XINPUT_FEEDBACK_HEADER Header;
    XINPUT_RUMBLE Rumble;
};

// XDEVICE_PREALLOC_TYPE: XInitDevices' optional list of devices to reserve USB memory for. The game passes none
// (count 0, NULL at 0x00166858), so it is only declared for the prototype.
struct XDEVICE_PREALLOC_TYPE {
    uint32_t DeviceType;          // a PXPP_DEVICE_TYPE guest pointer
    uint32_t dwPreallocCount;
};

#pragma pack(pop)

static_assert(sizeof(XINPUT_GAMEPAD) == 18, "XINPUT_GAMEPAD");
static_assert(offsetof(XINPUT_GAMEPAD, bAnalogButtons) == 2, "XINPUT_GAMEPAD.bAnalogButtons");
static_assert(offsetof(XINPUT_GAMEPAD, sThumbLX) == 10, "XINPUT_GAMEPAD.sThumbLX");
static_assert(offsetof(XINPUT_GAMEPAD, sThumbRY) == 16, "XINPUT_GAMEPAD.sThumbRY");
static_assert(sizeof(XINPUT_STATE) == 22, "XINPUT_STATE");
static_assert(offsetof(XINPUT_STATE, Gamepad) == 4, "XINPUT_STATE.Gamepad");
static_assert(sizeof(XINPUT_RUMBLE) == 4, "XINPUT_RUMBLE");
static_assert(sizeof(XINPUT_CAPABILITIES) == 25, "XINPUT_CAPABILITIES (0x001C3C22 zeroes 6 dwords and a byte)");
static_assert(offsetof(XINPUT_CAPABILITIES, In) == 3, "XINPUT_CAPABILITIES.In (wButtons at caps+3, 0x00166CD0)");
static_assert(offsetof(XINPUT_CAPABILITIES, Out) == 21, "XINPUT_CAPABILITIES.Out (+0x13 report, 2-byte header)");
static_assert(sizeof(XINPUT_FEEDBACK_HEADER) == 0x42, "XINPUT_FEEDBACK_HEADER");
static_assert(offsetof(XINPUT_FEEDBACK_HEADER, hEvent) == 4, "XINPUT_FEEDBACK_HEADER.hEvent");
static_assert(offsetof(XINPUT_FEEDBACK, Rumble) == 0x42, "XINPUT_FEEDBACK.Rumble (device+0x436 - device+0x3F4)");
static_assert(sizeof(XINPUT_FEEDBACK) == 0x46, "XINPUT_FEEDBACK");
static_assert(sizeof(XDEVICE_PREALLOC_TYPE) == 8, "XDEVICE_PREALLOC_TYPE");

}  // namespace xapi
