// Guest and host stacks (spec M4b-D13). A deterministic kernel runs a root thread whose routine counts as guest
// code (the fixture's guest_code_end covers the test binary), so it runs on the guest stack of the thread's arena
// block. The root then calls host functions through guest-entry stubs, exactly as the game calls a patched kernel or
// XDK function, and checks where each side's ESP is, that arguments and results cross intact for every calling
// convention, that host residue stays off the guest stack, and that exceptions and thread exit still work.
// 32-bit Windows only: elsewhere stacks never switch.
#if defined(_M_IX86)
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <intrin.h>

#include <cstdint>
#include <cstring>
#include <stdexcept>

#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;

namespace {

// A test function's own address as a guest routine: this file runs its functions as guest code on the guest stack
// (the fixture's guest_code_end covers them), which only a real code address does (x86 only).
template <typename F>
xmem::GuestAddr code_address(F* function) {
    return xmem::GuestAddr(reinterpret_cast<uintptr_t>(function));
}

constexpr uint32_t kEverythingIsGuestCode = 0xFFFFF000;

// Executable memory for the stubs (the host allocates them from its ExecArena; a test has none).
uint8_t* g_code = nullptr;
size_t g_code_used = 0;

// Called from the test's main thread only (REQUIRE throws, which must not happen on a guest thread).
template <typename Fn>
Fn stub_for(Fn target) {
    if (!g_code) {
        g_code = static_cast<uint8_t*>(xplat_vm_reserve(nullptr, 0x10000, 1));
        xplat_vm_commit(g_code, 0x10000, XPLAT_VM_READ | XPLAT_VM_WRITE | XPLAT_VM_EXEC);
    }
    uint8_t* code = g_code + g_code_used;
    g_code_used += 16;
    REQUIRE(write_guest_entry_stub(code, reinterpret_cast<const void*>(target)));
    return reinterpret_cast<Fn>(code);
}

// An address inside the calling function's stack frame (where its return address is stored).
__declspec(noinline) uintptr_t here() {
    return uintptr_t(_AddressOfReturnAddress());
}

const detail::ThreadStacks& stacks() {
    return detail::current_thread().stacks;
}

bool on_guest_stack(uintptr_t sp) {
    const detail::ThreadStacks& s = stacks();
    return sp >= s.sw.host_high && sp < s.block + s.block_size;
}

bool on_host_stack(uintptr_t sp) {
    const detail::ThreadStacks& s = stacks();
    return sp >= s.sw.host_low && sp < s.sw.host_high;
}

// ---- Host functions, reached through stubs.
uintptr_t g_host_sp = 0;

int XBOXAPI host_sum3(int a, int b, int c) {
    volatile uint8_t residue[4096];
    for (size_t i = 0; i < sizeof residue; ++i) residue[i] = 0xAB;   // what host code leaves behind
    g_host_sp = here();
    return a + b + c + residue[100] - 0xAB;
}

int __cdecl host_cdecl5(int a, int b, int c, int d, int e) {
    g_host_sp = here();
    return a + 10 * b + 100 * c + 1000 * d + 10000 * e;
}

int __fastcall host_fast3(int a, int b, int c) {
    g_host_sp = here();
    return a * 100 + b * 10 + c;
}

uint64_t XBOXAPI host_u64() {
    return 0x1122334455667788ull;
}

int XBOXAPI host_throws_and_catches(int x) {
    try {
        throw std::runtime_error("inside the host stack");
    } catch (const std::runtime_error&) {
        return x + 1;
    }
}

// Nested: a host function that calls guest code, which calls a host function again.
uintptr_t g_outer_host_sp = 0;
uintptr_t g_inner_guest_sp = 0;
uintptr_t g_inner_host_sp = 0;
uintptr_t g_inner_return_slot = 0;   // where call_guest's CALL put its return address on the guest stack
int (XBOXAPI* g_sum_stub)(int, int, int) = nullptr;

int XBOXAPI guest_inner(int x) {
    g_inner_guest_sp = here();
    g_inner_return_slot = uintptr_t(_AddressOfReturnAddress());
    const int r = g_sum_stub(x, 1, 1);
    g_inner_host_sp = g_host_sp;
    return r;
}

int XBOXAPI host_outer(int x) {
    g_outer_host_sp = here();
    const uint32_t args[1] = {uint32_t(x)};
    return int(call_guest(reinterpret_cast<const void*>(&guest_inner), args, 1));
}

// A host function whose own SSE math raises MXCSR's sticky flags; the guest must not see them (spec M14-D10).
int XBOXAPI host_raises_sse_flags(int x) {
    _mm_setcsr(_mm_getcsr() | 0x3F);   // IE DE ZE OE UE PE
    return x;
}

// A host function that calls another stub while it is on the host stack: the stub's direct path.
int XBOXAPI host_calls_stub(int x) {
    return g_sum_stub(x, 10, 100);
}

// call_guest_regs (spec M7-D4), as the A/B harness calls an original: ECX and EDX go in, EAX, EDX and ST0 come back,
// and the guest function runs on the guest stack.
uintptr_t g_regs_guest_sp = 0;
uintptr_t g_regs_return_slot = 0;   // where call_guest_regs's CALL put its return address on the guest stack

int __fastcall guest_fast(int a, int b, int c) {
    g_regs_guest_sp = here();
    g_regs_return_slot = uintptr_t(_AddressOfReturnAddress());
    return a * 100 + b * 10 + c;
}

float __cdecl guest_half(int x) {
    return float(x) * 0.5f;
}

uint64_t __cdecl guest_u64() {
    return 0x8877665544332211ull;
}

struct RegsResults {
    uint32_t fast = 0;
    uint32_t return_slot = 0;   // what call_guest_regs left there
    double half = 0;
    uint32_t u64_eax = 0, u64_edx = 0;
};
RegsResults g_regs;

int XBOXAPI host_calls_guest_regs(int) {
    const uint32_t three[1] = {3};
    GuestRegs in;
    in.ecx = 1;
    in.edx = 2;
    g_regs.fast = call_guest_regs(reinterpret_cast<const void*>(&guest_fast), three, 1, in).eax;
    g_regs.return_slot = *reinterpret_cast<const uint32_t*>(g_regs_return_slot);   // host code: the slot is intact
    const uint32_t seven[1] = {7};
    GuestRegs f;
    f.float_return = 1;
    g_regs.half = call_guest_regs(reinterpret_cast<const void*>(&guest_half), seven, 1, f).st0;
    const GuestRegs wide = call_guest_regs(reinterpret_cast<const void*>(&guest_u64), nullptr, 0, GuestRegs{});
    g_regs.u64_eax = wide.eax;
    g_regs.u64_edx = wide.edx;
    return 0;
}

// The registers guest code starts with when host code calls it (spec M14-D10): EAX the routine's own address, ECX and
// EDX as call_guest_regs passes them (0 for call_guest), and EBX, ESI, EDI and EBP 0. A routine that pushes a
// callee-saved register, or calls a host function whose guest-entry save area keeps EBP, ESI, EDI, EAX, ECX and EDX,
// leaves them on the guest stack, where the game may read them back as stale stack (save_game.txt's frame 5033 copied
// such a word into the heap); the native host starts the routine with the same values.
struct EntryRegisters {
    uint32_t eax = 0xFFFFFFFF, ecx = 0xFFFFFFFF, edx = 0xFFFFFFFF, ebx = 0xFFFFFFFF, esi = 0xFFFFFFFF,
             edi = 0xFFFFFFFF, ebp = 0xFFFFFFFF;
};
EntryRegisters g_entry;   // written by guest_records_entry_registers
EntryRegisters g_by_call_guest, g_by_call_guest_regs;
uint32_t g_recorder_result = 0, g_recorder_regs_result = 0;

// stdcall uint32_t(uint32_t x): records the registers it starts with and returns x (RET 4). Naked, so no prologue runs
// first; the parameter has no name because a naked function reads it through ESP.
__declspec(naked) uint32_t XBOXAPI guest_records_entry_registers(uint32_t) {
    __asm {
        mov g_entry.eax, eax
        mov g_entry.ecx, ecx
        mov g_entry.edx, edx
        mov g_entry.ebx, ebx
        mov g_entry.esi, esi
        mov g_entry.edi, edi
        mov g_entry.ebp, ebp
        mov eax, [esp+4]
        ret 4
    }
}

int XBOXAPI host_calls_recorder(int x) {
    const uint32_t args[1] = {uint32_t(x)};
    g_recorder_result = call_guest(reinterpret_cast<const void*>(&guest_records_entry_registers), args, 1);
    g_by_call_guest = g_entry;
    GuestRegs in;
    in.ecx = 0x0C0C0C0C;
    in.edx = 0x0E0E0E0E;
    g_recorder_regs_result =
        call_guest_regs(reinterpret_cast<const void*>(&guest_records_entry_registers), args, 1, in).eax;
    g_by_call_guest_regs = g_entry;
    return x;
}

// The stubs, made on the main thread before the guest threads start.
struct Stubs {
    int(XBOXAPI* sum3)(int, int, int);
    int(__cdecl* cdecl5)(int, int, int, int, int);
    int(__fastcall* fast3)(int, int, int);
    uint64_t(XBOXAPI* u64)();
    int(XBOXAPI* cpp)(int);
    int(XBOXAPI* outer)(int);
    void(XBOXAPI* terminate)(NTSTATUS);
    int(XBOXAPI* calls_stub)(int);
    int(XBOXAPI* regs)(int);
    int(XBOXAPI* sse_flags)(int);
    int(XBOXAPI* recorder)(int);
};
Stubs g_stubs{};

void make_stubs() {
    if (g_stubs.sum3) return;
    g_stubs = {stub_for(&host_sum3),  stub_for(&host_cdecl5),           stub_for(&host_fast3),
               stub_for(&host_u64),   stub_for(&host_throws_and_catches), stub_for(&host_outer),
               stub_for(&PsTerminateSystemThread), stub_for(&host_calls_stub), stub_for(&host_calls_guest_regs),
               stub_for(&host_raises_sse_flags), stub_for(&host_calls_recorder)};
    g_sum_stub = g_stubs.sum3;
}

// Guest code that keeps values in the callee-saved registers across a stub call, the way compiled guest code does:
// EBX, ESI, EDI and EBP must come back unchanged.
bool callee_saved_registers_survive() {
    int(XBOXAPI * fn)(int, int, int) = g_sum_stub;
    uint32_t ebx_after = 0, esi_after = 0, edi_after = 0, ebp_before = 0, ebp_after = 0;
    __asm {
        push ebx
        push esi
        push edi
        mov ebp_before, ebp
        mov ebx, 0x11111111
        mov esi, 0x22222222
        mov edi, 0x33333333
        push 3
        push 2
        push 1
        call fn
        mov ebx_after, ebx
        mov esi_after, esi
        mov edi_after, edi
        mov ebp_after, ebp
        pop edi
        pop esi
        pop ebx
    }
    return ebx_after == 0x11111111u && esi_after == 0x22222222u && edi_after == 0x33333333u && ebp_after == ebp_before;
}

// What a stub call leaves in its save area's EAX, ECX and EDX slots on the guest stack (xkrnl_guest_entry_common: below
// the return address the target, then EBP, ESI, EDI, EAX, ECX, EDX), read back after the call as guest code reading
// stack it never wrote would. EAX and EDX hold whatever the last host function left there (the hybrid host's are its
// compiler's, spec M4b-R6), so the switch writes 0 over both slots; ECX is the guest's own (spec M14-D10).
struct SaveAreaSlots {
    uint32_t eax = 0xFFFFFFFF, ecx = 0xFFFFFFFF, edx = 0xFFFFFFFF;
};
SaveAreaSlots save_area_after_a_call() {
    int(XBOXAPI * fn)(int, int, int) = g_sum_stub;
    uint32_t eax_slot = 0, ecx_slot = 0, edx_slot = 0;
    __asm {
        push ebx
        push 3
        push 2
        push 1
        mov ebx, esp                     ; the CALL puts the return address at ebx-4, the save area below it
        mov eax, 0x0A0A0A0A
        mov ecx, 0x0C0C0C0C
        mov edx, 0x0E0E0E0E
        call fn
        mov eax, [ebx-24]                ; return address - 20: EAX
        mov eax_slot, eax
        mov eax, [ebx-28]                ; return address - 24: ECX
        mov ecx_slot, eax
        mov eax, [ebx-32]                ; return address - 28: EDX
        mov edx_slot, eax
        pop ebx
    }
    SaveAreaSlots s;
    s.eax = eax_slot;
    s.ecx = ecx_slot;
    s.edx = edx_slot;
    return s;
}

// ---- The root (guest code).
struct Results {
    bool root_on_guest = false;
    int sum = 0;
    bool sum_host_side = false;
    bool residue_on_guest_stack = false;
    int cdecl5 = 0;
    int fast3 = 0;
    uint64_t u64 = 0;
    int cpp = 0;
    int nested = 0;
    bool nested_guest_side = false;
    bool nested_host_below = false;
    uint32_t nested_return_slot = 0;   // what call_guest left in its return address's slot
    bool seh_caught = false;
    int direct = 0;
    bool registers_survive = false;
    bool regs_guest_side = false;
    bool mxcsr_kept = false;
    int recorder = 0;
    SaveAreaSlots save_area;
    uintptr_t block = 0;   // the stack block's offset in the arena
};
Results g_results;

bool scan_for_residue(uintptr_t sp) {
    // Below the root's ESP: everything the host call could have touched if it ran on this stack.
    const auto* p = reinterpret_cast<const uint32_t*>((sp - 16 * 1024) & ~uintptr_t(3));
    const auto* end = reinterpret_cast<const uint32_t*>(sp & ~uintptr_t(3));
    for (; p < end; ++p) {
        if (*p == 0xABABABABu) return true;
    }
    return false;
}

bool seh_catches_a_fault() {
    __try {
        *static_cast<volatile int*>(nullptr) = 1;
    } __except (1 /* EXCEPTION_EXECUTE_HANDLER */) {
        return true;
    }
    return false;
}

void XBOXAPI root(PVOID) {
    Results& r = g_results;
    r.block = stacks().block - detail::state().arena.base();   // test kernels place their arena anywhere
    const uintptr_t sp = here();
    r.root_on_guest = on_guest_stack(sp);
    r.sum = g_stubs.sum3(1, 2, 3);
    r.sum_host_side = on_host_stack(g_host_sp);
    r.residue_on_guest_stack = scan_for_residue(here());
    r.cdecl5 = g_stubs.cdecl5(1, 2, 3, 4, 5);
    r.fast3 = g_stubs.fast3(1, 2, 3);
    r.u64 = g_stubs.u64();
    r.cpp = g_stubs.cpp(41);
    r.nested = g_stubs.outer(5);
    // Read before any call: a call would write its own frame there.
    r.nested_return_slot = *reinterpret_cast<const uint32_t*>(g_inner_return_slot);
    r.nested_guest_side = on_guest_stack(g_inner_guest_sp) && g_inner_guest_sp < sp;
    r.nested_host_below = on_host_stack(g_outer_host_sp) && on_host_stack(g_inner_host_sp) &&
                          g_inner_host_sp < g_outer_host_sp;
    r.seh_caught = seh_catches_a_fault();
    r.direct = g_stubs.calls_stub(1);
    r.registers_survive = callee_saved_registers_survive();
    g_stubs.regs(0);
    r.regs_guest_side = on_guest_stack(g_regs_guest_sp);
    const uint32_t mxcsr = _mm_getcsr() & ~0x3Fu;
    _mm_setcsr(mxcsr);
    g_stubs.sse_flags(0);
    r.mxcsr_kept = _mm_getcsr() == mxcsr;
    r.recorder = g_stubs.recorder(9);
    r.save_area = save_area_after_a_call();
}

// ---- With no guest code range, call_guest runs a function where it is called: the thread routine stays on the host
// stack it was called from.
bool g_root_on_host_stack = false;

void XBOXAPI records_where_it_runs(PVOID) {
    g_root_on_host_stack = on_host_stack(here());
}

// ---- A thread that ends from the host stack, through PsTerminateSystemThread reached by a stub. The root waits for
// it (under the token, so the exiting thread has released its block by then) and starts a second thread, whose block
// must land where the first one's was.
uintptr_t g_ended_block = 0;
uintptr_t g_next_block = 0;

void XBOXAPI terminates_from_host(PVOID) {
    g_ended_block = stacks().block;
    g_stubs.terminate(STATUS_SUCCESS);
    g_ended_block = 0;   // never reached
}

void XBOXAPI records_block(PVOID) {
    g_next_block = stacks().block;
}

void XBOXAPI exit_root(PVOID) {
    HANDLE a = 0;
    PsCreateSystemThreadEx(g(&a), 0, 0, 0, nullptr, code_address(&terminates_from_host), 0, FALSE, FALSE, 0);
    NtWaitForSingleObject(a, FALSE, nullptr);
    NtClose(a);
    HANDLE b = 0;
    PsCreateSystemThreadEx(g(&b), 0, 0, 0, nullptr, code_address(&records_block), 0, FALSE, FALSE, 0);
    NtWaitForSingleObject(b, FALSE, nullptr);
    NtClose(b);
}

void run_thread(PKSTART_ROUTINE routine) {
    make_stubs();
    KernelFixture f({}, /*deterministic=*/true, kEverythingIsGuestCode);
    HANDLE h = 0;
    REQUIRE(PsCreateSystemThreadEx(g(&h), 0, 0, 0, nullptr, routine, 0, FALSE, FALSE, 0) == STATUS_SUCCESS);
    LARGE_INTEGER ten_seconds;
    ten_seconds.QuadPart = -100'000'000;
    REQUIRE(NtWaitForSingleObject(h, FALSE, g(&ten_seconds)) == STATUS_WAIT_0);
    NtClose(h);
}

Results run_root() {
    g_results = Results{};
    run_thread(code_address(&root));
    return g_results;
}

// ---- The stack scrub's range (spec M11-D8): host code reached through a stub learns the guest stack below the
// entry, [low, top). The scrub zeroes below `top`, so everything the guest still needs (the return address and the
// arguments, 28 bytes and more above it) must lie at or above it.
struct ScrubRange {
    bool found = false;
    uint32_t low = 0, top = 0;
    uint32_t above[4] = {};   // the dwords from top + 28: the guest's return address, then the stdcall arguments
    uintptr_t root_sp = 0;
    uint32_t expected_low = 0;
};
ScrubRange g_scrub;
int(XBOXAPI* g_scrub_stub)(int, int, int) = nullptr;

int XBOXAPI host_records_scrub_range(int, int, int) {
    g_scrub.found = guest_stack_below_entry(&g_scrub.low, &g_scrub.top);
    if (g_scrub.found)
        std::memcpy(g_scrub.above, reinterpret_cast<const void*>(uintptr_t(g_scrub.top) + 28), sizeof g_scrub.above);
    return 0;
}

void XBOXAPI scrub_root(PVOID) {
    g_scrub.root_sp = here();
    g_scrub.expected_low = stacks().sw.host_high + uint32_t(detail::kStackGuardBytes);
    g_scrub_stub(0x11111111, 0x22222222, 0x33333333);
}

}  // namespace

