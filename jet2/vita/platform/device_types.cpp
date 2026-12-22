// The XPP device-type objects the game passes to XGetDevices, XGetDeviceChanges and XInputOpen. On the Xbox they are
// the USB class drivers' XPP_DEVICE_TYPE { ULONG Reserved[3]; } (XDK/Usb/usb.h), all zero in the image. Only their
// addresses matter: libs/xapi compares them.
#include <cstdint>

extern "C" {

uint32_t XDEVICE_TYPE_GAMEPAD_TABLE[3];        // 0x001BC860, XDK/Usb/xid.cpp
uint32_t XDEVICE_TYPE_MEMORY_UNIT_TABLE[3];    // 0x001BC7E0, XDK/Usb/mu.cpp

}
