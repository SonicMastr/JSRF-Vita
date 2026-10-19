// The x86 Windows half of the guest/host stack separation (spec M4b-D13; the design is in ../stack_switch.h).
// This file includes <windows.h> for the TEB and TLS, so it lives under src/x86/ and never meets status.h,
// mm_constants.h or io_constants.h.
#include <windows.h>

#include <intrin.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>

#include "kernel_state.h"
#include "stack_blocks.h"
#include "stack_switch.h"

namespace xkrnl::detail {
namespace {

// The TLS slot that holds the calling thread's StackSwitchState* (null: not switching). guest_entry_common reads it
// as fs:[0xE10 + 4 * index] (TEB.TlsSlots), so the index must be one of the 64 inline slots.
DWORD g_tls_index = TLS_OUT_OF_INDEXES;

}  // namespace
}  // namespace xkrnl::detail

// Read by the assembly below (a C name keeps the inline assembler's lookup simple). 0 until the slot exists.
extern "C" uint32_t g_xkrnl_switch_tls_offset = 0;

namespace xkrnl::detail {
namespace {

bool make_tls_slot() {
    static const bool ok = [] {
        const DWORD index = TlsAlloc();
        if (index == TLS_OUT_OF_INDEXES || index >= 64) return false;   // past TlsSlots: the expansion array
        g_tls_index = index;
        g_xkrnl_switch_tls_offset = 0xE10 + 4 * index;   // TEB.TlsSlots (x86)
        return true;
    }();
    return ok;
}

// The guest->host entry. The stub left [ESP] = the target, [ESP+4] = the guest's return address, [ESP+8] = the first
// argument dword. Calling conventions differ (stdcall, cdecl, fastcall, thiscall, and the XDK's register thunks), so
// this routine keeps every argument register as it was and lets the callee's own RET n decide how many argument
// bytes are popped.
//
//   1. Save EBP, ESI, EDI, EAX, ECX, EDX on the guest stack (the save area; ESI points at it from here on).
//   2. If this thread does not switch (no state), or ESP is already on the host stack (a host->guest call that did
//      not go through call_guest), undo step 1 and RET into the target: a plain jump with the caller's stack.
//   3. Build a frame on the host stack: kArgDwords argument dwords copied from the guest stack, then the save-area
//      pointer, the old host_sp and guest_sp, and the state pointer. host_sp/guest_sp move below the frames in use,
//      so nested entries and call_guest calls stack up below them.
//   4. Keep the guest's MXCSR, restore EAX, ECX, EDX (register arguments), write 0 over the save area's EAX and EDX
//      and CALL the target with ESP at the copied arguments. The save area stays on the guest stack, where the game
//      may read it later as stale stack (0x00067B60 copies a 720-byte stack struct of its caller, unwritten fields
//      included, into the heap), and EAX and EDX are often what the last host function left there: this build's
//      compiler's values (spec M4b-R6), which the native host cannot leave. So both hosts leave 0 in those two slots
//      (spec M14-D10); ECX after a host call is the guest's own (step 5), so its slot keeps it.
//   5. ESP - (frame base) is what the callee popped. Put the guest's MXCSR back: the host function's own SSE math
//      raises sticky flags (PE, DE) that the game would read later (0x0015F0F0 stores MXCSR in a hashed global), and
//      the native host's host functions never touch the guest's MXCSR (spec M14-D10). Put host_sp/guest_sp back, move
//      the guest's return address up by what the callee popped (where a direct RET n would have left ESP), restore
//      EDI, EBP, ESI and RET on the guest stack. EAX and EDX (the result, EDX:EAX for 64-bit results) and the FPU
//      stack are left as the callee set them.
//
// Frame layout from its base (= the callee's ESP on entry minus the return address):
//   +0      kArgDwords copied argument dwords
//   +128    guest save-area pointer
//   +132    old host_sp
//   +136    old guest_sp
//   +140    StackSwitchState*
//   +144    the guest's MXCSR
// 160 bytes, a multiple of 16, so the callee's stack keeps the 16-byte alignment host_sp has.
constexpr uint32_t kArgDwords = 32;   // more than any kernel or XDK function the game calls takes
static_assert(kArgDwords * 4 + 32 == 160, "the assembly below hard-codes the frame layout");

}  // namespace
}  // namespace xkrnl::detail

