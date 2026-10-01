#include "patch/trap.h"

#include <cstring>

#include "patch/x86.h"
#include "symbols/csv.h"
#include "symbols/symbol_db.h"

namespace {
host::patch::TrapHandler g_handler = nullptr;
}

// C++ side of a trap: forwards to the registered handler (host/boot.cpp installs one that logs and exits).
// Without a handler it always calls __debugbreak(); the break-if-debugger-else-exit behaviour of spec §6.3
// is the handler's job (host/boot.cpp on_trap).
extern "C" void __cdecl jsrf_trap_dispatch(uint32_t id, uint32_t return_address) {
    if (g_handler) {
        g_handler(id, return_address);
    } else {
        __debugbreak();
    }
}

// Shared tail of every trap stub. Entered by `jmp` from the stub, so on entry:
//   [esp]   = trap id (pushed by the stub)
//   [esp+4] = return address of whoever called the trapped function
// It calls jsrf_trap_dispatch(id, return_address) (cdecl: arguments pushed right to left, caller pops them),
// then returns to the caller with a plain `ret`, without popping the trapped function's arguments. That is
// only correct for caller-pops (cdecl) targets; for stdcall or stack-argument fastcall targets the caller's
// stack would be off by the argument size. The production handler exits the process, so this return path
// is only reached by tests and by handlers that return. Only eax/ecx/edx are used, which cdecl allows to be
// clobbered; the trapped function's own arguments are never looked at.
// Naked, so the compiler adds no prologue and the stack layout above holds. extern "C" so the stubs and the
// asm can refer to it by an unmangled name.
extern "C" __declspec(naked) void jsrf_trap_common() {
    __asm {
        mov eax, [esp]           // eax = trap id
        mov ecx, [esp+4]         // ecx = return address of the trapped call
        push ecx                 // 2nd argument: return_address
        push eax                 // 1st argument: id
        call jsrf_trap_dispatch
        add esp, 8               // pop the two arguments
        add esp, 4               // pop the id pushed by the stub; [esp] is now the caller's return address
        ret                      // return to the caller (only reached if the handler returns)
    }
}

namespace host::patch {

void set_trap_handler(TrapHandler handler) {
    g_handler = handler;
}

uint32_t TrapTable::make_stub(TrapInfo info) {
    const uint32_t id = uint32_t(infos_.size());
    infos_.push_back(std::move(info));
    // The stub is 10 bytes:  68 <id: 4 bytes>   push imm32 id
    //                        E9 <rel32>         jmp jsrf_trap_common
    // (the rel32 is relative to the end of the JMP, p + 10; encode_rel32 is given the JMP's own start, p + 5,
    // and adds the 5 itself). `push` + `jmp` leaves the caller's return address directly above the id,
    // which is what jsrf_trap_common expects.
    uint8_t* p = arena_.alloc(10);
    p[0] = 0x68;  // push imm32
    std::memcpy(p + 1, &id, 4);
    const auto jmp = encode_rel32(kOpJmpRel32, uintptr_t(p + 5), uintptr_t(&jsrf_trap_common));
    std::memcpy(p + 5, jmp.data(), jmp.size());
    flush_icache(p, 10);
    return uint32_t(uintptr_t(p));
}

std::string format_trap(const TrapInfo& info, uint32_t return_address, const symbols::SymbolDb* syms) {
    std::string s = "TRAP ";
    if (info.kind == TrapKind::Kernel) {
        s += "kernel " + info.name + " (ordinal " + std::to_string(info.value) + ")";
    } else {
        s += "xdk " + info.name + " (" + symbols::hex8(info.value) + ")";
    }
    s += " called from " + symbols::hex8(return_address);
    if (syms) s += " [" + syms->describe(return_address) + "]";
    return s;
}

}  // namespace host::patch
