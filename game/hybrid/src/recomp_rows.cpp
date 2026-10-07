// Recompiled rows on the hybrid host (spec M13-D11; the design is in game/hybrid/recomp_rows.h). MSVC x86 inline
// assembly is allowed here because the hybrid layer is x86-only (spec M10-D2).
#include "game/hybrid/recomp_rows.h"

#include <xkrnl/kernel.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "game/recomp/ops.h"

// The context, the TLS offsets and two one-instruction scratch slots, under C names so the assembly below can name
// them. The scratch slots hold a value from one instruction to the next with no kernel call between, so no other guest
// thread can run there (deterministic mode, spec M4b-D5).
extern "C" {
game::recomp::Cpu g_recomp_cpu;
uint32_t g_recomp_kpcr_tls_offset = 0;     // fs: offset of the fake KPCR's TLS slot
uint32_t g_recomp_switch_tls_offset = 0;   // fs: offset of xkrnl's StackSwitchState* slot
uint32_t g_recomp_call_target = 0;         // the x86 call's target, read by its CALL
uint32_t g_recomp_return_target = 0;       // the guest's return address, read by the entry's final JMP
uint32_t g_recomp_x86_return = 0;          // the host return address recomp_x86_call's CALL pushes
}

namespace {

// The offsets the assembly uses (cpu.h asserts the first ones too).
using game::recomp::Cpu;
static_assert(offsetof(Cpu, eax) == 0x00 && offsetof(Cpu, ecx) == 0x04 && offsetof(Cpu, edx) == 0x08 &&
                  offsetof(Cpu, ebx) == 0x0C && offsetof(Cpu, esp) == 0x10 && offsetof(Cpu, ebp) == 0x14 &&
                  offsetof(Cpu, esi) == 0x18 && offsetof(Cpu, edi) == 0x1C,
              "the general registers");
static_assert(offsetof(Cpu, fs_base) == 0x24 && offsetof(Cpu, tib_base) == 0x28 &&
                  offsetof(Cpu, returns_float) == 0x2C && offsetof(Cpu, st0) == 0x30 &&
                  offsetof(Cpu, x87_control) == 0x38 && offsetof(Cpu, mxcsr) == 0x3C && offsetof(Cpu, xmm) == 0x40 &&
                  offsetof(Cpu, st) == 0xC0 && offsetof(Cpu, st_top) == 0x100 && offsetof(Cpu, eflags) == 0x104,
              "the other fields the assembly reads and writes");
static_assert(sizeof(game::recomp::Xmm) == 16, "XMM0-7 are 16 bytes apart");

std::vector<game::recomp::DispatchEntry> g_rows;

void run_translation(game::recomp::Cpu& c, uint32_t, game::recomp::Function translation, bool) {
    translation(c);
}

game::hybrid::RowRunner g_runner = &run_translation;
uint64_t g_x86_calls = 0;

}  // namespace

// Runs the row at `address` for recomp_enter: its translation, through the host's row runner.
extern "C" void __cdecl recomp_run_row(game::recomp::Cpu* c, uint32_t address);

// A row's entry, reached from a thread that is not on a stack block, or on its host stack (guest code that host code
// ran without xkrnl::call_guest). --recompiled needs --deterministic, where every guest thread is on a stack block and
// guest code runs on its guest stack (spec M4b-D13), so this is a bug; it ends the process.
extern "C" void __cdecl recomp_no_stack_block() {
    std::fprintf(stderr, "recomp: a recompiled row was entered off a guest stack (spec M13-D11)\n");
    std::abort();
}

