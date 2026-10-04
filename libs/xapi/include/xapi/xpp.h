#pragma once
// Stubs for XAPI's hardware-facing entry points in the XPP section, the USB, input and memory-unit stack (spec M2
// §5). They report "nothing attached". The host registers them as XDK replacements; real input and memory units
// come in M4. Each stub is stdcall, like the XAPI function it replaces (checked in Ghidra; see xpp.cpp).
#include <cstdint>
#include <vector>

#include <xkrnl/callconv.h>
#include <xkrnl/exports.h>
#include <xkrnl/xdk_replacement.h>

namespace xapi {

// What the stubs need from outside this library.
struct Services {
    // The game's own XAPI SetLastError (0x00146429 in JSRF, which runs natively), so an error a stub reports is the
    // one GetLastError returns. May be null (tests).
    // Calling convention: stdcall with 1 argument. The function ends in `RET 4` (0x00146454), and its callers
    // (0x001C3BFE, 0x001C3C09) push the argument and do no stack cleanup after the CALL (Ghidra, default.xbe). The
    // host refuses to boot unless symbols/xdk.csv lists SetLastError as stdcall (host/boot.cpp).
    void(XBOXAPI* set_last_error)(uint32_t error) = nullptr;
};
void set_services(const Services& services);

// One stub, named as in symbols/xdk.csv (the shared row type, xkrnl/xdk_replacement.h).
using XdkReplacement = xkrnl::XdkReplacement;
const std::vector<XdkReplacement>& xpp_replacements();

// The stubs. Parameter names follow the XDK prototypes.
void XBOXAPI XInitDevices(uint32_t preallocated_type_count, void* preallocated_types);
uint32_t XBOXAPI XGetDevices(void* device_type);
int32_t XBOXAPI XGetDeviceChanges(void* device_type, uint32_t* insertions, uint32_t* removals);
void* XBOXAPI XInputOpen(void* device_type, uint32_t port, uint32_t slot, void* polling_parameters);
uint32_t XBOXAPI XInputGetState(void* device, void* state);
uint32_t XBOXAPI XMountMUA(uint32_t port, uint32_t slot, char* drive);

}  // namespace xapi