extern "C" __declspec(naked) void xkrnl_guest_entry_common() {
    __asm {
        push ebp
        push esi
        push edi
        push eax
        push ecx
        push edx
        mov esi, esp                     ; save area: edx ecx eax edi esi ebp | target | ret | args
        mov eax, g_xkrnl_switch_tls_offset
        test eax, eax
        jz direct
        mov eax, fs:[eax]                ; StackSwitchState* of this thread, or 0
        test eax, eax
        jz direct
        cmp esi, [eax+8]                 ; already on the host stack?
        jb on_guest_stack
        cmp esi, [eax+12]
        jb direct
    on_guest_stack:
        mov edi, [eax]                   ; host_sp
        sub edi, 160                     ; the frame's base
        mov [edi+128], esi
        mov ecx, [eax]
        mov [edi+132], ecx
        mov ecx, [eax+4]
        mov [edi+136], ecx
        mov [edi+140], eax
        stmxcsr dword ptr [edi+144]      ; the guest's MXCSR
        mov [eax], edi                   ; nested entries go below this frame
        mov [eax+4], esi                 ; nested call_guest calls go below the save area
        lea esi, [esi+32]                ; the first argument dword
        mov ecx, 32
        cld
        rep movsd                        ; edi -> frame+128, esi -> save+32+128
        sub edi, 128
        sub esi, 160
        mov esp, edi                     ; on the host stack
        mov edx, [esi]
        mov ecx, [esi+4]
        mov eax, [esi+8]
        mov dword ptr [esi], 0           ; the save area's EDX and EAX: residue the native host leaves as 0 too
        mov dword ptr [esi+8], 0
        call dword ptr [esi+24]
        ; back: ESI and EDI survived (callee-saved), EAX/EDX hold the result
        ldmxcsr dword ptr [edi+144]      ; the guest's MXCSR, without the host function's flags
        mov ecx, esp
        sub ecx, edi                     ; bytes the callee popped
        push eax
        push edx
        mov eax, [edi+140]
        mov edx, [edi+132]
        mov [eax], edx                   ; host_sp back
        mov edx, [edi+136]
        mov [eax+4], edx                 ; guest_sp back
        pop edx
        pop eax
        lea ecx, [esi+ecx+28]            ; where the return address goes so that RET leaves ESP as RET n would
        mov ebp, [esi+28]
        mov [ecx], ebp
        mov dword ptr [esi+24], 0        ; the target is a host address: leave none behind on the guest stack
        mov edi, [esi+12]
        mov ebp, [esi+20]
        mov esi, [esi+16]                ; the save area is read in full before ESP moves above it
        mov esp, ecx
        ret
    direct:
        pop edx
        pop ecx
        pop eax
        pop edi
        pop esi
        pop ebp
        ret                              ; pops the target: a jump to it with the guest's own stack
    }
}

