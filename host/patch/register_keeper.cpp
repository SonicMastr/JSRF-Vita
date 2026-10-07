#include "patch/register_keeper.h"

#include <cstring>

#include "patch/x86.h"

namespace host::patch {
namespace {

// Appends machine code to a buffer.
struct Emitter {
    uint8_t* at;
    uint8_t* start;

    void byte(uint8_t b) { *at++ = b; }
    void dword(uint32_t d) {
        std::memcpy(at, &d, 4);   // little-endian, like x86
        at += 4;
    }
    // [ESP + disp] as a ModRM memory operand with a SIB byte (ESP always needs one): `reg` is the ModRM reg field.
    // mod 01 takes a signed 8-bit displacement, mod 10 a 32-bit one.
    void esp_operand(uint8_t reg, int32_t disp) {
        const bool small = disp >= -128 && disp <= 127;
        byte(uint8_t((small ? 0x44 : 0x84) | (reg << 3)));
        byte(0x24);   // SIB: base ESP, no index
        if (small) byte(uint8_t(int8_t(disp)));
        else dword(uint32_t(disp));
    }
};

}  // namespace

KeptCall kept_call_of(const game::Replacement& row) {
    KeptCall call;
    call.stack_dwords = row.stack_dwords;
    call.callee_pops = row.convention != game::Convention::Cdecl;
    call.keep_edx = row.returns != game::Returns::EaxEdx;
    call.keep_eax = row.returns == game::Returns::Nothing || row.returns == game::Returns::Float ||
                    row.returns == game::Returns::Double;
    return call;
}

size_t write_register_keeping_stub(uint8_t* code, uintptr_t target, const KeptCall& call) {
    Emitter e{code, code};
    const int32_t args = int32_t(call.stack_dwords * 4);
    const int32_t saved = call.keep_eax ? 3 : 2;
    if (call.keep_eax) e.byte(0x50);   // PUSH EAX
    e.byte(0x51);                      // PUSH ECX
    e.byte(0x52);                      // PUSH EDX
    // Copy the arguments, the last first. The caller's return address and the saved registers are below them, so the
    // last argument is at [ESP + saved * 4 + args]; each PUSH moves ESP down 4, which brings the one before it to the
    // same displacement.
    for (uint32_t i = 0; i < call.stack_dwords; ++i) {
        e.byte(0xFF);   // PUSH r/m32 (FF /6)
        e.esp_operand(6, saved * 4 + args);
    }
    const auto call_insn = encode_rel32(kOpCallRel32, uintptr_t(e.at), target);
    for (uint8_t b : call_insn) e.byte(b);
    // The CALL's return address is now just below the copies, or below where they were when the callee popped them:
    // zero it. A callee reached through the deterministic guest-entry stub returns by copying the address up by the
    // bytes it popped (xkrnl_guest_entry_common, libs/xkrnl/src/x86/stack_switch.cpp), to just below ESP: zero that
    // slot too (on a direct return it is the last argument copy, dead by now).
    e.byte(0xC7);   // MOV r/m32, imm32 (C7 /0)
    e.esp_operand(0, call.callee_pops ? -(args + 4) : -4);
    e.dword(0);
    if (call.callee_pops && args != 0) {
        e.byte(0xC7);
        e.esp_operand(0, -4);
        e.dword(0);
    }
    if (!call.callee_pops && args != 0) {
        e.byte(0x8D);   // LEA ESP, [ESP + args]: drop the copies (LEA leaves the flags as the callee set them)
        e.esp_operand(4, args);
    }
    if (call.keep_edx) {
        e.byte(0x5A);   // POP EDX
    } else {
        e.byte(0x8D);   // LEA ESP, [ESP + 4]: skip the saved EDX, keeping the result's high dword
        e.esp_operand(4, 4);
    }
    e.byte(0x59);   // POP ECX
    if (call.keep_eax) e.byte(0x58);   // POP EAX
    if (call.callee_pops && args != 0) {
        e.byte(0xC2);   // RET imm16: pop the caller's arguments, as the original's RET n does
        e.byte(uint8_t(args & 0xFF));
        e.byte(uint8_t(args >> 8));
    } else {
        e.byte(0xC3);   // RET
    }
    return size_t(e.at - e.start);
}

}  // namespace host::patch
