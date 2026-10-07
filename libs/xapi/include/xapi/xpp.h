#pragma once
// XAPI's memory-unit entry points in the XPP section (spec M2 §5, M4a-D2): the game has no memory unit. The input
// functions of the same section are in xapi/input.h. Also the services both files use from outside this library.
// Each function is stdcall, like the XAPI function it replaces (checked in Ghidra; see xpp.cpp).
#include <cstdint>
#include <vector>

#include <xmem/guest.h>
#include <xkrnl/callconv.h>
#include <xkrnl/exports.h>
#include <xkrnl/xdk_replacement.h>

namespace xapi {

// What the XPP replacements need from outside this library.
struct Services {
    // The game's own XAPI SetLastError (0x00146429 in JSRF, which runs natively), so an error a replacement reports is
    // the one GetLastError returns. May be null (tests).
    // Calling convention: stdcall with 1 argument. The function ends in `RET 4` (0x00146454), and its callers
    // (0x001C3BFE, 0x001C3C09) push the argument and do no stack cleanup after the CALL (Ghidra, default.xbe). The
    // host refuses to boot unless symbols/xdk.csv lists SetLastError as stdcall (host/boot.cpp).
    // Its guest address (xkrnl::call_routine calls it; spec M14-D6); 0 when there is none.
    xmem::GuestAddr set_last_error = 0;
};
void set_services(const Services& services);

// One replacement, named as in symbols/xdk.csv (the shared row type, xkrnl/xdk_replacement.h).
using XdkReplacement = xkrnl::XdkReplacement;
// The memory-unit stubs: XMountMUA, XUnmountMU.
const std::vector<XdkReplacement>& xpp_replacements();

// Parameter names follow the XDK prototypes.
uint32_t XBOXAPI XMountMUA(uint32_t port, uint32_t slot, xmem::GuestPtr<char> drive);   // guest addresses (M14-D3)
uint32_t XBOXAPI XUnmountMU(uint32_t port, uint32_t slot);

}  // namespace xapi
