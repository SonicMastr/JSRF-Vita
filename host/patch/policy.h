#pragma once
// Which XDK functions the host patches, and how (spec M2-D2, §3.3). redirect=yes in xdk.csv means "may be
// redirected": the game reaches the function from outside the XDK. Whether it is redirected depends on the
// registry and on the library.
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "patch/registry.h"
#include "symbols/symbol_db.h"

namespace host::patch {

enum class XdkOutcome : uint8_t {
    Untouched,    // redirect=no: only reached from inside the XDK
    Registered,   // a host replacement exists: JMP to it
    Native,       // XAPILIB outside the XPP section: the original code runs (spec M2-D1)
    Trapped,      // XPP, D3D8, DSOUND, XGRAPHC (or any other library): JMP to a trap stub until replaced
};

struct XdkDecision {
    const symbols::XdkSym* sym = nullptr;
    XdkOutcome outcome = XdkOutcome::Untouched;
};

// The functions.csv section of XAPI's USB, input and memory-unit stack (0x001BC7C0-0x001C3F57; section table in
// docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md §4). It drives hardware the host does not
// have, so its entry points are stubbed instead of run natively (spec M2 §5).
constexpr const char* kXppSection = "XPP";

XdkOutcome decide_xdk(const symbols::XdkSym& x, const std::string& section, const Registry& registry);
// Whether the original code runs for this outcome: Untouched and Native leave the function's bytes alone; Registered
// and Trapped put a JMP over them.
bool runs_original(XdkOutcome outcome);
// One decision per xdk.csv row, in file order. A row's section is the one of the functions.csv function containing
// its address ("" if none).
std::vector<XdkDecision> plan_xdk(const symbols::SymbolDb& syms, const Registry& registry);
// Entry addresses whose first bytes get a JMP (Registered or Trapped). Their fs: sites disappear behind it, so the
// fs: pass skips exactly these functions and rewrites the ones that run natively (spec M2 §3.3).
std::set<uint32_t> patched_functions(const std::vector<XdkDecision>& plan);

// Registered XDK functions (sorted) that no row of `plan` replaces: the name matches no xdk.csv row, or the row is
// redirect=no (Untouched), so the registration would silently do nothing. boot() refuses to run with any.
std::vector<std::string> unused_xdk_registrations(const std::vector<XdkDecision>& plan, const Registry& registry);

struct XdkCounts {
    size_t registered = 0;
    size_t trapped = 0;
    size_t native = 0;
};

}  // namespace host::patch
