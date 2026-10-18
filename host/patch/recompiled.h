#pragma once
// Recompiled rows at boot (spec M13-D11): which translations of the build's game_recomp run, and the JMP that sends
// x86 callers of each one to it.
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "game/recomp/runtime.h"
#include "loader/va_span.h"
#include "patch/exec_arena.h"
#include "patch/redirect.h"

namespace host::patch {

// The translations a --recompiled value names: "all", or names of the form f_0003CA20 separated by commas (in any
// case). Fails, naming it, on a name with no translation.
std::optional<std::vector<game::recomp::DispatchEntry>> choose_recompiled(
    const std::string& value, std::span<const game::recomp::DispatchEntry> translations, std::string& err);

// What happens at each chosen row's address.
struct RecompiledPlan {
    std::vector<game::recomp::DispatchEntry> on;        // the rows whose translations run
    std::vector<game::recomp::DispatchEntry> patched;   // those of them x86 callers reach through a JMP
    std::vector<uint32_t> owned;                        // left out: another patch is already at the address
    std::vector<uint32_t> inside;                       // call-only rows inside another translation's code: on,
                                                        // never patched
};

// Decides each row:
// - a function start whose first 5 bytes in `mem` differ from the XBE's (`original`) belongs to another patch (a
//   decompiled row, the stack scrub's entry, an XDK or fs: patch): the row is left out and calls to it stay x86 calls;
// - an entry that is not reached by CALL alone (kEntryCallOnly clear: inside a function, or a start that code jumps or
//   falls into) runs for calls and jumps from translations only, and always, chosen or not: x86 code that reaches it
//   may have something other than a return address at ESP, so it is never patched;
// - a chosen call-only start is on, and patched too unless another known start (`starts`, sorted) lies inside its
//   first 5 bytes, or the function (`size_of`, 0 when unknown) is shorter than 5 bytes and the rest are not padding
//   (CC or 90): a JMP there would cut into other code;
// - nor when it lies inside the code another translation decoded from its entry (DispatchEntry::code_bytes): it is
//   inside one of that function's instructions (Ghidra's FUN_00100000 inside 0x000FFFD0's MOVZX at 0x000FFFFF), and a
//   JMP there would cut into it. The translator demotes such a start; this check holds a stale translation to that.
// `translations` is every entry of the translation, `chosen` those --recompiled names.
RecompiledPlan plan_recompiled(std::span<const game::recomp::DispatchEntry> chosen,
                               std::span<const game::recomp::DispatchEntry> translations,
                               std::span<const uint32_t> starts, const std::function<uint32_t(uint32_t)>& size_of,
                               const std::function<std::span<const uint8_t>(uint32_t, uint32_t)>& original,
                               loader::VaSpan mem);

// For each patched row: its stub (game::hybrid::write_recompiled_stub) in `stubs`, and a JMP rel32 to it over the
// row's first 5 bytes, which plan_recompiled checked against the XBE. `log` receives each JMP's 5 original bytes.
bool apply_recompiled(const RecompiledPlan& plan, loader::VaSpan mem, ExecArena& stubs, std::string& err,
                      std::vector<PatchRecord>* log = nullptr);

}  // namespace host::patch