TEST_CASE("stack switch: a guest thread runs guest code on the guest stack and host code on the host stack") {
    REQUIRE(stack_switch_supported());
    const Results r = run_root();
    CHECK(r.block != 0);
    CHECK(r.root_on_guest);
    CHECK(r.sum == 6);
    CHECK(r.sum_host_side);
    CHECK_FALSE(r.residue_on_guest_stack);
    CHECK(r.cdecl5 == 54321);
    CHECK(r.fast3 == 123);
    CHECK(r.u64 == 0x1122334455667788ull);
    CHECK(r.cpp == 42);
    CHECK(r.nested == 7);
    CHECK(r.nested_guest_side);
    CHECK(r.nested_host_below);
    // Not this build's host address, which differs between builds, but the value the native host pushes there
    // (spec M14-D10).
    CHECK(r.nested_return_slot == kGuestCallReturnAddress);
    CHECK(r.seh_caught);
    CHECK(r.direct == 111);
    CHECK(r.registers_survive);
    CHECK(r.mxcsr_kept);
}

TEST_CASE("stack switch: call_guest_regs passes ECX/EDX and returns EAX, EDX and ST0 from the guest stack") {
    g_regs = RegsResults{};
    const Results r = run_root();
    CHECK(r.regs_guest_side);
    CHECK(g_regs.fast == 123u);
    CHECK(g_regs.return_slot == kGuestCallReturnAddress);   // as call_guest and the native host leave it (M14-D10)
    CHECK(g_regs.half == 3.5);
    CHECK(g_regs.u64_eax == 0x44332211u);
    CHECK(g_regs.u64_edx == 0x88776655u);
}

