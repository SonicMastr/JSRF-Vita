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
    return call;
}

size_t write_register_keeping_stub(uint8_t* code, uintptr_t target, const KeptCall& call) {
    Emitter e{code, code};
    const int32_t args = int32_t(call.stack_dwords * 4);
    e.byte(0x51);   // PUSH ECX
    e.byte(0x52);   // PUSH EDX
    // Copy the arguments, the last first. The caller's return address and the two saved registers are below them, so
    // the last argument is at [ESP + 8 + args]; each PUSH moves ESP down 4, which brings the one before it to the same
    // displacement.
    for (uint32_t i = 0; i < call.stack_dwords; ++i) {
        e.byte(0xFF);   // PUSH r/m32 (FF /6)
        e.esp_operand(6, 8 + args);
    }
    const auto call_insn = encode_rel32(kOpCallRel32, uintptr_t(e.at), target);
    for (uint8_t b : call_insn) e.byte(b);
    // The CALL's return address is now just below the copies, or below where they were when the callee popped them.
    e.byte(0xC7);   // MOV r/m32, imm32 (C7 /0): zero it
    e.esp_operand(0, call.callee_pops ? -(args + 4) : -4);
    e.dword(0);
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
