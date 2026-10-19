#pragma once
// The native billboard group (spec M18-D8, plan Task T6.2): hand-written bodies for three functions of one draw.
//
//   0x000C3A60 (224 bytes, THISCALL, RET 4)  draw_group: a group object's draw. Three passes over its child list
//              (+0x44, next child at +0xC8): every child's +0x30 method between a matrix push and pop; then, after the
//              renderer's render-state call (vtable +0x128 with 0x306, 0), the children not hidden (+0x30 bit 1 clear)
//              at level 2 (+0x4C) through their +0x38 method; then, after the render-state call with 0x302, 0x303,
//              those of them no deeper than 50.0 (+0x48, 0x001CCA24) through their +0x3C method. An argument of 7
//              instead stores 20.0f at +0x10 and returns.
//   0x000C2FE0 (211 bytes, RET 0)            draw_child: the children's +0x30 method (vtables 0x001CDC60, 0x001CDCB0
//              and 0x001CDCF8). It translates the matrix by the child's position (+0x04), takes its level from
//              0x000C29C0 for its shared model (the table at *(0x00257CEC) + 0xC0, index +0x60) and stores it at +0x4C;
//              a level-2 or level-3 child that is not hidden is rotated about Y by its angle (+0x40) plus 0x8000 and
//              its model drawn through the model's +0x14 method with +0x7C and +0x80, with +0x6C at the model's +0x5C
//              and its fade at +0x58: 1.0 at level 2, (400.0 - depth) * 0.01 at level 3.
//   0x000C29C0 (217 bytes, RET 4)            level: the child's level for one model. The model's centre (its record
//              at +0x0C, +0x54) transformed by the matrix; its depth, the absolute value of the result's z, stored at
//              +0x48; +0x30 bit 4 set and bit 0 cleared once (when bit 4 was clear). Level 0 from 400.0 (0x001CA43C)
//              on, for a NaN depth, or outside the renderer's sphere test (vtable +0x9C, 0x00153C50); else +0x30 bit 0
//              set and level 1 up to 15.0 (0x001C4BA4), 2 below 300.0 (0x001CA438), 3 from there.
//
// The bodies follow the original instruction by instruction in the original's registers (the Cpu's, which the helpers
// and the guest code they call see): the guest stack frames and their stale bytes, every return address pushed before
// a call (an indirect call's before its target is read, as the translation's call macro does), every guest load and
// store in the original's order, the x87 values as the translation keeps them (doubles, FST through x87_fst_f32, a
// memory operand through x87_f32, FNSTSW's word through x87_status_word with the stack empty after FCOMP) and EAX's low
// word after each FNSTSW. Local TEST, CMP and FCOM flags are never published to the Cpu (the translation publishes
// none here either); whatever the helpers change in it stays. The x87 comparisons map their PF tests by condition
// bits (spec M10-D4): `test ah, 5; jp` skips unless ST0 < the operand (C0 alone), `test ah, 0x41; jp` unless
// ST0 <= it (C0 or C3 alone); unordered sets both bits of either mask, so a NaN depth takes the skip.
//
// Memory: one DirectMemory at entry (the base read once, no write hook called). Precondition: no write observer
// (game::recomp::g_write_hook null) for the whole call, which the installer checks at startup
// (billboard_group_install.h); the guest base never moves while guest code runs.
//
// The policy, Calls:
// - direct<Target, Return>(c): the original's CALL rel32 of Target: push Return, then run it. Target is one of the six
//   helper rows (matrix::push 0x001BA9C0, pop 0x001BAA50, translate_by 0x001BAAA0, rotate_y 0x001BB330,
//   transform_point 0x001BAB20, math::absolute 0x0014C7F0) or 0x000C29C0;
// - indirect_entry(c, target): an indirect CALL whose return address is already pushed.
// The generated oracle and the full-state differential proof against the translation stay outside Git (they are game
// code); tests/native/test_billboard_group.cpp runs these bodies with a fake policy over hand-built groups.
#include <game/recomp/cpu.h>
#include <game/recomp/ops.h>

#include <atomic>
#include <cstdint>

