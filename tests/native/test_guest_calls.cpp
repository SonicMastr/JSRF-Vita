// The native host's guest calls (spec M14-D6, D7, D8): host code calling translated guest code on a guest thread's
// stack, and translated code calling host functions through the externals table. The guest code is the recompiler's
// fixture translation (tests/recomp/fixtures.py, game::recomp::fixtures), so these run on every host.
#include <doctest/doctest.h>
#include <game/recomp/runtime.h>
#include <game_overrides.h>
#include <guest_calls.h>
#include <overrides.h>
#include <recomp_generated.h>
#include <typed_game_row.h>
#include <xkrnl/adapter.h>
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>
#include <xkrnl/status.h>

#include <cstdint>
#include <cstring>
#include <string>

#include "native_fixture.h"

TEST_CASE("native CPU thread-local storage survives two concurrent host threads") {
    NativeFixture fixture;
    auto& cpu = native::thread_cpu();
    cpu.eax = 0x87654321;
    const uint32_t kpcr = xkrnl::current_kpcr();
    REQUIRE(native::check_thread_local_storage());
    CHECK(cpu.eax == 0x87654321);
    CHECK(xkrnl::current_kpcr() == kpcr);
}

using namespace xkrnl;

namespace {

// Fixture addresses (tests/recomp/fixtures.py).
constexpr uint32_t kAddArgs = 0x00011000;    // cdecl int(int a, int b)
constexpr uint32_t kSumDwords = 0x00011200;  // stdcall int(int* p, int n), RET 8
constexpr uint32_t kStoreFma = 0x00011500;   // cdecl void(float* p, float* out): *out = p[0] * p[1] + p[2]

// The native fixture (native_fixture.h) with the recompiler's fixtures as the translation.
struct FixtureTranslation : NativeFixture {
    FixtureTranslation() { game::recomp::fixtures::register_translation(); }
};

// A host function translated code calls: adds its two stack arguments, and calls the guest's add_args with them on
// the way, to show a host function can call back into guest code in the middle of a translated call.
uint32_t g_inner_result = 0;
uint32_t g_inner_esp = 0;   // the thread's ESP while the host function runs: where nested guest calls start
uint32_t XBOXAPI host_add_through_guest(uint32_t a, uint32_t b) {
    g_inner_esp = native::thread_cpu().esp;
    const uint32_t args[2] = {a, b};
    g_inner_result = call_routine(kAddArgs, args, 2);
    return a + b + 1000;
}

}  // namespace

TEST_CASE("native call_guest runs a translation on the thread's guest stack and gives ESP back") {
    FixtureTranslation f;
    game::recomp::Cpu& cpu = native::thread_cpu();
    const uint32_t esp = cpu.esp;
    CHECK(esp != 0);
    CHECK(cpu.fs_base == current_kpcr());
    CHECK(cpu.tib_base == cpu.fs_base);   // fs:[0] is the KPCR's NT_TIB (spec M14-D8)

    const uint32_t cdecl_args[2] = {40, 2};
    CHECK(call_routine(kAddArgs, cdecl_args, 2) == 42);
    CHECK(cpu.esp == esp);

    auto* values = static_cast<int32_t*>(f.block.bytes(12));
    values[0] = 5;
    values[1] = 6;
    values[2] = 7;
    const uint32_t stdcall_args[2] = {test_support::GuestBlock::addr(values), 3};
    CHECK(call_routine(kSumDwords, stdcall_args, 2) == 18);   // RET 8 popped them; ESP is still back
    CHECK(cpu.esp == esp);
}

TEST_CASE("a guest thread from PsCreateSystemThreadEx runs its translated system routine on its stack block") {
    FixtureTranslation f;
    auto* in = static_cast<float*>(f.block.bytes(12));
    in[0] = 2.0f;
    in[1] = 3.0f;
    in[2] = 0.5f;
    auto* out = static_cast<float*>(f.block.bytes(4));
    // SystemRoutine(StartRoutine, StartContext) = store_fma(p, out): the kernel passes the two values through as dwords.
    HANDLE thread = 0;
    REQUIRE(PsCreateSystemThreadEx(g(&thread), 0, 0x4000, 0, nullptr, test_support::GuestBlock::addr(in),
                                   test_support::GuestBlock::addr(out), FALSE, FALSE, kStoreFma) == STATUS_SUCCESS);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, nullptr) == STATUS_SUCCESS);
    CHECK(*out == 6.5f);
    CHECK(NtClose(thread) == STATUS_SUCCESS);
}

