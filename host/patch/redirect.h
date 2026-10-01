#pragma once
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "loader/va_span.h"
#include "patch/exec_arena.h"
#include "patch/trap.h"
#include "symbols/symbol_db.h"

namespace host::patch {

// Entry addresses of every xdk.csv row with redirect=yes.
std::set<uint32_t> redirect_targets(const std::vector<symbols::XdkSym>& xdk);

// Rewrites every class=kpcr site whose function is not in `redirected` (spec §6.2 step 5) after
// checking its bytes. Fails, listing them, on class=dynamic sites outside redirected functions.
bool apply_fs_rewrites(const std::vector<symbols::FsAccess>& sites, const std::set<uint32_t>& redirected,
                       loader::VaSpan mem, ExecArena& arena, uint32_t tls_slot, size_t& rewritten, std::string& err);

// For each redirect=yes row: verifies the prologue bytes, then writes JMP rel32 to a new Xdk trap
// stub (spec §6.2 step 4).
bool apply_xdk_redirects(const std::vector<symbols::XdkSym>& xdk, loader::VaSpan mem, TrapTable& traps,
                         std::string& err);

}  // namespace host::patch