TEST_CASE("stack switch: guest code host code calls starts with fixed registers, no host address (spec M14-D10)") {
    g_by_call_guest = EntryRegisters{};
    g_by_call_guest_regs = EntryRegisters{};
    const Results r = run_root();
    CHECK(r.recorder == 9);
    CHECK(g_recorder_result == 9u);
    CHECK(g_recorder_regs_result == 9u);
    const uint32_t routine = uint32_t(reinterpret_cast<uintptr_t>(&guest_records_entry_registers));
    for (const EntryRegisters* seen : {&g_by_call_guest, &g_by_call_guest_regs}) {
        const bool regs = seen == &g_by_call_guest_regs;
        CAPTURE(regs);
        CHECK(seen->eax == routine);
        CHECK(seen->ecx == (regs ? 0x0C0C0C0Cu : 0u));
        CHECK(seen->edx == (regs ? 0x0E0E0E0Eu : 0u));
        CHECK(seen->ebx == 0u);
        CHECK(seen->esi == 0u);
        CHECK(seen->edi == 0u);
        CHECK(seen->ebp == 0u);
    }
    CHECK(r.registers_survive);   // and the guest code that made the host call gets its own back
}

TEST_CASE("stack switch: a host call's save area keeps the guest's ECX, and 0 where EAX and EDX were (spec M14-D10)") {
    const Results r = run_root();
    CHECK(r.save_area.eax == 0u);
    CHECK(r.save_area.ecx == 0x0C0C0C0Cu);
    CHECK(r.save_area.edx == 0u);
}