TEST_CASE("translated code reaches a host function by address through its adapter, which may call guest code") {
    FixtureTranslation f;
    constexpr uint32_t kHostAddress = 0x00055550;   // no translation there
    native::set_external(kHostAddress, adapter<&host_add_through_guest, CallConv::Stdcall>());
    game::recomp::Cpu& cpu = native::thread_cpu();
    const uint32_t esp = cpu.esp;
    // What a translated `push 7; push 5; call 0x00055550` leaves: the arguments, then the return address.
    cpu.esp -= 12;
    game::recomp::store32(cpu.esp, 0x00012345);
    game::recomp::store32(cpu.esp + 4, 5);
    game::recomp::store32(cpu.esp + 8, 7);
    game::recomp::call_indirect(cpu, kHostAddress);
    CHECK(cpu.eax == 1012);
    CHECK(g_inner_result == 12);          // the guest code it called ran on the same stack, below the call's frame
    CHECK(cpu.esp == esp);                // stdcall: the return address and both arguments are gone
}

TEST_CASE("a host call leaves the guest stack and ECX as the hybrid host's stack switch does (spec M14-D10)") {
    // libs/xkrnl/src/x86/stack_switch.cpp, xkrnl_guest_entry_common: below the return address the target (zeroed on
    // the way out) and the save area EBP, ESI, EDI, EAX, ECX, EDX, with 0 written over EAX and EDX (what the last host
    // function left in them differs between the hosts, spec M4b-R6); nested guest calls below that; the return address
    // moved up by the bytes the callee popped, and ECX pointing at it. Translated code that reads stack it never wrote
    // then reads the same bytes on both hosts.
    FixtureTranslation f;
    constexpr uint32_t kHostAddress = 0x00055550;
    native::set_external(kHostAddress, adapter<&host_add_through_guest, CallConv::Stdcall>());
    game::recomp::Cpu& cpu = native::thread_cpu();
    const uint32_t esp = cpu.esp;
    cpu.esp -= 12;
    const uint32_t ret_slot = cpu.esp;
    game::recomp::store32(ret_slot, 0x00012345);
    game::recomp::store32(ret_slot + 4, 5);
    game::recomp::store32(ret_slot + 8, 7);
    game::recomp::store32(ret_slot - 4, 0xEEEEEEEE);
    cpu.ebp = 0x0B0B0B0B;
    cpu.esi = 0x05050505;
    cpu.edi = 0x0D0D0D0D;
    cpu.eax = 0x0A0A0A0A;
    cpu.ecx = 0x0C0C0C0C;
    cpu.edx = 0x0E0E0E0E;
    game::recomp::call_indirect(cpu, kHostAddress);
    CHECK(game::recomp::load32(ret_slot - 4) == 0);
    CHECK(game::recomp::load32(ret_slot - 8) == 0x0B0B0B0B);
    CHECK(game::recomp::load32(ret_slot - 12) == 0x05050505);
    CHECK(game::recomp::load32(ret_slot - 16) == 0x0D0D0D0D);
    CHECK(game::recomp::load32(ret_slot - 20) == 0);   // EAX's slot
    CHECK(game::recomp::load32(ret_slot - 24) == 0x0C0C0C0C);
    CHECK(game::recomp::load32(ret_slot - 28) == 0);   // EDX's slot
    CHECK(g_inner_esp == ret_slot - 28);
    CHECK(game::recomp::load32(ret_slot + 8) == 0x00012345);   // RET 8 moved it over the last argument
    CHECK(game::recomp::load32(ret_slot + 4) == 5);
    CHECK(cpu.ecx == ret_slot + 8);
    CHECK(cpu.esp == esp);
    CHECK(cpu.ebp == 0x0B0B0B0B);
    CHECK(cpu.esi == 0x05050505);
    CHECK(cpu.edi == 0x0D0D0D0D);
}

namespace {
// The registers a guest routine starts with (a whole native Cpu function in place of add_args' translation): cdecl
// uint32_t(uint32_t x), returning x.
struct EntryRegisters {
    uint32_t eax, ecx, edx, ebx, esi, edi, ebp;
};
EntryRegisters g_entry{};
void records_entry_registers(game::recomp::Cpu& c) {
    g_entry = EntryRegisters{c.eax, c.ecx, c.edx, c.ebx, c.esi, c.edi, c.ebp};
    c.ebx = c.esi = c.edi = c.ebp = 0x5A5A5A5A;   // a callee that broke the convention: the caller's come back anyway
    c.eax = game::recomp::load32(c.esp + 4);
    c.esp += 4;   // RET
}
}  // namespace