// call_guest's switch: runs fn(args...) with ESP at `guest_sp` (below the guest frames in use), and records the host
// ESP in host_sp first, so a guest->host entry made by fn continues below this function's frame. ESP is reset from the
// host frame afterwards: that makes the routine right for stdcall and cdecl callees alike.
// The CALL leaves this build's own return address on the guest stack, below the arguments, where the game may read it
// later as stale stack; the routine writes xkrnl::kGuestCallReturnAddress over it when fn returns, the value the
// native host pushes there, so runs on the two hosts leave the same bytes (spec M14-D10).
// fn starts with fixed registers, the native host's too (host_native/runtime/guest_calls.cpp, spec M14-D10): EAX is
// fn's own address, which the CALL goes through, and ECX, EDX, EBX, ESI, EDI and EBP are 0. Here they held the
// switch's state, the host frame, the argument array and host_sp, host addresses that differ between builds and between
// runs; fn's pushes, and a guest->host entry's save area (EBP, ESI, EDI, EAX, ECX, EDX), left them on the guest stack,
// and save_game.txt's save copied one such stale word into the heap at frame 5033. So the host frame waits at host_sp
// (the first dword a nested entry leaves alone: its frame ends 12 bytes below) and the state is read back from the
// thread's TLS slot, as xkrnl_guest_entry_common reads it.
// Naked: the parameters are read through EBP, so they have no names (an unused name would warn).
static_assert(xkrnl::kGuestCallReturnAddress == 0xFFFEFFF0u, "xkrnl_call_on_guest_stack writes this value");
extern "C" __declspec(naked) uint32_t __cdecl xkrnl_call_on_guest_stack(xkrnl::detail::StackSwitchState* /*s*/,
                                                                         const void* /*fn*/, const uint32_t* /*args*/,
                                                                         uint32_t /*count*/) {
    __asm {
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        mov ebx, [ebp+8]                 ; state
        push dword ptr [ebx]             ; old host_sp   at ebp-16
        push dword ptr [ebx+4]           ; old guest_sp  at ebp-20
        mov eax, esp
        sub eax, 64
        and eax, 0FFFFFFF0h
        mov [ebx], eax                   ; guest->host entries made by fn go below this frame
        mov edi, [ebx+4]                 ; guest_sp
        mov ecx, [ebp+20]                ; count
        mov esi, [ebp+16]                ; args
        mov esp, edi                     ; on the guest stack
    push_args:
        test ecx, ecx
        jz call_fn
        dec ecx
        push dword ptr [esi+ecx*4]
        jmp push_args
    call_fn:
        mov [eax], ebp                   ; EAX is host_sp: the host frame waits there
        mov eax, [ebp+12]                ; fn
        xor edx, edx                     ; ECX is 0 already, the argument loop's end
        xor ebx, ebx
        xor esi, esi
        xor edi, edi
        xor ebp, ebp
        call eax
        mov ecx, g_xkrnl_switch_tls_offset
        mov ebx, fs:[ecx]                ; the state, from the thread's TLS slot
        mov ecx, [ebx]                   ; host_sp, as nested entries put it back
        mov ebp, [ecx]                   ; the host frame
        mov ecx, [ebp+20]                ; count
        shl ecx, 2
        mov esi, [ebx+4]                 ; guest_sp, as nested entries put it back
        sub esi, ecx
        mov dword ptr [esi-4], 0FFFEFFF0h   ; the return address's slot: xkrnl::kGuestCallReturnAddress
        lea esp, [ebp-20]                ; back on the host stack, whatever the callee popped
        pop dword ptr [ebx+4]            ; guest_sp back
        pop dword ptr [ebx]              ; host_sp back
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret
    }
}

// Same shape on the current stack (no state to update), for guest calls made off a stack block.
extern "C" __declspec(naked) uint32_t __cdecl xkrnl_call_on_current_stack(const void* /*fn*/,
                                                                          const uint32_t* /*args*/,
                                                                          uint32_t /*count*/) {
    __asm {
        push ebp
        mov ebp, esp
        push esi
        mov ecx, [ebp+16]
        mov esi, [ebp+12]
    push_args:
        test ecx, ecx
        jz call_fn
        dec ecx
        push dword ptr [esi+ecx*4]
        jmp push_args
    call_fn:
        call dword ptr [ebp+8]
        lea esp, [ebp-4]
        pop esi
        pop ebp
        ret
    }
}

// call_guest_regs's two paths. `regs` is an xkrnl::GuestRegs: +0 eax, +4 ecx, +8 edx, +12 float_return, +16 st0.
// ECX and EDX are loaded last, just before the call, because the argument loop uses ECX. After the call EAX, EDX
// and (when float_return) ST0 are stored back through `regs`, reloaded from the frame because ESI and EDI may
// already hold other things. The guest-stack path then writes xkrnl::kGuestCallReturnAddress over the return address
// its CALL left, and starts fn with EAX its own address and EBX, ESI, EDI and EBP 0, as xkrnl_call_on_guest_stack
// does (spec M14-D10).
static_assert(offsetof(xkrnl::GuestRegs, eax) == 0 && offsetof(xkrnl::GuestRegs, ecx) == 4 &&
                  offsetof(xkrnl::GuestRegs, edx) == 8 && offsetof(xkrnl::GuestRegs, float_return) == 12 &&
                  offsetof(xkrnl::GuestRegs, st0) == 16,
              "the assembly below uses fixed offsets");

