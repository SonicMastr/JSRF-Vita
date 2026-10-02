#pragma once
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "loader/va_span.h"
#include "patch/exec_arena.h"
#include "patch/policy.h"
#include "patch/registry.h"
#include "patch/trap.h"
#include "symbols/symbol_db.h"

namespace host::patch {

// The original bytes of one patched location (spec §12.2 item 5). A log of these lets a patch be
// undone or audited later.
struct PatchRecord {
    uint32_t address = 0;
    std::vector<uint8_t> original;
};

// Rewrites every class=kpcr site whose function is not in `patched` (the functions apply_xdk_plan puts a JMP on;
// spec §6.2 step 5, M2 §3.3) after checking its bytes. Fails, listing them, on class=dynamic sites outside patched
// functions. If `log` is non-null, appends the original bytes of each rewritten instruction.
bool apply_fs_rewrites(const std::vector<symbols::FsAccess>& sites, const std::set<uint32_t>& patched,
                       loader::VaSpan mem, ExecArena& arena, uint32_t tls_slot, size_t& rewritten, std::string& err,
                       std::vector<PatchRecord>* log = nullptr);

// Applies the policy decisions (spec M2 §3.3). For each Registered or Trapped row: verifies the prologue bytes,
// then writes JMP rel32 to the registered host function or to a new Xdk trap stub. Native and Untouched rows are
// left alone. A Registered row's xdk.csv callconv must equal its registry entry's convention, because the JMP
// hands the caller's stack to the replacement unchanged. If `log` is not null, appends the 5 original bytes of
// each JMP. `counts` receives the number of rows of each outcome.
bool apply_xdk_plan(const std::vector<XdkDecision>& plan, const Registry& registry, loader::VaSpan mem,
                    TrapTable& traps, XdkCounts& counts, std::string& err, std::vector<PatchRecord>* log = nullptr);

}  // namespace host::patch