TEST_CASE("host code calls guest code with EAX the routine's address and the others 0, as the hybrid host (M14-D10)") {
    // libs/xkrnl/src/x86/stack_switch.cpp, xkrnl_call_on_guest_stack: the hybrid host calls through EAX and clears the
    // other registers, so neither host's own values (there the switch's state, frame and argument array, host
    // addresses that differ between builds and runs) reach the guest stack through the routine's pushes or a guest
    // entry's save area. The caller's EBX, ESI, EDI and EBP come back when the routine returns.
    FixtureTranslation f;
    REQUIRE(native::override_with_function(kAddArgs, &records_entry_registers));
    game::recomp::Cpu& cpu = native::thread_cpu();
    const uint32_t esp = cpu.esp;
    cpu.eax = 0x0A0A0A0A;
    cpu.ecx = 0x0C0C0C0C;
    cpu.edx = 0x0E0E0E0E;
    cpu.ebx = 0x0B0B0B0B;
    cpu.esi = 0x05050505;
    cpu.edi = 0x0D0D0D0D;
    cpu.ebp = 0x0F0F0F0F;
    const uint32_t args[1] = {9};
    CHECK(call_routine(kAddArgs, args, 1) == 9);
    CHECK(g_entry.eax == kAddArgs);
    CHECK(g_entry.ecx == 0);
    CHECK(g_entry.edx == 0);
    CHECK(g_entry.ebx == 0);
    CHECK(g_entry.esi == 0);
    CHECK(g_entry.edi == 0);
    CHECK(g_entry.ebp == 0);
    CHECK(cpu.esp == esp);
    CHECK(cpu.ebx == 0x0B0B0B0B);
    CHECK(cpu.esi == 0x05050505);
    CHECK(cpu.edi == 0x0D0D0D0D);
    CHECK(cpu.ebp == 0x0F0F0F0F);
}

namespace {
uint32_t XCDECL host_multiply(uint32_t a, uint32_t b) {
    return a * b;
}
constexpr uint32_t kDoubleSum = 0x00011300;   // cdecl int(int a, int b): add_args(a, b) * 2, a direct call
}  // namespace

namespace {
const char* g_trapped_name = nullptr;
uint32_t g_trapped_address = 0;
void record_trap(const char* name, uint32_t address) {
    g_trapped_name = name;
    g_trapped_address = address;
}
}  // namespace

TEST_CASE("a trap override stops the run where the hybrid host traps, naming the function") {
    FixtureTranslation f;
    native::set_trap_handler(&record_trap);   // the default prints and stops the process
    g_trapped_name = nullptr;
    REQUIRE(native::override_with_trap(kAddArgs, "D3DDevice_Unsupported"));
    const uint32_t args[2] = {20, 3};
    call_routine(kDoubleSum, args, 2);   // double_sum calls add_args: the trap runs (and, in a test, returns)
    REQUIRE(g_trapped_name != nullptr);
    CHECK(std::string(g_trapped_name) == "D3DDevice_Unsupported");
    CHECK(g_trapped_address == kAddArgs);
    CHECK_FALSE(native::override_with_trap(0x00011001, "nowhere"));
    native::set_trap_handler(nullptr);
}

namespace {
std::string g_stop_line;
void record_stop(const char* line) {
    g_stop_line = line;
}
}  // namespace

TEST_CASE("a call of an address with no translation and no host function stops the run, naming it and its caller") {
    FixtureTranslation f;
    native::set_stop_handler(&record_stop);   // the default prints and aborts
    g_stop_line.clear();
    game::recomp::Cpu& cpu = native::thread_cpu();
    const uint32_t esp = cpu.esp;
    cpu.esp -= 4;
    game::recomp::store32(cpu.esp, 0x0014B52C);   // the return address a translated `call eax` pushed
    game::recomp::call_indirect(cpu, 0x00181212);  // in a test the handler returns, and so does the call
    CHECK(g_stop_line == "TRAP native: no translation and no host function at 0x00181212, called from 0x0014B52C");
    cpu.esp = esp;
    native::set_stop_handler(nullptr);
}