extern "C" __declspec(naked) void __cdecl xkrnl_call_regs_on_guest_stack(xkrnl::detail::StackSwitchState* /*s*/,
                                                                         const void* /*fn*/,
                                                                         const uint32_t* /*args*/,
                                                                         uint32_t /*count*/,
                                                                         xkrnl::GuestRegs* /*regs*/) {
    __asm {
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        mov ebx, [ebp+8]                 ; state
        push dword ptr [ebx]             ; old host_sp   at ebp-16
        push dword ptr [ebx+4]           ; old guest_sp  at ebp-20
        mov eax, esp
        sub eax, 64
        and eax, 0FFFFFFF0h
        mov [ebx], eax                   ; guest->host entries made by fn go below this frame
        mov edi, [ebx+4]                 ; guest_sp
        mov ecx, [ebp+20]                ; count
        mov esi, [ebp+16]                ; args
        mov esp, edi                     ; on the guest stack
    push_args:
        test ecx, ecx
        jz call_fn
        dec ecx
        push dword ptr [esi+ecx*4]
        jmp push_args
    call_fn:
        mov [eax], ebp                   ; EAX is host_sp: the host frame waits there
        mov eax, [ebp+24]                ; regs
        mov ecx, [eax+4]
        mov edx, [eax+8]
        mov eax, [ebp+12]                ; fn
        xor ebx, ebx
        xor esi, esi
        xor edi, edi
        xor ebp, ebp
        call eax
        mov ecx, g_xkrnl_switch_tls_offset   ; EAX, EDX and ST0 hold the result; ECX is free
        mov ebx, fs:[ecx]                ; the state, from the thread's TLS slot
        mov ecx, [ebx]                   ; host_sp, as nested entries put it back
        mov ebp, [ecx]                   ; the host frame
        mov esi, [ebp+24]
        mov [esi], eax
        mov [esi+8], edx
        cmp dword ptr [esi+12], 0
        je no_float
        fstp qword ptr [esi+16]
    no_float:
        mov ecx, [ebp+20]                ; count
        shl ecx, 2
        mov esi, [ebx+4]                 ; guest_sp, as nested entries put it back
        sub esi, ecx
        mov dword ptr [esi-4], 0FFFEFFF0h   ; the return address's slot, as in xkrnl_call_on_guest_stack
        lea esp, [ebp-20]                ; back on the host stack, whatever the callee popped
        pop dword ptr [ebx+4]            ; guest_sp back
        pop dword ptr [ebx]              ; host_sp back
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret
    }
}

extern "C" __declspec(naked) void __cdecl xkrnl_call_regs_on_current_stack(const void* /*fn*/,
                                                                           const uint32_t* /*args*/,
                                                                           uint32_t /*count*/,
                                                                           xkrnl::GuestRegs* /*regs*/) {
    __asm {
        push ebp
        mov ebp, esp
        push esi
        mov ecx, [ebp+16]
        mov esi, [ebp+12]
    push_args:
        test ecx, ecx
        jz call_fn
        dec ecx
        push dword ptr [esi+ecx*4]
        jmp push_args
    call_fn:
        mov eax, [ebp+20]                ; regs
        mov ecx, [eax+4]
        mov edx, [eax+8]
        call dword ptr [ebp+8]
        mov esi, [ebp+20]
        mov [esi], eax
        mov [esi+8], edx
        cmp dword ptr [esi+12], 0
        je no_float
        fstp qword ptr [esi+16]
    no_float:
        lea esp, [ebp-4]
        pop esi
        pop ebp
        ret
    }
}

// The caller's ESP (just above this function's return address).
extern "C" __declspec(naked) uint32_t __cdecl xkrnl_caller_esp() {
    __asm {
        lea eax, [esp+4]
        ret
    }
}

// Calls fn(arg) with ESP = new_sp, then comes back to the caller's stack. The old EBP (which locates the caller's
// frame) is kept on the new stack.
extern "C" __declspec(naked) void __cdecl xkrnl_call_on_stack(uint32_t /*new_sp*/, void(__cdecl* /*fn*/)(void*),
                                                               void* /*arg*/) {
    __asm {
        push ebp
        mov ebp, esp
        mov eax, [ebp+8]
        mov ecx, [ebp+12]
        mov edx, [ebp+16]
        mov esp, eax
        push ebp
        push edx
        call ecx
        add esp, 4
        pop ebp
        mov esp, ebp
        pop ebp
        ret
    }
}