TEST_CASE("stack switch: call_guest runs a function outside the guest code range where it is called") {
    make_stubs();
    g_root_on_host_stack = false;
    KernelFixture f({}, /*deterministic=*/true, /*guest_code_end=*/0);
    HANDLE h = 0;
    REQUIRE(PsCreateSystemThreadEx(g(&h), 0, 0, 0, nullptr, code_address(&records_where_it_runs), 0, FALSE, FALSE, 0) ==
            STATUS_SUCCESS);
    LARGE_INTEGER ten_seconds;
    ten_seconds.QuadPart = -100'000'000;
    REQUIRE(NtWaitForSingleObject(h, FALSE, g(&ten_seconds)) == STATUS_WAIT_0);
    NtClose(h);
    CHECK(g_root_on_host_stack);
}

TEST_CASE("stack switch: the stack block is at the same arena address on every run") {
    const uintptr_t first = run_root().block;
    const uintptr_t second = run_root().block;
    CHECK(first != 0);
    CHECK(first == second);
}

TEST_CASE("stack switch: PsTerminateSystemThread from the host stack ends the thread and frees its block") {
    g_ended_block = 0;
    g_next_block = 0;
    run_thread(code_address(&exit_root));
    CHECK(g_ended_block != 0);
    CHECK(g_next_block == g_ended_block);
}