// Gives the FPU's status word the context's sticky exception flags (bits 0-5, game/recomp/ops.h), before x86 code runs
// again: the translation raised them in Cpu::x87_status where the original would have raised them in the FPU. FNSTENV
// and FLDENV are the only way to write them; FNSTENV also masks every exception, and FLDENV puts the control word back.
// Called from the assembly below on the host stack; it holds no object with a destructor (see recomp_rows.h).
extern "C" void __cdecl recomp_sync_sticky() {
    uint16_t status;
    __asm fnstsw status
    const uint16_t want = uint16_t(g_recomp_cpu.x87_status & game::recomp::kX87StickyMask);
    if ((status & game::recomp::kX87StickyMask) == want) return;
    uint8_t environment[28];   // the 32-bit protected-mode layout: the status word at +4
    __asm fnstenv environment
    uint16_t word;
    std::memcpy(&word, environment + 4, 2);
    word = uint16_t((word & ~game::recomp::kX87StickyMask) | want);
    std::memcpy(environment + 4, &word, 2);
    __asm fldenv environment
}

// The entry of every recompiled row. Its stub (write_recompiled_stub) has stored EAX into g_recomp_cpu and put the
// row's address in EAX; ESP is the guest's, at its return address.
//
//   1. Store ECX..EDI and ESP, EFLAGS (a function entered by a jump with live flags reads them, spec M13-D4), XMM0-7,
//      the x87 control word, MXCSR, and the fs: bases: the thread's fake KPCR, and its Windows TEB (NT_TIB.Self at
//      fs:[18h]), which holds the exception list. Nothing is written to the guest stack. The x87 stack is empty at a
//      call (MSVC's x86 ABI) except for a function that takes its arguments there (the CRT's _ftol, and the few the
//      manifest lists as reading below their entry depth): its values go into Cpu::st, ST0 last, where the dynamic
//      stack of their translations reads them (M13-D5). TOP is (8 - depth) mod 8.
//   2. Move to the host stack as the guest-entry stub does (xkrnl stack_switch.cpp): a frame below host_sp, which
//      moves below it, so nested entries stack up beneath. The frame keeps the old host_sp and guest_sp, the state
//      and the guest's return address. guest_sp becomes the guest's ESP: host->guest calls made meanwhile go below.
//   3. Run the row (recomp_run_row) with the context.
//   4. Put host_sp and guest_sp back, give the FPU the context's sticky flags, load XMM0-7, MXCSR, the control word,
//      the values left on the dynamic x87 stack (bottom first) and ST0 for a float result on top of them, and every
//      register from the context, and JMP to the return address with the ESP the translation's RET left.
extern "C" __declspec(naked) void recomp_enter() {
    __asm {
        mov dword ptr [g_recomp_cpu + 04h], ecx
        mov dword ptr [g_recomp_cpu + 08h], edx
        mov dword ptr [g_recomp_cpu + 0Ch], ebx
        mov dword ptr [g_recomp_cpu + 10h], esp
        mov dword ptr [g_recomp_cpu + 14h], ebp
        mov dword ptr [g_recomp_cpu + 18h], esi
        mov dword ptr [g_recomp_cpu + 1Ch], edi
        mov edi, eax                     ; the row's address
        ; EFLAGS: LAHF puts SF ZF AF PF CF in AH at their EFLAGS bit positions (7 6 4 2 0); OF is bit 11.
        lahf
        seto al
        movzx edx, ah
        movzx eax, al
        shl eax, 11
        or eax, edx
        or eax, 2                        ; bit 1 is always set
        mov dword ptr [g_recomp_cpu + 104h], eax
        movups xmmword ptr [g_recomp_cpu + 40h], xmm0
        movups xmmword ptr [g_recomp_cpu + 50h], xmm1
        movups xmmword ptr [g_recomp_cpu + 60h], xmm2
        movups xmmword ptr [g_recomp_cpu + 70h], xmm3
        movups xmmword ptr [g_recomp_cpu + 80h], xmm4
        movups xmmword ptr [g_recomp_cpu + 90h], xmm5
        movups xmmword ptr [g_recomp_cpu + 0A0h], xmm6
        movups xmmword ptr [g_recomp_cpu + 0B0h], xmm7
        fnstcw word ptr [g_recomp_cpu + 38h]
        stmxcsr dword ptr [g_recomp_cpu + 3Ch]
        mov dword ptr [g_recomp_cpu + 2Ch], 0     ; returns_float
        fnstsw ax
        mov ecx, eax
        and ecx, 473Fh                            ; C0-C3 and the sticky flags
        mov word ptr [g_recomp_cpu + 3Ah], cx     ; x87_status
        shr eax, 11
        and eax, 7
        neg eax
        and eax, 7                                ; the x87 stack's depth
        mov dword ptr [g_recomp_cpu + 100h], eax  ; st_top
    entry_st:
        test eax, eax
        jz entry_st_done
        dec eax
        fstp qword ptr [g_recomp_cpu + 0C0h + eax*8]
        jmp entry_st
    entry_st_done:
        mov eax, g_recomp_kpcr_tls_offset
        mov eax, fs:[eax]
        mov dword ptr [g_recomp_cpu + 24h], eax   ; fs_base
        mov eax, fs:[18h]
        mov dword ptr [g_recomp_cpu + 28h], eax   ; tib_base
        ; 2. The host stack.
        mov ecx, g_recomp_switch_tls_offset
        test ecx, ecx
        jz no_block
        mov ecx, fs:[ecx]                ; StackSwitchState*
        test ecx, ecx
        jz no_block
        cmp esp, [ecx+8]                 ; already on the host stack? (guest code run without call_guest)
        jb on_guest_stack
        cmp esp, [ecx+12]
        jb no_block
    on_guest_stack:
        mov edx, [ecx]                   ; host_sp
        sub edx, 16                      ; the frame: +0 old host_sp, +4 old guest_sp, +8 state, +12 return address
        mov eax, [ecx]
        mov [edx], eax
        mov eax, [ecx+4]
        mov [edx+4], eax
        mov [edx+8], ecx
        mov eax, [esp]                   ; the guest's return address
        mov [edx+12], eax
        mov [ecx], edx
        mov [ecx+4], esp
        mov esp, edx
        ; 3. recomp_run_row(&g_recomp_cpu, address)
        push edi
        push offset g_recomp_cpu
        call recomp_run_row
        add esp, 8
        ; 4. Back.
        mov ecx, [esp+8]
        mov eax, [esp]
        mov [ecx], eax                   ; host_sp
        mov eax, [esp+4]
        mov [ecx+4], eax                 ; guest_sp
        mov eax, [esp+12]
        mov g_recomp_return_target, eax
        call recomp_sync_sticky
        movups xmm0, xmmword ptr [g_recomp_cpu + 40h]
        movups xmm1, xmmword ptr [g_recomp_cpu + 50h]
        movups xmm2, xmmword ptr [g_recomp_cpu + 60h]
        movups xmm3, xmmword ptr [g_recomp_cpu + 70h]
        movups xmm4, xmmword ptr [g_recomp_cpu + 80h]
        movups xmm5, xmmword ptr [g_recomp_cpu + 90h]
        movups xmm6, xmmword ptr [g_recomp_cpu + 0A0h]
        movups xmm7, xmmword ptr [g_recomp_cpu + 0B0h]
        ldmxcsr dword ptr [g_recomp_cpu + 3Ch]
        fldcw word ptr [g_recomp_cpu + 38h]
        mov ecx, dword ptr [g_recomp_cpu + 100h]
        xor edx, edx
    exit_st:
        cmp edx, ecx
        jae exit_st_done
        fld qword ptr [g_recomp_cpu + 0C0h + edx*8]
        inc edx
        jmp exit_st
    exit_st_done:
        mov dword ptr [g_recomp_cpu + 100h], 0
        cmp dword ptr [g_recomp_cpu + 2Ch], 0
        je no_float
        fld qword ptr [g_recomp_cpu + 30h]   ; a float result in ST0, as the original returns it
    no_float:
        cld
        mov eax, dword ptr [g_recomp_cpu + 00h]
        mov ecx, dword ptr [g_recomp_cpu + 04h]
        mov edx, dword ptr [g_recomp_cpu + 08h]
        mov ebx, dword ptr [g_recomp_cpu + 0Ch]
        mov ebp, dword ptr [g_recomp_cpu + 14h]
        mov esi, dword ptr [g_recomp_cpu + 18h]
        mov edi, dword ptr [g_recomp_cpu + 1Ch]
        mov esp, dword ptr [g_recomp_cpu + 10h]
        jmp dword ptr [g_recomp_return_target]
    no_block:
        call recomp_no_stack_block
    }
}