namespace native::billboard_group {

// The original's addresses the bodies and their installer name.
constexpr uint32_t kDrawGroup = 0x000C3A60;
constexpr uint32_t kDrawChild = 0x000C2FE0;
constexpr uint32_t kLevel = 0x000C29C0;

namespace detail {
// The renderer object's pointer (the vtable at its +0, +0x128 the render-state call, +0x9C the sphere test) and the
// model table's holder (+0xC0 the table of model pointers), as 0x000C3A9C, 0x000C2A28 and 0x000C2FEB read them.
constexpr uint32_t kRenderer = 0x00251D6C;
constexpr uint32_t kModelTableHolder = 0x00257CEC;
// The float constants (.rdata): 50.0, the third pass's depth limit; 400.0, the far limit and the fade's start;
// 15.0, level 1's limit; 300.0, level 2's; 0.01, the fade's slope (0x3C23D70A).
constexpr uint32_t kThirdPassDepth = 0x001CCA24;
constexpr uint32_t kFarDepth = 0x001CA43C;
constexpr uint32_t kNearDepth = 0x001C4BA4;
constexpr uint32_t kFullDepth = 0x001CA438;
constexpr uint32_t kFadeSlope = 0x001CA434;

inline void push(game::recomp::Cpu& c, const game::recomp::DirectMemory& mem, uint32_t value) {
    c.esp -= 4;
    mem.store32(c.esp, value);
}
inline uint32_t pop(game::recomp::Cpu& c, const game::recomp::DirectMemory& mem) {
    const uint32_t value = mem.load32(c.esp);
    c.esp += 4;
    return value;
}
// FCOMP m32 then FNSTSW AX with the x87 stack empty after the pop: the condition bits of ST0 against the operand, with
// the operand read as the x87 reads it (a denormal sets DE), into AX's low word as the translation writes it.
inline void compare_into_ax(game::recomp::Cpu& c, const game::recomp::DirectMemory& mem, double st0, uint32_t operand) {
    using namespace game::recomp;
    const uint16_t conditions = x87_compare(st0, x87_f32(c, mem.load32(operand)));
    c.eax = (c.eax & 0xFFFF0000u) | x87_status_word(conditions, 0, c.x87_status);
}
// `test ah, mask; jp`: whether the jump is taken (PF: an even number of the masked bits set).
inline bool ah_parity(const game::recomp::Cpu& c, uint32_t mask) {
    return game::recomp::parity((c.eax >> 8) & mask);
}
}  // namespace detail

// 0x000C29C0. ECX the child, [ESP+4] the model; returns the level in EAX and pops its argument (RET 4).
template <class Calls>
void level(game::recomp::Cpu& JSRF_RC_RESTRICT c) {
    using namespace game::recomp;
    using detail::push;
    using detail::pop;
    const DirectMemory mem;
    // C29C0..C29F4: the 16-byte local (ESP+4..+0x13 after the first push) gets the model record's centre.
    c.esp -= 0x10;
    c.eax = mem.load32(c.esp + 0x14);
    push(c, mem, c.esi);
    c.esi = c.ecx;
    c.ecx = mem.load32(c.eax + 0xC) + 0x54;
    c.edx = mem.load32(c.ecx);
    mem.store32(c.esp + 4, c.edx);
    c.eax = mem.load32(c.ecx + 4);
    mem.store32(c.esp + 8, c.eax);
    c.edx = mem.load32(c.ecx + 8);
    mem.store32(c.esp + 0xC, c.edx);
    c.eax = mem.load32(c.ecx + 0xC);
    push(c, mem, c.edi);
    c.edx = c.esp + 8;
    c.ecx = c.esp + 8;
    mem.store32(c.esp + 0x14, c.eax);
    c.edi = 0;
    // transform_point(ECX out, EDX in): the centre in place.
    Calls::template direct<0x001BAB20, 0x000C29FB>(c);
    c.ecx = mem.load32(c.esp + 0x10);   // its z
    push(c, mem, c.ecx);
    Calls::template direct<0x0014C7F0, 0x000C2A05>(c);   // math::absolute: the result in ST0
    const double depth = c.st0;
    // C2A05: FST [ESI+0x48] keeps ST0, which the FCOMP below pops.
    mem.store_f32(c.esi + 0x48, x87_fst_f32(c, depth));
    c.eax = mem.load32(c.esi + 0x30);
    c.esp += 4;
    if ((c.eax & 0x10) == 0) {
        c.eax = (c.eax & 0xFFFFFFFEu) | 0x10;
        mem.store32(c.esi + 0x30, c.eax);
    }
    detail::compare_into_ax(c, mem, depth, detail::kFarDepth);
    bool visible = !detail::ah_parity(c, 5);   // C2A26: on only when depth < 400.0
    if (visible) {
        // C2A28: the renderer's sphere test (stdcall, the renderer and the centre; it pops both).
        c.eax = mem.load32(detail::kRenderer);
        c.edx = mem.load32(c.eax);
        c.ecx = c.esp + 8;
        push(c, mem, c.ecx);
        push(c, mem, c.eax);
        push(c, mem, 0x000C2A3B);
        Calls::indirect_entry(c, mem.load32(c.edx + 0x9C));
        visible = c.eax != 0;
    }
    if (visible) {
        // C2A3F: the depth again from memory (the sphere test may have written it).
        const double near = x87_f32(c, mem.load32(c.esi + 0x48));
        c.eax = mem.load32(c.esi + 0x30);
        const uint16_t conditions = x87_compare(near, x87_f32(c, mem.load32(detail::kNearDepth)));
        c.eax |= 1;
        mem.store32(c.esi + 0x30, c.eax);
        c.eax = (c.eax & 0xFFFF0000u) | x87_status_word(conditions, 0, c.x87_status);
        if (!detail::ah_parity(c, 0x41)) {
            c.edi = pop(c, mem);   // C2A58: depth <= 15.0
            c.eax = 1;
        } else {
            const double full = x87_f32(c, mem.load32(c.esi + 0x48));
            detail::compare_into_ax(c, mem, full, detail::kFullDepth);
            c.edi = pop(c, mem);
            c.eax = detail::ah_parity(c, 5) ? 3 : 2;   // C2A73: 2 below 300.0
        }
    } else {
        c.eax = c.edi;   // C2A8F: level 0
        c.edi = pop(c, mem);
    }
    c.esi = pop(c, mem);
    c.esp += 0x10;
    c.returns_float = 0;
    c.esp += 8;   // RET 4
}

// 0x000C2FE0. ECX the child; leaves the level (or what the model's draw left) in EAX. Bare RET.
template <class Calls>
void draw_child(game::recomp::Cpu& JSRF_RC_RESTRICT c) {
    using namespace game::recomp;
    using detail::push;
    using detail::pop;
    const DirectMemory mem;
    push(c, mem, c.esi);
    c.esi = c.ecx;
    c.ecx = c.esi + 4;
    Calls::template direct<0x001BAAA0, 0x000C2FEB>(c);   // translate_by(ECX)
    c.ecx = mem.load32(detail::kModelTableHolder);
    c.edx = mem.load32(c.ecx + 0xC0);
    c.eax = mem.load32(c.esi + 0x60);
    c.eax = mem.load32(c.edx + c.eax * 4);
    push(c, mem, c.eax);
    c.ecx = c.esi;
    Calls::template direct<kLevel, 0x000C3005>(c);
    // C3005: TEST EAX,EAX before the store; the store does not change the flags.
    mem.store32(c.esi + 0x4C, c.eax);
    if (c.eax != 0 && (mem.load8(c.esi + 0x30) & 2) == 0) {
        const bool fade = c.eax == 3;
        push(c, mem, c.edi);
        if (fade || c.eax != 1) {
            // C3020 (level 3) and C3072 (level 2) load the same model in a different register order.
            if (fade) {
                c.edx = mem.load32(detail::kModelTableHolder);
                c.ecx = mem.load32(c.esi + 0x60);
                c.eax = mem.load32(c.edx + 0xC0);
                c.edi = mem.load32(c.eax + c.ecx * 4);
            } else {
                c.eax = mem.load32(detail::kModelTableHolder);
                c.ecx = mem.load32(c.eax + 0xC0);
                c.edx = mem.load32(c.esi + 0x60);
                c.edi = mem.load32(c.ecx + c.edx * 4);
            }
            c.ecx = mem.load32(c.esi + 0x40) + 0x8000;
            if (fade) {
                Calls::template direct<0x001BB330, 0x000C3040>(c);   // rotate_y(ECX)
                // C3040..C3057: FLD 400.0, FSUB depth, FMUL 0.01, FSTP to the model's +0x58, between the loads.
                double fade_value = x87_f32(c, mem.load32(detail::kFarDepth));
                c.ecx = mem.load32(c.esi + 0x6C);
                c.edx = mem.load32(c.edi);
                mem.store32(c.edi + 0x5C, c.ecx);
                fade_value = x87_subtract(fade_value, x87_f32(c, mem.load32(c.esi + 0x48)));
                fade_value = x87_multiply(fade_value, x87_f32(c, mem.load32(detail::kFadeSlope)));
                mem.store_f32(c.edi + 0x58, x87_fst_f32(c, fade_value));
                c.eax = mem.load32(c.esi + 0x80);
                c.ecx = mem.load32(c.esi + 0x7C);
                push(c, mem, c.eax);
                push(c, mem, c.ecx);
                c.ecx = c.edi;
                push(c, mem, 0x000C306A);
                Calls::indirect_entry(c, mem.load32(c.edx + 0x14));
            } else {
                Calls::template direct<0x001BB330, 0x000C3091>(c);
                c.edx = mem.load32(c.esi + 0x6C);
                c.eax = mem.load32(c.edi);
                mem.store32(c.edi + 0x5C, c.edx);
                mem.store32(c.edi + 0x58, 0x3F800000u);   // 1.0f
                c.ecx = mem.load32(c.esi + 0x80);
                c.edx = mem.load32(c.esi + 0x7C);
                push(c, mem, c.ecx);
                push(c, mem, c.edx);
                c.ecx = c.edi;
                push(c, mem, 0x000C30B0);
                Calls::indirect_entry(c, mem.load32(c.eax + 0x14));
            }
        }
        c.edi = pop(c, mem);
    }
    c.esi = pop(c, mem);
    c.returns_float = 0;
    c.esp += 4;   // bare RET
}

// 0x000C3A60. ECX the group, [ESP+4] the pass argument (7: only the store). RET 4.
template <class Calls>
void draw_group(game::recomp::Cpu& JSRF_RC_RESTRICT c) {
    using namespace game::recomp;
    using detail::push;
    using detail::pop;
    const DirectMemory mem;
    push(c, mem, c.ebp);
    c.ebp = c.esp;
    const bool seven = mem.load32(c.ebp + 8) == 7;
    push(c, mem, c.edi);
    c.edi = c.ecx;
    if (seven) {
        mem.store32(c.edi + 0x10, 0x41A00000u);   // 20.0f
        c.edi = pop(c, mem);
        c.ebp = pop(c, mem);
        c.returns_float = 0;
        c.esp += 8;
        return;
    }
    push(c, mem, c.ebx);
    push(c, mem, c.esi);
    // C3A7A: every child's +0x30 method.
    for (c.esi = mem.load32(c.edi + 0x44); c.esi != 0; c.esi = mem.load32(c.esi + 0xC8)) {
        Calls::template direct<0x001BA9C0, 0x000C3A86>(c);   // matrix::push
        c.eax = mem.load32(c.esi);
        c.ecx = c.esi;
        push(c, mem, 0x000C3A8D);
        Calls::indirect_entry(c, mem.load32(c.eax + 0x30));
        Calls::template direct<0x001BAA50, 0x000C3A92>(c);   // matrix::pop
        std::atomic_signal_fence(std::memory_order_seq_cst);   // as the translation's loop barrier (spec M16-D9)
    }
    // C3A9C: the render-state call (this, 0x306, 0), then the second pass with EBX = 2.
    c.eax = mem.load32(detail::kRenderer);
    c.ecx = mem.load32(c.eax);
    c.esi = mem.load32(c.edi + 0x44);
    push(c, mem, 0);
    push(c, mem, 0x306);
    push(c, mem, c.eax);
    push(c, mem, 0x000C3AB4);
    Calls::indirect_entry(c, mem.load32(c.ecx + 0x128));
    c.ebx = 2;
    for (; c.esi != 0; c.esi = mem.load32(c.esi + 0xC8)) {
        // C3AC0: TEST [ESI+0x30], BL; CMP [ESI+0x4C], EBX (EBX as the calls left it).
        if ((mem.load8(c.esi + 0x30) & uint8_t(c.ebx)) == 0 && mem.load32(c.esi + 0x4C) == c.ebx) {
            Calls::template direct<0x001BA9C0, 0x000C3ACF>(c);
            c.edx = mem.load32(c.esi);
            c.ecx = c.esi;
            push(c, mem, 0x000C3AD6);
            Calls::indirect_entry(c, mem.load32(c.edx + 0x38));
            Calls::template direct<0x001BAA50, 0x000C3ADB>(c);
        }
        std::atomic_signal_fence(std::memory_order_seq_cst);
    }
    // C3AE5: the render-state call (this, 0x302, 0x303), then the third pass.
    c.eax = mem.load32(detail::kRenderer);
    c.ecx = mem.load32(c.eax);
    push(c, mem, 0x303);
    push(c, mem, 0x302);
    push(c, mem, c.eax);
    push(c, mem, 0x000C3AFD);
    Calls::indirect_entry(c, mem.load32(c.ecx + 0x128));
    for (c.esi = mem.load32(c.edi + 0x44); c.esi != 0; c.esi = mem.load32(c.esi + 0xC8)) {
        if ((mem.load8(c.esi + 0x30) & uint8_t(c.ebx)) == 0 && mem.load32(c.esi + 0x4C) == c.ebx) {
            // C3B0E: FLD depth; FCOMP 50.0; FNSTSW AX; TEST AH, 0x41; JP: on when depth <= 50.0.
            detail::compare_into_ax(c, mem, x87_f32(c, mem.load32(c.esi + 0x48)), detail::kThirdPassDepth);
            if (!detail::ah_parity(c, 0x41)) {
                Calls::template direct<0x001BA9C0, 0x000C3B23>(c);
                c.edx = mem.load32(c.esi);
                c.ecx = c.esi;
                push(c, mem, 0x000C3B2A);
                Calls::indirect_entry(c, mem.load32(c.edx + 0x3C));
                Calls::template direct<0x001BAA50, 0x000C3B2F>(c);
            }
        }
        std::atomic_signal_fence(std::memory_order_seq_cst);
    }
    c.esi = pop(c, mem);
    c.ebx = pop(c, mem);
    c.edi = pop(c, mem);
    c.ebp = pop(c, mem);
    c.returns_float = 0;
    c.esp += 8;   // RET 4
}

}  // namespace native::billboard_group