TEST_CASE("stack switch: guest_stack_below_entry names the guest stack below the entry's save area (spec M11-D8)") {
    uint32_t low = 0, top = 0;
    CHECK_FALSE(guest_stack_below_entry(&low, &top));   // the test's own thread has no stack block
    if (!g_scrub_stub) g_scrub_stub = stub_for(&host_records_scrub_range);
    g_scrub = ScrubRange{};
    run_thread(code_address(&scrub_root));
    REQUIRE(g_scrub.found);
    CHECK(g_scrub.low == g_scrub.expected_low);   // the guest stack's bottom, above the host stack and its guard
    CHECK(g_scrub.top > g_scrub.low);
    CHECK(g_scrub.top < g_scrub.root_sp);         // below the guest frame that made the call
    CHECK(g_scrub.root_sp - g_scrub.top < 0x100);
    CHECK(g_scrub.above[1] == 0x11111111u);       // the arguments, above the return address
    CHECK(g_scrub.above[2] == 0x22222222u);
    CHECK(g_scrub.above[3] == 0x33333333u);
}

namespace {

// ---- Host stack ranges on the block (spec M18-D4.1's entry check): host code on a thread's stack block reports its
// host stack exactly, [host_low, host_high), not the arena below it. The arena is one allocation with the XBE image, so
// the allocation's base would make the "front" range cover every thread whose block lies lower.
struct HostRange {
    bool ok = false;
    uintptr_t low = 0, high = 0;            // what xplat_thread_host_stack_range said
    uintptr_t host_low = 0, host_high = 0;  // the thread's host stack (ThreadStacks)
    uintptr_t local = 0;                    // a local of the host function
};
HostRange g_first_range, g_second_range;
HostRange* g_range_out = nullptr;
int(XBOXAPI* g_range_stub)(int) = nullptr;

int XBOXAPI host_records_range(int) {
    HostRange& r = *g_range_out;
    r.ok = xplat_thread_host_stack_range(&r.low, &r.high) == 1;
    r.host_low = stacks().sw.host_low;
    r.host_high = stacks().sw.host_high;
    r.local = here();
    return 0;
}

void XBOXAPI second_range_thread(PVOID) {
    g_range_out = &g_second_range;
    g_range_stub(0);
}

void XBOXAPI range_root(PVOID) {
    g_range_out = &g_first_range;
    g_range_stub(0);
    HANDLE h = 0;
    PsCreateSystemThreadEx(g(&h), 0, 0, 0, nullptr, code_address(&second_range_thread), 0, FALSE, FALSE, 0);
    NtWaitForSingleObject(h, FALSE, nullptr);
    NtClose(h);
}

}  // namespace

TEST_CASE("stack switch: host code on the block reports its host stack alone, so another thread's entry is foreign") {
    if (!g_range_stub) g_range_stub = stub_for(&host_records_range);
    g_first_range = HostRange{};
    g_second_range = HostRange{};
    run_thread(code_address(&range_root));
    for (const HostRange* r : {&g_first_range, &g_second_range}) {
        REQUIRE(r->ok);
        CHECK(r->low == r->host_low);
        CHECK(r->high == r->host_high);
        CHECK(r->low <= r->local);
        CHECK(r->local < r->high);
    }
    // xd3d8's check_front_entry with the first thread as the front: the second thread's local lies outside its range.
    const uintptr_t other = g_second_range.local;
    CHECK((other < g_first_range.low || other >= g_first_range.high));
}

#endif  // _M_IX86