namespace xkrnl::detail {
namespace {

NT_TIB* tib() {
    return reinterpret_cast<NT_TIB*>(NtCurrentTeb());
}

// The OS's last SEH record (Next = -1): its handler is the one SEHOP expects every chain to end in.
EXCEPTION_REGISTRATION_RECORD* final_seh_record() {
    auto* r = tib()->ExceptionList;
    while (r && r != reinterpret_cast<EXCEPTION_REGISTRATION_RECORD*>(uintptr_t(-1)) &&
           r->Next != reinterpret_cast<EXCEPTION_REGISTRATION_RECORD*>(uintptr_t(-1))) {
        r = r->Next;
    }
    return r;
}

struct BodyCall {
    ThreadContext* t;
    void (*body)(ThreadContext&);
};

// What the OS's own thread start does with an exception nobody handled: give the process's unhandled-exception
// filter (the host's crash filter, spec §6.5) its turn, then end the process with the exception code.
// Under a debugger UnhandledExceptionFilter answers EXCEPTION_CONTINUE_SEARCH, and the search goes on to the OS's
// final handler, which gives the debugger its second chance.
int top_level_filter(EXCEPTION_POINTERS* info) {
    const LONG verdict = UnhandledExceptionFilter(info);
    if (verdict == EXCEPTION_EXECUTE_HANDLER)
        TerminateProcess(GetCurrentProcess(), info->ExceptionRecord->ExceptionCode);
    return verdict;
}

void __cdecl guarded_body(void* arg) {
    auto* call = static_cast<BodyCall*>(arg);
    __try {
        call->body(*call->t);
    } __except (top_level_filter(GetExceptionInformation())) {
    }
}

void enter_block_teb(ThreadStacks& s, EXCEPTION_REGISTRATION_RECORD* terminal) {
    NT_TIB* t = tib();
    s.saved_exception_list = uint32_t(uintptr_t(t->ExceptionList));
    s.saved_stack_base = uint32_t(uintptr_t(t->StackBase));
    s.saved_stack_limit = uint32_t(uintptr_t(t->StackLimit));
    t->StackLimit = reinterpret_cast<void*>(s.sw.host_low);
    t->StackBase = reinterpret_cast<void*>(s.block + s.block_size);
    t->ExceptionList = terminal;
}

void leave_block_teb(const ThreadStacks& s) {
    NT_TIB* t = tib();
    t->ExceptionList = reinterpret_cast<EXCEPTION_REGISTRATION_RECORD*>(uintptr_t(s.saved_exception_list));
    t->StackBase = reinterpret_cast<void*>(uintptr_t(s.saved_stack_base));
    t->StackLimit = reinterpret_cast<void*>(uintptr_t(s.saved_stack_limit));
}

}  // namespace

bool stack_switch_supported() {
    return make_tls_slot();
}

uint32_t stack_switch_tls_offset() {
    return stack_switch_supported() ? g_xkrnl_switch_tls_offset : 0;
}

const void* guest_entry_common_address() {
    return stack_switch_supported() ? reinterpret_cast<const void*>(&xkrnl_guest_entry_common) : nullptr;
}

bool write_guest_entry_stub(uint8_t* code, const void* target) {
    if (!stack_switch_supported()) return false;
    // 68 imm32: PUSH target. E9 rel32: JMP xkrnl_guest_entry_common (relative to the end of the 10 bytes).
    const uint32_t imm = uint32_t(uintptr_t(target));
    const int32_t rel = int32_t(uintptr_t(&xkrnl_guest_entry_common) - (uintptr_t(code) + kGuestEntryStubBytes));
    code[0] = 0x68;
    std::memcpy(code + 1, &imm, 4);
    code[5] = 0xE9;
    std::memcpy(code + 6, &rel, 4);
    return true;
}

void run_on_thread_stacks(ThreadContext& t, uint32_t guest_stack_bytes, void (*body)(ThreadContext&)) {
    ThreadStacks& s = t.stacks;
    allocate_thread_stack_block(t, guest_stack_bytes);   // the same block on every host (stack_blocks.h)
    // The block's first SEH record sits at the top of the host stack: Next = -1 and the OS's final handler, so the
    // chain inside the block ends the way SEHOP requires.
    auto* terminal = reinterpret_cast<EXCEPTION_REGISTRATION_RECORD*>(uintptr_t(s.sw.host_high - 16));
    const EXCEPTION_REGISTRATION_RECORD* os_final = final_seh_record();
    terminal->Next = reinterpret_cast<EXCEPTION_REGISTRATION_RECORD*>(uintptr_t(-1));
    terminal->Handler = os_final ? os_final->Handler : nullptr;
    s.sw.host_sp = s.sw.host_high - 64;   // below the terminal record, 16-byte aligned
    // Below this function's frame on the OS stack. leave_thread_stacks() never returns, so what it overwrites below
    // here (this frame's callees) is dead by then; the frames above, and their SEH records, stay intact.
    s.os_sp = (xkrnl_caller_esp() - 128) & ~0xFu;
    BodyCall call{&t, body};
    enter_block_teb(s, terminal);
    TlsSetValue(g_tls_index, &s.sw);
    xkrnl_call_on_stack(s.sw.host_sp, &guarded_body, &call);
    TlsSetValue(g_tls_index, nullptr);
    leave_block_teb(s);
}

[[noreturn]] void leave_thread_stacks(ThreadContext& t, void (*exit)(ThreadContext&)) {
    TlsSetValue(g_tls_index, nullptr);
    leave_block_teb(t.stacks);
    xkrnl_call_on_stack(t.stacks.os_sp, reinterpret_cast<void(__cdecl*)(void*)>(exit), &t);
    std::fprintf(stderr, "xkrnl: a thread's exit routine returned\n");
    std::abort();
}

bool on_thread_stacks() {
    return g_tls_index != TLS_OUT_OF_INDEXES && TlsGetValue(g_tls_index) != nullptr;
}

// The block is [guard][host stack][guard][guest stack] (run_on_thread_stacks), so the guest stack starts one guard
// above the host stack's top. guest_sp is the innermost guest->host entry's save area while host code it reached runs
// (xkrnl_guest_entry_common sets it, step 3).
bool guest_stack_below_entry(uint32_t* low, uint32_t* top) {
    auto* sw = g_tls_index != TLS_OUT_OF_INDEXES ? static_cast<StackSwitchState*>(TlsGetValue(g_tls_index)) : nullptr;
    if (!sw) return false;
    *low = sw->host_high + uint32_t(kStackGuardBytes);
    *top = sw->guest_sp;
    return *top > *low;
}

uint32_t call_guest(const void* fn, const uint32_t* args, uint32_t count) {
    auto* sw = g_tls_index != TLS_OUT_OF_INDEXES ? static_cast<StackSwitchState*>(TlsGetValue(g_tls_index)) : nullptr;
    const Config& c = state().config;
    const uintptr_t a = uintptr_t(fn);
    const bool guest_code = a >= c.guest_code_begin && a < c.guest_code_end;
    // Only host code on the host stack switches: host code that the guest reached without a stub runs on the guest
    // stack, below the frames guest_sp points under, and switching there would overwrite them.
    const uintptr_t sp = uintptr_t(_AddressOfReturnAddress());
    const bool on_host_stack = sw && sp >= sw->host_low && sp < sw->host_high;
    if (on_host_stack && guest_code) return xkrnl_call_on_guest_stack(sw, fn, args, count);
    return xkrnl_call_on_current_stack(fn, args, count);
}

uint32_t default_guest_caller(xmem::GuestAddr fn, const uint32_t* args, uint32_t count) {
    return call_guest(reinterpret_cast<const void*>(uintptr_t(fn)), args, count);
}

GuestRegs call_guest_regs(const void* fn, const uint32_t* args, uint32_t count, GuestRegs in) {
    // The same choice as call_guest above.
    auto* sw = g_tls_index != TLS_OUT_OF_INDEXES ? static_cast<StackSwitchState*>(TlsGetValue(g_tls_index)) : nullptr;
    const Config& c = state().config;
    const uintptr_t a = uintptr_t(fn);
    const bool guest_code = a >= c.guest_code_begin && a < c.guest_code_end;
    const uintptr_t sp = uintptr_t(_AddressOfReturnAddress());
    const bool on_host_stack = sw && sp >= sw->host_low && sp < sw->host_high;
    GuestRegs regs = in;
    if (on_host_stack && guest_code) xkrnl_call_regs_on_guest_stack(sw, fn, args, count, &regs);
    else xkrnl_call_regs_on_current_stack(fn, args, count, &regs);
    return regs;
}

}  // namespace xkrnl::detail
