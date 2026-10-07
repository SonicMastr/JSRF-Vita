// The recompiled rows' hooks on the hybrid host (spec M13-D11, game/hybrid/src/recomp_rows.cpp), run on a
// deterministic kernel's guest thread with its stack block, as jsrf.exe runs them:
// - call_x86 (a translation's call out), from host code on the host stack, to hand-assembled x86 code and to a stdcall
//   host function behind a guest-entry stub;
// - a row's entry (recomp_enter, through write_recompiled_stub), called from guest code on the guest stack.
// Each checks the registers, XMM, the x87 stack both ways, the stack-switch state and the guest stack's bytes.
// Results are recorded on the guest thread and checked on the test's thread (a failing CHECK throws). 32-bit Windows.
#if defined(_M_IX86)
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>
#include <xplat/xplat.h>

#include <intrin.h>

#include <cstdint>
#include <cstring>

#include "../xkrnl/kernel_fixture.h"
#include "game/hybrid/recomp_rows.h"
#include "game/recomp/ops.h"
#include "game/recomp/runtime.h"

using namespace xkrnl;   // the kernel's types and functions (PVOID, HANDLE, PsCreateSystemThreadEx ...)

// TlsAlloc and TlsFree without <windows.h>, which must not meet xkrnl's headers (AGENTS: kernel rules).
extern "C" __declspec(dllimport) unsigned long __stdcall TlsAlloc();
extern "C" __declspec(dllimport) int __stdcall TlsFree(unsigned long index);

// The assembly below names these, so they have C names.
extern "C" {
uint32_t g_hooks_row_stub = 0;      // the row's stub, which the guest calls
uint32_t g_hooks_entry_eax = 0;
uint32_t g_hooks_entry_esi = 0;
uint32_t g_hooks_entry_edi = 0;
uint32_t g_hooks_entry_esp_moved = 0;   // ESP after the call, minus ESP before the push of the argument
double g_hooks_entry_st0 = 0;
}