// A call from a translation to x86 code: `target` runs on the guest stack at `guest_esp` with every register from the
// context, and every register it leaves goes back into the context. `slot_value` is what the original left in the
// dword below `guest_esp` (its CALL's return address, or a tail call's caller's): the CALL here pushes a host address
// there, which is put back afterwards so the guest stack holds what the original's did.
//
//   1. On the host stack: keep host_sp, guest_sp and the state, then point host_sp below this frame (with this frame's
//      EBP stored at host_sp itself, where nested frames never write: they go below it) and guest_sp at guest_esp.
//   2. Give the FPU the context's sticky flags. Load XMM0-7, MXCSR, the control word, the values of the caller's
//      dynamic x87 stack (a callee that takes its arguments there, bottom first) and EFLAGS (a callee entered with
//      live flags reads them), switch ESP to the guest stack, load the general registers last (they include EBP) and
//      CALL.
//   3. Store everything the callee left, the FPU's sticky flags too. The x87 stack's ST0, when there is one, is its
//      result (Cpu::st0); values below it go back on the dynamic stack (Cpu::st), where the translation's after-call
//      pushes the result on them.
//   4. Find this frame through host_sp (nested entries have put it back), take the x87 stack's values (as many as were
//      pushed: no result; otherwise ST0 is the result and the rest go back on the dynamic stack), restore host_sp and
//      guest_sp, write `slot_value` back wherever the CALL's host return address still is (below the call's ESP, and
//      below the callee's final ESP, where a stdcall host function's stub moves it), and reload the fs: bases:
//      another guest thread may have run during the call.
extern "C" __declspec(naked) void __cdecl recomp_x86_call(uint32_t /*target*/, uint32_t /*guest_esp*/,
                                                          uint32_t /*slot_value*/) {
    __asm {
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        mov ecx, g_recomp_switch_tls_offset
        test ecx, ecx
        jz no_block
        mov ecx, fs:[ecx]
        test ecx, ecx
        jz no_block
        push dword ptr [ecx]             ; old host_sp   at ebp-16
        push dword ptr [ecx+4]           ; old guest_sp  at ebp-20
        push ecx                         ; state         at ebp-24
        push dword ptr [g_recomp_cpu + 100h]   ; the dynamic-stack values pushed for the call, at ebp-28
        mov eax, esp
        sub eax, 64
        and eax, 0FFFFFFF0h
        mov [eax], ebp
        mov [ecx], eax                   ; host_sp
        mov eax, [ebp+12]
        mov [ecx+4], eax                 ; guest_sp
        mov eax, [ebp+8]
        mov g_recomp_call_target, eax
        mov g_recomp_x86_return, offset returned
        call recomp_sync_sticky
        ; 2.
        movups xmm0, xmmword ptr [g_recomp_cpu + 40h]
        movups xmm1, xmmword ptr [g_recomp_cpu + 50h]
        movups xmm2, xmmword ptr [g_recomp_cpu + 60h]
        movups xmm3, xmmword ptr [g_recomp_cpu + 70h]
        movups xmm4, xmmword ptr [g_recomp_cpu + 80h]
        movups xmm5, xmmword ptr [g_recomp_cpu + 90h]
        movups xmm6, xmmword ptr [g_recomp_cpu + 0A0h]
        movups xmm7, xmmword ptr [g_recomp_cpu + 0B0h]
        ldmxcsr dword ptr [g_recomp_cpu + 3Ch]
        fldcw word ptr [g_recomp_cpu + 38h]
        mov ecx, dword ptr [g_recomp_cpu + 100h]
        xor edx, edx
    push_st:
        cmp edx, ecx
        jae push_st_done
        fld qword ptr [g_recomp_cpu + 0C0h + edx*8]
        inc edx
        jmp push_st
    push_st_done:
        mov dword ptr [g_recomp_cpu + 100h], 0
        push dword ptr [g_recomp_cpu + 104h]
        popfd                            ; from here on only MOVs: the flags stay as loaded
        mov esp, [ebp+12]
        mov eax, dword ptr [g_recomp_cpu + 00h]
        mov ecx, dword ptr [g_recomp_cpu + 04h]
        mov edx, dword ptr [g_recomp_cpu + 08h]
        mov ebx, dword ptr [g_recomp_cpu + 0Ch]
        mov esi, dword ptr [g_recomp_cpu + 18h]
        mov edi, dword ptr [g_recomp_cpu + 1Ch]
        mov ebp, dword ptr [g_recomp_cpu + 14h]
        call dword ptr [g_recomp_call_target]
    returned:
        ; 3.
        mov dword ptr [g_recomp_cpu + 00h], eax
        mov dword ptr [g_recomp_cpu + 04h], ecx
        mov dword ptr [g_recomp_cpu + 08h], edx
        mov dword ptr [g_recomp_cpu + 0Ch], ebx
        mov dword ptr [g_recomp_cpu + 10h], esp
        mov dword ptr [g_recomp_cpu + 14h], ebp
        mov dword ptr [g_recomp_cpu + 18h], esi
        mov dword ptr [g_recomp_cpu + 1Ch], edi
        movups xmmword ptr [g_recomp_cpu + 40h], xmm0
        movups xmmword ptr [g_recomp_cpu + 50h], xmm1
        movups xmmword ptr [g_recomp_cpu + 60h], xmm2
        movups xmmword ptr [g_recomp_cpu + 70h], xmm3
        movups xmmword ptr [g_recomp_cpu + 80h], xmm4
        movups xmmword ptr [g_recomp_cpu + 90h], xmm5
        movups xmmword ptr [g_recomp_cpu + 0A0h], xmm6
        movups xmmword ptr [g_recomp_cpu + 0B0h], xmm7
        stmxcsr dword ptr [g_recomp_cpu + 3Ch]
        fnstcw word ptr [g_recomp_cpu + 38h]
        fnstsw ax
        mov ecx, eax
        and ecx, 3Fh                     ; the sticky flags the x86 code left
        mov dx, word ptr [g_recomp_cpu + 3Ah]
        and edx, 0FFC0h
        or edx, ecx
        mov word ptr [g_recomp_cpu + 3Ah], dx
        ; 4.
        mov eax, g_recomp_switch_tls_offset
        mov eax, fs:[eax]
        mov eax, [eax]                   ; host_sp, as set in step 1
        mov ebp, [eax]
        ; The x87 stack the callee left: as many values as were pushed means no result (a void callee that took no
        ; argument there); otherwise ST0 is the result and the values under it go back on the dynamic stack.
        fnstsw ax
        shr eax, 11
        and eax, 7
        neg eax
        and eax, 7                       ; the depth the callee left
        mov dword ptr [g_recomp_cpu + 2Ch], 0
        cmp eax, [ebp-28]
        je values_back
        test eax, eax
        jz values_back
        dec eax
        fstp qword ptr [g_recomp_cpu + 30h]
        mov dword ptr [g_recomp_cpu + 2Ch], 1
    values_back:
        mov dword ptr [g_recomp_cpu + 100h], eax
    pop_st:
        test eax, eax
        jz st_done
        dec eax
        fstp qword ptr [g_recomp_cpu + 0C0h + eax*8]
        jmp pop_st
    st_done:
        lea esp, [ebp-24]
        pop ecx                          ; state
        pop dword ptr [ecx+4]            ; guest_sp back
        pop dword ptr [ecx]              ; host_sp back
        ; The slot below the call's ESP gets what the original's CALL left there, unless the callee wrote it (the
        ; CRT's __SEH_prolog stores an argument over its own return address).
        mov eax, [ebp+12]
        mov ecx, [eax-4]
        cmp ecx, offset returned
        jne slot_written
        mov ecx, [ebp+16]
        mov [eax-4], ecx
    slot_written:
        ; And the slot below the ESP the callee left: xkrnl's guest-entry stub moves the return address there for a
        ; stdcall host function's RET n (stack_switch.cpp), where the original's own RET n leaves it.
        mov eax, dword ptr [g_recomp_cpu + 10h]
        mov ecx, [eax-4]
        cmp ecx, offset returned
        jne moved_slot_written
        mov ecx, [ebp+16]
        mov [eax-4], ecx
    moved_slot_written:
        mov eax, g_recomp_kpcr_tls_offset
        mov eax, fs:[eax]
        mov dword ptr [g_recomp_cpu + 24h], eax
        mov eax, fs:[18h]
        mov dword ptr [g_recomp_cpu + 28h], eax
        cld
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret
    no_block:
        call recomp_no_stack_block
    }
}

namespace game::hybrid {
namespace {

using game::recomp::Cpu;
using game::recomp::Function;

// A call out of a translation (game::recomp::Hooks::call_guest): an enabled row's translation is called directly, with
// the original's return address pushed as its CALL pushes it; anything else (the original, a decompiled row, a library
// replacement, a kernel thunk) is called as x86 code.
void call_out(Cpu& c, uint32_t target, uint32_t ret) {
    if (const Function f = recompiled_row(target)) {
        c.esp -= 4;
        game::recomp::store32(c.esp, ret);
        g_runner(c, target, f, true);
        return;
    }
    call_x86(target, c.esp, ret);
}

// A jump out of a translation (Hooks::tail_guest). The x86 target is called with ESP one dword above the jump's, so the
// CALL's return address takes the place of the caller's return address that the target would have found there.
void jump_out(Cpu& c, uint32_t target) {
    if (const Function f = recompiled_row(target)) {
        g_runner(c, target, f, false);   // a jump: ESP need not be at a return address
        return;
    }
    call_x86(target, c.esp + 4, game::recomp::load32(c.esp));
}

uint64_t (*g_timestamp)() = nullptr;

uint64_t read_timestamp() {
    return g_timestamp();
}

// The x87's own transcendental instructions (spec M10-D2) under the translation's control word, so A/B compares them
// with the original bit for bit. The thread's control word is put back afterwards.
double exact_fsin(double v) {
    double r;
    uint16_t saved;
    __asm {
        fnstcw saved
        fldcw word ptr [g_recomp_cpu + 38h]
        fld v
        fsin
        fstp r
        fldcw saved
    }
    return r;
}

double exact_fcos(double v) {
    double r;
    uint16_t saved;
    __asm {
        fnstcw saved
        fldcw word ptr [g_recomp_cpu + 38h]
        fld v
        fcos
        fstp r
        fldcw saved
    }
    return r;
}

// FPTAN replaces ST0 with its tangent and pushes 1.0, which the translation pushes itself.
double exact_fptan(double v) {
    double r;
    uint16_t saved;
    __asm {
        fnstcw saved
        fldcw word ptr [g_recomp_cpu + 38h]
        fld v
        fptan
        fstp st(0)
        fstp r
        fldcw saved
    }
    return r;
}

// FPATAN: atan(ST1 / ST0) in ST1's quadrant, with y in ST1 and x in ST0.
double exact_fpatan(double y, double x) {
    double r;
    uint16_t saved;
    __asm {
        fnstcw saved
        fldcw word ptr [g_recomp_cpu + 38h]
        fld y
        fld x
        fpatan
        fstp r
        fldcw saved
    }
    return r;
}

double exact_f2xm1(double v) {
    double r;
    uint16_t saved;
    __asm {
        fnstcw saved
        fldcw word ptr [g_recomp_cpu + 38h]
        fld v
        f2xm1
        fstp r
        fldcw saved
    }
    return r;
}

// FYL2X: ST1 * log2(ST0), with x in ST0 and y in ST1.
double exact_fyl2x(double x, double y) {
    double r;
    uint16_t saved;
    __asm {
        fnstcw saved
        fldcw word ptr [g_recomp_cpu + 38h]
        fld y
        fld x
        fyl2x
        fstp r
        fldcw saved
    }
    return r;
}

double exact_fyl2xp1(double x, double y) {
    double r;
    uint16_t saved;
    __asm {
        fnstcw saved
        fldcw word ptr [g_recomp_cpu + 38h]
        fld y
        fld x
        fyl2xp1
        fstp r
        fldcw saved
    }
    return r;
}

// FSCALE: ST0 * 2^trunc(ST1); ST1 stays, and is popped here.
double exact_fscale(double v, double scale) {
    double r;
    uint16_t saved;
    __asm {
        fnstcw saved
        fldcw word ptr [g_recomp_cpu + 38h]
        fld scale
        fld v
        fscale
        fstp r
        fstp st(0)
        fldcw saved
    }
    return r;
}

// FPREM until the remainder is complete (C2 clear), as the game's loops around it do.
double exact_fprem(double a, double b) {
    double r;
    uint16_t saved;
    __asm {
        fnstcw saved
        fldcw word ptr [g_recomp_cpu + 38h]
        fld b
        fld a
    again:
        fprem
        fnstsw ax
        test ah, 4
        jnz again
        fstp r
        fstp st(0)
        fldcw saved
    }
    return r;
}

}  // namespace

game::recomp::Cpu& recompiled_cpu() {
    return g_recomp_cpu;
}

void set_row_runner(RowRunner runner) {
    g_runner = runner ? runner : &run_translation;
}

void call_x86(uint32_t target, uint32_t guest_esp, uint32_t slot_value) {
    ++g_x86_calls;
    recomp_x86_call(target, guest_esp, slot_value);
}

uint32_t x86_return_address() {
    return g_recomp_x86_return;
}

uint64_t x86_calls() {
    return g_x86_calls;
}

void install_recompiled(uint32_t kpcr_tls_offset, uint64_t (*timestamp)()) {
    g_recomp_kpcr_tls_offset = kpcr_tls_offset;
    g_recomp_switch_tls_offset = xkrnl::stack_switch_tls_offset();
    g_timestamp = timestamp;
    static const game::recomp::Hooks hooks = {&call_out, &jump_out, nullptr, &read_timestamp};
    game::recomp::set_hooks(&hooks);
    static const game::recomp::X87Ops x87 = {&exact_fsin,  &exact_fcos,    &exact_fptan,  &exact_fpatan, &exact_f2xm1,
                                            &exact_fyl2x, &exact_fyl2xp1, &exact_fscale, &exact_fprem};
    game::recomp::g_x87_ops = &x87;
}

void set_recompiled_rows(std::vector<game::recomp::DispatchEntry> rows) {
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.address < b.address; });
    g_rows = std::move(rows);
}