TEST_CASE("an override puts a host function in place of a translation for its direct callers (spec M14-D11)") {
    FixtureTranslation f;
    REQUIRE(native::override_with_adapter(kAddArgs, adapter<&host_multiply, CallConv::Cdecl>()));
    const uint32_t args[2] = {20, 3};
    CHECK(call_routine(kDoubleSum, args, 2) == 120);   // (20 * 3) * 2: double_sum's call of add_args ran the host
    CHECK(call_routine(kAddArgs, args, 2) == 60);      // and so does an indirect call of it
    CHECK_FALSE(native::override_with_adapter(0x00011001, adapter<&host_multiply, CallConv::Cdecl>()));
    native::clear_overrides();
    CHECK(call_routine(kDoubleSum, args, 2) == 46);    // the translation again: (20 + 3) * 2
}

namespace {
// A decompiled method (spec M12-D4): `this` in ECX, two stack arguments, popped by the callee.
uint32_t g_row_esp = 0;   // the thread's ESP while the row runs: where nested guest calls start
uint32_t portable_scale(uint32_t* self, uint32_t a, uint32_t b) {
    g_row_esp = native::thread_cpu().esp;
    *self = a * b;
    return a + b;
}

// A call of kAddArgs, overridden by portable_scale, from translated code: what it must leave.
void check_game_override_call(FixtureTranslation& f) {
    // host/patch/register_keeper.cpp keeps ECX and EDX (and EAX when the result is not there) below the return address,
    // copies the stack arguments below them and CALLs the row through the stack switch, which leaves its own residue
    // below that call's return address (xkrnl_guest_entry_common); the keeper zeroes that return address where the
    // switch left it, drops the copies, puts the registers back and returns as the original's RET 8 would.
    auto& self = f.block.object<uint32_t>(0);
    game::recomp::Cpu& cpu = native::thread_cpu();
    const uint32_t esp = cpu.esp;
    cpu.esp -= 12;
    const uint32_t e = cpu.esp;   // the caller's CALL left its return address here
    game::recomp::store32(e, 0x00012345);
    game::recomp::store32(e + 4, 7);
    game::recomp::store32(e + 8, 3);
    cpu.ebp = 0x0B0B0B0B;
    cpu.esi = 0x05050505;
    cpu.edi = 0x0D0D0D0D;
    cpu.eax = 0x0A0A0A0A;
    cpu.ecx = test_support::GuestBlock::addr(&self);
    cpu.edx = 0x0E0E0E0E;
    const uint32_t this_address = cpu.ecx;
    game::recomp::call_indirect(cpu, kAddArgs);
    CHECK(self == 21);
    CHECK(cpu.eax == 10);
    CHECK(cpu.ecx == this_address);   // kept
    CHECK(cpu.edx == 0x0E0E0E0E);     // kept
    CHECK(cpu.esp == esp);            // RET 8
    const uint32_t expected[] = {
        this_address, 0x0E0E0E0E,     // e-4, e-8: the keeper's ECX and EDX (its EAX too when the result is not in EAX)
        0, 7,                         // e-12, e-16: the argument copies; the last one where the switch put the return
        0,                            // e-20: the keeper's CALL's return address, zeroed
        0,                            // e-24: the switch's target slot, zeroed
        0x0B0B0B0B, 0x05050505, 0x0D0D0D0D, 0, this_address, 0,   // e-28...e-48: the switch's save area, EAX and
                                                                // EDX written over with 0
    };
    for (uint32_t i = 0; i < 12; ++i) {
        INFO("e - ", 4 * (i + 1));
        CHECK(game::recomp::load32(e - 4 * (i + 1)) == expected[i]);
    }
    CHECK(g_row_esp == e - 48);
    CHECK(game::recomp::load32(e) == 0x00012345);
    CHECK(game::recomp::load32(e + 4) == 7);
    CHECK(game::recomp::load32(e + 8) == 3);
}
}  // namespace

TEST_CASE("a game override leaves the guest stack and registers as the hybrid host's entry for it does (M14-D10)") {
    FixtureTranslation f;
    REQUIRE(native::override_with_game_row(kAddArgs, portable_adapter<&portable_scale, CallConv::Thiscall>(),
                                           portable_call_shape<&portable_scale, CallConv::Thiscall>()));
    check_game_override_call(f);
}