namespace {

using game::recomp::Cpu;

constexpr uint32_t kEverythingIsGuestCode = 0xFFFFF000;
constexpr uint32_t kRowAddress = 0x00400000;   // the row's guest address: only its lookup matters
constexpr uint32_t kFakeKpcr = 0x00ABC000;

uint8_t* g_code = nullptr;
size_t g_code_used = 0;

uint8_t* put_code(const uint8_t* bytes, size_t size) {
    if (!g_code) {
        g_code = static_cast<uint8_t*>(xplat_vm_reserve(nullptr, 0x10000, 1));
        xplat_vm_commit(g_code, 0x10000, XPLAT_VM_READ | XPLAT_VM_WRITE | XPLAT_VM_EXEC);
    }
    uint8_t* at = g_code + g_code_used;
    std::memcpy(at, bytes, size);
    g_code_used += (size + 15) & ~size_t(15);
    return at;
}

// mov eax, [esp+4]; add eax, ecx; add eax, edx; mov ebx, 0x1234; xorps xmm1, xmm1; fld1; ret 4
const uint8_t kAddCode[] = {0x8B, 0x44, 0x24, 0x04, 0x03, 0xC1, 0x03, 0xC2, 0xBB, 0x34, 0x12, 0x00, 0x00,
                            0x0F, 0x57, 0xC9, 0xD9, 0xE8, 0xC2, 0x04, 0x00};
// fadd st(0), st(0); ret: takes its argument in ST0 and leaves it there, doubled (no new value)
const uint8_t kDoubleCode[] = {0xD8, 0xC0, 0xC3};

struct Results {
    bool host_ran = false;
    // call_x86 of kAddCode
    uint32_t eax = 0, ebx = 0, esi = 0, edi = 0, ebp = 0, esp_after = 0, guest_esp = 0, slot = 0;
    uint32_t returns_float = 0, st_top = 0;
    double st0 = 0;
    uint32_t xmm1_lane0 = 0, xmm3_lane2 = 0;
    uint32_t host_sp_before = 0, host_sp_after = 0, guest_sp_before = 0, guest_sp_after = 0;
    uint32_t fs_base = 0, tib_base = 0, tib_expected = 0;
    // call_x86 of kDoubleCode with 1.5 on the dynamic stack
    uint32_t arg_st_top = 0, arg_returns_float = 0;
    double arg_value = 0;
    // call_x86 of a stdcall host function behind a guest-entry stub
    uint32_t std_eax = 0, std_esp = 0, std_moved_slot = 0, std_call_slot = 0;
    // the entry
    uint32_t row_saw_ecx = 0, row_saw_arg = 0, row_saw_return = 0;
};
Results g_results;
uint8_t* g_add = nullptr;
uint8_t* g_double = nullptr;
uint8_t* g_host_add_stub = nullptr;
void(XBOXAPI* g_host_side_stub)() = nullptr;
unsigned long g_kpcr_slot = 0;

int XBOXAPI host_add(int a, int b) {
    return a * 10 + b;
}

uint32_t* switch_state() {
    return reinterpret_cast<uint32_t*>(uintptr_t(__readfsdword(xkrnl::stack_switch_tls_offset())));
}

uint32_t load(uint32_t address) {
    uint32_t v;
    std::memcpy(&v, reinterpret_cast<const void*>(uintptr_t(address)), 4);
    return v;
}

void store(uint32_t address, uint32_t v) {
    std::memcpy(reinterpret_cast<void*>(uintptr_t(address)), &v, 4);
}

// On the host stack, as a translation runs: the calls out.
void XBOXAPI host_side() {
    Results& r = g_results;
    r.host_ran = true;
    uint32_t* sw = switch_state();
    Cpu& c = game::hybrid::recompiled_cpu();
    c = Cpu{};
    // A guest stack area below the guest frames in use (guest_sp is the entry's save area).
    const uint32_t guest_esp = (sw[1] - 0x800) & ~0xFu;
    r.guest_esp = guest_esp;
    store(guest_esp, 5);   // the argument
    c.ecx = 10;
    c.edx = 20;
    c.esi = 0x51;
    c.edi = 0xD1;
    c.ebp = 0xB0;
    c.esp = guest_esp;
    c.xmm[1].lane[0] = 0x1111;
    c.xmm[3].lane[2] = 0xABCD;
    r.host_sp_before = sw[0];
    r.guest_sp_before = sw[1];
    game::hybrid::call_x86(uint32_t(uintptr_t(g_add)), guest_esp, 0xCAFEF00Du);
    r.host_sp_after = sw[0];
    r.guest_sp_after = sw[1];
    r.eax = c.eax;
    r.ebx = c.ebx;
    r.esi = c.esi;
    r.edi = c.edi;
    r.ebp = c.ebp;
    r.esp_after = c.esp;
    r.slot = load(guest_esp - 4);
    r.returns_float = c.returns_float;
    r.st_top = c.st_top;
    r.st0 = c.st0;
    r.xmm1_lane0 = c.xmm[1].lane[0];
    r.xmm3_lane2 = c.xmm[3].lane[2];
    r.fs_base = c.fs_base;
    r.tib_base = c.tib_base;

    // An x87 argument on the dynamic stack, left there by a callee that returns nothing new (spec M13-D5).
    c.esp = guest_esp;
    c.st[0] = 1.5;
    c.st_top = 1;
    game::hybrid::call_x86(uint32_t(uintptr_t(g_double)), guest_esp, 0);
    r.arg_st_top = c.st_top;
    r.arg_returns_float = c.returns_float;
    r.arg_value = c.st[0];

    // A stdcall host function behind xkrnl's guest-entry stub, which moves the return address up for its RET 8.
    c.esp = guest_esp;
    c.st_top = 0;
    store(guest_esp, 4);
    store(guest_esp + 4, 2);
    game::hybrid::call_x86(uint32_t(uintptr_t(g_host_add_stub)), guest_esp, 0x0BADC0DEu);
    r.std_eax = c.eax;
    r.std_esp = c.esp;
    r.std_moved_slot = load(c.esp - 4);
    r.std_call_slot = load(guest_esp - 4);
}

// The row's translation: reads ECX and its argument, returns ECX * 2 in EAX and 2.5 in ST0, changes ESI, and pops its
// return address and argument as a RET 4 does.
void row_body(Cpu& c) {
    g_results.row_saw_ecx = c.ecx;
    g_results.row_saw_return = load(c.esp);
    g_results.row_saw_arg = load(c.esp + 4);
    c.eax = c.ecx * 2;
    c.esi = 0x5151;
    c.st0 = 2.5;
    c.returns_float = 1;
    c.esp += 8;
}

}  // namespace

// Guest code: calls the row's stub with ECX = 21 and one argument, as x86 code calls a patched function, and records
// what the entry gives back. EBX, ESI, EDI and EBP are the caller's, so they are saved around it.
extern "C" __declspec(naked) void hooks_call_row() {
    __asm {
        pushad
        mov ecx, 21
        mov esi, 0
        mov edi, 0D1D1h
        mov ebx, esp
        push 77h
        call dword ptr [g_hooks_row_stub]
        mov g_hooks_entry_eax, eax
        mov g_hooks_entry_esi, esi
        mov g_hooks_entry_edi, edi
        mov eax, esp
        sub eax, ebx
        mov g_hooks_entry_esp_moved, eax
        fstp qword ptr [g_hooks_entry_st0]
        popad
        ret
    }
}

namespace {

void XBOXAPI hooks_root(PVOID) {
    __writefsdword(0xE10 + 4 * g_kpcr_slot, kFakeKpcr);   // this thread's "fake KPCR" (TEB.TlsSlots)
    g_results.tib_expected = __readfsdword(0x18);
    g_host_side_stub();
    hooks_call_row();
}

}  // namespace