game::recomp::Function recompiled_row(uint32_t address) {
    const auto it = std::lower_bound(g_rows.begin(), g_rows.end(), address,
                                     [](const game::recomp::DispatchEntry& e, uint32_t a) { return e.address < a; });
    return it != g_rows.end() && it->address == address ? it->function : nullptr;
}

void write_recompiled_stub(uint8_t* code, uint32_t address) {
    // A3 moffs32: MOV [g_recomp_cpu.eax], EAX. B8 imm32: MOV EAX, address. E9 rel32: JMP recomp_enter (relative to the
    // end of the 15 bytes).
    const uint32_t eax_slot = uint32_t(uintptr_t(&g_recomp_cpu.eax));
    const uint32_t function = address;
    const int32_t rel = int32_t(uintptr_t(&recomp_enter) - (uintptr_t(code) + kRecompiledStubBytes));
    code[0] = 0xA3;
    std::memcpy(code + 1, &eax_slot, 4);
    code[5] = 0xB8;
    std::memcpy(code + 6, &function, 4);
    code[10] = 0xE9;
    std::memcpy(code + 11, &rel, 4);
}

}  // namespace game::hybrid

extern "C" void __cdecl recomp_run_row(game::recomp::Cpu* c, uint32_t address) {
    const game::recomp::Function translation = game::hybrid::recompiled_row(address);
    if (!translation) game::recomp::stop(address, "a recompiled row's stub for a row that is not on");
    g_runner(*c, address, translation, true);
}
