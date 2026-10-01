#include "patch/trap.h"

#include <cstring>

#include "patch/x86.h"
#include "symbols/csv.h"
#include "symbols/symbol_db.h"

namespace {
host::patch::TrapHandler g_handler = nullptr;
}

extern "C" void __cdecl jsrf_trap_dispatch(uint32_t id, uint32_t return_address) {
    if (g_handler) {
        g_handler(id, return_address);
    } else {
        __debugbreak();
    }
}

// Entered with [esp] = trap id (pushed by the stub), [esp+4] = return address of the trapped call.
extern "C" __declspec(naked) void jsrf_trap_common() {
    __asm {
        mov eax, [esp]
        mov ecx, [esp+4]
        push ecx
        push eax
        call jsrf_trap_dispatch
        add esp, 8
        add esp, 4
        ret
    }
}

namespace host::patch {

void set_trap_handler(TrapHandler handler) {
    g_handler = handler;
}

uint32_t TrapTable::make_stub(TrapInfo info) {
    const uint32_t id = uint32_t(infos_.size());
    infos_.push_back(std::move(info));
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
