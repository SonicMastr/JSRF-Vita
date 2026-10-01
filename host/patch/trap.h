#pragma once
// Trap stubs: every unimplemented kernel import / XDK function lands here (spec §6.3).
#include <cstdint>
#include <string>
#include <vector>

#include "patch/exec_arena.h"

namespace host::symbols {
class SymbolDb;
}

namespace host::patch {

enum class TrapKind : uint8_t { Kernel, Xdk };

struct TrapInfo {
    TrapKind kind;
    std::string name;
    uint32_t value;  // kernel ordinal, or the XDK function's original address
};

using TrapHandler = void (*)(uint32_t trap_id, uint32_t return_address);

// Global handler called by every stub. With no handler set, a trap executes __debugbreak().
// "called from" is the nearest return address on the stack: for an XDK function reached by a tail JMP
// it is the tail-caller's caller. All stubs must be created and the handler set before any guest thread
// runs: make_stub / set_trap_handler are not thread-safe against concurrent traps.
void set_trap_handler(TrapHandler handler);

class TrapTable {
public:
    explicit TrapTable(ExecArena& arena) : arena_(arena) {}
    // Generates `push imm32 id; jmp jsrf_trap_common` and returns its address.
    uint32_t make_stub(TrapInfo info);
    const TrapInfo& info(uint32_t id) const { return infos_.at(id); }
    size_t size() const { return infos_.size(); }

private:
    ExecArena& arena_;
    std::vector<TrapInfo> infos_;
};

std::string format_trap(const TrapInfo& info, uint32_t return_address, const symbols::SymbolDb* syms);

}  // namespace host::patch
