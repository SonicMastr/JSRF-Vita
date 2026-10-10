#pragma once
// What becomes of each XDK function (spec M2-D2, §3.3), on either host. redirect=yes in xdk.csv means "may be
// redirected": the game reaches the function from outside the XDK. Whether it is redirected depends on whether a
// library replaces it and on the library: the hybrid host puts a JMP over a replaced or trapped function
// (host/patch/policy.h), a native host overrides its translation (host_native/runtime/overrides.h).
#include <cstdint>
#include <string>

#include "symbols/symbol_db.h"

namespace host::patch {

enum class XdkOutcome : uint8_t {
    Untouched,    // redirect=no: only reached from inside the XDK
    Registered,   // a host replacement exists
    Native,       // XAPILIB outside the XPP section: the game's own code runs (spec M2-D1)
    Trapped,      // XPP, D3D8, DSOUND, XGRAPHC (or any other library): stops the run until replaced
};

// The functions.csv section of XAPI's USB, input and memory-unit stack (0x001BC7C0-0x001C3F57; section table in
// docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md §4). It drives hardware the host does not
// have, so its entry points are stubbed instead of run natively (spec M2 §5).
constexpr const char* kXppSection = "XPP";

// `registered`: a library replaces the function (one of its rows names it). `section` is the functions.csv section of
// the function containing the row's address ("" if none).
XdkOutcome decide_xdk(const symbols::XdkSym& x, const std::string& section, bool registered);
// Whether the game's own code runs for this outcome: Untouched and Native leave the function alone; Registered and
// Trapped replace it.
bool runs_original(XdkOutcome outcome);

}  // namespace host::patch
