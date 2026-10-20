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
// The bodies follow the original instruction by instruction in the original's registers: the guest stack frames and
// their stale bytes, every return address pushed before a call (an indirect call's target read before the push, as x86
// CALL and the translation's call macro do), every guest load and store in the original's order, the x87 values as the
// translation keeps them (doubles, FST through x87_fst_f32, a memory operand through x87_f32, FNSTSW's word through
// x87_status_word with the stack empty after FCOMP) and EAX's low word after each FNSTSW. Local TEST, CMP and FCOM
// flags are never published to the Cpu (the translation publishes none here either). The x87 comparisons map their PF
// tests by condition bits (spec M10-D4): `test ah, 5; jp` skips unless ST0 < the operand (C0 alone), `test ah, 0x41;
// jp` unless ST0 <= it (C0 or C3 alone); unordered sets both bits of either mask, so a NaN depth takes the skip.
//
// Registers live in locals and reach the Cpu only where guest code or another body can see it: before an indirect
// call or the call of 0x000C29C0 every register is written to the Cpu and read back after it, as the translation does,
// and at the return. A helper row's bridge runs on the locals themselves (no Cpu round trip). A body that worked on the
// Cpu's fields instead was 9% slower than the translation on x86-64 (GCC 13, -O3): the Cpu escapes into the calls, so
// GCC reloaded the fields after every guest store; one that synced the Cpu around every helper call too executed as
// many instructions as the translation. The inner bodies are forced inline into their callers.
//
// Memory: one DirectMemory at entry (the base read once, no write hook called). Precondition: no write observer
// (game::recomp::g_write_hook null) for the whole call, which the installer checks at startup
// (billboard_group_install.h); the guest base never moves while guest code runs.
//
// The policy, Calls, is called with the return address pushed:
// - helper<Target>(r, c): the original's CALL rel32 of one of the six helper rows (matrix::push 0x001BA9C0, pop
//   0x001BAA50, translate_by 0x001BAAA0, rotate_y 0x001BB330, transform_point 0x001BAB20, math::absolute 0x0014C7F0),
//   on the body's registers `r` (eax ... edi), which it reads and leaves as the row's bridge leaves the Cpu's; the
//   Cpu's own general registers are stale then, and its ST0 and returns_float are the bridge's;
// - call<Target>(c): the original's CALL rel32 of 0x000C29C0, with the registers in the Cpu;
// - indirect(c, target): an indirect CALL, with the registers in the Cpu.
// The generated oracle and the full-state differential proof against the translation stay outside Git (they are game
// code); tests/native/test_billboard_group.cpp runs these bodies with a fake policy over hand-built groups.
#include <game/recomp/cpu.h>
#include <game/recomp/ops.h>

#include <atomic>
#include <cstdint>

#if defined(_MSC_VER)
#define JSRF_BILLBOARD_INLINE __forceinline
#else
#define JSRF_BILLBOARD_INLINE inline __attribute__((always_inline))
#endif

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

// One body's state besides the Cpu: guest memory and the general registers in locals. Every operation takes the
// body's Cpu, its parameter, restrict-qualified as a translated function's is (spec M16-D9); the Machine holds no
// reference to it.
template <class Calls>
struct Machine {
    const game::recomp::DirectMemory mem;
    uint32_t eax, ecx, edx, ebx, esp, ebp, esi, edi;

