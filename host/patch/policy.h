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
#include "patch/xdk_policy.h"
#include "symbols/symbol_db.h"

namespace host::patch {

struct XdkDecision {
    const symbols::XdkSym* sym = nullptr;
    XdkOutcome outcome = XdkOutcome::Untouched;
};

// decide_xdk (patch/xdk_policy.h) with the registry saying whether the function is registered.
XdkOutcome decide_xdk(const symbols::XdkSym& x, const std::string& section, const Registry& registry);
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
