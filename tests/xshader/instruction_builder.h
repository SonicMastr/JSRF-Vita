#pragma once
// Builds decoded xshader::Instructions directly, written the way the assembly reads (r(2, "xxyy"), v(0), c(5),
// neg(...)), for interpreter tests that do not need microcode. Shared by test_interpreter.cpp and test_batch.cpp.
#include <xshader/xshader.h>

#include <cstdint>

namespace xshader_test::ops {

using namespace xshader;

// Write masks in the NV2A bit order (facts §3).
inline constexpr uint8_t kX = 8, kY = 4, kZ = 2, kW = 1, kXYZW = 15;

// Sources, written the way the assembly reads: r(2, "xxyy"), v(0), c(5, "zzzz"), neg(...).
inline void set_swizzle(Source& s, const char* swizzle) {
    for (int k = 0; k < 4; ++k)
        s.swizzle[k] = uint8_t(swizzle[k] == 'x' ? 0 : swizzle[k] == 'y' ? 1 : swizzle[k] == 'z' ? 2 : 3);
}
inline Source r(int index, const char* swizzle = "xyzw") {
    Source s;
    s.type = RegType::Temp;
    s.index = uint8_t(index);
    set_swizzle(s, swizzle);
    return s;
}
inline Source v(int index, const char* swizzle = "xyzw") {
    Source s;
    s.type = RegType::Input;
    s.index = uint8_t(index);
    set_swizzle(s, swizzle);
    return s;
}
inline Source c(int reg, const char* swizzle = "xyzw") {
    Source s;
    s.type = RegType::Constant;
    s.index = uint8_t(reg + 96);
    set_swizzle(s, swizzle);
    return s;
}
inline Source neg(Source s) {
    s.negate = true;
    return s;
}

// An NV2A instruction has one constant slot and one input slot (facts §3); copy them from the sources that name one.
inline Instruction with_slots(Instruction ins) {
    for (const Source* s : {&ins.a, &ins.b, &ins.c}) {
        if (s->type == RegType::Constant) ins.constant_index = int(s->index) - 96;
        if (s->type == RegType::Input) ins.input_index = s->index;
    }
    return ins;
}
// A MAC op writing temp `dst` with `mask`.
inline Instruction mac(MacOp op, int dst, uint8_t mask, Source a, Source b = {}, Source cc = {}) {
    Instruction ins;
    ins.mac = op;
    ins.a = a;
    ins.b = b;
    ins.c = cc;
    ins.mac_temp = uint8_t(dst);
    ins.mac_temp_mask = mask;
    return with_slots(ins);
}
// A MAC op writing an output register instead.
inline Instruction mac_out(MacOp op, Output o, uint8_t mask, Source a, Source b = {}, Source cc = {}) {
    Instruction ins = mac(op, 0, 0, a, b, cc);
    ins.output = o;
    ins.output_mask = mask;
    return ins;
}
// An ILU op alone, writing temp `dst` (a lone ILU writes r[OUT_R]).
inline Instruction ilu(IluOp op, int dst, uint8_t mask, Source cc) {
    Instruction ins;
    ins.ilu = op;
    ins.c = cc;
    ins.mac_temp = uint8_t(dst);
    ins.ilu_temp_mask = mask;
    return with_slots(ins);
}
// An ILU op alone, writing an output register.
inline Instruction ilu_out(IluOp op, Output o, uint8_t mask, Source cc) {
    Instruction ins = ilu(op, 0, 0, cc);
    ins.output = o;
    ins.output_mask = mask;
    ins.output_from_ilu = true;
    return ins;
}
inline Instruction arl(Source a) {
    Instruction ins;
    ins.mac = MacOp::Arl;
    ins.a = a;
    return with_slots(ins);
}
inline Instruction relative(Instruction ins) {
    ins.relative = true;
    return ins;
}

}  // namespace xshader_test::ops