    JSRF_BILLBOARD_INLINE explicit Machine(const game::recomp::Cpu& c) { load(c); }
    JSRF_BILLBOARD_INLINE void load(const game::recomp::Cpu& c) {
        eax = c.eax; ecx = c.ecx; edx = c.edx; ebx = c.ebx; esp = c.esp; ebp = c.ebp; esi = c.esi; edi = c.edi;
    }
    JSRF_BILLBOARD_INLINE void store(game::recomp::Cpu& c) const {
        c.eax = eax; c.ecx = ecx; c.edx = edx; c.ebx = ebx; c.esp = esp; c.ebp = ebp; c.esi = esi; c.edi = edi;
    }
    JSRF_BILLBOARD_INLINE void push(uint32_t value) {
        esp -= 4;
        mem.store32(esp, value);
    }
    JSRF_BILLBOARD_INLINE uint32_t pop() {
        const uint32_t value = mem.load32(esp);
        esp += 4;
        return value;
    }
    // CALL rel32 of one of the six helper rows, returning to Return: its bridge on these registers, which leaves the
    // stack and the registers as the bridge on the Cpu would, without writing them to the Cpu and reading them back
    // (the helpers call no guest code; typed_game_row.h, run_unobserved_typed_game_row_on).
    template <uint32_t Target, uint32_t Return>
    JSRF_BILLBOARD_INLINE void helper(game::recomp::Cpu& c) {
        push(Return);
        Calls::template helper<Target>(*this, c);
    }
    // CALL rel32 Target (0x000C29C0), returning to Return, with the registers in the Cpu.
    template <uint32_t Target, uint32_t Return>
    JSRF_BILLBOARD_INLINE void call(game::recomp::Cpu& c) {
        push(Return);
        store(c);
        Calls::template call<Target>(c);
        load(c);
    }
    // CALL [vtable + offset], returning to Return: the target read before the return address is pushed (x86 CALL).
    JSRF_BILLBOARD_INLINE void call_method(game::recomp::Cpu& c, uint32_t vtable, uint32_t offset, uint32_t ret) {
        const uint32_t target = mem.load32(vtable + offset);
        push(ret);
        store(c);
        Calls::indirect(c, target);
        load(c);
    }
    // RET n.
    JSRF_BILLBOARD_INLINE void ret(game::recomp::Cpu& c, uint32_t popped) {
        c.returns_float = 0;
        esp += 4 + popped;
        store(c);
    }
    // FCOMP m32 then FNSTSW AX with the x87 stack empty after the pop: the condition bits of ST0 against the operand,
    // read as the x87 reads it (a denormal sets DE), into AX's low word as the translation writes it.
    JSRF_BILLBOARD_INLINE void compare_into_ax(game::recomp::Cpu& c, double st0, uint32_t operand) {
        using namespace game::recomp;
        const uint16_t conditions = x87_compare(st0, x87_f32(c, mem.load32(operand)));
        eax = (eax & 0xFFFF0000u) | x87_status_word(conditions, 0, c.x87_status);
    }
    // `test ah, mask; jp`: whether the jump is taken (PF: an even number of the masked bits set).
    JSRF_BILLBOARD_INLINE bool ah_parity(uint32_t mask) const { return game::recomp::parity((eax >> 8) & mask); }
};
}  // namespace detail

// 0x000C29C0. ECX the child, [ESP+4] the model; returns the level in EAX and pops its argument (RET 4).
template <class Calls>
JSRF_BILLBOARD_INLINE void level(game::recomp::Cpu& JSRF_RC_RESTRICT c) {
    using namespace game::recomp;
    detail::Machine<Calls> m(c);
    const DirectMemory& mem = m.mem;
    // C29C0..C29F4: the 16-byte local (ESP+4..+0x13 after the first push) gets the model record's centre.
    m.esp -= 0x10;
    m.eax = mem.load32(m.esp + 0x14);
    m.push(m.esi);
    m.esi = m.ecx;
    m.ecx = mem.load32(m.eax + 0xC) + 0x54;
    m.edx = mem.load32(m.ecx);
    mem.store32(m.esp + 4, m.edx);
    m.eax = mem.load32(m.ecx + 4);
    mem.store32(m.esp + 8, m.eax);
    m.edx = mem.load32(m.ecx + 8);
    mem.store32(m.esp + 0xC, m.edx);
    m.eax = mem.load32(m.ecx + 0xC);
    m.push(m.edi);
    m.edx = m.esp + 8;
    m.ecx = m.esp + 8;
    mem.store32(m.esp + 0x14, m.eax);
    m.edi = 0;
    // transform_point(ECX out, EDX in): the centre in place.
    m.template helper<0x001BAB20, 0x000C29FB>(c);
    m.ecx = mem.load32(m.esp + 0x10);   // its z
    m.push(m.ecx);
    m.template helper<0x0014C7F0, 0x000C2A05>(c);   // math::absolute: the result in ST0
    const double depth = c.st0;
    // C2A05: FST [ESI+0x48] keeps ST0, which the FCOMP below pops.
    mem.store_f32(m.esi + 0x48, x87_fst_f32(c, depth));
    m.eax = mem.load32(m.esi + 0x30);
    m.esp += 4;
    if ((m.eax & 0x10) == 0) {
        m.eax = (m.eax & 0xFFFFFFFEu) | 0x10;
        mem.store32(m.esi + 0x30, m.eax);
    }
    m.compare_into_ax(c, depth, detail::kFarDepth);
    bool visible = !m.ah_parity(5);   // C2A26: on only when depth < 400.0
    if (visible) {
        // C2A28: the renderer's sphere test (stdcall, the renderer and the centre; it pops both).
        m.eax = mem.load32(detail::kRenderer);
        m.edx = mem.load32(m.eax);
        m.ecx = m.esp + 8;
        m.push(m.ecx);
        m.push(m.eax);
        m.call_method(c, m.edx, 0x9C, 0x000C2A3B);
        visible = m.eax != 0;
    }
    if (visible) {
        // C2A3F: the depth again from memory (the sphere test may have written it).
        const double near_depth = x87_f32(c, mem.load32(m.esi + 0x48));
        m.eax = mem.load32(m.esi + 0x30);
        const uint16_t conditions = x87_compare(near_depth, x87_f32(c, mem.load32(detail::kNearDepth)));
        m.eax |= 1;
        mem.store32(m.esi + 0x30, m.eax);
        m.eax = (m.eax & 0xFFFF0000u) | x87_status_word(conditions, 0, c.x87_status);
        if (!m.ah_parity(0x41)) {
            m.edi = m.pop();   // C2A58: depth <= 15.0
            m.eax = 1;
        } else {
            const double full_depth = x87_f32(c, mem.load32(m.esi + 0x48));
            m.compare_into_ax(c, full_depth, detail::kFullDepth);
            m.edi = m.pop();
            m.eax = m.ah_parity(5) ? 3 : 2;   // C2A73: 2 below 300.0
        }
    } else {
        m.eax = m.edi;   // C2A8F: level 0
        m.edi = m.pop();
    }
    m.esi = m.pop();
    m.esp += 0x10;
    m.ret(c, 4);
}

