#include "xapi/xpp.h"

#include <xkrnl/kernel.h>

#include "last_error.h"

namespace xapi {
namespace {

Services g_services;

constexpr uint32_t kErrorInvalidDrive = 15;           // ERROR_INVALID_DRIVE (0xF)
constexpr uint32_t kErrorDeviceNotConnected = 1167;   // ERROR_DEVICE_NOT_CONNECTED (0x48F in the game's code)

}  // namespace

namespace detail {

void report_last_error(uint32_t error) {
    if (!g_services.set_last_error) return;
    if (xkrnl::on_guest_thread_stacks()) {
        // Deterministic mode (spec M4b-D13): the game's SetLastError (0x00146429) is guest code, so it runs on the
        // guest stack.
        xkrnl::call_guest(reinterpret_cast<const void*>(g_services.set_last_error), &error, 1);
        return;
    }
    g_services.set_last_error(error);
}

}  // namespace detail

void set_services(const Services& services) {
    g_services = services;
}

// Calling-convention evidence: the `RET n` at the end of each original function in default.xbe (Ghidra). The
// convention is stdcall (callee pops n bytes) and n/4 is the argument count.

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

// XUnmountMU (0x001BE8ED): `RET 8` (0x001BE9D6), stdcall with 2 arguments (port, slot). The original returns 0xF
// (ERROR_INVALID_DRIVE, `PUSH 0xF; POP EAX` at 0x001BE912) when the unit's bit in the mounted mask 0x00261798 is
// clear. XMountMUA above never mounts a unit, so that is the only case (plan ruling R6).
uint32_t XBOXAPI XUnmountMU(uint32_t, uint32_t) {
    return kErrorInvalidDrive;
}

const std::vector<XdkReplacement>& xpp_replacements() {
    static const std::vector<XdkReplacement> list = {
        {"XMountMUA", reinterpret_cast<const void*>(&XMountMUA), xkrnl::CallConv::Stdcall},
        {"XUnmountMU", reinterpret_cast<const void*>(&XUnmountMU), xkrnl::CallConv::Stdcall},
    };
    return list;
}

}  // namespace xapi
