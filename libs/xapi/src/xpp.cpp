#include "xapi/xpp.h"

namespace xapi {
namespace {

Services g_services;

constexpr uint32_t kErrorDeviceNotConnected = 1167;   // ERROR_DEVICE_NOT_CONNECTED (0x48F in the game's code)

void report_error(uint32_t error) {
    if (g_services.set_last_error) g_services.set_last_error(error);
}

}  // namespace

void set_services(const Services& services) {
    g_services = services;
}

// Calling-convention evidence for all six stubs: the `RET n` at the end of each original function in default.xbe
// (Ghidra, spec M2 §5). The convention is stdcall (callee pops n bytes) and n/4 is the argument count.

// XInitDevices (0x001BD5FA): a 5-byte `JMP 0x001BCBCC`; the target ends in `RET 8`, so stdcall with 2 arguments.
void XBOXAPI XInitDevices(uint32_t, void*) {
    // There is no USB stack to start: no devices will ever be found.
}

// XGetDevices (0x001BD5FF): `RET 4`, stdcall with 1 argument.
uint32_t XBOXAPI XGetDevices(void*) {
    return 0;   // the bitmask of ports with a device of this type: none
}

// XGetDeviceChanges (0x001BD621): `RET 0xC`, stdcall with 3 arguments.
int32_t XBOXAPI XGetDeviceChanges(void*, uint32_t* insertions, uint32_t* removals) {
    if (insertions) *insertions = 0;
    if (removals) *removals = 0;
    return 0;   // FALSE: nothing was plugged in or out
}

// XInputOpen (0x001C3BA1): `RET 0x10`, stdcall with 4 arguments.
void* XBOXAPI XInputOpen(void*, uint32_t, uint32_t, void*) {
    report_error(kErrorDeviceNotConnected);
    return nullptr;
}

// XInputGetState (0x001C3E14): `RET 8`, stdcall with 2 arguments.
uint32_t XBOXAPI XInputGetState(void*, void*) {
    return kErrorDeviceNotConnected;
}

// XMountMUA (0x001BE7DE): `RET 0xC`, stdcall with 3 arguments. On entry the original clears the optional `drive`
// out-parameter (`TEST EAX,EAX` / `AND byte ptr [EAX],0` at 0x001BE7EA-0x001BE7EE). It writes a drive letter into it
// in two places: after a successful mount (0x001BE8BE, behind a null check) and when the unit is already mounted
// (a bit is set in the mask at 0x00261798): that path stores the letter at 0x001BE814 with no null check and returns
// 0x55 (ERROR_ALREADY_ASSIGNED). A mount that fails otherwise leaves the out-parameter 0. This stub never mounts, so
// it only ever sees the failure case.
uint32_t XBOXAPI XMountMUA(uint32_t, uint32_t, char* drive) {
    if (drive) *drive = 0;
    return kErrorDeviceNotConnected;
}

const std::vector<XdkReplacement>& xpp_replacements() {
    static const std::vector<XdkReplacement> list = {
        {"XInitDevices", reinterpret_cast<const void*>(&XInitDevices), xkrnl::CallConv::Stdcall},
        {"XGetDevices", reinterpret_cast<const void*>(&XGetDevices), xkrnl::CallConv::Stdcall},
        {"XGetDeviceChanges", reinterpret_cast<const void*>(&XGetDeviceChanges), xkrnl::CallConv::Stdcall},
        {"XInputOpen", reinterpret_cast<const void*>(&XInputOpen), xkrnl::CallConv::Stdcall},
        {"XInputGetState", reinterpret_cast<const void*>(&XInputGetState), xkrnl::CallConv::Stdcall},
        {"XMountMUA", reinterpret_cast<const void*>(&XMountMUA), xkrnl::CallConv::Stdcall},
    };
    return list;
}

}  // namespace xapi