// 0x000C2FE0. ECX the child; leaves the level (or what the model's draw left) in EAX. Bare RET.
template <class Calls>
JSRF_BILLBOARD_INLINE void draw_child(game::recomp::Cpu& JSRF_RC_RESTRICT c) {
    using namespace game::recomp;
    detail::Machine<Calls> m(c);
    const DirectMemory& mem = m.mem;
    m.push(m.esi);
    m.esi = m.ecx;
    m.ecx = m.esi + 4;
    m.template helper<0x001BAAA0, 0x000C2FEB>(c);   // translate_by(ECX)
    m.ecx = mem.load32(detail::kModelTableHolder);
    m.edx = mem.load32(m.ecx + 0xC0);
    m.eax = mem.load32(m.esi + 0x60);
    m.eax = mem.load32(m.edx + m.eax * 4);
    m.push(m.eax);
    m.ecx = m.esi;
    m.template call<kLevel, 0x000C3005>(c);
    // C3005: TEST EAX,EAX before the store; the store does not change the flags.
    mem.store32(m.esi + 0x4C, m.eax);
    if (m.eax != 0 && (mem.load8(m.esi + 0x30) & 2) == 0) {
        const bool fade = m.eax == 3;
        m.push(m.edi);
        if (fade || m.eax != 1) {
            // C3020 (level 3) and C3072 (level 2) load the same model in a different register order.
            if (fade) {
                m.edx = mem.load32(detail::kModelTableHolder);
                m.ecx = mem.load32(m.esi + 0x60);
                m.eax = mem.load32(m.edx + 0xC0);
                m.edi = mem.load32(m.eax + m.ecx * 4);
            } else {
                m.eax = mem.load32(detail::kModelTableHolder);
                m.ecx = mem.load32(m.eax + 0xC0);
                m.edx = mem.load32(m.esi + 0x60);
                m.edi = mem.load32(m.ecx + m.edx * 4);
            }
            m.ecx = mem.load32(m.esi + 0x40) + 0x8000;
            if (fade) {
                m.template helper<0x001BB330, 0x000C3040>(c);   // rotate_y(ECX)
                // C3040..C3057: FLD 400.0, FSUB depth, FMUL 0.01, FSTP to the model's +0x58, between the loads.
                double fade_value = x87_f32(c, mem.load32(detail::kFarDepth));
                m.ecx = mem.load32(m.esi + 0x6C);
                m.edx = mem.load32(m.edi);
                mem.store32(m.edi + 0x5C, m.ecx);
                fade_value = x87_subtract(fade_value, x87_f32(c, mem.load32(m.esi + 0x48)));
                fade_value = x87_multiply(fade_value, x87_f32(c, mem.load32(detail::kFadeSlope)));
                mem.store_f32(m.edi + 0x58, x87_fst_f32(c, fade_value));
                m.eax = mem.load32(m.esi + 0x80);
                m.ecx = mem.load32(m.esi + 0x7C);
                m.push(m.eax);
                m.push(m.ecx);
                m.ecx = m.edi;
                m.call_method(c, m.edx, 0x14, 0x000C306A);
            } else {
                m.template helper<0x001BB330, 0x000C3091>(c);
                m.edx = mem.load32(m.esi + 0x6C);
                m.eax = mem.load32(m.edi);
                mem.store32(m.edi + 0x5C, m.edx);
                mem.store32(m.edi + 0x58, 0x3F800000u);   // 1.0f
                m.ecx = mem.load32(m.esi + 0x80);
                m.edx = mem.load32(m.esi + 0x7C);
                m.push(m.ecx);
                m.push(m.edx);
                m.ecx = m.edi;
                m.call_method(c, m.eax, 0x14, 0x000C30B0);
            }
        }
        m.edi = m.pop();
    }
    m.esi = m.pop();
    m.ret(c, 0);
}