TEST_CASE("a game override's compile-time bridge runs from its slot and leaves what the generic bridge leaves") {
    // boot.cpp installs every selected row with its compile-time bridge (typed_game_row.h, game_overrides.cpp): the
    // slot runs it directly, and game_row_matches still knows the row by its adapter and shape (M16-D16's checks).
    FixtureTranslation f;
    const auto entry = portable_adapter<&portable_scale, CallConv::Thiscall>();
    const auto shape = portable_call_shape<&portable_scale, CallConv::Thiscall>();
    const game::recomp::Function bridge = &native::run_typed_game_row<&portable_scale, CallConv::Thiscall>;
    REQUIRE(native::override_with_game_row(kAddArgs, entry, shape, bridge));
    CHECK(game::recomp::find_function(kAddArgs) == bridge);
    CHECK(native::game_row_matches(kAddArgs, entry, shape));
    xkrnl::CallShape other = shape;
    other.callee_pops = false;
    CHECK_FALSE(native::game_row_matches(kAddArgs, entry, other));
    check_game_override_call(f);
    native::clear_overrides();
    CHECK(game::recomp::find_function(kAddArgs) != bridge);   // the translation again
    CHECK_FALSE(native::game_row_matches(kAddArgs, entry, shape));
}

TEST_CASE("an override list's row takes its adapter, call shape and compile-time bridge from one function") {
    // game_overrides.cpp's JSRF_ROW names the function and convention once, through make_game_override, so a row's
    // slot cannot run a bridge for another function or convention than the adapter and shape game_row_matches knows.
    const native::GameOverride r =
        native::make_game_override<&portable_scale, CallConv::Thiscall>(kAddArgs, "portable_scale", "5589E5");
    constexpr xkrnl::CallShape shape = portable_call_shape<&portable_scale, CallConv::Thiscall>();
    CHECK(r.address == kAddArgs);
    CHECK(std::string(r.name) == "portable_scale");
    CHECK(std::string(r.bytes) == "5589E5");
    CHECK(r.entry == portable_adapter<&portable_scale, CallConv::Thiscall>());
    CHECK(r.shape.stack_bytes == shape.stack_bytes);
    CHECK(r.shape.callee_pops == shape.callee_pops);
    CHECK(r.shape.result_in_eax == shape.result_in_eax);
    CHECK(r.shape.result_in_edx == shape.result_in_edx);
    CHECK(r.bridge == &native::run_typed_game_row<&portable_scale, CallConv::Thiscall>);
}

TEST_CASE("the native host's game overrides are the override lists' rows, each with an adapter (spec M14-D11)") {
    const std::vector<native::GameOverride>& rows = native::game_overrides();
    CHECK(rows.size() == 462);   // every area's list (game/overrides/), the hybrid host's real rows
    for (const native::GameOverride& r : rows) {
        INFO(r.name);
        CHECK(r.entry != nullptr);
        CHECK(r.bridge != nullptr);   // its compile-time bridge (typed_game_row.h), which boot.cpp installs
        CHECK(std::strlen(r.bytes) >= 10);   // at least the 5 bytes a JMP covers
    }
    CHECK(std::string(rows.front().name) == "rng_seed");
    CHECK(rows.front().address == 0x0014C2A0);
}

TEST_CASE("an override must pop what the original's RET n pops, as the translation's dispatch table says (M14-D11)") {
    FixtureTranslation f;
    xkrnl::CallShape stdcall8;
    stdcall8.stack_bytes = 8;
    stdcall8.callee_pops = true;
    std::string err;
    CHECK(native::pops_like_original(kSumDwords, stdcall8, err));   // sum_dwords: RET 8
    xkrnl::CallShape stdcall4 = stdcall8;
    stdcall4.stack_bytes = 4;
    CHECK_FALSE(native::pops_like_original(kSumDwords, stdcall4, err));
    CHECK(err == "pops 4 argument bytes where the original's RET pops 8");
    xkrnl::CallShape cdecl8 = stdcall8;
    cdecl8.callee_pops = false;
    CHECK_FALSE(native::pops_like_original(kSumDwords, cdecl8, err));   // the caller would pop them twice
    CHECK(native::pops_like_original(kAddArgs, cdecl8, err));           // add_args: RET
    CHECK(native::pops_like_original(0x00055550, stdcall4, err));       // nothing translated there: nothing to check
}