TEST_CASE("recomp hooks: a call out and a row's entry keep every register, the x87 stack and the guest stack exact") {
    REQUIRE(xkrnl::stack_switch_supported());
    g_results = Results{};
    g_kpcr_slot = TlsAlloc();
    REQUIRE(g_kpcr_slot < 64);
    game::hybrid::install_recompiled(0xE10 + 4 * g_kpcr_slot, [] { return uint64_t(0); });
    game::hybrid::set_row_runner(nullptr);
    game::hybrid::set_recompiled_rows({game::recomp::DispatchEntry{kRowAddress, &row_body, 0}});
    g_add = put_code(kAddCode, sizeof kAddCode);
    g_double = put_code(kDoubleCode, sizeof kDoubleCode);
    uint8_t* code = put_code(kAddCode, xkrnl::kGuestEntryStubBytes);   // room, overwritten below
    REQUIRE(xkrnl::write_guest_entry_stub(code, reinterpret_cast<const void*>(&host_add)));
    g_host_add_stub = code;
    code = put_code(kAddCode, xkrnl::kGuestEntryStubBytes);
    REQUIRE(xkrnl::write_guest_entry_stub(code, reinterpret_cast<const void*>(&host_side)));
    g_host_side_stub = reinterpret_cast<void(XBOXAPI*)()>(code);
    uint8_t row_stub[game::hybrid::kRecompiledStubBytes] = {};
    code = put_code(row_stub, sizeof row_stub);
    game::hybrid::write_recompiled_stub(code, kRowAddress);
    g_hooks_row_stub = uint32_t(uintptr_t(code));
    {
        KernelFixture f({}, /*deterministic=*/true, kEverythingIsGuestCode);
        HANDLE h = 0;
        // Real code at its own address: the root runs as guest code on its stack block.
        const xkrnl::PKSTART_ROUTINE root = xkrnl::PKSTART_ROUTINE(reinterpret_cast<uintptr_t>(&hooks_root));
        REQUIRE(PsCreateSystemThreadEx(g(&h), 0, 0, 0, nullptr, root, 0, FALSE, FALSE, 0) == 0);
        LARGE_INTEGER ten_seconds;
        ten_seconds.QuadPart = -100'000'000;
        REQUIRE(NtWaitForSingleObject(h, FALSE, g(&ten_seconds)) == 0);
        NtClose(h);
    }
    game::recomp::set_hooks(nullptr);
    game::recomp::g_x87_ops = nullptr;
    game::hybrid::set_recompiled_rows({});
    TlsFree(g_kpcr_slot);

    const Results& r = g_results;
    REQUIRE(r.host_ran);
    // call_x86: the registers the code computed, the ones it left, ESP after its RET 4, ST0, XMM.
    CHECK(r.eax == 35u);
    CHECK(r.ebx == 0x1234u);
    CHECK(r.esi == 0x51u);
    CHECK(r.edi == 0xD1u);
    CHECK(r.ebp == 0xB0u);
    CHECK(r.esp_after == r.guest_esp + 4);
    CHECK(r.returns_float == 1u);
    CHECK(r.st0 == 1.0);
    CHECK(r.st_top == 0u);
    CHECK(r.xmm1_lane0 == 0u);
    CHECK(r.xmm3_lane2 == 0xABCDu);
    // The guest stack holds the original's return address where the CALL pushed a host one, and the switch state is
    // back as it was; the fs: bases are this thread's.
    CHECK(r.slot == 0xCAFEF00Du);
    CHECK(r.host_sp_after == r.host_sp_before);
    CHECK(r.guest_sp_after == r.guest_sp_before);
    CHECK(r.fs_base == kFakeKpcr);
    CHECK(r.tib_base == r.tib_expected);
    // An argument on the dynamic stack goes onto the FPU and comes back, doubled, with no result over it.
    CHECK(r.arg_st_top == 1u);
    CHECK(r.arg_returns_float == 0u);
    CHECK(r.arg_value == 3.0);
    // A stdcall host function: its result, its RET 8, and the original's return address in both slots.
    CHECK(r.std_eax == 42u);
    CHECK(r.std_esp == r.guest_esp + 8);
    CHECK(r.std_moved_slot == 0x0BADC0DEu);
    CHECK(r.std_call_slot == 0x0BADC0DEu);
    // The entry: the translation saw the caller's ECX, return address and argument; the caller got EAX, ESI, ST0 and
    // ESP back as the translation left them (RET 4: the argument popped), and EDI unchanged.
    CHECK(r.row_saw_ecx == 21u);
    CHECK(r.row_saw_arg == 0x77u);
    CHECK(r.row_saw_return != 0u);
    CHECK(g_hooks_entry_eax == 42u);
    CHECK(g_hooks_entry_esi == 0x5151u);
    CHECK(g_hooks_entry_edi == 0xD1D1u);
    CHECK(g_hooks_entry_esp_moved == 0u);
    CHECK(g_hooks_entry_st0 == 2.5);
}
#endif