// 0x000C3A60. ECX the group, [ESP+4] the pass argument (7: only the store). RET 4.
template <class Calls>
void draw_group(game::recomp::Cpu& JSRF_RC_RESTRICT c) {
    using namespace game::recomp;
    detail::Machine<Calls> m(c);
    const DirectMemory& mem = m.mem;
    m.push(m.ebp);
    m.ebp = m.esp;
    const bool seven = mem.load32(m.ebp + 8) == 7;
    m.push(m.edi);
    m.edi = m.ecx;
    if (seven) {
        mem.store32(m.edi + 0x10, 0x41A00000u);   // 20.0f
        m.edi = m.pop();
        m.ebp = m.pop();
        m.ret(c, 4);
        return;
    }
    m.push(m.ebx);
    m.push(m.esi);
    // C3A7A: every child's +0x30 method.
    for (m.esi = mem.load32(m.edi + 0x44); m.esi != 0; m.esi = mem.load32(m.esi + 0xC8)) {
        m.template helper<0x001BA9C0, 0x000C3A86>(c);   // matrix::push
        m.eax = mem.load32(m.esi);
        m.ecx = m.esi;
        m.call_method(c, m.eax, 0x30, 0x000C3A8D);
        m.template helper<0x001BAA50, 0x000C3A92>(c);   // matrix::pop
        std::atomic_signal_fence(std::memory_order_seq_cst);   // as the translation's loop barrier (spec M16-D9)
    }
    // C3A9C: the render-state call (this, 0x306, 0), then the second pass with EBX = 2.
    m.eax = mem.load32(detail::kRenderer);
    m.ecx = mem.load32(m.eax);
    m.esi = mem.load32(m.edi + 0x44);
    m.push(0);
    m.push(0x306);
    m.push(m.eax);
    m.call_method(c, m.ecx, 0x128, 0x000C3AB4);
    m.ebx = 2;
    for (; m.esi != 0; m.esi = mem.load32(m.esi + 0xC8)) {
        // C3AC0: TEST [ESI+0x30], BL; CMP [ESI+0x4C], EBX (EBX as the calls left it).
        if ((mem.load8(m.esi + 0x30) & uint8_t(m.ebx)) == 0 && mem.load32(m.esi + 0x4C) == m.ebx) {
            m.template helper<0x001BA9C0, 0x000C3ACF>(c);
            m.edx = mem.load32(m.esi);
            m.ecx = m.esi;
            m.call_method(c, m.edx, 0x38, 0x000C3AD6);
            m.template helper<0x001BAA50, 0x000C3ADB>(c);
        }
        std::atomic_signal_fence(std::memory_order_seq_cst);
    }
    // C3AE5: the render-state call (this, 0x302, 0x303), then the third pass.
    m.eax = mem.load32(detail::kRenderer);
    m.ecx = mem.load32(m.eax);
    m.push(0x303);
    m.push(0x302);
    m.push(m.eax);
    m.call_method(c, m.ecx, 0x128, 0x000C3AFD);
    for (m.esi = mem.load32(m.edi + 0x44); m.esi != 0; m.esi = mem.load32(m.esi + 0xC8)) {
        if ((mem.load8(m.esi + 0x30) & uint8_t(m.ebx)) == 0 && mem.load32(m.esi + 0x4C) == m.ebx) {
            // C3B0E: FLD depth; FCOMP 50.0; FNSTSW AX; TEST AH, 0x41; JP: on when depth <= 50.0.
            m.compare_into_ax(c, x87_f32(c, mem.load32(m.esi + 0x48)), detail::kThirdPassDepth);
            if (!m.ah_parity(0x41)) {
                m.template helper<0x001BA9C0, 0x000C3B23>(c);
                m.edx = mem.load32(m.esi);
                m.ecx = m.esi;
                m.call_method(c, m.edx, 0x3C, 0x000C3B2A);
                m.template helper<0x001BAA50, 0x000C3B2F>(c);
            }
        }
        std::atomic_signal_fence(std::memory_order_seq_cst);
    }
    m.esi = m.pop();
    m.ebx = m.pop();
    m.edi = m.pop();
    m.ebp = m.pop();
    m.ret(c, 4);
}

}  // namespace native::billboard_group

#undef JSRF_BILLBOARD_INLINE
